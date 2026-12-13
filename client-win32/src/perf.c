/* Splitweb Win32 client: D1 baseline instrumentation (docs/d/D-READINESS.md).
 *
 * Active only while the log is open (-t or -l) and not switched off by the
 * test script (perf off): without a log every hook is one test of a static
 * flag and the program behaves as before. Counters are fixed-size (about
 * 400 bytes), integer only, and are written as a compact summary (perf
 * command, and at exit): no per-event output except the optional CRC lines
 * (perf crc on), at most PERF_CRC_LINES.
 *
 * Times come from clock_now/clock_us (QueryPerformanceCounter, or
 * GetTickCount where it is missing; both exist on Windows 95). Windows 9x
 * has no per-thread CPU time (GetThreadTimes is NT only), so "busy" is the
 * wall time spent handling messages: an upper bound on this program's CPU
 * use, which includes preemption by other programs. "idle" is the time
 * blocked in GetMessage. Sockets are non-blocking: the read time is the
 * time spent in recv itself, never a wait. */
#include <string.h>
#include "sw_win.h"
#include "imgmem.h"

#define PERF_CRC_LINES 200
#define PERF_HIST 6                 /* message handling: <1, <10, <50, <100, <250, >=250 ms */
#define PERF_DEC_LOG_MAX 64
#define PERF_PAINT_LOG_MAX 32

static const unsigned long hist_ms[PERF_HIST - 1] = { 1, 10, 50, 100, 250 };

typedef struct { unsigned long n, us, max_us; } perf_acc;

typedef struct {
    unsigned long session, image_id;
    unsigned width, height, format, codec, ok, pal8_kind;
    unsigned long total_us, copy_us, lut_us, codec_us, setup_us, scan_us, conv_us;
    unsigned long scan_max_us, conv_max_us;
    unsigned scan_max_y, conv_max_y;
    unsigned long pal8_new, simd_calls, clock_calls;
    unsigned long heap0, heap1;
    unsigned long free0_kib, free1_kib, cache0_kib, cache1_kib, swap0_kib, swap1_kib, po0, po1;
} perf_dec_rec;

typedef struct {
    unsigned long seq, total_us, dec_n, dec_us, dib_n, dib_us, blit_n, blit_us;
} perf_paint_rec;

static struct {
    int on, crc;
    LONGLONG t0;                    /* since the start or the last reset */
    unsigned long clock_calls;
    /* message loop */
    LONGLONG idle_from;
    unsigned long msgs, busy_ms, busy_us, idle_ms, idle_us, msg_max_us;
    UINT msg_max_id;
    unsigned long hist[PERF_HIST];
    unsigned long script_msgs, script_ms, script_us;
    /* receive */
    unsigned long rx_bytes, rx_reads, rx_read_us;
    perf_acc slice;                 /* one input call: read and protocol decode */
    unsigned long rx_wb, rx_hist[5];   /* D7: empty reads; read sizes <=512, <=1460, <=2920, <4096, full */
    unsigned long rx_dec_us, rx_after_us, rx_full_slices;   /* D7: protocol decode, after_input, slices cut by the byte limit */
    LONGLONG rx_first, rx_last;
    int rx_any;
    /* D7 E1: time in reads that found nothing; slices by source (other, FD_READ, timer, FD_WRITE, FD_CLOSE):
       started, first read empty (a redundant or stale notification), yields; slices by end reason (rxloop.h) */
    unsigned long rx_wb_us;
    int rx_src;
    unsigned long rx_src_n[5], rx_src_empty[5], rx_src_yield[5], rx_why[8];
    /* image decodes, by codec (RAW, DEFLATE, JPEG, other) */
    perf_acc dec[4];
    LONGLONG dec_t;
    int dec_open;
    sw_image_info dec_cur, dec_max;
    unsigned long dec_max_us;
    unsigned long dec_failed;
    mc_snapshot dec_sn0;
    unsigned long dec_heap0;
    perf_dec_rec dec_log[PERF_DEC_LOG_MAX];
    unsigned dec_log_n;
    /* paints, GDI, scroll */
    perf_acc paint, paint_cached, paint_decoding;
    perf_acc gdi_1to1, gdi_stretch, gdi_blit, soft_stretch;
    perf_acc scroll_op, scroll_swex;
    unsigned long paint_dec_us, paint_dec_max_us, paints_decoding;
    unsigned long paint_dec_n, paint_dib_n, paint_dib_us, paint_blit_n, paint_blit_us;
    LONGLONG paint_t;
    int painting;
    perf_paint_rec paint_log[PERF_PAINT_LOG_MAX];
    unsigned paint_log_n;
    /* memory peaks (charged bytes) */
    sw_u32 l1_peak, l2_peak, lib_peak, ws_peak;
    /* placeholders drawn, by reason: [0] local, [1] server */
    unsigned long ph[2][6];
    unsigned crc_lines;
} P;

static LONGLONG now(void)
{
    P.clock_calls++;
    return clock_now();
}

static unsigned long since(LONGLONG t)
{
    P.clock_calls++;
    return clock_us(t);
}

static void acc(perf_acc *a, unsigned long us)
{
    a->n++;
    a->us += us;
    if (us > a->max_us)
        a->max_us = us;
}

/* microseconds kept in two parts: the whole milliseconds never wrap in a run */
static void add_us(unsigned long *ms, unsigned long *us, unsigned long d)
{
    *us += d;
    *ms += *us / 1000;
    *us %= 1000;
}

void perf_start(int on)
{
    memset(&P, 0, sizeof(P));
    P.on = on;
    if (on)
        P.t0 = P.idle_from = now();
}

int perf_on(void)
{
    return P.on;
}

/* ---------------------------------------------------------- message loop */

LONGLONG perf_msg_begin(void)
{
    LONGLONG t;
    if (!P.on)
        return 0;
    t = now();
    if (P.idle_from)
        add_us(&P.idle_ms, &P.idle_us, clock_us(P.idle_from));
    return t;
}

void perf_msg_end(LONGLONG t, UINT id)
{
    unsigned long us;
    int k;
    if (!P.on || !t)
        return;
    us = since(t);
    if (id == WM_APP_SCRIPT) {
        /* the test script's own commands (several paints, waits for nothing):
           not user-visible handling; their paints and decodes are counted */
        P.script_msgs++;
        add_us(&P.script_ms, &P.script_us, us);
        P.idle_from = now();
        return;
    }
    P.msgs++;
    add_us(&P.busy_ms, &P.busy_us, us);
    if (us > P.msg_max_us) {
        P.msg_max_us = us;
        P.msg_max_id = id;
    }
    for (k = 0; k < PERF_HIST - 1 && us >= hist_ms[k] * 1000UL; k++)
        ;
    P.hist[k]++;
    P.idle_from = now();
}

/* --------------------------------------------------------------- receive */

LONGLONG perf_rx_begin(void)
{
    return P.on ? now() : 0;
}

void perf_rx_read(LONGLONG t, long n)
{
    unsigned long us;
    if (!P.on || !t)
        return;
    us = since(t);
    P.rx_read_us += us;
    P.rx_reads++;
    if (n == 0) {
        P.rx_wb++;
        P.rx_wb_us += us;
    }
    else if (n > 0)
        P.rx_hist[n <= 512 ? 0 : n <= 1460 ? 1 : n <= 2920 ? 2 : n < 4096 ? 3 : 4]++;
    if (n > 0) {
        P.rx_bytes += (unsigned long)n;
        P.rx_last = now();
        if (!P.rx_any) {
            P.rx_first = P.rx_last;
            P.rx_any = 1;
        }
    }
}

/* D7: which 0 = protocol decode of one buffer, 1 = after_input, 2 = a slice ended at the byte limit */
void perf_rx_phase(LONGLONG t, int which)
{
    if (!P.on)
        return;
    if (which == 2)
        P.rx_full_slices++;
    else if (t)
        (which ? &P.rx_after_us : &P.rx_dec_us)[0] += since(t);
}

void perf_rx_source(int src)
{
    P.rx_src = src >= 0 && src < 5 ? src : 0;
}

void perf_rx_yield(void)
{
    if (P.on)
        P.rx_src_yield[P.rx_src]++;
    P.rx_src = PERF_RX_OTHER;
}

void perf_rx_end(int why, int first)
{
    if (P.on) {
        P.rx_src_n[P.rx_src]++;
        if (first == 0)
            P.rx_src_empty[P.rx_src]++;
        P.rx_why[why > 0 && why < 8 ? why : 0]++;
    }
    P.rx_src = PERF_RX_OTHER;
}

/* rxstats LABEL (test scripts) and the exit report: the D7 E1 receive counters with the busy time,
   so a script can bracket an idle period or a transfer */
void perf_rx_stats(const char *label)
{
    if (!P.on)
        return;
    log_line("rxstats %s: busy %lu ms %lu us, %lu messages; recv %lu (empty %lu), %lu us in recv, %lu us in empty recv, "
             "%lu bytes; read sizes <=512/<=1460/<=2920/<4096/4096 %lu/%lu/%lu/%lu/%lu", label, P.busy_ms, P.busy_us,
             P.msgs, P.rx_reads, P.rx_wb, P.rx_read_us, P.rx_wb_us, P.rx_bytes, P.rx_hist[0], P.rx_hist[1],
             P.rx_hist[2], P.rx_hist[3], P.rx_hist[4]);
    log_line("rxstats %s: slices by source other/FD_READ/timer/FD_WRITE/FD_CLOSE %lu/%lu/%lu/%lu/%lu, first read empty "
             "%lu/%lu/%lu/%lu/%lu, yields %lu/%lu/%lu/%lu/%lu", label,
             P.rx_src_n[0], P.rx_src_n[1], P.rx_src_n[2], P.rx_src_n[3], P.rx_src_n[4],
             P.rx_src_empty[0], P.rx_src_empty[1], P.rx_src_empty[2], P.rx_src_empty[3], P.rx_src_empty[4],
             P.rx_src_yield[0], P.rx_src_yield[1], P.rx_src_yield[2], P.rx_src_yield[3], P.rx_src_yield[4]);
    log_line("rxstats %s: slice ends limit %lu, empty read %lu, short read %lu, end %lu, stopped %lu, wait room %lu, "
             "wait decode %lu; input calls %lu, total %lu us, max %lu us", label, P.rx_why[1], P.rx_why[2], P.rx_why[3],
             P.rx_why[4], P.rx_why[5], P.rx_why[6], P.rx_why[7], P.slice.n, P.slice.us, P.slice.max_us);
}

void perf_rx_slice(LONGLONG t)
{
    if (P.on && t)
        acc(&P.slice, since(t));
}

/* --------------------------------------------------------- decode, paint */

static unsigned long crc_tab[256];

static unsigned long crc32(unsigned long c, const sw_u8 *p, sw_u32 n)
{
    if (!crc_tab[1]) {
        unsigned long i, k, v;
        for (i = 0; i < 256; i++) {
            for (v = i, k = 0; k < 8; k++)
                v = v & 1 ? 0xEDB88320UL ^ (v >> 1) : v >> 1;
            crc_tab[i] = v;
        }
    }
    c ^= 0xFFFFFFFFUL;
    while (n--)
        c = crc_tab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFUL;
}

/* the rows of the decoded copy just made, top to bottom, padding left out:
   the host verifier (tests/d1_verify.py) computes the same */
static void crc_line(void)
{
    const sw_image_info *in = &P.dec_cur;
    sw_u32 y, row;
    unsigned long c = 0;
    int bpp = in->format == SW_PF_PAL8 ? 1 : in->format == SW_PF_RGB888 ? 3
              : in->format == SW_PF_RGB555 || in->format == SW_PF_RGB565 ? 2 : 0;
    if (!P.crc || P.crc_lines >= PERF_CRC_LINES || !G.img.last || !bpp)
        return;
    row = (sw_u32)in->width * (sw_u32)bpp;
    for (y = 0; y < in->height; y++) {
        const sw_u8 *r = im_row(G.img.last, in, y);
        if (!r)
            return;
        c = crc32(c, r, row);
    }
    P.crc_lines++;
#ifdef SW_JPEG_MMX
    /* D4: the calls into the MMX routines during this decode (0: scalar code only) */
    log_line("crc: session %lu image %lu %ux%u format %u codec %u crc %08lx mmx %lu", G.session_serial,
             (unsigned long)in->image_id, (unsigned)in->width, (unsigned)in->height, (unsigned)in->format,
             (unsigned)in->codec, c, G.s ? (unsigned long)G.s->stats.last_simd_calls : 0UL);
#else
    log_line("crc: session %lu image %lu %ux%u format %u codec %u crc %08lx", G.session_serial,
             (unsigned long)in->image_id, (unsigned)in->width, (unsigned)in->height, (unsigned)in->format,
             (unsigned)in->codec, c);
#endif
}

/* the decode in progress ends: the next begins, or the paint's preparation is over */
void perf_decode_end(void)
{
    unsigned long us;
    if (!P.on || !P.dec_open)
        return;
    us = since(P.dec_t);
    P.dec_open = 0;
    if (!G.img.last)
        P.dec_failed++;     /* no copy, or the decode failed and freed it */
    acc(&P.dec[P.dec_cur.codec < 3 ? P.dec_cur.codec : 3], us);
    if (us >= P.dec_max_us) {
        P.dec_max_us = us;
        P.dec_max = P.dec_cur;
    }
    if (P.painting)
        P.paint_dec_us += us;
    crc_line();
}

void perf_decode_begin(const sw_image_info *info)
{
    if (!P.on)
        return;
    perf_decode_end();
    P.dec_cur = *info;
    P.dec_open = 1;
    memadv_sample(&G.memadv, &P.dec_sn0);
    P.dec_heap0 = G.heap_live;
    P.dec_t = now();
}

sw_u32 perf_clock_fn(void *user)
{
    (void)user;
    return clock_ticks();
}

void perf_decode_phase_done(void *user, const sw_image_info *info, const sw_decode_phase *ph)
{
    unsigned long us;
    mc_snapshot sn1;
    unsigned long heap1;
    (void)user;
    (void)info;
    if (!P.on || !P.dec_open)
        return;
    us = since(P.dec_t);
    P.dec_open = 0;
    P.clock_calls += ph->clock_calls;
    memadv_sample(&G.memadv, &sn1);
    heap1 = G.heap_live;
    if (!ph->ok)
        P.dec_failed++;
    acc(&P.dec[P.dec_cur.codec < 3 ? P.dec_cur.codec : 3], us);
    if (us >= P.dec_max_us) {
        P.dec_max_us = us;
        P.dec_max = P.dec_cur;
    }
    if (P.painting) {
        P.paint_dec_us += us;
        P.paint_dec_n++;
    }
    if (P.dec_log_n < PERF_DEC_LOG_MAX) {
        perf_dec_rec *r = &P.dec_log[P.dec_log_n++];
        r->session = G.session_serial;
        r->image_id = P.dec_cur.image_id;
        r->width = P.dec_cur.width;
        r->height = P.dec_cur.height;
        r->format = P.dec_cur.format;
        r->codec = P.dec_cur.codec;
        r->ok = ph->ok;
        r->pal8_kind = ph->pal8_kind;
        r->total_us = us;
        r->copy_us = clock_ticks_to_us(ph->t_copy);
        r->lut_us = clock_ticks_to_us(ph->t_lut);
        r->codec_us = clock_ticks_to_us(ph->t_codec);
        r->setup_us = clock_ticks_to_us(ph->t_setup);
        r->scan_us = clock_ticks_to_us(ph->t_scan);
        r->conv_us = clock_ticks_to_us(ph->t_conv);
        r->scan_max_us = clock_ticks_to_us(ph->t_scan_max);
        r->conv_max_us = clock_ticks_to_us(ph->t_conv_max);
        r->scan_max_y = ph->scan_max_y;
        r->conv_max_y = ph->conv_max_y;
        r->pal8_new = ph->pal8_new;
        r->simd_calls = ph->simd_calls;
        r->clock_calls = ph->clock_calls;
        r->heap0 = P.dec_heap0;
        r->heap1 = heap1;
        r->free0_kib = (unsigned long)(P.dec_sn0.phys_free / 1024);
        r->free1_kib = (unsigned long)(sn1.phys_free / 1024);
        r->cache0_kib = (unsigned long)(P.dec_sn0.cache_current / 1024);
        r->cache1_kib = (unsigned long)(sn1.cache_current / 1024);
        r->swap0_kib = (unsigned long)(P.dec_sn0.swap_in_use / 1024);
        r->swap1_kib = (unsigned long)(sn1.swap_in_use / 1024);
        r->po0 = P.dec_sn0.page_outs;
        r->po1 = sn1.page_outs;
    }
    crc_line();
}

void perf_gdi_dib(unsigned long us, int stretched)
{
    if (!P.on)
        return;
    acc(stretched == 2 ? &P.soft_stretch : stretched ? &P.gdi_stretch : &P.gdi_1to1, us);
    if (P.painting) {
        P.paint_dib_n++;
        P.paint_dib_us += us;
    }
}

void perf_gdi_blit(unsigned long us)
{
    if (!P.on)
        return;
    acc(&P.gdi_blit, us);
    if (P.painting) {
        P.paint_blit_n++;
        P.paint_blit_us += us;
    }
}

void perf_scroll_swex(unsigned long us)
{
    if (P.on)
        acc(&P.scroll_swex, us);
}

void perf_scroll_op(unsigned long us)
{
    if (P.on)
        acc(&P.scroll_op, us);
}

static void sample_memory(void)
{
    const sw_session *s = G.s;
    if (!s)
        return;
    if (s->l1_used > P.l1_peak)
        P.l1_peak = s->l1_used;
    if (s->image_used.lo > P.l2_peak)
        P.l2_peak = s->image_used.lo;
    if (s->mem.peak > P.lib_peak)
        P.lib_peak = s->mem.peak;
    if (s->stats.ws_peak > P.ws_peak)
        P.ws_peak = s->stats.ws_peak;
}

void perf_paint_begin(void)
{
    if (!P.on)
        return;
    P.painting = 1;
    P.paint_dec_us = 0;
    P.paint_dec_n = 0;
    P.paint_dib_n = 0;
    P.paint_dib_us = 0;
    P.paint_blit_n = 0;
    P.paint_blit_us = 0;
    P.paint_t = now();
}

void perf_paint_end(void)
{
    unsigned long us;
    if (!P.on || !P.painting)
        return;
    perf_decode_end();
    us = since(P.paint_t);
    acc(&P.paint, us);
    if (P.paint_dec_n || P.paint_dec_us) {
        acc(&P.paint_decoding, us);
        P.paints_decoding++;
        if (P.paint_dec_us > P.paint_dec_max_us)
            P.paint_dec_max_us = P.paint_dec_us;
    } else {
        acc(&P.paint_cached, us);
    }
    if (P.paint_log_n < PERF_PAINT_LOG_MAX) {
        perf_paint_rec *r = &P.paint_log[P.paint_log_n++];
        r->seq = (unsigned long)P.paint.n;
        r->total_us = us;
        r->dec_n = P.paint_dec_n;
        r->dec_us = P.paint_dec_us;
        r->dib_n = P.paint_dib_n;
        r->dib_us = P.paint_dib_us;
        r->blit_n = P.paint_blit_n;
        r->blit_us = P.paint_blit_us;
    }
    P.painting = 0;
    sample_memory();
}

void perf_input_done(void)
{
    if (P.on)
        sample_memory();
}

void perf_placeholder(int server, int reason)
{
    if (P.on)
        P.ph[server ? 1 : 0][reason >= 0 && reason <= 4 ? reason : 5]++;
}

/* ---------------------------------------------------------------- output */

static void line_acc(const char *what, const perf_acc *a)
{
    log_line("perf: %s %lu, total %lu us, max %lu us", what, a->n, a->us, a->max_us);
}

void perf_report(const char *label)
{
    unsigned long wall, cal, k;
    LONGLONG t;
    /* Inline strings keep Watcom from emitting a pointer table in CODE. */
    static const char codec[4][8] = { "raw", "deflate", "jpeg", "other" };
    if (!P.on)
        return;
    wall = since(P.t0) / 1000;
    sample_memory();
    log_line("perf %s: wall %lu ms, busy %lu ms, idle in GetMessage %lu ms, %lu messages, longest %lu us "
             "(message 0x%x); test script %lu steps, %lu ms (not counted)", label, wall, P.busy_ms, P.idle_ms,
             P.msgs, P.msg_max_us, P.msg_max_id, P.script_msgs, P.script_ms);
    log_line("perf: handling <1 ms %lu, <10 %lu, <50 %lu, <100 %lu, <250 %lu, >=250 %lu", P.hist[0],
             P.hist[1], P.hist[2], P.hist[3], P.hist[4], P.hist[5]);
    log_line("perf: received %lu bytes in %lu reads (%lu us in recv), first to last byte %lu ms",
             P.rx_bytes, P.rx_reads, P.rx_read_us,
             P.rx_any ? (unsigned long)((clock_us(P.rx_first) - clock_us(P.rx_last)) / 1000) : 0UL);
    line_acc("input calls (read + protocol decode)", &P.slice);
    log_line("perf: rx empty reads %lu, read sizes <=512 %lu, <=1460 %lu, <=2920 %lu, <4096 %lu, full %lu; "
             "decode_input %lu us, after_input %lu us, slices cut at the limit %lu",
             P.rx_wb, P.rx_hist[0], P.rx_hist[1], P.rx_hist[2], P.rx_hist[3], P.rx_hist[4],
             P.rx_dec_us, P.rx_after_us, P.rx_full_slices);
    perf_rx_stats(label);
    for (k = 0; k < 4; k++)
        if (P.dec[k].n)
            line_acc(codec[k], &P.dec[k]);
    if (P.dec_max.width)
        log_line("perf: longest decode %lu us, image %lu %ux%u codec %u; %lu decodes without a copy",
                 P.dec_max_us, (unsigned long)P.dec_max.image_id, (unsigned)P.dec_max.width, (unsigned)P.dec_max.height,
                 (unsigned)P.dec_max.codec, P.dec_failed);
    line_acc("paints", &P.paint);
    line_acc("paints cached", &P.paint_cached);
    line_acc("paints decoding_all", &P.paint_decoding);
    log_line("perf: paints decoding %lu, most decode time in one paint %lu us", P.paints_decoding,
             P.paint_dec_max_us);
    line_acc("gdi dib1to1", &P.gdi_1to1);
    line_acc("gdi stretch", &P.gdi_stretch);
    line_acc("soft stretch", &P.soft_stretch);
    line_acc("gdi blit", &P.gdi_blit);
    line_acc("scroll ops", &P.scroll_op);
    line_acc("scroll ScrollWindowEx", &P.scroll_swex);
    for (k = 0; k < P.dec_log_n; k++) {
        const perf_dec_rec *r = &P.dec_log[k];
        log_line("perf-dec: s=%lu id=%lu %ux%u f=%u c=%u ok=%u pk=%u total=%lu copy=%lu lut=%lu codec=%lu "
                 "setup=%lu scan=%lu conv=%lu smax=%lu@%u cmax=%lu@%u pal_new=%lu mmx=%lu clk=%lu",
                 r->session, r->image_id, r->width, r->height, r->format, r->codec, r->ok, r->pal8_kind,
                 r->total_us, r->copy_us, r->lut_us, r->codec_us, r->setup_us, r->scan_us,
                 r->conv_us, r->scan_max_us, r->scan_max_y, r->conv_max_us, r->conv_max_y,
                 r->pal8_new, r->simd_calls, r->clock_calls);
        log_line("perf-dec-mem: s=%lu id=%lu heap=%lu->%lu free=%lu->%lu cache=%lu->%lu "
                 "swap=%lu->%lu po=%lu->%lu",
                 r->session, r->image_id, r->heap0, r->heap1, r->free0_kib, r->free1_kib,
                 r->cache0_kib, r->cache1_kib, r->swap0_kib, r->swap1_kib, r->po0, r->po1);
    }
    for (k = 0; k < P.paint_log_n; k++) {
        const perf_paint_rec *r = &P.paint_log[k];
        log_line("perf-paint: #%lu total=%lu dec_n=%lu dec=%lu dib_n=%lu dib=%lu blit_n=%lu blit=%lu",
                 r->seq, r->total_us, r->dec_n, r->dec_us, r->dib_n, r->dib_us, r->blit_n, r->blit_us);
    }
    if (G.s)
        log_line("perf: L1 hits %lu misses %lu evictions %lu", (unsigned long)G.s->stats.hits,
                 (unsigned long)G.s->stats.misses, (unsigned long)G.s->stats.evictions);
#ifdef SW_JPEG_MMX
    if (G.s)
        log_line("perf: JPEG MMX routines ran in %lu of %lu decodes, %lu calls", (unsigned long)G.s->stats.simd_decodes,
                 (unsigned long)G.s->stats.decodes, (unsigned long)G.s->stats.simd_calls);
#endif
    log_line("perf: peaks L1 %lu, L2 %lu, library memory %lu, decoder workspace %lu bytes",
             (unsigned long)P.l1_peak, (unsigned long)P.l2_peak, (unsigned long)P.lib_peak,
             (unsigned long)P.ws_peak);
    log_line("perf: placeholders drawn, local/server by reason 1-4: %lu/%lu %lu/%lu %lu/%lu %lu/%lu, "
             "other %lu/%lu", P.ph[0][1], P.ph[1][1], P.ph[0][2], P.ph[1][2], P.ph[0][3], P.ph[1][3],
             P.ph[0][4], P.ph[1][4], P.ph[0][0] + P.ph[0][5], P.ph[1][0] + P.ph[1][5]);
    /* the cost of the clock itself, times the readings taken */
    t = clock_now();
    for (k = 0; k < 1000; k++)
        clock_now();
    cal = clock_us(t);
    log_line("perf: %lu clock readings at %lu ns each: about %lu us of overhead", P.clock_calls, cal,
             P.clock_calls / 1000 * cal + P.clock_calls % 1000 * cal / 1000);
}

void perf_reset(void)
{
    int crc = P.crc, on = P.on;
    perf_start(on);
    P.crc = crc;
}

void perf_crc(int on)
{
    P.crc = on;
}

void perf_off(void)
{
    P.on = 0;
}
