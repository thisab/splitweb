/* sw_d5_bench: libjpeg-turbo decoder settings benchmark (D5), scalar and original MMX.
 *
 * One JPEG=turbo-mmx program, the D3 input (D3BENCH.DAT, tests/bench/gen_d3_bench.py): 12
 * JPEG streams (180x180, 360x360, 640x480; 4:2:0, 4:2:2, 4:4:4, greyscale). Each stream is
 * decoded with every decoder setting that can change its pixels (sw_decode_req.jpeg_opts:
 * 0 accurate IDCT + fancy upsampling, 1 fast IDCT, 2 no fancy upsampling (merged for 4:2:0
 * and 4:2:2), 3 both; 4:4:4 and greyscale only 0 and 1, NO_FANCY being inert there), with
 * the MMX routines forced off (SW_SIMD_OFF) and in the automatic mode (SW_SIMD_AUTO).
 *
 * Two builds of this file (the same source):
 *  - diagnostic (default build, MMX call counting): one RGB555 decode per setting and mode;
 *    the output of both modes must be identical, setting 0 must equal the libjpeg-turbo scalar
 *    SHA-256 of D3BENCH.DAT, and the AUTO decode reports which MMX routines ran
 *    (sw_decode_result.simd_routines). No timing.
 *  - performance (make COUNT=0, SW_SIMD_NOCOUNT: no per-call counting): RGB555, 3 timed
 *    decodes per setting and mode, the settings of a stream interleaved within each
 *    repetition and the mode order alternating (median of 3); then PAL8 with the stand-in
 *    palette's static LUT, 2 timed per setting and mode (minimum). Every timed decode is
 *    checked against the first decode of its setting (FNV-1a), in both modes.
 * Win32 charge rule (granule 8, overhead 8), W_max = 384 KiB. QueryPerformanceCounter on
 * Win32; all output is buffered and written once at exit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "splitweb.h"
#include "sw_codec.h"
#include "testalloc.h"
#include "sha256.h"

#ifdef _WIN32
#include <windows.h>
typedef LARGE_INTEGER ts_t;
static LARGE_INTEGER qpc_freq;
static int qpc_ok;
static void timer_init(void) { qpc_ok = QueryPerformanceFrequency(&qpc_freq) && qpc_freq.QuadPart > 0; }
static ts_t timer_now(void)
{
    LARGE_INTEGER t;
    if (qpc_ok)
        QueryPerformanceCounter(&t);
    else {
        t.HighPart = 0;
        t.LowPart = GetTickCount();
    }
    return t;
}
static unsigned long timer_us(ts_t t0, ts_t t1)
{
    if (!qpc_ok)
        return (unsigned long)(t1.LowPart - t0.LowPart) * 1000UL;
    return (unsigned long)(((t1.QuadPart - t0.QuadPart) * 1000000LL) / qpc_freq.QuadPart);
}
#else
#include <time.h>
typedef clock_t ts_t;
static void timer_init(void) {}
static ts_t timer_now(void) { return clock(); }
static unsigned long timer_us(ts_t t0, ts_t t1)
{
    return (unsigned long)(((double)(t1 - t0) * 1000000.0) / (double)CLOCKS_PER_SEC);
}
#endif

#ifdef D5_CC
#define CC 1
#else
#define CC 0
#endif
#ifdef SW_SIMD_NOCOUNT
#define PERF 1
#else
#define PERF 0
#endif

static char outbuf[16384];
static size_t outlen;

static void oprintf(const char *fmt, ...)
{
    va_list ap;
    int n;
    if (outlen + 256 >= sizeof(outbuf))
        return;
    va_start(ap, fmt);
    n = vsprintf(outbuf + outlen, fmt, ap);
    va_end(ap);
    if (n > 0)
        outlen += (size_t)n;
}

typedef struct d5_case {
    char name[16];
    sw_u16 w, h;
    sw_u32 len;
    unsigned nset;            /* settings measured for this stream */
    sw_u8 set[4];             /* their jpeg_opts values */
    sw_u8 tur_555[32];
    sw_u8 *jpg;
} d5_case;

typedef struct mem_rd {
    const sw_u8 *data;
    sw_u32 len;
} mem_rd;

static const sw_u8 *rd_fn(void *user, sw_u32 off, sw_u32 *n)
{
    mem_rd *r = (mem_rd *)user;
    if (off >= r->len)
        return 0;
    *n = r->len - off;
    return r->data + off;
}

typedef struct pix_rows {
    sw_u8 *buf;
    sw_u32 stride;
} pix_rows;

static sw_u8 *row_fn(void *user, sw_u16 y)
{
    pix_rows *pr = (pix_rows *)user;
    return pr->buf + (sw_u32)y * pr->stride;
}

static sw_u32 get_u32(const sw_u8 *p)
{
    return (sw_u32)p[0] | ((sw_u32)p[1] << 8) | ((sw_u32)p[2] << 16) | ((sw_u32)p[3] << 24);
}
static sw_u16 get_u16(const sw_u8 *p)
{
    return (sw_u16)((sw_u16)p[0] | ((sw_u16)p[1] << 8));
}

static sw_u32 fnv_rows(const sw_u8 *buf, sw_u16 w, sw_u16 h, sw_u32 stride, unsigned bpp)
{
    sw_u32 v = 2166136261UL, n = (sw_u32)w * bpp, x;
    sw_u16 y;
    for (y = 0; y < h; y++) {
        const sw_u8 *p = buf + (sw_u32)y * stride;
        for (x = 0; x < n; x++)
            v = (v ^ p[x]) * 16777619UL;
    }
    return v & 0xFFFFFFFFUL;
}

#if !PERF
static void sha_rows(const sw_u8 *buf, sw_u16 w, sw_u16 h, sw_u32 stride, unsigned bpp, sw_u8 out[32])
{
    sha256_ctx st;
    sw_u16 y;
    sha256_init(&st);
    for (y = 0; y < h; y++)
        sha256_update(&st, buf + (sw_u32)y * stride, (sw_u32)w * bpp);
    sha256_final(&st, out);
}

#else
static unsigned long med3(const unsigned long *v)
{
    unsigned long a = v[0], b = v[1], c = v[2];
    if (a > b) { unsigned long t = a; a = b; b = t; }
    if (b > c) { unsigned long t = b; b = c; c = t; }
    return a > b ? a : b;
}

static unsigned long permil(unsigned long a, unsigned long b)
{
    return b ? (unsigned long)(((double)a * 1000.0) / (double)b + 0.5) : 0UL;
}
#endif

static unsigned want_simd;
static int failures, mismatches;

typedef struct outcome {
    unsigned long us;
    sw_u32 ws_peak;
    sw_u32 fnv;
    unsigned routines;
} outcome;

/* One decode; 1 when it succeeded, released everything and dispatched as expected. */
static int run_one(const d5_case *c, sw_u8 fmt, const sw_u8 *pal, sw_pal8_map *map, sw_u8 mode,
                   sw_u8 opts, sw_u8 *dst, outcome *o)
{
    sw_testalloc ta;
    sw_allocator base;
    sw_mem ws;
    sw_image_info in;
    sw_decode_req q;
    sw_decode_result r;
    mem_rd rd;
    pix_rows pr;
    ts_t t0, t1;
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&ws, &base, 393216UL, 8, 8);
    memset(&in, 0, sizeof(in));
    in.width = c->w;
    in.height = c->h;
    in.format = fmt;
    in.codec = SW_CODEC_JPEG;
    in.stride = sw_image_data_size(c->w, 1, fmt).lo;
    in.decoded_size = sw_image_data_size(c->w, c->h, fmt).lo;
    in.encoded_size = c->len;
    rd.data = c->jpg;
    rd.len = c->len;
    pr.buf = dst;
    pr.stride = in.stride;
    memset(&q, 0, sizeof(q));
    q.info = &in;
    q.read = rd_fn;
    q.read_user = &rd;
    q.row = row_fn;
    q.row_user = &pr;
    q.ws = &ws;
    q.simd = mode;
    q.jpeg_opts = opts;
    if (fmt == SW_PF_PAL8) {
        q.palette = pal;
        q.palette_n = 256;
        q.pal8_map = map;
    }
    t0 = timer_now();
    sw_image_decode(&q, &r);
    t1 = timer_now();
    o->us = timer_us(t0, t1);
    o->ws_peak = ws.peak;
    o->routines = r.simd_routines;
    if (r.status != SW_DEC_OK || ws.live != 0 || ta.live != 0 || ta.errors != 0
        || r.simd != (mode == SW_SIMD_AUTO ? want_simd : 0U)) {
        failures++;
        return 0;
    }
    o->fnv = fnv_rows(dst, c->w, c->h, in.stride, fmt == SW_PF_RGB555 ? 2U : 1U);
    return 1;
}

#if PERF
static sw_u8 mode_of(unsigned m)
{
    return (sw_u8)(m ? SW_SIMD_AUTO : SW_SIMD_OFF);
}
#endif

int main(int argc, char **argv)
{
    const char *in_path = "D3BENCH.DAT";
    const char *out_path = PERF ? "D5PERF.TXT" : "D5DIAG.TXT";
    FILE *f;
    sw_u8 hdr[8], standin[768], dynpal[768], tmp[32], skip[32];
    sw_u32 def_len, n_cases, i;
    d5_case cases[12];
    sw_u8 *dst;
    unsigned caps, s;
    ts_t wall0, wall1;

    if (argc >= 2) in_path = argv[1];
    if (argc >= 3) out_path = argv[2];
    timer_init();
    wall0 = timer_now();
    caps = sw_simd_caps();
    want_simd = (caps & SW_SIMD_CAP_BUILD) && (caps & SW_SIMD_CAP_MMX) ? 1U : 0U;

    oprintf("# Splitweb D5 libjpeg-turbo decoder settings benchmark (%s build%s)\n",
            PERF ? "performance" : "diagnostic", CC ? ", compiler comparison: RGB555, settings 0 and 3" : "");
    oprintf("backend=turbo-mmx simd_build=%u cpu_mmx=%u counting=%u\n", (caps & SW_SIMD_CAP_BUILD) != 0,
            (caps & SW_SIMD_CAP_MMX) != 0, (caps & SW_SIMD_CAP_COUNT) != 0);
#ifdef _WIN32
    {
        MEMORYSTATUS ms;
        DWORD v = GetVersion();
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        oprintf("identity: phys_kib=%lu avail_kib=%lu win=%u.%u qpc_hz=%lu uptime_s=%lu\n",
                (unsigned long)(ms.dwTotalPhys / 1024), (unsigned long)(ms.dwAvailPhys / 1024),
                (unsigned)(v & 0xFF), (unsigned)((v >> 8) & 0xFF),
                qpc_ok ? (unsigned long)qpc_freq.QuadPart : 0UL, (unsigned long)(GetTickCount() / 1000UL));
    }
#else
    oprintf("identity: host\n");
#endif

    f = fopen(in_path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", in_path); return 2; }
    if (fread(hdr, 1, 8, f) != 8 || memcmp(hdr, "SWD3BN01", 8) != 0
        || fread(standin, 1, 768, f) != 768 || fread(dynpal, 1, 768, f) != 768
        || fread(tmp, 1, 8, f) != 8 || fread(skip, 1, 32, f) != 32) {
        fclose(f); return 2;
    }
    def_len = get_u32(tmp + 4);
    if (fseek(f, (long)def_len, SEEK_CUR) != 0 || fread(tmp, 1, 4, f) != 4) { fclose(f); return 2; }
    n_cases = get_u32(tmp);
    if (n_cases != 12) { fclose(f); return 2; }
    for (i = 0; i < n_cases; i++) {
        d5_case *c = &cases[i];
        size_t nl;
        if (fread(c->name, 1, 16, f) != 16 || fread(tmp, 1, 8, f) != 8) { fclose(f); return 2; }
        c->name[15] = 0;
        c->w = get_u16(tmp);
        c->h = get_u16(tmp + 2);
        c->len = get_u32(tmp + 4);
        if (fread(skip, 1, 32, f) != 32 || fread(c->tur_555, 1, 32, f) != 32
            || fread(skip, 1, 32, f) != 32 || fread(skip, 1, 32, f) != 32
            || fread(skip, 1, 32, f) != 32 || fread(skip, 1, 32, f) != 32) {
            fclose(f); return 2;
        }
        nl = strlen(c->name);
        c->nset = nl >= 4 && (strcmp(c->name + nl - 4, "_420") == 0 || strcmp(c->name + nl - 4, "_422") == 0)
                  ? 4U : 2U;
        c->set[0] = 0; c->set[1] = 1; c->set[2] = 2; c->set[3] = 3;
#ifdef D5_CC
        /* the compiler comparison: the default and the fastest setting only */
        if (c->nset == 4) {
            c->set[1] = 3;
            c->nset = 2;
        }
#endif
        c->jpg = (sw_u8 *)malloc(c->len);
        if (!c->jpg || fread(c->jpg, 1, c->len, f) != c->len) { fclose(f); return 2; }
    }
    fclose(f);
    (void)dynpal;
    dst = (sw_u8 *)malloc(640UL * 480UL * 2UL + 4096UL);
    if (!dst) return 2;

#if !PERF
    {
        /* the diagnostic pass: identical output in both modes, the reference for setting 0,
           and the MMX routines that ran */
        oprintf("\n[diag] stream setting fnv_off fnv_auto eq ref routines_auto ws_off,auto\n");
        for (i = 0; i < n_cases; i++)
            for (s = 0; s < cases[i].nset; s++) {
                outcome o[2];
                int eq = 0, ref = -1;
                if (run_one(&cases[i], SW_PF_RGB555, 0, 0, SW_SIMD_OFF, (sw_u8)s, dst, &o[0])) {
                    if (s == 0) {
                        sw_u8 sha[32];
                        sha_rows(dst, cases[i].w, cases[i].h, sw_image_data_size(cases[i].w, 1, SW_PF_RGB555).lo,
                                 2U, sha);
                        ref = memcmp(sha, cases[i].tur_555, 32) == 0;
                        if (!ref)
                            mismatches++;
                    }
                    if (run_one(&cases[i], SW_PF_RGB555, 0, 0, SW_SIMD_AUTO, (sw_u8)s, dst, &o[1])) {
                        eq = o[0].fnv == o[1].fnv;
                        if (!eq)
                            mismatches++;
                    }
                }
                oprintf("  %-10s s%u %08lx %08lx eq=%d ref=%d r=%03x ws=%lu,%lu\n", cases[i].name, s,
                        (unsigned long)o[0].fnv, (unsigned long)o[1].fnv, eq, ref, o[1].routines,
                        (unsigned long)o[0].ws_peak, (unsigned long)o[1].ws_peak);
            }
    }
#else
    {
        unsigned long sum[4][2];
        memset(sum, 0, sizeof(sum));
        oprintf("\n[rgb555] stream setting med_us off,auto ratio ws off,auto eq fnv\n");
        for (i = 0; i < n_cases; i++) {
            const d5_case *c = &cases[i];
            unsigned long t[4][2][3];
            sw_u32 h[4][2], wp[4][2];
            unsigned r, k;
            int eq[4];
            for (s = 0; s < c->nset; s++) {
                outcome o;
                eq[s] = 1;
                wp[s][0] = wp[s][1] = 0;
                for (k = 0; k < 2; k++) {
                    h[s][k] = 0;
                    if (run_one(c, SW_PF_RGB555, 0, 0, mode_of(k), c->set[s], dst, &o)) {
                        h[s][k] = o.fnv;
                        wp[s][k] = o.ws_peak;
                    }
                }
                if (h[s][0] != h[s][1]) {
                    eq[s] = 0;
                    mismatches++;
                }
            }
            /* 3 repetitions; within each, every setting (start rotating) in both modes,
               the mode order alternating */
            for (r = 0; r < 3; r++)
                for (k = 0; k < c->nset; k++) {
                    unsigned ss = (k + r + i) % c->nset, j;
                    for (j = 0; j < 2; j++) {
                        unsigned m = (j + r + ss) & 1U;
                        outcome o;
                        t[ss][m][r] = 0;
                        if (run_one(c, SW_PF_RGB555, 0, 0, mode_of(m), c->set[ss], dst, &o)) {
                            t[ss][m][r] = o.us;
                            if (o.fnv != h[ss][m]) {
                                eq[ss] = 0;
                                mismatches++;
                            }
                        }
                    }
                }
            for (s = 0; s < c->nset; s++) {
                unsigned long a = med3(t[s][0]), b = med3(t[s][1]);
                sum[s][0] += a;
                sum[s][1] += b;
                oprintf("  %-10s s%u %lu,%lu ratio=%lu ws=%lu,%lu eq=%d fnv=%08lx\n", c->name, c->set[s], a, b,
                        permil(a, b), (unsigned long)wp[s][0], (unsigned long)wp[s][1], eq[s],
                        (unsigned long)h[s][0]);
            }
        }
        oprintf("  sum s0 %lu,%lu s1 %lu,%lu (all 12); s2 %lu,%lu s3 %lu,%lu (the 6 subsampled)\n",
                sum[0][0], sum[0][1], sum[1][0], sum[1][1], sum[2][0], sum[2][1], sum[3][0], sum[3][1]);

#ifndef D5_CC
        {
        sw_pal8_map smap;
        sw_pal8_map_init(&smap);
        if (!sw_pal8_map_prepare(&smap, 0, standin, 256, SW_PAL8_MAP_AUTO))
            failures++;
        oprintf("\n[pal8_static] kind=%u stream setting min_us off,auto ratio eq fnv\n", (unsigned)smap.kind);
        memset(sum, 0, sizeof(sum));
        for (i = 0; i < n_cases; i++) {
            const d5_case *c = &cases[i];
            for (s = 0; s < c->nset; s++) {
                unsigned long best[2];
                sw_u32 h0 = 0;
                unsigned r;
                int eq = 1, have = 0;
                best[0] = best[1] = 0xFFFFFFFFUL;
                for (r = 0; r < 2; r++) {
                    unsigned j;
                    for (j = 0; j < 2; j++) {
                        unsigned m = (j + r + s) & 1U;
                        outcome o;
                        if (!run_one(c, SW_PF_PAL8, standin, &smap, mode_of(m), (sw_u8)s, dst, &o)) {
                            eq = 0;
                            continue;
                        }
                        if (!have) {
                            h0 = o.fnv;
                            have = 1;
                        } else if (o.fnv != h0) {
                            eq = 0;
                            mismatches++;
                        }
                        if (o.us < best[m])
                            best[m] = o.us;
                    }
                }
                sum[s][0] += best[0];
                sum[s][1] += best[1];
                oprintf("  %-10s s%u %lu,%lu ratio=%lu eq=%d fnv=%08lx\n", c->name, s, best[0], best[1],
                        permil(best[0], best[1]), eq, (unsigned long)h0);
            }
        }
        oprintf("  sum s0 %lu,%lu s1 %lu,%lu; s2 %lu,%lu s3 %lu,%lu\n", sum[0][0], sum[0][1], sum[1][0],
                sum[1][1], sum[2][0], sum[2][1], sum[3][0], sum[3][1]);
        sw_pal8_map_free(&smap, 0);
        }
#endif
    }
#endif

    wall1 = timer_now();
    oprintf("\nresult: build=%s simd_used=%u wall_us=%lu mismatches=%d failures=%d\n",
            PERF ? "performance" : "diagnostic", want_simd, timer_us(wall0, wall1), mismatches, failures);
    f = fopen(out_path, "wb");
    if (f) { fwrite(outbuf, 1, outlen, f); fclose(f); }
    fwrite(outbuf, 1, outlen, stdout);
    free(dst);
    for (i = 0; i < n_cases; i++) free(cases[i].jpg);
    return (mismatches || failures) ? 1 : 0;
}
