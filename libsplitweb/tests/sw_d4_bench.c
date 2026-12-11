/* sw_d4_bench: compact paired libjpeg-turbo 3.2.1 scalar vs MMX benchmark (D4).
 *
 * One JPEG=turbo-mmx executable, the D3 input (D3BENCH.DAT, tests/bench/gen_d3_bench.py):
 * 12 JPEG streams (small 180x180, medium 360x360, large 640x480; 4:2:0, 4:2:2, 4:4:4,
 * greyscale) with the exact libjpeg-turbo 3.2.1 SHA-256 of each output. Every decode runs
 * twice per stream and format, once with the MMX routines forced off (SW_SIMD_OFF) and once
 * in the automatic mode (SW_SIMD_AUTO: MMX when CPUID reports it), interleaved so that
 * neither mode always runs first:
 *  - [rgb555]: 1 verified decode per mode, then 4 timed per mode in the order
 *    OFF AUTO AUTO OFF AUTO OFF OFF AUTO; the median (mean of the middle two) per mode
 *  - [pal8_static]: the stand-in palette's static LUT; 1 verified + 2 timed per mode
 *    (OFF AUTO AUTO OFF); the minimum per mode
 *  - [pal8_lazy]: the dynamic palette's persistent lazy map (D2) on 4 streams, a fresh map per
 *    mode: the cold decode (it fills the map) and one warm decode; the first mode alternates
 * Each verified decode must equal the libjpeg-turbo scalar hash in both modes (exact
 * equivalence), report the MMX routines as used exactly when AUTO and the CPU has MMX, and
 * release all workspace. Win32 charge rule (granule 8, overhead 8), W_max = 384 KiB.
 * QueryPerformanceCounter on Win32; all output is buffered and written once at exit. */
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

static char outbuf[12288];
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

typedef struct d4_case {
    char name[16];
    sw_u16 w, h;
    sw_u32 len;
    sw_u8 tur_555[32], tur_p8s[32], tur_p8d[32];
    sw_u8 *jpg;
} d4_case;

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

static void hash_unpadded(const sw_u8 *buf, sw_u16 w, sw_u16 h, sw_u32 stride, unsigned bpp, sw_u8 out[32])
{
    sha256_ctx st;
    sw_u16 y;
    sha256_init(&st);
    for (y = 0; y < h; y++)
        sha256_update(&st, buf + (sw_u32)y * stride, (sw_u32)w * bpp);
    sha256_final(&st, out);
}

/* the median of four: the mean of the middle two */
static unsigned long med4(const unsigned long *v)
{
    unsigned long a[4], t;
    unsigned i, j;
    memcpy(a, v, sizeof(a));
    for (i = 0; i < 4; i++)
        for (j = i + 1; j < 4; j++)
            if (a[j] < a[i]) { t = a[i]; a[i] = a[j]; a[j] = t; }
    return (a[1] + a[2] + 1) / 2;
}

/* 1000 * a / b (b > 0), for speed ratios: OFF time over AUTO time */
static unsigned long permil(unsigned long a, unsigned long b)
{
    return b ? (unsigned long)(((double)a * 1000.0) / (double)b + 0.5) : 0UL;
}

static unsigned want_simd; /* 1 when AUTO must use the MMX routines (built in, CPU has MMX) */
static int failures, mismatches;

/* One decode. Returns 1 when it succeeded, released everything and dispatched as expected. */
static int run_one(const d4_case *c, sw_u8 fmt, const sw_u8 *pal, sw_pal8_map *map, sw_u8 mode,
                   sw_u8 *dst, unsigned long *us, sw_u32 *ws_peak, sw_u8 *sha)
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
    if (fmt == SW_PF_PAL8) {
        q.palette = pal;
        q.palette_n = 256;
        q.pal8_map = map;
    }
    t0 = timer_now();
    sw_image_decode(&q, &r);
    t1 = timer_now();
    *us = timer_us(t0, t1);
    if (ws.peak > *ws_peak)
        *ws_peak = ws.peak;
    if (r.status != SW_DEC_OK || ws.live != 0 || ta.live != 0 || ta.errors != 0
        || r.simd != (mode == SW_SIMD_AUTO ? want_simd : 0U)) {
        failures++;
        return 0;
    }
    if (sha)
        hash_unpadded(dst, c->w, c->h, in.stride, fmt == SW_PF_RGB555 ? 2U : 1U, sha);
    return 1;
}

/* A verified decode: the hash must be the libjpeg-turbo scalar one. */
static int verify(const d4_case *c, sw_u8 fmt, const sw_u8 *pal, sw_pal8_map *map, sw_u8 mode,
                  const sw_u8 *expect, sw_u8 *dst, unsigned long *us, sw_u32 *ws_peak)
{
    sw_u8 sha[32];
    if (!run_one(c, fmt, pal, map, mode, dst, us, ws_peak, sha))
        return 0;
    if (memcmp(sha, expect, 32) != 0) {
        mismatches++;
        return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    static const sw_u8 order8[8] = { 0, 1, 1, 0, 1, 0, 0, 1 }; /* 0 = OFF, 1 = AUTO */
    static const unsigned rep_idx[4] = { 0, 4, 8, 11 };
    const char *in_path = "D3BENCH.DAT";
    const char *out_path = "D4BENCH.TXT";
    FILE *f;
    sw_u8 hdr[8], standin[768], dynpal[768], tmp[32], skip[32];
    sw_u32 def_len, n_cases, i;
    d4_case cases[12];
    sw_u8 *dst;
    unsigned caps;
    unsigned long sum_off = 0, sum_auto = 0;
    ts_t wall0, wall1;

    if (argc >= 2) in_path = argv[1];
    if (argc >= 3) out_path = argv[2];
    timer_init();
    wall0 = timer_now();
    caps = sw_simd_caps();
    want_simd = (caps & SW_SIMD_CAP_BUILD) && (caps & SW_SIMD_CAP_MMX) ? 1U : 0U;

    oprintf("# Splitweb D4 libjpeg-turbo scalar vs MMX benchmark\n");
    oprintf("backend=turbo-mmx simd_build=%u cpu_mmx=%u\n", (caps & SW_SIMD_CAP_BUILD) != 0,
            (caps & SW_SIMD_CAP_MMX) != 0);
#ifdef _WIN32
    {
        MEMORYSTATUS ms;
        DWORD v = GetVersion();
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        oprintf("identity: phys_kib=%lu avail_kib=%lu win=%u.%u qpc_hz=%lu\n",
                (unsigned long)(ms.dwTotalPhys / 1024), (unsigned long)(ms.dwAvailPhys / 1024),
                (unsigned)(v & 0xFF), (unsigned)((v >> 8) & 0xFF),
                qpc_ok ? (unsigned long)qpc_freq.QuadPart : 0UL);
    }
#else
    oprintf("identity: host\n");
#endif

    /* D3BENCH.DAT: the DEFLATE control is skipped; only the libjpeg-turbo hashes are kept */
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
        d4_case *c = &cases[i];
        if (fread(c->name, 1, 16, f) != 16 || fread(tmp, 1, 8, f) != 8) { fclose(f); return 2; }
        c->name[15] = 0;
        c->w = get_u16(tmp);
        c->h = get_u16(tmp + 2);
        c->len = get_u32(tmp + 4);
        if (fread(skip, 1, 32, f) != 32 || fread(c->tur_555, 1, 32, f) != 32
            || fread(skip, 1, 32, f) != 32 || fread(c->tur_p8s, 1, 32, f) != 32
            || fread(skip, 1, 32, f) != 32 || fread(c->tur_p8d, 1, 32, f) != 32) {
            fclose(f); return 2;
        }
        c->jpg = (sw_u8 *)malloc(c->len);
        if (!c->jpg || fread(c->jpg, 1, c->len, f) != c->len) { fclose(f); return 2; }
    }
    fclose(f);
    dst = (sw_u8 *)malloc(640UL * 480UL * 2UL + 4096UL);
    if (!dst) return 2;

    /* RGB555 */
    oprintf("\n[rgb555] med_us off,auto  ratio=off/auto*1000  ws_peak off,auto  eq\n");
    for (i = 0; i < n_cases; i++) {
        unsigned long t[2][4], u;
        sw_u32 wp[2];
        unsigned k, n[2];
        int eq;
        wp[0] = wp[1] = 0;
        eq = verify(&cases[i], SW_PF_RGB555, 0, 0, SW_SIMD_OFF, cases[i].tur_555, dst, &u, &wp[0]);
        eq &= verify(&cases[i], SW_PF_RGB555, 0, 0, SW_SIMD_AUTO, cases[i].tur_555, dst, &u, &wp[1]);
        n[0] = n[1] = 0;
        for (k = 0; k < 8; k++) {
            unsigned m = order8[k];
            run_one(&cases[i], SW_PF_RGB555, 0, 0, (sw_u8)(m ? SW_SIMD_AUTO : SW_SIMD_OFF), dst,
                    &t[m][n[m]], &wp[m], 0);
            n[m]++;
        }
        sum_off += med4(t[0]);
        sum_auto += med4(t[1]);
        oprintf("  %-10s %lu,%lu ratio=%lu ws=%lu,%lu eq=%d\n", cases[i].name, med4(t[0]),
                med4(t[1]), permil(med4(t[0]), med4(t[1])), (unsigned long)wp[0],
                (unsigned long)wp[1], eq);
    }
    oprintf("  sum %lu,%lu ratio=%lu\n", sum_off, sum_auto, permil(sum_off, sum_auto));

    /* PAL8, the stand-in palette's static LUT */
    {
        sw_pal8_map smap;
        unsigned long so = 0, sa = 0;
        sw_pal8_map_init(&smap);
        if (!sw_pal8_map_prepare(&smap, 0, standin, 256, SW_PAL8_MAP_AUTO))
            failures++;
        oprintf("\n[pal8_static] kind=%u  min_us off,auto  ratio  ws_peak off,auto  eq\n",
                (unsigned)smap.kind);
        for (i = 0; i < n_cases; i++) {
            unsigned long t[2][2], u;
            sw_u32 wp[2];
            unsigned k, n[2];
            int eq;
            wp[0] = wp[1] = 0;
            eq = verify(&cases[i], SW_PF_PAL8, standin, &smap, SW_SIMD_OFF, cases[i].tur_p8s, dst, &u, &wp[0]);
            eq &= verify(&cases[i], SW_PF_PAL8, standin, &smap, SW_SIMD_AUTO, cases[i].tur_p8s, dst, &u, &wp[1]);
            n[0] = n[1] = 0;
            for (k = 0; k < 4; k++) {
                unsigned m = order8[k];
                run_one(&cases[i], SW_PF_PAL8, standin, &smap, (sw_u8)(m ? SW_SIMD_AUTO : SW_SIMD_OFF),
                        dst, &t[m][n[m]], &wp[m], 0);
                n[m]++;
            }
            t[0][0] = t[0][0] < t[0][1] ? t[0][0] : t[0][1];
            t[1][0] = t[1][0] < t[1][1] ? t[1][0] : t[1][1];
            so += t[0][0];
            sa += t[1][0];
            oprintf("  %-10s %lu,%lu ratio=%lu ws=%lu,%lu eq=%d\n", cases[i].name, t[0][0], t[1][0],
                    permil(t[0][0], t[1][0]), (unsigned long)wp[0], (unsigned long)wp[1], eq);
        }
        oprintf("  sum %lu,%lu ratio=%lu\n", so, sa, permil(so, sa));
        sw_pal8_map_free(&smap, 0);
    }

    /* PAL8, the dynamic palette's persistent lazy map: a fresh map per mode */
    {
        unsigned k;
        oprintf("\n[pal8_lazy] cold_us off,auto  warm_us off,auto  persist_ch  eq\n");
        for (k = 0; k < 4; k++) {
            const d4_case *c = &cases[rep_idx[k]];
            unsigned long cold[2], warm[2];
            sw_u32 wp = 0, pch = 0;
            unsigned j;
            int eq = 1;
            for (j = 0; j < 2; j++) {
                unsigned m = (j + k) & 1U; /* the first mode alternates */
                sw_testalloc pta;
                sw_allocator pbase, palloc;
                sw_mem pmem;
                sw_pal8_map lmap;
                sw_u8 mode = (sw_u8)(m ? SW_SIMD_AUTO : SW_SIMD_OFF);
                sw_testalloc_init(&pta, &pbase);
                sw_mem_init(&pmem, &pbase, 0, 8, 8);
                sw_mem_allocator(&pmem, &palloc);
                sw_pal8_map_init(&lmap);
                if (!sw_pal8_map_prepare(&lmap, &palloc, dynpal, 256, SW_PAL8_MAP_LAZY))
                    failures++;
                eq &= verify(c, SW_PF_PAL8, dynpal, &lmap, mode, c->tur_p8d, dst, &cold[m], &wp);
                eq &= verify(c, SW_PF_PAL8, dynpal, &lmap, mode, c->tur_p8d, dst, &warm[m], &wp);
                pch = pmem.live;
                sw_pal8_map_free(&lmap, &palloc);
                if (pmem.live != 0 || pta.live != 0 || pta.errors != 0)
                    failures++;
            }
            oprintf("  %-10s %lu,%lu %lu,%lu persist_ch=%lu eq=%d\n", c->name, cold[0], cold[1],
                    warm[0], warm[1], (unsigned long)pch, eq);
        }
    }

    wall1 = timer_now();
    oprintf("\nresult: backend=turbo-mmx simd_used=%u wall_us=%lu mismatches=%d failures=%d\n",
            want_simd, timer_us(wall0, wall1), mismatches, failures);
    f = fopen(out_path, "wb");
    if (f) { fwrite(outbuf, 1, outlen, f); fclose(f); }
    fwrite(outbuf, 1, outlen, stdout);
    free(dst);
    for (i = 0; i < n_cases; i++) free(cases[i].jpg);
    return (mismatches || failures) ? 1 : 0;
}
