/* The Win32 client's portable core against a Splitweb server over TCP (D9
 * checkpoint 5, D-196): the client's HELLO and session parameters (caps.c),
 * libsplitweb's decoder and encoders, and the interaction state (ia.c), used
 * as net.c, doc.c, view.c and interact.c use them; only the windows, the
 * dialog and Winsock are replaced by steps on the command line and POSIX
 * sockets. tests/run_net_ia.py starts the servers and runs the scenarios.
 *
 * Usage: net_ia PORT STEP...
 *   go:URL             NAVIGATE, then wait for its document
 *   wait:MS            read for MS milliseconds
 *   click:KIND#N[=O]   the Nth region of KIND (link, button, checkbox, text,
 *                      password) of the shown document, hit-tested at its
 *                      centre as the view does; CLICK with the next seq; with
 *                      =O, wait for the result and expect outcome O
 *   _click:KIND#N      the same, without waiting
 *   open:N[=E]         the text entry on the Nth TEXT_INPUT region (1-based,
 *                      line boxes of one element counted once); E: the
 *                      ia_open answer expected (ok, password), default ok
 *   confirm:TEXT[!]=E  confirm the open entry (! submit, \n CR LF); E: ia_confirm's
 *                      answer (ok: sent at once, wait, bad); sent when due
 *   cancel             cancel the open entry
 *   result=O[/ns]      wait for a result (if none yet) and expect it
 *   expect:K=V         entry=none|open|waiting, changed=0|1, dropped=load|gone|
 *                      pass|closed|-, value=TEXT (the entry's copy), field:N=TEXT
 *                      (the Nth text field of the shown document), docs=N,
 *                      restore=N (RESTORE documents seen), same=0|1 (last document)
 * Host campaigns on real sites (D9 G10 investigation; test code only):
 *   NET_IA_VIEWPORT=WxH  the viewport offered (default 640x400)
 *   STEP "-"           read the steps from standard input, one per line; each
 *                      step ends with a line "@done MS" (its duration)
 *   list:KIND          the regions of KIND (link, button, checkbox, text, select)
 *                      by Nth: target, bounds (px), flags; a link's address
 *                      without its query and fragment (their length only); for
 *                      buttons and check boxes the text drawn inside them; never
 *                      a field's value
 *   clickn:KIND#N[@SY][=O]  as click, scrolled so that the region's centre is in
 *                      the viewport (CLICK carries that scroll position); a region
 *                      of a viewport-fixed layer is clicked at its place in the
 *                      layer (the scroll is SY, default 0, whatever it is: 9.6),
 *                      with the layer's id; @SY forces the scroll of a document
 *                      region too; =nohit expects the view's hit test not to
 *                      reach the region (a layer covers it): nothing is sent
 *   back, forward      BACK or FORWARD, then wait for the document
 *   result?            wait for the result (if none yet) and report it
 *   stats              the shown document: revision, size, images, placeholders
 *                      by reason, regions
 * Every step prints what it saw; never a typed text or a field's value (the
 * expectations compare them). Exit status: 0 if every expectation held. */
#define _POSIX_C_SOURCE 200112L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "caps.h"
#include "imgmem.h"
#include "palcore.h"
#include "ia.h"

static int checks, failures;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("  FAIL: %s\n", what); } } while (0)

static void *t_alloc(void *user, sw_size n) { (void)user; return malloc(n ? n : 1); }
static void t_free(void *user, void *p, sw_size n) { (void)user; (void)n; free(p); }
static const sw_allocator A = { t_alloc, t_free, 0 };

static int fd = -1;
static sw_session *S;
static im_env env;
static ia_state IA;
static ia_buffers B;
static sw_u8 fonts[2048 + SW_HEADER_SIZE];
static sw_u32 fonts_len;
static sw_u32 peer_max = 8192;
static int vw = 640, vh = 400;       /* NET_IA_VIEWPORT */

/* what was seen */
static unsigned long docs, restores, results_seen;
static int last_same, cur_same, closed, fatal;
static int have_result, hello_ok;
static sw_msg_result last;
static int dropped_why_seen;

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void send_bytes(const sw_u8 *p, sw_u32 n)
{
    while (n && fd >= 0) {
        ssize_t k = send(fd, p, n, 0);
        if (k <= 0) {
            printf("  send failed\n");
            closed = 1;
            return;
        }
        p += k;
        n -= (sw_u32)k;
    }
}

static sw_u8 out[8192];

static int out_end(sw_writer *w, const char *what)
{
    if (sw_w_status(w) != SW_OK) {
        printf("  %s not encoded (%d)\n", what, sw_w_status(w));
        return 0;
    }
    send_bytes(out, w->len);
    return 1;
}

/* ------------------------------------------------------------ session */

static int session_open(void)
{
    const caps_profile *pf = caps_profile_for(0, 64UL * CAPS_MIB);
    caps_over o;
    caps_budget b;
    sw_limits l;
    sw_session_params p;
    sw_writer w;
    sw_u16 offer;
    static const char *const fam[3] = { "Arial", "Times New Roman", "Courier New" };
    int i;
    /* the FONT list as doc_init declares it with every face installed */
    sw_w_init(&w, fonts, sizeof(fonts), 65536UL);
    sw_w_frame_begin(&w, SW_OP_HELLO);
    for (i = 0; i < 12; i++) {
        sw_tlv_font_begin(&w, (sw_u16)(i + 1), (sw_u8)(i % 4), 1, SW_CS_WINDOWS_1252, fam[i / 4], 0);
        sw_w_tlv_end(&w);
    }
    sw_w_frame_end(&w);
    if (sw_w_status(&w) != SW_OK)
        return 0;
    fonts_len = w.len - SW_HEADER_SIZE;
    caps_over_none(&o);
    o.codecs = caps_codecs_setting(CAPS_CODECS_DEFAULT_A, CAPS_CODECS_DEFAULT_B);
    /* as doc.c: INTERACTION offered, its state in O */
    caps_budget_compute(&b, 64UL * CAPS_MIB, 21UL * CAPS_MIB, caps_other(pf, pf->draw_cap) + (sw_u32)ia_fixed_bytes(),
                        &o);
    caps_limits(&l, pf, &b);
    /* net_offered_features on a display without mask support */
    offer = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS) | SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH)
                     | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS) | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                     | SW_FEATURE_BIT(SW_FEAT_INTERACTION) | caps_codec_features(&b));
    caps_session_params(&p, pf, &b, &l, offer, SW_PF_RGB555, SW_FORMAT_BIT(SW_PF_RGB555), 0);
    p.dec.viewport_width = (sw_u16)vw;
    p.fonts = fonts + SW_HEADER_SIZE;
    p.fonts_len = fonts_len;
    memset(&env, 0, sizeof(env));
    env.granule = p.mem_granule;
    env.overhead = p.mem_overhead;
    im_sink(&env, &p.sink);
    im_copy_ops(&env, &p.copy);
    S = (sw_session *)malloc(sizeof(sw_session));
    if (!S || sw_session_init(S, &A, &p) != SW_OK)
        return 0;
    sw_w_init(&w, out, sizeof(out), 8192);
    sw_enc_preamble(&w, SW_VERSION_MAJOR, SW_VERSION_MINOR);
    caps_hello(&w, vw, vh, SW_PF_RGB555, 0, &l, fonts + SW_HEADER_SIZE, fonts_len, "splitweb-win32 net_ia",
               "windows-98", offer);
    return out_end(&w, "HELLO");
}

static const char *outcome_name(sw_u8 o)
{
    static const char *const n[] = { "NO_CHANGE", "REFRESHED", "NAVIGATED", "STALE", "REFUSED", "SUPERSEDED",
                                     "FAILED" };
    return o < 7 ? n[o] : "?";
}

static const char *why_name(int w)
{
    static const char *const n[] = { "-", "load", "gone", "pass", "closed", "nav" };
    return w >= 0 && w <= 5 ? n[w] : "?";
}

/* interact.c's send_waiting */
static void send_waiting(void)
{
    sw_u32 seq, rev, target;
    sw_u8 flags;
    sw_writer w;
    if (!ia_take(&IA, &seq, &rev, &target, &flags))
        return;
    sw_w_init(&w, out, sizeof(out), peer_max);
    sw_enc_input_text(&w, SW_CS_WINDOWS_1252, rev, seq, target, flags, B.e.text, B.e.text_len);
    if (!out_end(&w, "INPUT_TEXT")) {
        ia_unsend(&IA);
        return;
    }
    printf("  INPUT_TEXT seq %lu target %lu revision %lu%s, %u bytes\n", (unsigned long)seq, (unsigned long)target,
           (unsigned long)rev, (flags & SW_INPUT_SUBMIT) ? " submit" : "", (unsigned)B.e.text_len);
}

static void entry_event(const char *when, int k)
{
    if (k == IA_E_DROPPED) {
        dropped_why_seen = IA.dropped_why;
        printf("  entry dropped at %s: %s\n", when, why_name(IA.dropped_why));
    } else if (k == IA_E_CHANGED) {
        printf("  entry: the field changed (revision %lu): confirmation needed\n", (unsigned long)B.e.revision);
    } else if (k == IA_E_KEPT) {
        printf("  entry kept, revision %lu\n", (unsigned long)B.e.revision);
    }
}

static void message(void)
{
    const sw_message *m = &S->dec.msg;
    sw_writer w;
    switch (m->op) {
    case SW_OP_HELLO_ACK:
        peer_max = m->u.hello_ack.max_message;
        hello_ok = 1;
        ia_start(&IA, (S->dec.features & SW_FEATURE_BIT(SW_FEAT_INTERACTION)) != 0, &B.e);
        printf("  HELLO_ACK features 0x%x charset %u\n", (unsigned)S->dec.features, (unsigned)m->u.hello_ack.charset);
        break;
    case SW_OP_PING:
        sw_w_init(&w, out, sizeof(out), peer_max);
        sw_enc_pong(&w, m->u.token);
        out_end(&w, "PONG");
        break;
    case SW_OP_BEGIN_DOCUMENT:
        cur_same = (m->u.begin.flags & SW_DOC_SAME_PAGE) != 0;
        entry_event("BEGIN_DOCUMENT", ia_doc_begin(&IA, cur_same));
        break;
    case SW_OP_SCROLL_TO:
        if (m->u.scroll_to.disposition == SW_SCROLL_KEEP)
            restores++;
        break;
    case SW_OP_END_DOCUMENT: {
        const sw_doc *d = sw_session_document(S);
        docs++;
        last_same = cur_same;
        printf("  document %lu revision %lu%s, %lu records\n", docs, (unsigned long)m->u.end.revision,
               cur_same ? " SAME_PAGE" : "", d ? (unsigned long)d->records : 0UL);
        entry_event("END_DOCUMENT", ia_doc_end(&IA, d, cur_same));
        cur_same = 0;
        break;
    }
    case SW_OP_INTERACTION_RESULT: {
        int k = ia_result(&IA, &m->u.result);
        results_seen++;
        printf("  RESULT seq %lu %s%s revision %lu\n", (unsigned long)m->u.result.seq,
               outcome_name(m->u.result.outcome),
               (m->u.result.flags & SW_RESULT_NOT_SUBMITTED) ? " NOT_SUBMITTED" : "",
               (unsigned long)m->u.result.revision);
        CHECK(k == 0, "the result is the outstanding interaction's (10.11, client checks)");
        have_result = 1;
        last = m->u.result;
        send_waiting();
        break;
    }
    case SW_OP_ERROR:
        printf("  ERROR %u%s\n", (unsigned)m->u.error.code, m->u.error.fatal ? " (fatal)" : "");
        break;
    }
}

/* Reads and decodes until done() or the time is up. */
static void pump(long ms, int (*done)(void))
{
    static sw_u8 buf[16384];
    long end = now_ms() + ms;
    while (!closed && !fatal && !(done && done())) {
        struct pollfd p;
        long left = end - now_ms();
        ssize_t n;
        sw_u32 pos = 0;
        if (left <= 0)
            break;
        p.fd = fd;
        p.events = POLLIN;
        if (poll(&p, 1, (int)(left > 200 ? 200 : left)) <= 0)
            continue;
        n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) {
            closed = 1;
            entry_event("the close", ia_closed(&IA));
            printf("  connection closed\n");
            break;
        }
        while (pos < (sw_u32)n) {
            sw_size used = 0;
            int ev = sw_session_feed(S, buf + pos, (sw_size)((sw_u32)n - pos), &used), i;
            pos += (sw_u32)used;
            for (i = 0; i < S->nresp; i++) {
                sw_writer w;
                sw_w_init(&w, out, sizeof(out), peer_max);
                sw_enc_client_error(&w, S->resp[i].code, S->resp[i].subject, 0);
                out_end(&w, "CLIENT_ERROR");
                printf("  CLIENT_ERROR %u subject %lu\n", (unsigned)S->resp[i].code,
                       (unsigned long)S->resp[i].subject);
            }
            if (ev == SW_EV_MESSAGE)
                message();
            else if (ev == SW_EV_FATAL) {
                fatal = 1;
                printf("  stream stopped: reason %u problem %u\n", (unsigned)S->fatal.reason,
                       (unsigned)S->fatal.problem);
                break;
            } else if (ev == SW_EV_NEED_INPUT)
                break;
        }
    }
}

static unsigned long want_docs;
static int docs_reached(void) { return docs >= want_docs && !S->in_doc; }
static int result_in(void) { return have_result; }
static int got_hello(void) { return hello_ok; }

/* ------------------------------------------------------------- regions */

static int kind_of(const char *k, int *password)
{
    *password = 0;
    if (!strcmp(k, "link")) return SW_RK_LINK;
    if (!strcmp(k, "button")) return SW_RK_BUTTON;
    if (!strcmp(k, "checkbox")) return SW_RK_CHECKBOX;
    if (!strcmp(k, "text")) return SW_RK_TEXT_INPUT;
    if (!strcmp(k, "password")) { *password = 1; return SW_RK_TEXT_INPUT; }
    return -1;
}

/* the Nth element (by target_node, first line box) of KIND in the shown document */
static const sw_rec *nth(int kind, int password, int n)
{
    const sw_doc *d = sw_session_document(S);
    const sw_rec *r;
    sw_iter it;
    sw_u32 seen[64];
    int ns = 0, i;
    if (!d)
        return 0;
    for (r = sw_doc_first(d, &it); r; r = sw_doc_next(&it)) {
        const sw_rec_region *g;
        int dup = 0;
        if (r->type != SW_REC_REGION)
            continue;
        g = (const sw_rec_region *)sw_rec_body(r);
        if (g->kind != kind || (kind == SW_RK_TEXT_INPUT && ((g->flags & SW_RF_PASSWORD) != 0) != password))
            continue;
        for (i = 0; i < ns; i++)
            dup |= seen[i] == g->target_node;
        if (dup)
            continue;
        if (ns < 64)
            seen[ns++] = g->target_node;
        if (ns == n)
            return r;
    }
    return 0;
}

static int click(char *arg, int wait)
{
    char *eq = strchr(arg, '='), *hash = strchr(arg, '#');
    int pw, kind, n;
    const sw_rec *r;
    const sw_rec_region *g;
    const sw_doc *d = sw_session_document(S);
    sw_hit hit;
    sw_i32 c, row;
    sw_u32 seq;
    sw_writer w;
    if (eq)
        *eq++ = 0;
    if (!hash)
        return 0;
    *hash = 0;
    kind = kind_of(arg, &pw);
    n = atoi(hash + 1);
    r = kind < 0 ? 0 : nth(kind, pw, n);
    if (!r || !d) {
        CHECK(0, "the region exists");
        return 1;
    }
    g = (const sw_rec_region *)sw_rec_body(r);
    /* its centre on the screen, unscrolled (the pages fit the viewport), through its layer's mapping */
    c = sw_fx_round(g->bounds.x + g->bounds.w / 2);
    row = sw_fx_round(g->bounds.y + g->bounds.h / 2) + sw_layer_offset(d, r->layer, 0);
    if (!sw_hit_test(d, 0, c, row, &hit)
        || ((const sw_rec_region *)sw_rec_body(hit.region))->target_node != g->target_node) {
        CHECK(0, "the view's hit test finds the region");
        return 1;
    }
    if (ia_begin(&IA, IA_CLICK, 0, &seq) != IA_OK) {
        printf("  click not sent: an interaction is outstanding\n");
        return 1;
    }
    sw_w_init(&w, out, sizeof(out), peer_max);
    sw_enc_click(&w, d->revision, &hit, seq, 0, 0);
    if (!out_end(&w, "CLICK")) {
        ia_unsend(&IA);
        return 1;
    }
    printf("  CLICK seq %lu target %lu revision %lu at %ld,%ld\n", (unsigned long)seq,
           (unsigned long)g->target_node, (unsigned long)d->revision, (long)c, (long)row);
    have_result = 0;
    if (wait) {
        pump(70000, result_in);
        CHECK(have_result, "a result arrived");
        if (eq && have_result)
            CHECK(!strcmp(eq, outcome_name(last.outcome)), "the expected outcome");
    }
    return 1;
}

static void unescape(const char *in, sw_u8 *outp, sw_u32 *n)
{
    *n = 0;
    while (*in && *n < SW_INPUT_TEXT_MAX + 8) {
        if (in[0] == '\\' && in[1] == 'n') {
            outp[(*n)++] = 13;
            outp[(*n)++] = 10;
            in += 2;
        } else {
            outp[(*n)++] = (sw_u8)*in++;
        }
    }
}

static int value_is(const sw_u8 *v, sw_u32 vn, const char *want)
{
    static sw_u8 t[SW_INPUT_TEXT_MAX + 16];
    sw_u32 n;
    unescape(want, t, &n);
    return vn == n && !memcmp(v, t, n);
}

static void expect(char *kv)
{
    char *v = strchr(kv, '=');
    if (!v) {
        CHECK(0, "expect:K=V");
        return;
    }
    *v++ = 0;
    if (!strcmp(kv, "entry")) {
        static const char *const st[3] = { "none", "open", "waiting" };
        CHECK(!strcmp(v, st[B.e.state < 3 ? B.e.state : 0]), "entry state");
        printf("  entry %s\n", st[B.e.state < 3 ? B.e.state : 0]);
    } else if (!strcmp(kv, "changed")) {
        CHECK(B.e.changed == atoi(v), "changed flag");
    } else if (!strcmp(kv, "dropped")) {
        CHECK(!strcmp(v, why_name(dropped_why_seen)), "drop reason");
        dropped_why_seen = 0;
    } else if (!strcmp(kv, "value")) {
        CHECK(value_is(B.e.value, B.e.value_len, v), "the entry's copy of the value");
    } else if (!strncmp(kv, "field:", 6)) {
        const sw_rec *r = nth(SW_RK_TEXT_INPUT, 0, atoi(kv + 6));
        CHECK(r && value_is(sw_rec_bytes(r), ((const sw_rec_region *)sw_rec_body(r))->text_len, v),
              "the field's value in the shown document");
    } else if (!strcmp(kv, "docs")) {
        CHECK(docs == (unsigned long)atol(v), "documents received");
    } else if (!strcmp(kv, "restore")) {
        CHECK(restores == (unsigned long)atol(v), "RESTORE documents");
    } else if (!strcmp(kv, "same")) {
        CHECK(last_same == atoi(v), "SAME_PAGE of the last document");
    } else {
        CHECK(0, "a known expectation");
    }
}

/* ------------------------------------------- real-site campaign steps */

static void put_safe(const sw_u8 *t, sw_u32 n, int url)
{
    sw_u32 i;
    for (i = 0; i < n && i < 160; i++) {
        if (url && (t[i] == '?' || t[i] == '#')) {
            printf("%c<%lu>", t[i], (unsigned long)(n - i - 1));
            return;
        }
        putchar(t[i] >= 32 && t[i] < 127 && t[i] != '"' ? t[i] : '.');
    }
}

/* the text drawn inside a region, of the region's own layer (its coordinates are that layer's): up
 * to 60 bytes */
static void label_of(const sw_doc *d, const sw_rec *reg)
{
    const sw_rec_region *g = (const sw_rec_region *)sw_rec_body(reg);
    const sw_rec *r;
    sw_iter it;
    int n = 0;
    for (r = sw_doc_first(d, &it); r && n < 60; r = sw_doc_next(&it)) {
        const sw_rec_text *t;
        if (r->type != SW_REC_TEXT || r->layer != reg->layer)
            continue;
        t = (const sw_rec_text *)sw_rec_body(r);
        if (t->x >= g->bounds.x && t->x < g->bounds.x + g->bounds.w && t->baseline >= g->bounds.y
            && t->baseline <= g->bounds.y + g->bounds.h + 64) {
            sw_u32 k = t->byte_count < (sw_u32)(60 - n) ? t->byte_count : (sw_u32)(60 - n);
            put_safe(sw_rec_bytes(r), k, 0);
            putchar(' ');
            n += (int)k + 1;
        }
    }
}

static void list_regions(const char *k)
{
    const sw_doc *d = sw_session_document(S);
    int pw, kind = kind_of(k, &pw), n;
    const sw_rec *r;
    if (!d || kind < 0) {
        CHECK(0, "list: a document and a known kind");
        return;
    }
    for (n = 1; (r = nth(kind, pw, n)) != 0; n++) {
        const sw_rec_region *g = (const sw_rec_region *)sw_rec_body(r);
        printf("  %s#%d target %lu at %ld,%ld %ldx%ld flags 0x%x action %u layer %u", k, n,
               (unsigned long)g->target_node, (long)sw_fx_round(g->bounds.x), (long)sw_fx_round(g->bounds.y),
               (long)sw_fx_round(g->bounds.w), (long)sw_fx_round(g->bounds.h), (unsigned)g->flags,
               (unsigned)g->action, (unsigned)r->layer);
        if (kind == SW_RK_LINK) {
            printf(" href \"");
            put_safe(sw_rec_bytes(r), g->text_len, 1);
            printf("\"");
        } else if (kind == SW_RK_BUTTON || kind == SW_RK_CHECKBOX) {
            printf(" label \"");
            label_of(d, r);
            printf("\"");
        }
        printf("\n");
    }
    printf("  list %s: %d\n", k, n - 1);
}

/* clickn: the region's centre brought into the viewport by the scroll the CLICK carries (a layer's
 * region: at its place in the layer, whatever the scroll, which is SY or 0) */
static void click_scrolled(char *arg)
{
    char *eq = strchr(arg, '='), *hash = strchr(arg, '#'), *at;
    int pw, kind, found, on_target, nohit = 0;
    const sw_rec *r;
    const sw_rec_region *g;
    const sw_doc *d = sw_session_document(S);
    sw_hit hit;
    sw_i32 cx, cy, row, sy, maxy;
    long forced = -1;
    sw_u32 seq;
    sw_writer w;
    long t0 = now_ms();
    if (eq) {
        *eq++ = 0;
        nohit = !strcmp(eq, "nohit");
    }
    if (!hash || !d) {
        CHECK(0, "clickn:KIND#N and a document");
        return;
    }
    *hash = 0;
    at = strchr(hash + 1, '@');
    if (at)
        forced = atol(at + 1);
    kind = kind_of(arg, &pw);
    r = kind < 0 ? 0 : nth(kind, pw, atoi(hash + 1));
    if (!r) {
        CHECK(0, "the region exists");
        return;
    }
    g = (const sw_rec_region *)sw_rec_body(r);
    cx = sw_fx_round(g->bounds.x + g->bounds.w / 2);
    cy = sw_fx_round(g->bounds.y + g->bounds.h / 2);
    maxy = sw_fx_round(d->height) - vh;
    if (maxy < 0)
        maxy = 0;
    sy = r->layer ? 0 : cy - vh / 2;
    if (forced >= 0)
        sy = (sw_i32)forced;
    if (sy > maxy)
        sy = maxy;
    if (sy < 0)
        sy = 0;
    row = cy + sw_layer_offset(d, r->layer, sy);
    found = cx < vw && sw_hit_test(d, sy, cx, row, &hit);
    on_target = found && ((const sw_rec_region *)sw_rec_body(hit.region))->target_node == g->target_node;
    if (nohit) {
        /* nothing may be sent for it: no hit, or a hit in a layer (the layer covers the document's region) */
        int covered = !found || hit.layer_id != 0;
        printf("  clickn: target %lu %s at %ld,%ld (scroll %ld)\n", (unsigned long)g->target_node,
               !covered ? "hit in the document" : found ? "not hit (a layer's region is there)" : "not hit (covered or empty)",
               (long)cx, (long)row, (long)sy);
        CHECK(covered && !on_target, "the view's hit test does not reach the region (a layer covers it)");
        return;
    }
    if (!on_target) {
        printf("  clickn: target %lu not hit at %ld,%ld (scroll %ld)\n", (unsigned long)g->target_node, (long)cx,
               (long)row, (long)sy);
        CHECK(0, "the view's hit test finds the region");
        return;
    }
    if (ia_begin(&IA, IA_CLICK, 0, &seq) != IA_OK) {
        printf("  click not sent: an interaction is outstanding\n");
        return;
    }
    sw_w_init(&w, out, sizeof(out), peer_max);
    sw_enc_click(&w, d->revision, &hit, seq, 0, sy > 0x1FFFFF ? 0x7FFFFFC0L : sy * 64);
    if (!out_end(&w, "CLICK")) {
        ia_unsend(&IA);
        return;
    }
    printf("  CLICK seq %lu target %lu revision %lu at %ld,%ld layer %lu scroll %ld\n", (unsigned long)seq,
           (unsigned long)g->target_node, (unsigned long)d->revision, (long)cx, (long)row,
           (unsigned long)hit.layer_id, (long)sy);
    have_result = 0;
    pump(70000, result_in);
    CHECK(have_result, "a result arrived");
    if (have_result)
        printf("  result %s after %ld ms\n", outcome_name(last.outcome), now_ms() - t0);
    if (eq && have_result)
        CHECK(!strcmp(eq, outcome_name(last.outcome)), "the expected outcome");
}

static void stats(void)
{
    const sw_doc *d = sw_session_document(S);
    const sw_rec *r;
    sw_iter it;
    unsigned long img = 0, ph[5] = { 0, 0, 0, 0, 0 }, reg = 0;
    if (!d) {
        printf("  stats: no document\n");
        return;
    }
    for (r = sw_doc_first(d, &it); r; r = sw_doc_next(&it)) {
        if (r->type == SW_REC_IMAGE)
            img++;
        else if (r->type == SW_REC_REGION)
            reg++;
        else if (r->type == SW_REC_PLACEHOLDER) {
            sw_u8 k = ((const sw_rec_placeholder *)sw_rec_body(r))->reason;
            ph[k < 5 ? k : 0]++;
        }
    }
    printf("  stats: docs %lu revision %lu height %ld records %lu images %lu regions %lu placeholders "
           "TOO_LARGE %lu CACHE_FULL %lu UNAVAILABLE %lu DECODING_FAILED %lu other %lu; results %lu\n", docs,
           (unsigned long)d->revision, (long)sw_fx_round(d->height), (unsigned long)d->records, img, reg, ph[1], ph[2],
           ph[3], ph[4], ph[0], results_seen);
}

static void nav(int fwd)
{
    sw_writer w;
    sw_w_init(&w, out, sizeof(out), peer_max);
    if (fwd)
        sw_enc_forward(&w);
    else
        sw_enc_back(&w);
    if (out_end(&w, fwd ? "FORWARD" : "BACK")) {
        entry_event("NAVIGATE", ia_drop_waiting(&IA, IA_WHY_NAV));
        want_docs = docs + 1;
        pump(70000, docs_reached);
        CHECK(docs >= want_docs, "the document arrived");
    }
}

static void step(char *s)
{
    /* never a typed text or a value: confirm and the value expectations without them */
    if (!strncmp(s, "confirm:", 8))
        printf("confirm\n");
    else if (!strncmp(s, "expect:value=", 13) || !strncmp(s, "expect:field:", 13))
        printf("%.*s\n", (int)(strchr(s, '=') ? strchr(s, '=') - s : (long)strlen(s)), s);
    else
        printf("%s\n", s);
    if (!strncmp(s, "list:", 5)) {
        list_regions(s + 5);
    } else if (!strncmp(s, "clickn:", 7)) {
        click_scrolled(s + 7);
    } else if (!strcmp(s, "back") || !strcmp(s, "forward")) {
        nav(s[0] == 'f');
    } else if (!strcmp(s, "stats")) {
        stats();
    } else if (!strncmp(s, "go:", 3)) {
        sw_writer w;
        sw_w_init(&w, out, sizeof(out), peer_max);
        sw_enc_navigate(&w, SW_CS_WINDOWS_1252, (const sw_u8 *)s + 3, (sw_u32)strlen(s + 3));
        if (out_end(&w, "NAVIGATE")) {
            entry_event("NAVIGATE", ia_drop_waiting(&IA, IA_WHY_NAV));   /* ia_nav_sent */
            want_docs = docs + 1;
            pump(60000, docs_reached);
            CHECK(docs >= want_docs, "the document arrived");
        }
    } else if (!strncmp(s, "wait:", 5)) {
        pump(atol(s + 5), 0);
    } else if (!strncmp(s, "click:", 6)) {
        click(s + 6, strchr(s, '=') != 0);
    } else if (!strncmp(s, "_click:", 7)) {
        click(s + 7, 0);
    } else if (!strncmp(s, "open:", 5)) {
        char *eq = strchr(s, '=');
        const sw_rec *r;
        int k;
        if (eq)
            *eq++ = 0;
        r = nth(SW_RK_TEXT_INPUT, eq && !strcmp(eq, "password"), atoi(s + 5));
        if (!r) {
            CHECK(0, "the text field exists");
            return;
        }
        k = ia_open(&IA, (const sw_rec_region *)sw_rec_body(r), sw_rec_bytes(r), sw_session_document(S)->revision);
        printf("  ia_open %d\n", k);
        CHECK(k == (eq && !strcmp(eq, "password") ? IA_PASSWORD : IA_OK), "ia_open's answer");
    } else if (!strncmp(s, "confirm:", 8)) {
        char *eq = strrchr(s, '=');
        static sw_u8 t[SW_INPUT_TEXT_MAX + 16];
        sw_u32 n;
        int submit = 0, k;
        if (!eq) {
            CHECK(0, "confirm:TEXT=E");
            return;
        }
        *eq++ = 0;
        unescape(s + 8, t, &n);
        if (n && t[n - 1] == '!') {
            submit = 1;
            n--;
        }
        have_result = 0;
        k = ia_confirm(&IA, t, n, submit);
        printf("  ia_confirm %d\n", k);
        CHECK(!strcmp(eq, k == IA_OK ? "ok" : k == IA_WAIT ? "wait" : k == IA_BAD_TEXT ? "bad" : "?"),
              "ia_confirm's answer");
        if (k == IA_OK)
            send_waiting();
    } else if (!strcmp(s, "cancel")) {
        ia_cancel(&IA);
    } else if (!strcmp(s, "result?")) {
        /* campaign: wait for the result, report it, expect nothing */
        long t0 = now_ms();
        if (!have_result)
            pump(70000, result_in);
        printf("  result %s%s after %ld ms\n", have_result ? outcome_name(last.outcome) : "NONE",
               have_result && (last.flags & SW_RESULT_NOT_SUBMITTED) ? " NOT_SUBMITTED" : "", now_ms() - t0);
        have_result = 0;
    } else if (!strncmp(s, "result=", 7)) {
        char *ns = strchr(s, '/');
        if (ns)
            *ns++ = 0;
        if (!have_result)
            pump(70000, result_in);
        CHECK(have_result && !strcmp(s + 7, outcome_name(last.outcome))
              && ((last.flags & SW_RESULT_NOT_SUBMITTED) != 0) == (ns && !strcmp(ns, "ns")), "the expected result");
        have_result = 0;
    } else if (!strncmp(s, "expect:", 7)) {
        expect(s + 7);
    } else {
        CHECK(0, "a known step");
    }
}

int main(int argc, char **argv)
{
    struct sockaddr_in a;
    int i;
    if (argc < 2) {
        fprintf(stderr, "usage: net_ia PORT STEP... (or -: steps from standard input)\n");
        return 2;
    }
    if (getenv("NET_IA_VIEWPORT"))
        sscanf(getenv("NET_IA_VIEWPORT"), "%dx%d", &vw, &vh);
    if (vw < 64 || vw > 4096 || vh < 64 || vh > 4096) {
        fprintf(stderr, "net_ia: NET_IA_VIEWPORT out of range\n");
        return 2;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)atoi(argv[1]));
    a.sin_addr.s_addr = htonl(0x7F000001UL);
    if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        printf("FAIL: cannot connect to the server (%d)\n", errno);
        return 1;
    }
    if (!session_open()) {
        printf("FAIL: session\n");
        return 1;
    }
    pump(10000, got_hello);
    CHECK(hello_ok && IA.on, "the session enables INTERACTION");
    if (argc == 3 && !strcmp(argv[2], "-")) {
        static char line[4096];
        fflush(stdout);
        while (!fatal && !closed && fgets(line, sizeof(line), stdin)) {
            long t0 = now_ms();
            line[strcspn(line, "\r\n")] = 0;
            if (line[0])
                step(line);
            printf("@done %ld\n", now_ms() - t0);
            fflush(stdout);
        }
    } else {
        for (i = 2; i < argc && !fatal && !closed; i++)
            step(argv[i]);
    }
    CHECK(!fatal, "the stream never broke the protocol");
    close(fd);
    sw_session_release(S);
    free(S);
    printf("net_ia: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
