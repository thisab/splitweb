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

static const unsigned long hist_ms[PERF_HIST - 1] = { 1, 10, 50, 100, 250 };

typedef struct { unsigned long n, us, max_us; } perf_acc;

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
    LONGLONG rx_first, rx_last;
    int rx_any;
    /* image decodes, by codec (RAW, DEFLATE, JPEG, other) */
    perf_acc dec[4];
    LONGLONG dec_t;
    int dec_open;
    sw_image_info dec_cur, dec_max;
    unsigned long dec_max_us;
    unsigned long dec_failed;
    /* paints */
    perf_acc paint;
    unsigned long paint_dec_us, paint_dec_max_us, paints_decoding;
    LONGLONG paint_t;
    int painting;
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
    if (!P.on || !t)
        return;
    P.rx_read_us += since(t);
    P.rx_reads++;
    if (n > 0) {
        P.rx_bytes += (unsigned long)n;
        P.rx_last = now();
        if (!P.rx_any) {
            P.rx_first = P.rx_last;
            P.rx_any = 1;
        }
    }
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
    P.dec_t = now();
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
    P.paint_t = now();
}

void perf_paint_end(void)
{
    if (!P.on || !P.painting)
        return;
    perf_decode_end();
    acc(&P.paint, since(P.paint_t));
    P.painting = 0;
    if (P.paint_dec_us) {
        P.paints_decoding++;
        if (P.paint_dec_us > P.paint_dec_max_us)
            P.paint_dec_max_us = P.paint_dec_us;
    }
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
    for (k = 0; k < 4; k++)
        if (P.dec[k].n)
            line_acc(codec[k], &P.dec[k]);
    if (P.dec_max.width)
        log_line("perf: longest decode %lu us, image %lu %ux%u codec %u; %lu decodes without a copy",
                 P.dec_max_us, (unsigned long)P.dec_max.image_id, (unsigned)P.dec_max.width, (unsigned)P.dec_max.height,
                 (unsigned)P.dec_max.codec, P.dec_failed);
    line_acc("paints", &P.paint);
    log_line("perf: paints decoding %lu, most decode time in one paint %lu us", P.paints_decoding,
             P.paint_dec_max_us);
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
