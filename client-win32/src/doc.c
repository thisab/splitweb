/* Splitweb Win32 client: the session, its memory and its input.
 *
 * The input is either a local stream fixture (a server-to-client stream with
 * its preamble, read in 4 KiB pieces; each fixture is a new session, and the
 * answers the client would send are encoded and logged), or the connection
 * to a server (net.c; each connection is a new session, and answers are
 * sent). */
#include <string.h>
#include "sw_win.h"
#include "rxloop.h"
#include "ia.h"

/* --------------------------------------------------------------- memory */

/* Every allocation, the library's included, comes from this program's
 * private heap and is counted here: requested bytes, not the heap's own
 * overhead. The library also charges its own model of it (D-068). */
void *mem_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    p = HeapAlloc(G.heap, 0, n ? n : 1);
    if (!p) {
        G.heap_fail++;
        if (G.s && G.mc.budget_a > 0) {
            unsigned act = mc_on_alloc_fail(&G.mc, G.s->l1_used, (sw_u32)GetTickCount());
            if (act & MC_ACT_CAP_CHANGED)
                sw_store_set_l1_cap(G.s, G.mc.l1_soft_cap);
            if (act & (MC_ACT_CAP_CHANGED | MC_ACT_STATE_CHANGED))
                log_line("memctrl: alloc failure (%lu bytes): state %s L_soft %lu (A %lu, U %lu, L %lu)",
                         (unsigned long)n, mc_state_name(G.mc.state), (unsigned long)G.mc.l1_soft_cap,
                         (unsigned long)G.mc.budget_a, (unsigned long)G.s->image_used.lo,
                         (unsigned long)G.s->l1_used);
        }
        return 0;
    }
    G.heap_live += (unsigned long)n;
    if (G.heap_live > G.heap_peak)
        G.heap_peak = G.heap_live;
    G.heap_count++;
    return p;
}

void mem_free(void *user, void *p, sw_size n)
{
    (void)user;
    if (!p)
        return;
    HeapFree(G.heap, 0, p);
    G.heap_live -= (unsigned long)n;
}

/* ---------------------------------------------------------------- faces */

/* The declared faces (D-079): SCALABLE, windows-1252, no advance tables
 * until milestone 2.5d. Face ids are fixed; a face not installed is not
 * declared. */
static const struct { sw_u16 id; const char *family; sw_u8 style; } faces[12] = {
    { 1, "Arial", 0 }, { 2, "Arial", 1 }, { 3, "Arial", 2 }, { 4, "Arial", 3 },
    { 5, "Times New Roman", 0 }, { 6, "Times New Roman", 1 },
    { 7, "Times New Roman", 2 }, { 8, "Times New Roman", 3 },
    { 9, "Courier New", 0 }, { 10, "Courier New", 1 },
    { 11, "Courier New", 2 }, { 12, "Courier New", 3 },
};

static int CALLBACK face_found(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM l)
{
    (void)lf;
    (void)tm;
    if (type & TRUETYPE_FONTTYPE)
        *(int *)l = 1;
    return 1;
}

const char *doc_face_family(sw_u16 face_id, sw_u8 *style)
{
    if (face_id < 1 || face_id > 12)
        return 0;
    *style = faces[face_id - 1].style;
    return faces[face_id - 1].family;
}

int doc_init(void)
{
    static sw_u8 buf[2048 + SW_HEADER_SIZE];
    sw_writer w;
    HDC dc = GetDC(NULL);
    int i, have[3] = { 0, 0, 0 };
    for (i = 0; i < 3; i++)
        EnumFontFamiliesA(dc, faces[4 * i].family, (FONTENUMPROCA)face_found, (LPARAM)&have[i]);
    ReleaseDC(NULL, dc);
    sw_w_init(&w, buf, sizeof(buf), 65536UL);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    for (i = 0; i < 12; i++) {
        if (!have[i / 4])
            continue;
        sw_tlv_font_begin(&w, faces[i].id, faces[i].style, 1, SW_CS_WINDOWS_1252,
                          faces[i].family, 0);
        sw_w_tlv_end(&w);
        G.faces++;
    }
    sw_w_frame_end(&w);
    if (sw_w_status(&w) != SW_OK)
        return 0;
    G.hello_len = w.len - SW_HEADER_SIZE;
    memcpy(G.hello, buf + SW_HEADER_SIZE, (size_t)G.hello_len);
    log_line("faces declared: %d (Arial %s, Times New Roman %s, Courier New %s)", G.faces,
             have[0] ? "yes" : "no", have[1] ? "yes" : "no", have[2] ? "yes" : "no");
    return 1;
}

/* --------------------------------------------------------------- input */

/* Input from either source passes through inbuf: the fixture file is read
 * into it, and so is the socket (one recv of at most 4 KiB at a time); the
 * decoder copies frames only into its own frame buffer, and image rows go
 * straight from inbuf to the image sink. */
static sw_u8 inbuf[4096];
static DWORD in_len, in_pos;

#define NET_SLICE_BYTES 16384UL  /* network input per call, then the queue */

static void close_file(void)
{
    if (G.file && G.file != INVALID_HANDLE_VALUE)
        CloseHandle(G.file);
    G.file = 0;
    G.feeding = 0;
    in_len = in_pos = 0;
}

void doc_release(void)
{
    close_file();
    if (G.s) {
        doc_mem_log_stats("session-end");
        sw_session_release(G.s);
        mem_free(0, G.s, sizeof(sw_session));
        G.s = 0;
    }
    if (G.rq.q) {
        if (G.rq.n)
            log_line("session: %u image reports not sent (the session ended)", G.rq.n);
        log_line("session: image reports: %lu queued, %lu sent, %lu lost", G.rq.queued, G.rq.sent,
                 G.rq.full);
        mem_free(0, G.rq.q, (sw_size)G.rq.cap * sizeof(pp_report));
    }
    pp_queue_init(&G.rq, 0, 0);
    draw_fonts_release();
    draw_stretch_release();     /* the next session allocates it again if it needs it (D-167) */
}

/* What the next session offers (D-135): computed once, before the session,
 * for its parameters and for HELLO. net: a connection, else a fixture, which
 * is a recorded server stream and may use whatever this client can draw. */
/* [images] of the INI file (IMAGES.md 4.6): each value only lowers.
 * Codecs: a missing section or key keeps the automatic choice, an empty value
 * asks for RAW only; the key is read twice with two printable defaults
 * (caps_codecs_setting), not with a control-character sentinel default, which
 * the client no longer relies on (D-138: on Windows 98, without the key, the
 * former reading asked for RAW only; the profile API's part is not measured). */
static void read_overrides(caps_over *o)
{
    char t[64], u[64];
    caps_over_none(o);
    o->budget_kib = (sw_u32)GetPrivateProfileIntA("images", "ImageBudgetKiB", -1, G.ini);
    o->reserve_kib = (sw_u32)GetPrivateProfileIntA("images", "DecodeReserveKiB", -1, G.ini);
    o->max_enc_kib = (sw_u32)GetPrivateProfileIntA("images", "MaxEncodedKiB", -1, G.ini);
    o->max_dec_kib = (sw_u32)GetPrivateProfileIntA("images", "MaxDecodedKiB", -1, G.ini);
    GetPrivateProfileStringA("images", "Codecs", CAPS_CODECS_DEFAULT_A, t, sizeof(t), G.ini);
    GetPrivateProfileStringA("images", "Codecs", CAPS_CODECS_DEFAULT_B, u, sizeof(u), G.ini);
    o->codecs = caps_codecs_setting(t, u);
    if (o->codecs < 0) {
        /* measurement for D-138: what the former sentinel default returns
           for this missing key on this system (one read, log only) */
        GetPrivateProfileStringA("images", "Codecs", "\x01", u, sizeof(u), G.ini);
        log_line("images: [images] Codecs not set: automatic (probe: a default of byte 0x01 came back as "
                 "%d byte(s), first byte 0x%02x)", lstrlenA(u), (unsigned)(unsigned char)u[0]);
    } else
        log_line("images: [images] Codecs = \"%s\": %s%s%s", t, o->codecs & CAPS_DEFLATE ? "deflate " : "",
                 o->codecs & CAPS_JPEG ? "jpeg" : "", o->codecs ? "" : "RAW only");
}

static void caps_compute(int net)
{
    sww_caps *c = &G.caps;
    const sww_profile *pf = G.prof;
    memset(c, 0, sizeof(*c));
    if (net) {
        /* one pixel format, as in 0.3 (D-086, D-135 F2) */
        char pfs[32];
        int pfok = 1;
        sw_u8 pfset;
        c->pal8 = pf->mib <= 2 || G.bpp <= 8;
        GetPrivateProfileStringA("images", "PixelFormat", "", pfs, sizeof(pfs), G.ini);
        pfset = caps_parse_pixel_format(pfs, &pfok);
        if (!pfok)
            log_line("images: [images] PixelFormat \"%s\" invalid; using default (auto)", pfs);
        /* the display's own 5-6-5 layout when verified (D6.1), else the canonical RGB555 */
        c->format = caps_choose_format(c->pal8, G.native565, pfset);
        if (!c->pal8)
            log_line("images: session pixel format %s (display %d bits, native 5-6-5 path %s, [images] PixelFormat %s)",
                     c->format == SW_PF_RGB565 ? "RGB565" : "RGB555", G.bpp, G.native565 ? "verified" : "not available",
                     pfset == CAPS_PIXFMT_RGB555 ? "rgb555" : "auto");
        c->formats = SW_FORMAT_BIT(c->format);
        c->features = net_offered_features(0);
        if (c->pal8)
            c->ident = draw_declare_palette(c->rgb, 1);  /* the realized identity palette, or the stand-in (D-108) */
        else
            draw_session_palette(0);
    } else {
        c->pal8 = 1;
        c->format = SW_PF_PAL8;
        c->formats = (sw_u16)(SW_FORMAT_BIT(SW_PF_PAL8) | SW_FORMAT_BIT(SW_PF_RGB555)
                              | SW_FORMAT_BIT(SW_PF_RGB565) | SW_FORMAT_BIT(SW_PF_RGB888));
        c->features = net_offered_features(1);
        draw_declare_palette(c->rgb, 0);   /* fixtures are generated for the stand-in */
    }
    /* the image budget (IMAGES.md 4.1-4.2, D5.2 Strategy E): V_eff is read once
       per session before any image is allocated; counterfactual Policy A
       (phys_free only) is computed and logged alongside Strategy E. */
    {
        sw_u32 other = caps_other(pf, (sw_u32)G.draw_cap);
        sw_u32 kappa = 0, rcache = 0, v_eff;
        /* the interaction state is fixed and outside the document's (10.14) */
        if (c->features & SW_FEATURE_BIT(SW_FEAT_INTERACTION)) {
            other += (sw_u32)ia_fixed_bytes();
            log_line("interaction: %lu bytes of its state counted in O", ia_fixed_bytes());
        }
        memadv_sample(&G.memadv, &G.mc_init_sn);
        read_overrides(&c->over);
        caps_budget_compute(&G.b_orig, (sw_u32)G.phys, G.mc_init_sn.phys_free, other, &c->over);
        v_eff = mc_effective_avail(&G.mc_init_sn, &kappa, &rcache);
        caps_budget_compute(&c->b, (sw_u32)G.phys, v_eff, other, &c->over);
        log_line("memadv: cache_rel=%u paging_rel=%u free=%lu cache=%lu cmin=%lu R=%lu kappa=%lu/1024 V_eff=%lu swap=%lu/%lu page_outs=%lu",
                 (unsigned)G.mc_init_sn.cache_reliable, (unsigned)G.mc_init_sn.paging_reliable,
                 (unsigned long)G.mc_init_sn.phys_free, (unsigned long)G.mc_init_sn.cache_current,
                 (unsigned long)G.mc_init_sn.cache_min, (unsigned long)rcache, (unsigned long)kappa,
                 (unsigned long)v_eff, (unsigned long)G.mc_init_sn.swap_in_use,
                 (unsigned long)G.mc_init_sn.swap_size, (unsigned long)G.mc_init_sn.page_outs);
        log_line("images: Policy A counterfactual: V %lu -> A %lu (tier %d); Strategy E: V_eff %lu -> A %lu (tier %d)",
                 (unsigned long)G.b_orig.avail, (unsigned long)G.b_orig.budget, G.b_orig.tier,
                 (unsigned long)c->b.avail, (unsigned long)c->b.budget, c->b.tier);
    }
    caps_limits(&c->lim, pf, &c->b);
    c->ws_max = c->b.ws_max;
    c->mem_limit = caps_mem_limit(pf, pf->max_message, &c->b, (sw_u32)sizeof(sw_image), c->pal8);
    /* the codecs the tier allows (4.2); none when A = 0 */
    c->features = (sw_u16)(c->features | caps_codec_features(&c->b));
    log_line("images: P %lu, V %lu, O %lu, H %lu, 0.30 P %lu: A %lu (tier %d), R %lu, max_encoded %lu, max_decoded %lu, "
             "codecs %s%s, W_max %lu, library limit %lu%s%s", (unsigned long)c->b.phys, (unsigned long)c->b.avail,
             (unsigned long)c->b.other, (unsigned long)c->b.headroom, (unsigned long)c->b.cap30,
             (unsigned long)c->b.budget, c->b.tier, (unsigned long)c->b.reserve, (unsigned long)c->b.max_encoded,
             (unsigned long)c->b.max_decoded, (c->b.codecs & CAPS_DEFLATE) ? "deflate " : "",
             (c->b.codecs & CAPS_JPEG) ? "jpeg" : c->b.codecs ? "" : "none", (unsigned long)c->ws_max,
             (unsigned long)c->mem_limit, c->b.lowered ? "; lowered by [images]" : "",
             c->b.ignored ? "; a value of [images] above the computed one was ignored" : "");
    if (!c->b.budget)
        log_line("images: insufficient memory for images: every image is a placeholder");
}

/* The status note of a session whose image budget is 0 (IMAGES.md 4.2). */
const char *doc_images_note(void)
{
    return G.s && !G.caps.b.budget ? " Insufficient memory for images." : "";
}

/* Apply controller action to the active session store and log transitions.
   An upward step of the cap with a soft-refused image now eligible repaints
   the view once, so it is drawn without waiting for input (D7.1). */
static void memctrl_apply(unsigned act, const mc_snapshot *sn)
{
    if (!G.s)
        return;
    if (act & MC_ACT_CAP_CHANGED) {
        sw_u32 before = G.s->l1_soft_cap;
        sw_store_set_l1_cap(G.s, G.mc.l1_soft_cap);
        if (G.mc.l1_soft_cap > before && before != 0xFFFFFFFFUL && G.view
            && sw_store_soft_retry_due(G.s)) {
            InvalidateRect(G.view, NULL, FALSE);
            G.mc_repaints++;
        }
    }
    if (act & MC_ACT_TRIM_L1)
        sw_store_trim_l1(G.s, G.mc.trim_target);
    if (act & (MC_ACT_CAP_CHANGED | MC_ACT_STATE_CHANGED | MC_ACT_MONITOR_DEGRADED | MC_ACT_COUNTER_RESET
               | MC_ACT_TRIM_L1))
        log_line("memctrl: state %s L_soft %lu (A %lu, U %lu, L %lu) act 0x%x reason 0x%x free %lu cache %lu swap %lu po %lu"
                 " T %lu V %lu trim %lu",
                 mc_state_name(G.mc.state), (unsigned long)G.mc.l1_soft_cap,
                 (unsigned long)G.mc.budget_a, (unsigned long)G.s->image_used.lo,
                 (unsigned long)G.s->l1_used, act, G.mc.last_reason,
                 sn ? (unsigned long)sn->phys_free : 0UL,
                 sn ? (unsigned long)sn->cache_current : 0UL,
                 sn ? (unsigned long)sn->swap_in_use : 0UL,
                 sn ? (unsigned long)sn->page_outs : 0UL,
                 (unsigned long)G.mc.last_t, (unsigned long)G.mc.last_v,
                 (act & MC_ACT_TRIM_L1) ? (unsigned long)G.mc.trim_target : 0UL);
}

static void mem_check_at(sw_u32 now, int force)
{
    mc_snapshot sn;
    unsigned act;
    memadv_sample(&G.memadv, &sn);
    act = mc_update(&G.mc, &sn, G.s->l1_used, now, force);
    memctrl_apply(act, &sn);
}

void doc_mem_check(int force)
{
    sw_u32 now;
    if (!G.s || G.mc.budget_a == 0)
        return;
    now = (sw_u32)GetTickCount();
    if (!force && !mc_should_sample(&G.mc, now))
        return;
    mem_check_at(now, force);
}

/* Paint-independent sampling (D7.1): from TIMER_NET, at most once a second,
   so that evidence, calm and recovery do not wait for paints. */
static void doc_mem_idle(void)
{
    sw_u32 now;
    if (!G.s || G.mc.budget_a == 0)
        return;
    now = (sw_u32)GetTickCount();
    if (!mc_should_sample_idle(&G.mc, now))
        return;
    G.mc_idle_samples++;
    mem_check_at(now, 0);
}

void doc_mem_log_stats(const char *tag)
{
    const sw_session *s = G.s;
    unsigned long avg = G.memadv.queries ? (unsigned long)(G.memadv.total_us / G.memadv.queries) : 0UL;
    log_line("memctrl %s: state %s cache_en %d L_soft %lu (min %lu, A %lu) U %lu L %lu W_peak %lu; "
             "samples %lu escalations %lu recoveries %lu alloc_fails %lu guard_refusals %lu "
             "soft_refusals %lu soft_evictions %lu resets %lu degraded %lu; "
             "clamps %lu invalid %lu idle_samples %lu repaints %lu T %lu V %lu; "
             "swap init %lu peak %lu now %lu; advisor queries %lu total %lu us avg %lu us max %lu us",
             tag ? tag : "", mc_state_name(G.mc.state), G.mc.cache_enabled,
             (unsigned long)G.mc.l1_soft_cap, (unsigned long)G.mc.l1_soft_min,
             (unsigned long)G.mc.budget_a,
             s ? (unsigned long)s->image_used.lo : 0UL,
             s ? (unsigned long)s->l1_used : 0UL,
             s ? (unsigned long)s->stats.ws_peak : 0UL,
             (unsigned long)G.mc.samples, (unsigned long)G.mc.escalations,
             (unsigned long)G.mc.recoveries, (unsigned long)G.mc.alloc_fails,
             (unsigned long)G.mc.guard_refusals,
             s ? (unsigned long)s->stats.soft_refusals : 0UL,
             s ? (unsigned long)s->stats.soft_evictions : 0UL,
             (unsigned long)G.mc.counter_resets, (unsigned long)G.mc.degraded_events,
             (unsigned long)G.mc.clamps, (unsigned long)G.mc.invalid_samples,
             (unsigned long)G.mc_idle_samples, (unsigned long)G.mc_repaints,
             (unsigned long)G.mc.last_t, (unsigned long)G.mc.last_v,
             (unsigned long)G.mc.swap_init, (unsigned long)G.mc.swap_peak,
             (unsigned long)G.mc.prev_swap,
             (unsigned long)G.memadv.queries, (unsigned long)G.memadv.total_us,
             avg, (unsigned long)G.memadv.max_us);
}

/* The swap guard (IMAGES.md 4.8, D5.2 Strategy E): before a copy of 1 MiB or
   more, take a fresh advisor sample, update the pressure controller, refuse
   under active pressure, and otherwise check reliable cache-aware availability
   (falling back to phys_free when unavailable or DEGRADED) without
   double-counting already-resident client allocations. */
static int img_guard(void *user, sw_u32 size)
{
    mc_snapshot sn;
    unsigned act = 0;
    int ok;
    (void)user;
    memadv_sample(&G.memadv, &sn);
    ok = mc_guard_allow(&G.mc, &sn, size, G.s ? G.s->l1_used : 0UL,
                        (sw_u32)GetTickCount(), &act);
    memctrl_apply(act, &sn);
    if (ok)
        return 1;
    log_line("images: swap guard: a copy of %lu bytes refused (state %s, free %lu, V_eff %lu, H %lu)",
             (unsigned long)size, mc_state_name(G.mc.state), (unsigned long)sn.phys_free,
             (unsigned long)mc_effective_avail(&sn, 0, 0), (unsigned long)G.caps.b.headroom);
    return 0;
}

static int session_new(sw_u16 viewport_width)
{
    sw_session_params p;
    const sww_caps *c = &G.caps;
    G.s = (sw_session *)mem_alloc(0, sizeof(sw_session));
    if (!G.s)
        return 0;
    caps_session_params(&p, G.prof, &c->b, &c->lim, c->features, c->format, c->formats,
                        c->pal8 ? c->rgb : 0);
    p.dec.viewport_width = viewport_width;
    {
        /* JPEG decoder settings (D4, D5/D5.1): default is s2 (accurate integer IDCT,
           non-fancy/merged upsampling) with automatic MMX dispatch (scalar fallback).
           Invalid INI values fall back predictably to their defaults with a log note. */
        char idct_s[32], up_s[32], mmx_s[32], pal8_s[32];
        int idct_ok = 1, up_ok = 1, mmx_ok = 1, pal8_ok = 1;
        sw_u8 idct_opt, up_opt, simd_opt, pal8_opt;
        unsigned simd = sw_simd_caps();
        GetPrivateProfileStringA("images", "JpegIdct", "", idct_s, sizeof(idct_s), G.ini);
        GetPrivateProfileStringA("images", "JpegUpsampling", "", up_s, sizeof(up_s), G.ini);
        GetPrivateProfileStringA("images", "JpegMmx", "", mmx_s, sizeof(mmx_s), G.ini);
        GetPrivateProfileStringA("images", "Pal8Map", "", pal8_s, sizeof(pal8_s), G.ini);
        idct_opt = caps_parse_jpeg_idct(idct_s, &idct_ok);
        up_opt = caps_parse_jpeg_upsampling(up_s, &up_ok);
        simd_opt = caps_parse_jpeg_mmx(mmx_s, &mmx_ok);
        pal8_opt = caps_parse_pal8_map(pal8_s, &pal8_ok);
        if (!idct_ok)
            log_line("images: [images] JpegIdct \"%s\" invalid; using default (accurate)", idct_s);
        if (!up_ok)
            log_line("images: [images] JpegUpsampling \"%s\" invalid; using default (merged)", up_s);
        if (!mmx_ok)
            log_line("images: [images] JpegMmx \"%s\" invalid; using default (auto)", mmx_s);
        if (!pal8_ok)
            log_line("images: [images] Pal8Map \"%s\" invalid; using default (auto)", pal8_s);
        p.jpeg_opts = (sw_u8)(idct_opt | up_opt);
        p.simd = simd_opt;
        p.pal8_mode = pal8_opt;
        log_line("images: JPEG options: idct=%s upsampling=%s pal8_map=%s (jpeg_opts=%u)",
                 (p.jpeg_opts & SW_JPEG_FAST_IDCT) ? "fast" : "accurate",
                 (p.jpeg_opts & SW_JPEG_NO_FANCY) ? "merged" : "fancy",
                 pal8_opt == SW_PAL8_MAP_LAZY ? "lazy"
                 : (pal8_opt == SW_PAL8_MAP_COMPLETE ? "complete" : "auto"),
                 (unsigned)p.jpeg_opts);
        if (simd & SW_SIMD_CAP_BUILD) {
            int on = (simd_opt == SW_SIMD_AUTO);
            log_line("images: JPEG MMX routines built in; CPU MMX %s; [images] JpegMmx %s: %s",
                     simd & SW_SIMD_CAP_MMX ? "yes" : "no", on ? "auto" : "0",
                     on && (simd & SW_SIMD_CAP_MMX) ? "MMX" : "scalar");
        }
    }
    p.fonts = G.hello;
    p.fonts_len = G.hello_len;
    {
        unsigned long forced = G.img.fail_next;     /* imgfail before a go applies to its session */
        memset(&G.img, 0, sizeof(G.img));
        G.img.fail_next = forced;
    }
    im_sink(&G.img, &p.sink);
    G.img.granule = p.mem_granule;
    G.img.overhead = p.mem_overhead;
    G.img.guard = img_guard;
    G.img.guard_min = CAPS_GUARD_MIN;
    G.img.decoding = draw_decoding;
    im_copy_ops(&G.img, &p.copy);
    if (perf_on()) {
        p.decode_clock = perf_clock_fn;
        p.decode_done = perf_decode_phase_done;
    }
    /* the report queue (D-135 F5, D-136 a): two per image; see
       PP_QUEUE_BOUND for why that bounds it */
    {
        unsigned cap = PP_QUEUE_BOUND(p.max_images);
        pp_queue_init(&G.rq, (pp_report *)mem_alloc(0, (sw_size)cap * sizeof(pp_report)), cap);
    }
    if (!G.rq.q || sw_session_init(G.s, &G.alloc, &p) != SW_OK) {
        mem_free(0, G.rq.q, (sw_size)G.rq.cap * sizeof(pp_report));
        pp_queue_init(&G.rq, 0, 0);
        mem_free(0, G.s, sizeof(sw_session));
        G.s = 0;
        return 0;
    }
    mc_init(&G.mc, c->b.budget, c->b.headroom, &G.mc_init_sn, (sw_u32)GetTickCount());
    G.mc_idle_samples = G.mc_repaints = 0;
    G.session_serial++;
    return 1;
}

static void session_reset(void)
{
    doc_release();
    G.file_name[0] = 0;
    G.docs = G.fed = 0;
    G.paused = G.eof = G.fatal = 0;
    G.charset_ok = 1;
    view_document_changed();
}

int doc_open(const char *file, const char *url)
{
    char name[MAX_PATH];
    lstrcpyA(name, file);
    session_reset();
    G.file = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, NULL);
    if (G.file == INVALID_HANDLE_VALUE) {
        G.file = 0;
        sww_status("Cannot open the local fixture for %s.", url);
        sww_title();
        sww_nav_buttons();
        return 0;
    }
    /* a fixture's viewport is the stream's: no width check */
    caps_compute(0);
    if (!session_new(0)) {
        close_file();
        sww_status("The session could not start.");
        return 0;
    }
    lstrcpyA(G.file_name, name);
    G.feeding = 1;
    G.step = 1;
    sww_title();
    sww_nav_buttons();
    sww_status("Loading local fixture %s ...%s", url, doc_images_note());
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
    return 1;
}

/* A new session for a new connection: nothing survives a reconnection
 * (6.1). The document shown so far is released with the old session. */
int doc_open_net(void)
{
    session_reset();
    in_len = in_pos = 0;
    caps_compute(1);
    if (!session_new(G.declared_w ? G.declared_w : (sw_u16)G.vw))
        return 0;
    G.feeding = 1;
    G.step = 0;
    return 1;
}

/* The connection closed: what arrived stays shown, nothing more is read. */
void doc_net_closed(void)
{
    dl_closed();
    G.feeding = 0;
    in_len = in_pos = 0;
    if (G.s && G.s->in_doc)
        log_line("network: the connection closed inside a document; it stays incomplete");
}

static void answer(sw_u16 code, sw_u32 subject)
{
    sw_u8 b[64];
    sw_writer w;
    if (G.net) {
        net_client_error(code, subject);
        return;
    }
    sw_w_init(&w, b, sizeof(b), 65536UL);
    sw_enc_client_error(&w, code, subject, 0);
    log_line("answer (not sent, local fixture): CLIENT_ERROR code %u subject %lu, %lu bytes",
             (unsigned)code, (unsigned long)subject, (unsigned long)w.len);
}

/* ------------------------------------------------------- image reports */

/* A report that did not fit the queue: never, with its bound (PP_QUEUE_BOUND);
 * logged and counted, never dropped silently. */
static void report_lost(void *u, const sw_response *r)
{
    (void)u;
    log_line("session: image report queue full: CLIENT_ERROR %u for image %lu not sent",
             (unsigned)r->code, (unsigned long)r->subject);
}

/* After every paint (draw_end): the paint's reports go to the queue at once,
 * before another paint or feed could clear them; they are sent from the
 * message loop. */
void doc_paint_end(pp_paint *pp)
{
    pp_end(pp, G.s, &G.rq, report_lost, 0);
    if (G.rq.n)
        PostMessageA(G.frame, WM_APP_REPORTS, 0, 0);
}

static void answer(sw_u16 code, sw_u32 subject);

/* Reports go only to the connection of their own session. HANDSHAKE is set
 * at FD_CONNECT just before doc_open_net replaces the session (releasing the
 * old one and its queue) and writes the preamble and HELLO, without
 * returning to the message loop; so in HANDSHAKE and READY the queue
 * belongs to this connection and a report follows HELLO. While there is no
 * connection or it is still being made (the old page stays shown and may be
 * painted), reports wait: a write would reach a dead buffer, or fail on the
 * connecting socket and abort the attempt. */
static int report_room(void *u)
{
    (void)u;
    return pp_report_room(G.net, G.net_state == NET_HANDSHAKE || G.net_state == NET_READY,
                          net_out_free(), NET_OUT_RESERVE + 64);
}

static void report_send(void *u, sw_u16 code, sw_u32 subject)
{
    (void)u;
    answer(code, subject);
}

/* Sends queued reports while the session's connection is open and the
 * output buffer has room. Returns 1 when the queue is empty (input may
 * continue), 0 while reports wait (FD_WRITE resumes them; without an open
 * connection they wait until doc_release discards them with their session,
 * which logs how many were not sent). A send that closes the connection
 * stops the rest at the next room check. */
int doc_reports_flush(void)
{
    return pp_flush(&G.rq, report_room, report_send, 0);
}

static void doc_url(char *u)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    int n = 0;
    if (d && d->url_len) {
        n = d->url_len < SWW_URL_MAX ? d->url_len : SWW_URL_MAX;
        memcpy(u, d->url, (size_t)n);
    }
    u[n] = 0;
}

/* The INITIAL position of the document being received (10.9): applied at its
   END_DOCUMENT, forgotten at the next BEGIN_DOCUMENT or when it never ends. */
static struct {
    int valid;
    sw_u32 revision;
    sw_i32 x, y;
} initial;

/* A document of the same page load (SAME_PAGE, 9.1, feature 13): the scroll
   position when it began, kept while it is received; RESTORE (10.9) keeps it,
   clamped, at its END_DOCUMENT, which otherwise shows it at the top. */
static struct {
    int same;
    int restore;
    sw_u32 revision;
    sw_i32 x, y;
} keep;

/* SCROLL_TO (10.9): the decoder has checked it and says whether it applies. */
static void scroll_to(const sw_msg_scroll_to *t)
{
    if (t->disposition == SW_SCROLL_KEEP) {
        keep.restore = 1;
        keep.revision = t->revision;
        return;
    }
    if (t->disposition == SW_SCROLL_AT_END) {
        initial.valid = 1;
        initial.revision = t->revision;
        initial.x = sw_fx_round(t->x);
        initial.y = sw_fx_round(t->y);
        return;
    }
    if (t->disposition != SW_SCROLL_NOW) {
        log_line("network: SCROLL_TO for revision %lu ignored (not the document shown)",
                 (unsigned long)t->revision);
        return;
    }
    if (!(t->flags & SW_SCROLL_URL_ONLY)) {
        view_pan_to(sw_fx_round(t->x), 0);
        view_scroll_to(sw_fx_round(t->y), 0);
    }
    if (t->url.n) {
        char u[SWW_URL_MAX + 1];
        int n = t->url.n < SWW_URL_MAX ? (int)t->url.n : SWW_URL_MAX;
        memcpy(u, t->url.p, (size_t)n);     /* ascii, checked by the decoder */
        u[n] = 0;
        if (G.net)
            lstrcpyA(G.url, u);
        sww_set_address(u);
    }
    log_line("network: SCROLL_TO FRAGMENT revision %lu%s, at %ld,%ld: %s", (unsigned long)t->revision,
             (t->flags & SW_SCROLL_URL_ONLY) ? " (address only)" : "", (long)G.sx, (long)G.sy, G.url);
    if (G.net) {
        G.loading = 0;      /* the answer to a navigation request */
        sww_status("Done: %s", G.url);
        G.net_events++;
        script_kick();
    }
}

static void message(void)
{
    const sw_message *m = &G.s->dec.msg;
    switch (m->op) {
    case SW_OP_HELLO_ACK:
        G.charset_ok = (m->u.hello_ack.charset == SW_CS_WINDOWS_1252);
        log_line("session: protocol %u.%u, features 0x%x, charset %u, pixel format %u, max_message %lu, ping interval %u s",
                 (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR, (unsigned)G.s->dec.features,
                 (unsigned)m->u.hello_ack.charset, (unsigned)m->u.hello_ack.pixel_format,
                 (unsigned long)m->u.hello_ack.max_message, (unsigned)m->u.hello_ack.ping_interval);
        if (!G.charset_ok)
            sww_status("The session's charset (%u) is not one this client declares: its text is not drawn.",
                       (unsigned)m->u.hello_ack.charset);
        if (G.net)
            net_ready(m->u.hello_ack.max_message, m->u.hello_ack.ping_interval);
        break;
    case SW_OP_PING:
        if (G.net)
            net_pong(m->u.token);
        break;
    case SW_OP_DOWNLOAD_OFFER:
        dl_offer(&m->u.download_offer);
        break;
    case SW_OP_DOWNLOAD_END:
        dl_end(&m->u.download_end);
        break;
    case SW_OP_SCROLL_TO:
        scroll_to(&m->u.scroll_to);
        break;
    case SW_OP_BEGIN_DOCUMENT:
        initial.valid = 0;
        keep.same = (m->u.begin.flags & SW_DOC_SAME_PAGE) != 0;
        keep.restore = 0;
        keep.x = G.sx;
        keep.y = G.sy;
        view_same_page(keep.same);
        ia_doc_began(keep.same);
        if (G.net)
            sww_status("Receiving a document from the server ...");
        else
            sww_status("Receiving document %lu of the local fixture ...", G.docs + 1);
        break;
    case SW_OP_END_DOCUMENT:
        G.docs++;
        if (initial.valid && initial.revision == m->u.end.revision) {
            view_document_changed();        /* the new document, at its top */
            view_place(initial.x, initial.y);
            log_line("network: INITIAL position %ld,%ld, at %ld,%ld", (long)initial.x, (long)initial.y,
                     (long)G.sx, (long)G.sy);
        } else if (keep.same) {
            view_document_changed();        /* the new document, where the old one was */
            if (keep.restore && keep.revision == m->u.end.revision)
                view_place(keep.x, keep.y);
            else
                view_place(0, 0);
            log_line("network: same page load%s, at %ld,%ld", keep.restore ? ", position kept" : "",
                     (long)G.sx, (long)G.sy);
        }
        initial.valid = 0;
        view_same_page(0);
        if (G.net) {
            char u[SWW_URL_MAX + 1];
            const sw_doc *d = sw_session_document(G.s);
            G.loading = 0;
            doc_url(u);
            sww_status("Done: %s%s", u, d && d->incomplete ? " (incomplete: over this client's limits)"
                       : d && (d->flags & 2) ? " (shortened by the server to fit this client)" : "");
            if (d && (d->incomplete || (d->flags & 2)))
                log_line("network: document %lu shown shortened (%s)", G.docs,
                         d->incomplete ? "incomplete here" : "TRUNCATED by the server");
            log_line("network: document %lu, revision %lu, %s, %lu records, U %lu", G.docs,
                     (unsigned long)m->u.end.revision, u, d ? (unsigned long)d->records : 0UL,
                     G.s ? (unsigned long)G.s->image_used.lo : 0UL);
            G.net_events++;
            script_kick();
        } else {
            if (G.step)
                G.paused = 1;
            sww_status("Done: local fixture, document %lu%s.", G.docs,
                       G.step ? " (F8: next document of the stream, if any)" : "");
        }
        sww_indicator();            /* "page shortened" follows the document shown (D-191 C4) */
        if (G.net)
            ia_doc_ended(keep.same);
        keep.same = keep.restore = 0;
        break;
    case SW_OP_INTERACTION_RESULT:
        if (!G.net)
            break;              /* a local fixture has no interaction */
        if (!ia_result_msg(&m->u.result)) {
            G.fatal = 1;
            answer(SW_ERR_PROTOCOL_VIOLATION, SW_OP_INTERACTION_RESULT);
            net_close("the server's interaction result broke the protocol");
        }
        break;
    case SW_OP_ERROR: {
        char t[201];
        int n = m->u.error.message.n < 200 ? m->u.error.message.n : 200;
        memcpy(t, m->u.error.message.p, (size_t)n);
        t[n] = 0;
        sww_status("Server error %u: %s", (unsigned)m->u.error.code, t);
        log_line("server ERROR %u%s: %s", (unsigned)m->u.error.code, m->u.error.fatal ? " (fatal)" : "", t);
        if (G.net) {
            G.loading = 0;      /* the answer to a navigation request */
            G.net_events++;
            script_kick();
        }
        break;
    }
    }
}

static void stream_stopped(void)
{
    G.fatal = 1;
    log_line("stream stopped: reason %u, problem %u, CLIENT_ERROR %u", (unsigned)G.s->fatal.reason,
             (unsigned)G.s->fatal.problem, (unsigned)G.s->fatal.client_error);
    if (G.s->fatal.client_error)
        answer(G.s->fatal.client_error, G.s->fatal.subject);
    if (G.net) {
        char why[160];
        if (G.s->fatal.reason == SW_STOP_PREAMBLE && G.s->fatal.problem == SW_P_BAD_MAGIC) {
            lstrcpyA(why, "the program on that port is not a Splitweb server (check the port)");
        } else if (G.s->fatal.reason == SW_STOP_PREAMBLE) {
            wsprintfA(why, "incompatible protocol: the server accepted version %u.%u, this client speaks %u.%u",
                      (unsigned)G.s->dec.pre.major, (unsigned)G.s->dec.pre.minor,
                      (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR);
        } else if (G.s->fatal.reason == SW_STOP_CLOSED) {
            lstrcpyA(why, "the server ended the session with a fatal error");
        } else {
            wsprintfA(why, "the server's stream broke the protocol (reason %u, problem %u)",
                      (unsigned)G.s->fatal.reason, (unsigned)G.s->fatal.problem);
        }
        net_close(why);
    } else {
        close_file();
        sww_status("The local fixture's stream stopped (reason %u, problem %u); what arrived is shown.",
                   (unsigned)G.s->fatal.reason, (unsigned)G.s->fatal.problem);
    }
}

/* Decodes what is in inbuf. Returns 1 when it is used up or input should
 * continue, 0 if the stream stopped, 2 if input must wait (image reports not
 * yet sent; a paint open). */
static int decode_input(void)
{
    int i;
    while (in_pos < in_len && G.feeding && !G.paused) {
        sw_size used = 0;
        int ev;
        if (!doc_reports_flush())
            return 2;           /* a paint's reports go first (C2e contract) */
        ev = sw_session_feed(G.s, inbuf + in_pos, (sw_size)(in_len - in_pos), &used);
        in_pos += (DWORD)used;
        if (ev == SW_EV_BUSY) {
            /* no feed runs inside a paint; nothing was consumed */
            log_line("internal error: input during a paint (SW_EV_BUSY); it is read again later");
            return 2;
        }
        for (i = 0; i < G.s->nresp; i++)
            answer(G.s->resp[i].code, G.s->resp[i].subject);
        if (ev == SW_EV_MESSAGE) {
            message();
        } else if (ev == SW_EV_DOWNLOAD_CHUNK) {
            dl_chunk(G.s->dec.chunk, G.s->dec.chunk_len);
        } else if (ev == SW_EV_PREAMBLE && G.s->dec.pre.status != 0) {
            /* the server refused the session (6.3); the reason is valid now */
            char r[101], why[256];
            int k = G.s->dec.pre.reason.n < 100 ? (int)G.s->dec.pre.reason.n : 100;
            memcpy(r, G.s->dec.pre.reason.p, (size_t)k);
            r[k] = 0;
            for (i = 0; i < k; i++)
                if ((unsigned char)r[i] < 0x20)
                    r[i] = '?';
            /* 6.3: 1 VERSION_UNSUPPORTED, 2 SERVER_BUSY */
            log_line("session refused by the server: preamble status %u", (unsigned)G.s->dec.pre.status);
            if (G.s->dec.pre.status == 2)
                wsprintfA(why, "the server is busy (it has too many sessions); try again later%s%s",
                          k ? ". It says: " : "", r);
            else if (G.s->dec.pre.status == 1)
                wsprintfA(why, "incompatible protocol: the server does not support version %u.%u%s%s",
                          (unsigned)SW_VERSION_MAJOR, (unsigned)SW_VERSION_MINOR, k ? ". It says: " : "", r);
            else
                wsprintfA(why, "the server refused the session (status %u%s%s)", (unsigned)G.s->dec.pre.status,
                          k ? ": " : "", r);
            G.fatal = 1;
            if (G.net) {
                net_close(why);
            } else {
                close_file();
                sww_status("The local fixture's stream: %s.", why);
            }
            return 0;
        } else if (ev == SW_EV_FATAL) {
            stream_stopped();
            return 0;
        } else if (ev == SW_EV_NEED_INPUT) {
            break;
        }
    }
    return 1;
}

#define PROGRESS_MS 300UL   /* network: a document in progress is redrawn at most this often */

static void after_input(void)
{
    static DWORD t_shown;
    /* Over the network a document can arrive in many small reads: redrawing
       it after each one starved the window's timers on the test machine
       (D-086). While it is in progress it is redrawn every PROGRESS_MS
       (doc_net_tick); its end, at once. */
    if (G.s && G.s->changed && G.net && G.s->in_doc && GetTickCount() - t_shown < PROGRESS_MS)
        return;
    if (G.s && G.s->changed) {
        char u[SWW_URL_MAX + 1];
        t_shown = GetTickCount();
        G.s->changed = 0;
        view_document_changed();
        doc_url(u);
        if (u[0]) {
            if (G.net)
                lstrcpyA(G.url, u);    /* the effective URL, as the server says */
            sww_set_address(u);
        }
        sww_title();                   /* after G.url: never the previous address */
    }
    sww_nav_buttons();
}

static void end_of_stream(void)
{
    sw_session_finish(G.s);
    close_file();
    G.eof = 1;
    if (!G.fatal)
        sww_status("Local fixture complete: %lu document%s.", G.docs, G.docs == 1 ? "" : "s");
}

/* Local fixture: decodes until the next document ends (step mode), the
 * input ends or the stream stops. One 4 KiB piece per call unless
 * whole_document. */
void doc_feed(int whole_document)
{
    if (G.net) {
        doc_net_input();
        return;
    }
    while (G.feeding && !G.paused) {
        if (in_pos >= in_len) {
            DWORD got = 0;
            if (!ReadFile(G.file, inbuf, sizeof(inbuf), &got, NULL) || got == 0) {
                end_of_stream();
                break;
            }
            in_len = got;
            in_pos = 0;
            G.fed += got;
        }
        if (decode_input() != 1)
            break;
        if (!whole_document)
            break;
    }
    after_input();
    if (G.feeding && !G.paused && !whole_document)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

/* Network: reads and decodes at most NET_SLICE_BYTES, then returns to the
 * message loop (D-086). It reads nothing while the user's input waits in
 * the queue (a timer resumes it after that input, which posted socket
 * events would otherwise overtake), or while the output buffer lacks room
 * for the answers that decoding may cause (FD_WRITE resumes it). */
static int rx_alive(void *u)
{
    (void)u;
    return G.feeding && G.net_state != NET_IDLE;
}

static int rx_room(void *u)
{
    (void)u;
    return net_out_free() >= NET_OUT_RESERVE && doc_reports_flush();
}

static int rx_buffered(void *u)
{
    (void)u;
    return in_pos < in_len;
}

static long rx_read(void *u)
{
    LONGLONG rt = perf_rx_begin();
    long n = G.tr->read(inbuf, (long)sizeof(inbuf));
    (void)u;
    perf_rx_read(rt, n);
    if (n > 0) {
        in_len = (DWORD)n;
        in_pos = 0;
        G.net_recv += (unsigned long)n;
    }
    return n;
}

static int rx_decode(void *u)
{
    LONGLONG pt = perf_rx_begin();
    int more = decode_input();
    (void)u;
    perf_rx_phase(pt, 0);
    return more;
}

static int rx_eof(void *u)
{
    (void)u;
    return net_peer_eof();
}

static const rx_ops rx = { 0, rx_alive, rx_room, rx_buffered, rx_read, rx_decode, rx_eof };

void doc_net_input(void)
{
    static int yielded;
    unsigned long done;
    LONGLONG t0;
    unsigned long us;
    rx_stats st;
    int why;
    if (!G.net || !G.feeding || !G.s || G.net_state == NET_IDLE) {
        perf_rx_source(PERF_RX_OTHER);
        return;
    }
    /* at most one yield in a row: input that keeps arriving (the mouse
       moving) cannot stop the reading */
    if (!yielded && (GetQueueStatus(QS_INPUT) >> 16)) {
        yielded = 1;
        G.net_yields++;
        perf_rx_yield();
        SetTimer(G.frame, TIMER_INPUT, 1, NULL);
        return;
    }
    yielded = 0;
    t0 = clock_now();
    G.net_calls++;
    /* FD_WRITE resumes a wait for room; FD_READ brings more after an empty
       (or, in the short mode, a short) read; the timer below continues the rest */
    why = rx_slice(&rx, (long)sizeof(inbuf), NET_SLICE_BYTES, G.rx_mode, &st);
    done = st.bytes;
    if (why == RX_END)
        net_close("the server closed the connection");
    if (why == RX_LIMIT)
        perf_rx_phase(0, 2);
    perf_rx_end(why, st.first);
    {
        LONGLONG at = perf_rx_begin();
        after_input();
        perf_rx_phase(at, 1);
    }
    perf_rx_slice(t0);
    perf_input_done();
    us = clock_us(t0);
    if (us > G.net_max_us)
        G.net_max_us = us;
    /* bytes left in inbuf, or a slice used up with more maybe waiting:
       continue after what the queue holds */
    if (G.feeding && G.net_state != NET_IDLE && net_out_free() >= NET_OUT_RESERVE && !G.rq.n
        && (in_pos < in_len || done >= NET_SLICE_BYTES))
        SetTimer(G.frame, TIMER_INPUT, 1, NULL);
}

/* TIMER_NET: shows the progress of a document whose input has paused, and
   samples the memory controller when nothing paints. */
void doc_net_tick(void)
{
    if (G.net && G.s) {
        after_input();
        doc_mem_idle();
    }
}

void doc_next(void)
{
    if (G.net || !G.feeding || !G.paused)
        return;
    G.paused = 0;
    sww_status("Reading the next document of the local fixture ...");
    if (!G.test)
        PostMessageA(G.frame, WM_APP_FEED, 0, 0);
}

void doc_stop(void)
{
    if (G.net || !G.feeding)
        return;
    close_file();
    sww_status("Stopped: the rest of the local fixture is not read.");
    sww_nav_buttons();
}
