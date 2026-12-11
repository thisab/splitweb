/* Controlled PAL8 mapping benchmark (D2): evaluates baseline per-decode
 * workspace table vs build-time static stand-in LUT vs persistent lazy vs
 * complete per-session table, verifies exact CRC-32 equivalence, and runs
 * a focused diagnostic for the D1 1.35 s vs 2.27 s JPEG timing difference.
 *
 * Buffered output: writes the summary once at exit (P233 storage policy). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "splitweb.h"
#include "sw_codec.h"
#include "testalloc.h"

#ifdef _WIN32
#include <windows.h>
static LARGE_INTEGER qpc_freq;
static int qpc_ok;
static void timer_init(void) { qpc_ok = QueryPerformanceFrequency(&qpc_freq) && qpc_freq.QuadPart > 0; }
static unsigned long timer_us(LARGE_INTEGER t0, LARGE_INTEGER t1)
{
    if (!qpc_ok)
        return (unsigned long)(t1.LowPart - t0.LowPart) * 1000UL;
    return (unsigned long)(((t1.QuadPart - t0.QuadPart) * 1000000LL) / qpc_freq.QuadPart);
}
static LARGE_INTEGER timer_now(void)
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

static char outbuf[32768];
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

/* Standard IEEE 802.3 CRC-32 */
static sw_u32 crc_tab[256];
static void crc_init(void)
{
    sw_u32 i, j, c;
    for (i = 0; i < 256; i++) {
        c = i;
        for (j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        crc_tab[i] = c;
    }
}

typedef struct d2_case {
    char name[24];
    sw_u16 w, h;
    sw_u32 len;
    sw_u8 *jpg;
} d2_case;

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

static int run_decode(const d2_case *c, const sw_u8 *pal, sw_pal8_map *map,
                      sw_u8 *dst, unsigned long *out_us, sw_u32 *out_crc, sw_u32 *out_ws_peak)
{
    sw_testalloc ta;
    sw_allocator base;
    sw_mem w;
    sw_image_info in;
    sw_decode_req q;
    sw_decode_result r;
    mem_rd rd;
    pix_rows pr;
#ifdef _WIN32
    LARGE_INTEGER t0, t1;
#else
    ts_t t0, t1;
#endif
    sw_testalloc_init(&ta, &base);
    sw_mem_init(&w, &base, 393216UL, 8, 8);
    memset(&in, 0, sizeof(in));
    in.width = c->w;
    in.height = c->h;
    in.format = SW_PF_PAL8;
    in.codec = SW_CODEC_JPEG;
    in.stride = sw_image_data_size(c->w, 1, SW_PF_PAL8).lo;
    in.decoded_size = sw_image_data_size(c->w, c->h, SW_PF_PAL8).lo;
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
    q.ws = &w;
    q.palette = pal;
    q.palette_n = 256;
    q.pal8_map = map;

    t0 = timer_now();
    sw_image_decode(&q, &r);
    t1 = timer_now();

    *out_us = timer_us(t0, t1);
    *out_ws_peak = w.peak;
    if (r.status != SW_DEC_OK || w.live != 0 || ta.live != 0 || ta.errors != 0)
        return 0;
    {
        sw_u32 y, crc = 0xFFFFFFFFUL;
        for (y = 0; y < c->h; y++) {
            const sw_u8 *row = dst + y * in.stride;
            sw_u32 x;
            for (x = 0; x < c->w; x++)
                crc = crc_tab[(crc ^ row[x]) & 0xFF] ^ (crc >> 8);
        }
        *out_crc = crc ^ 0xFFFFFFFFUL;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *in_path = "PAL8D2.DAT";
    const char *out_path = "PAL8D2.TXT";
    FILE *f;
    sw_u8 hdr[8], halftone[768], tmp[32];
    sw_u32 n_cases, i;
    d2_case cases[8];
    sw_u8 *dst;
    /* 6-decode session sequence: 4 distinct images + 2 warm repeats */
    static const unsigned seq[6] = { 0, 1, 2, 3, 0, 1 };
    sw_u32 ref_standin[6], ref_halftone[6];
    int mismatches = 0, failures = 0;

    if (argc >= 2) in_path = argv[1];
    if (argc >= 3) out_path = argv[2];
    timer_init();
    crc_init();

    oprintf("# Splitweb D2 PAL8 mapping benchmark\n");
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

    f = fopen(in_path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", in_path);
        return 1;
    }
    if (fread(hdr, 1, 8, f) != 8 || memcmp(hdr, "SWP8D2\0\1", 8) != 0
        || fread(halftone, 1, 768, f) != 768 || fread(tmp, 1, 4, f) != 4) {
        fclose(f);
        return 1;
    }
    n_cases = get_u32(tmp);
    if (n_cases < 4 || n_cases > 8) {
        fclose(f);
        return 1;
    }
    for (i = 0; i < n_cases; i++) {
        if (fread(tmp, 1, 32, f) != 32) { fclose(f); return 1; }
        memcpy(cases[i].name, tmp, 24);
        cases[i].name[23] = 0;
        cases[i].w = get_u16(tmp + 24);
        cases[i].h = get_u16(tmp + 26);
        cases[i].len = get_u32(tmp + 28);
        cases[i].jpg = (sw_u8 *)malloc(cases[i].len);
        if (!cases[i].jpg || fread(cases[i].jpg, 1, cases[i].len, f) != cases[i].len) {
            fclose(f);
            return 1;
        }
    }
    fclose(f);

    dst = (sw_u8 *)malloc(600UL * 450UL + 4096UL);
    if (!dst)
        return 1;

    /* Sanity check: halftone != standin */
    oprintf("palette_check: standin=%d halftone=%d\n",
            sw_pal8_is_standin(sw_pal8_standin_rgb, 256),
            sw_pal8_is_standin(halftone, 256));

    /* Run 5 session configurations */
    {
        struct cfg {
            const char *label;
            const sw_u8 *pal;
            int use_map;
            int mode;
            int is_standin;
        } cfgs[5];
        int ci;
        cfgs[0].label = "baseline_halftone"; cfgs[0].pal = halftone;            cfgs[0].use_map = 0; cfgs[0].mode = 0;                          cfgs[0].is_standin = 0;
        cfgs[1].label = "static_standin";    cfgs[1].pal = sw_pal8_standin_rgb; cfgs[1].use_map = 1; cfgs[1].mode = SW_PAL8_MAP_AUTO;           cfgs[1].is_standin = 1;
        cfgs[2].label = "lazy_standin";      cfgs[2].pal = sw_pal8_standin_rgb; cfgs[2].use_map = 1; cfgs[2].mode = SW_PAL8_MAP_LAZY;           cfgs[2].is_standin = 1;
        cfgs[3].label = "lazy_halftone";     cfgs[3].pal = halftone;            cfgs[3].use_map = 1; cfgs[3].mode = SW_PAL8_MAP_LAZY;           cfgs[3].is_standin = 0;
        cfgs[4].label = "complete_halftone"; cfgs[4].pal = halftone;            cfgs[4].use_map = 1; cfgs[4].mode = SW_PAL8_MAP_COMPLETE_FORCE; cfgs[4].is_standin = 0;

        for (ci = 0; ci < 5; ci++) {
            sw_testalloc pta;
            sw_allocator pbase, palloc;
            sw_mem pmem;
            sw_pal8_map pmap;
            unsigned long init_us = 0, total_us = 0;
            sw_u32 ws_peak = 0;
            unsigned s;

            sw_testalloc_init(&pta, &pbase);
            sw_mem_init(&pmem, &pbase, 0, 8, 8);
            sw_mem_allocator(&pmem, &palloc);
            sw_pal8_map_init(&pmap);

            if (cfgs[ci].use_map) {
#ifdef _WIN32
                LARGE_INTEGER t0 = timer_now(), t1;
#else
                ts_t t0 = timer_now(), t1;
#endif
                int ok = sw_pal8_map_prepare(&pmap, &palloc, cfgs[ci].pal, 256, cfgs[ci].mode);
                t1 = timer_now();
                init_us = timer_us(t0, t1);
                if (!ok) {
                    oprintf("FAIL prepare %s\n", cfgs[ci].label);
                    failures++;
                    continue;
                }
            }
            total_us = init_us;
            oprintf("\n[%s] kind=%u init_us=%lu persist_req=%lu persist_charged=%lu\n",
                    cfgs[ci].label, (unsigned)pmap.kind, init_us,
                    (unsigned long)pmap.owned_bytes, (unsigned long)pmem.live);
            for (s = 0; s < 6; s++) {
                unsigned long us = 0;
                sw_u32 crc = 0, wp = 0;
                if (!run_decode(&cases[seq[s]], cfgs[ci].pal,
                                cfgs[ci].use_map ? &pmap : 0, dst, &us, &crc, &wp)) {
                    oprintf("  FAIL step %u (%s)\n", s, cases[seq[s]].name);
                    failures++;
                    continue;
                }
                total_us += us;
                if (wp > ws_peak) ws_peak = wp;
                if (ci == 0) ref_halftone[s] = crc;
                else if (ci == 1) ref_standin[s] = crc;
                else if (cfgs[ci].is_standin && crc != ref_standin[s]) mismatches++;
                else if (!cfgs[ci].is_standin && crc != ref_halftone[s]) mismatches++;
                oprintf("  step=%u case=%s us=%lu ws_peak=%lu crc=%08lx\n",
                        s, cases[seq[s]].name, us, (unsigned long)wp, (unsigned long)crc);
            }
            oprintf("  summary: total_us=%lu ws_peak=%lu persist_charged=%lu\n",
                    total_us, (unsigned long)ws_peak, (unsigned long)pmem.live);
            sw_pal8_map_free(&pmap, &palloc);
            if (pmem.live != 0 || pta.live != 0 || pta.errors != 0) {
                oprintf("  FAIL leak after free\n");
                failures++;
            }
        }
    }

    /* Diagnostic for D1 1.35 s vs 2.27 s on d1_seed5_600x450:
       fresh heap vs +600 KiB resident heap blocks (mimicking D1 session 1) */
    {
        sw_pal8_map smap;
        sw_u8 *dummy[4];
        int pass, rep;
        sw_pal8_map_init(&smap);
        sw_pal8_map_prepare(&smap, 0, sw_pal8_standin_rgb, 256, SW_PAL8_MAP_AUTO);
        oprintf("\n[diag_seed5_heap]\n");
        for (pass = 0; pass < 2; pass++) {
            if (pass == 1) {
                for (rep = 0; rep < 4; rep++) {
                    dummy[rep] = (sw_u8 *)malloc(163840UL);
                    if (dummy[rep]) memset(dummy[rep], rep + 1, 163840UL);
                }
            }
            for (rep = 0; rep < 3; rep++) {
                unsigned long u_base = 0, u_stat = 0;
                sw_u32 c1 = 0, c2 = 0, w1 = 0, w2 = 0;
                run_decode(&cases[1], halftone, 0, dst, &u_base, &c1, &w1);
                run_decode(&cases[1], sw_pal8_standin_rgb, &smap, dst, &u_stat, &c2, &w2);
                oprintf("  heap=%s rep=%d baseline_us=%lu static_us=%lu crc_h=%08lx crc_s=%08lx\n",
                        pass ? "plus640k" : "fresh", rep, u_base, u_stat,
                        (unsigned long)c1, (unsigned long)c2);
            }
            if (pass == 1) {
                for (rep = 0; rep < 4; rep++) free(dummy[rep]);
            }
        }
    }

    oprintf("\nresult: mismatches=%d failures=%d\n", mismatches, failures);

    f = fopen(out_path, "wb");
    if (f) {
        fwrite(outbuf, 1, outlen, f);
        fclose(f);
    }
    fwrite(outbuf, 1, outlen, stdout);

    free(dst);
    for (i = 0; i < n_cases; i++) free(cases[i].jpg);
    return (mismatches || failures) ? 1 : 0;
}
