/* sw_bench: controlled decoder benchmark (test tool; checkpoint D preparation).
 *
 *   sw_bench [-n reps] [-f rgb555|pal8] [-o out.txt] BENCH.DAT
 *
 * BENCH.DAT (gen_bench.py) holds a palette and a list of cases: an encoded
 * image (DEFLATE or JPEG) with its expected decoded hash; a RAW case, which
 * copies the decoded rows of the case before it; or a case that decodes the
 * same encoded stream as the case before it (the identical JPEG input, decoded
 * to another pixel format). Everything is read into
 * memory first; each case is decoded once with the Win32 client's charge rule
 * (granule 8, overhead 8) through a counting allocator, its decoded rows are
 * hashed (SHA-256 of the unpadded rows) and compared with the host reference,
 * and it is then timed over `reps` further decodes. Only decoding is timed:
 * no file access, network, GDI or repaint. The results are kept in memory
 * and written once at the end, one line per case.
 *
 * Timer: QueryPerformanceCounter on Win32 (present on Windows 95; the counter
 * of a Pentium-class Windows 98 machine typically runs at 1.193182 MHz), with
 * GetTickCount as the fallback; clock() elsewhere (host validation only).
 *
 * Exit status: 0 if every case decoded, matched its hash and left nothing
 * live; 1 otherwise; 2 for usage, input or memory errors. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "splitweb.h"
#include "testalloc.h"
#include "sha256.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#define MAXREPS 20
#define NAMELEN 24
#define OUTMAX 98304U

static char outbuf[OUTMAX];
static unsigned outlen;

static void put(const char *s)
{
    unsigned n = (unsigned)strlen(s);
    if (outlen + n < OUTMAX) {
        memcpy(outbuf + outlen, s, n);
        outlen += n;
    }
}

/* ---------------------------------------------------------------- timer */

#ifdef _WIN32
static double tfreq;
static int use_qpc;

static const char *timer_init(void)
{
    LARGE_INTEGER f;
    if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
        tfreq = (double)f.QuadPart;
        use_qpc = 1;
        return "QueryPerformanceCounter";
    }
    tfreq = 1000.0;
    return "GetTickCount";
}

static double now_us(void)
{
    LARGE_INTEGER c;
    if (use_qpc && QueryPerformanceCounter(&c))
        return (double)c.QuadPart * 1e6 / tfreq;
    return (double)GetTickCount() * 1000.0;
}
#else
static double tfreq;

static const char *timer_init(void)
{
    tfreq = (double)CLOCKS_PER_SEC;
    return "clock";
}

static double now_us(void)
{
    return (double)clock() * 1e6 / tfreq;
}
#endif

/* ---------------------------------------------------------------- input */

static sw_u32 rd32(const sw_u8 *p)
{
    return (sw_u32)p[0] | (sw_u32)p[1] << 8 | (sw_u32)p[2] << 16 | (sw_u32)p[3] << 24;
}

static unsigned rd16(const sw_u8 *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

/* Case header: name[24], codec, format, width(2), height(2), kind(1), pad(1),
 * enc_size(4), sha256(32): 68 bytes, then enc_size bytes. kind: 0 its own
 * stream; 1 RAW (copy of the previous case's decoded rows; enc_size 0);
 * 2 the previous case's stream (enc_size 0). */
#define HDR 68

typedef struct bcase {
    char name[NAMELEN + 1];
    unsigned codec, fmt, w, h, raw;
    sw_u32 enc_size;
    const sw_u8 *sha, *data;
} bcase;

typedef struct src {
    const sw_u8 *p;
    sw_u32 n;
} src;

static const sw_u8 *rd(void *user, sw_u32 off, sw_u32 *n)
{
    src *s = (src *)user;
    if (off >= s->n) {
        *n = 0;
        return 0;
    }
    *n = s->n - off;
    return s->p + off;
}

typedef struct out {
    sw_u8 *buf;
    sw_u32 stride;
} out;

static sw_u8 *row(void *user, sw_u16 y)
{
    out *o = (out *)user;
    return o->buf + (sw_u32)y * o->stride;
}

static int decode(const sw_image_info *in, src *s, out *o, const sw_u8 *pal, sw_mem *w,
                  sw_testalloc *ta, sw_decode_result *res)
{
    sw_allocator base;
    sw_decode_req q;
    sw_testalloc_init(ta, &base);
    sw_mem_init(w, &base, 0, 8, 8);
    memset(&q, 0, sizeof(q));
    q.info = in;
    q.read = rd;
    q.read_user = s;
    q.row = row;
    q.row_user = o;
    q.ws = w;
    q.palette = pal;
    q.palette_n = 256;
    return sw_image_decode(&q, res);
}

/* RAW: the rows of the source copied into the image buffer, row by row. */
static void copy_rows(const sw_u8 *from, sw_u8 *to, sw_u32 stride, unsigned h)
{
    unsigned y;
    for (y = 0; y < h; y++)
        memcpy(to + (sw_u32)y * stride, from + (sw_u32)y * stride, (size_t)stride);
}

static void hash_rows(const sw_u8 *buf, sw_u32 stride, sw_u32 rowbytes, unsigned h,
                      sw_u8 digest[32])
{
    sha256_ctx c;
    unsigned y;
    sha256_init(&c);
    for (y = 0; y < h; y++)
        sha256_update(&c, buf + (sw_u32)y * stride, rowbytes);
    sha256_final(&c, digest);
}

static void sort(double *a, unsigned n)
{
    unsigned i, j;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && a[j - 1] > a[j]; j--) {
            double t = a[j];
            a[j] = a[j - 1];
            a[j - 1] = t;
        }
}

static const char *fmtname(unsigned f)
{
    return f == SW_PF_RGB555 ? "rgb555" : f == SW_PF_PAL8 ? "pal8" : "?";
}

static const char *codecname(unsigned c, unsigned raw)
{
    return raw ? "raw" : c == SW_CODEC_DEFLATE ? "deflate" : c == SW_CODEC_JPEG ? "jpeg" : "?";
}

int main(int argc, char **argv)
{
    const char *inname = 0, *outname = "BENCH.TXT", *only = 0, *tname;
    unsigned reps = 5, i, k, ncases, fails = 0, done = 0;
    long len;
    FILE *f = 0;
    sw_u8 *data = 0, *prev = 0, *cur = 0;
    sw_u32 prev_stride = 0, off;
    unsigned prev_w = 0, prev_h = 0, prev_fmt = 0;
    bcase *cs = 0;
    char line[400];
    double t_start, t_all;

    for (i = 1; i < (unsigned)argc; i++) {
        if (strcmp(argv[i], "-n") == 0 && i + 1 < (unsigned)argc)
            reps = (unsigned)atoi(argv[++i]);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < (unsigned)argc)
            outname = argv[++i];
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < (unsigned)argc)
            only = argv[++i];
        else
            inname = argv[i];
    }
    if (!inname || reps == 0 || reps > MAXREPS) {
        fprintf(stderr, "usage: sw_bench [-n reps (1-%d)] [-f rgb555|pal8] [-o out] BENCH.DAT\n",
                MAXREPS);
        return 2;
    }
    tname = timer_init();
    f = fopen(inname, "rb");
    if (!f || fseek(f, 0, SEEK_END) || (len = ftell(f)) < 12 + 768 || fseek(f, 0, SEEK_SET))
        goto bad;
    data = (sw_u8 *)malloc((size_t)len);
    if (!data || fread(data, 1, (size_t)len, f) != (size_t)len)
        goto bad;
    fclose(f);
    f = 0;
    if (memcmp(data, "SWBENCH1", 8) != 0)
        goto bad;
    ncases = (unsigned)rd32(data + 8);
    if (ncases == 0 || ncases > (unsigned long)(len - 12 - 768) / HDR)
        goto bad;
    cs = (bcase *)malloc(ncases * sizeof(bcase));
    if (!cs)
        goto bad;
    off = 12 + 768;
    for (i = 0; i < ncases; i++) {
        const sw_u8 *p = data + off;
        if (off + HDR > (sw_u32)len)
            goto bad;
        memcpy(cs[i].name, p, NAMELEN);
        cs[i].name[NAMELEN] = 0;
        for (k = 0; k < NAMELEN; k++)
            if (cs[i].name[k] == ' ')
                cs[i].name[k] = 0;
        cs[i].codec = p[24];
        cs[i].fmt = p[25];
        cs[i].w = rd16(p + 26);
        cs[i].h = rd16(p + 28);
        cs[i].raw = p[30] == 1;
        cs[i].enc_size = rd32(p + 32);
        cs[i].sha = p + 36;
        cs[i].data = p + HDR;
        off += HDR + cs[i].enc_size;
        if (p[30] == 2) {
            if (i == 0 || cs[i].enc_size != 0 || cs[i - 1].raw)
                goto bad;
            cs[i].data = cs[i - 1].data;
            cs[i].enc_size = cs[i - 1].enc_size;
        } else if (p[30] > 2) {
            goto bad;
        }
        if (off > (sw_u32)len || cs[i].w == 0 || cs[i].h == 0)
            goto bad;
    }

#ifdef _WIN32
    {
        MEMORYSTATUS ms;
        DWORD v = GetVersion();
        ms.dwLength = sizeof(ms);
        GlobalMemoryStatus(&ms);
        sprintf(line, "# sw_bench 1; windows %lu.%lu build %lu; physical %lu KiB; available %lu KiB\n",
                (unsigned long)(v & 0xFF), (unsigned long)((v >> 8) & 0xFF),
                (unsigned long)((v >> 16) & 0x7FFF), (unsigned long)(ms.dwTotalPhys / 1024),
                (unsigned long)(ms.dwAvailPhys / 1024));
        put(line);
    }
#else
    put("# sw_bench 1; host\n");
#endif
    sprintf(line, "# timer %s, %.0f Hz; reps %u; cases %u; input %ld bytes; filter %s\n", tname,
            tfreq, reps, ncases, len, only ? only : "none");
    put(line);
    put("# name fmt codec w h enc_bytes dec_bytes status reason hash W_charged allocs frees "
        "live_after alloc_errors us_min us_med us_max us_per_px_med\n");
    t_start = now_us();

    for (i = 0; i < ncases; i++) {
        bcase *c = &cs[i];
        sw_image_info in;
        sw_wide ds;
        sw_u32 rowbytes;
        src s;
        out o;
        sw_mem m;
        sw_testalloc t;
        sw_decode_result res;
        double tt[MAXREPS];
        sw_u8 dig[32];
        int st = SW_DEC_OK, ok;
        unsigned r;

        memset(&in, 0, sizeof(in));
        in.image_id = 1;
        in.width = (sw_u16)c->w;
        in.height = (sw_u16)c->h;
        in.format = (sw_u8)c->fmt;
        in.codec = (sw_u8)(c->raw ? SW_CODEC_RAW : c->codec);
        in.stride = sw_image_data_size((sw_u16)c->w, 1, (sw_u8)c->fmt).lo;
        ds = sw_image_data_size((sw_u16)c->w, (sw_u16)c->h, (sw_u8)c->fmt);
        in.decoded_size = ds.lo;
        in.encoded_size = c->raw ? ds.lo : c->enc_size;
        rowbytes = c->fmt == SW_PF_PAL8 ? c->w : 2 * c->w;
        o.stride = in.stride;
        o.buf = cur = ds.hi ? 0 : (sw_u8 *)malloc((size_t)in.decoded_size);
        if (!o.buf)
            goto bad;
        s.p = c->data;
        s.n = c->enc_size;
        memset(&t, 0, sizeof(t));
        memset(&m, 0, sizeof(m));
        memset(&res, 0, sizeof(res));

        if (c->raw) {
            /* the source is the decoded buffer of the case before (same image and format) */
            if (!prev || prev_w != c->w || prev_h != c->h || prev_fmt != c->fmt ||
                prev_stride != in.stride)
                goto bad;
            copy_rows(prev, o.buf, in.stride, c->h);
        } else {
            st = decode(&in, &s, &o, data + 12, &m, &t, &res);
        }
        hash_rows(o.buf, in.stride, rowbytes, c->h, dig);
        ok = st == SW_DEC_OK && memcmp(dig, c->sha, 32) == 0;

        if ((!only || strcmp(only, fmtname(c->fmt)) == 0) && st == SW_DEC_OK) {
            for (r = 0; r < reps; r++) {
                double t0;
                if (c->raw) {
                    t0 = now_us();
                    copy_rows(prev, o.buf, in.stride, c->h);
                    tt[r] = now_us() - t0;
                } else {
                    sw_mem m2;
                    sw_testalloc t2;
                    sw_decode_result r2;
                    t0 = now_us();
                    decode(&in, &s, &o, data + 12, &m2, &t2, &r2);
                    tt[r] = now_us() - t0;
                    if (t2.live != 0 || t2.errors != 0)
                        ok = 0;
                }
            }
            sort(tt, reps);
            done++;
        } else {
            for (r = 0; r < reps; r++)
                tt[r] = 0;
        }
        if (!c->raw && (t.live != 0 || t.errors != 0))
            ok = 0;
        if (!ok)
            fails++;
        sprintf(line, "%s %s %s %u %u %lu %lu %d %u %s%02x%02x%02x%02x %lu %lu %lu %lu %lu "
                      "%.0f %.0f %.0f %.4f\n",
                c->name, fmtname(c->fmt), codecname(c->codec, c->raw), c->w, c->h,
                (unsigned long)(c->raw ? in.decoded_size : c->enc_size),
                (unsigned long)in.decoded_size, st, (unsigned)res.reason, ok ? "ok:" : "BAD:",
                dig[0], dig[1], dig[2], dig[3], (unsigned long)m.peak,
                (unsigned long)t.count, (unsigned long)t.frees, (unsigned long)t.live,
                (unsigned long)t.errors, tt[0], tt[reps / 2], tt[reps - 1],
                tt[reps / 2] / ((double)c->w * c->h));
        put(line);

        /* keep this buffer as the RAW source of the next case */
        if (prev)
            free(prev);
        prev = o.buf;
        cur = 0;
        prev_w = c->w;
        prev_h = c->h;
        prev_fmt = c->fmt;
        prev_stride = in.stride;
    }
    t_all = now_us() - t_start;
    sprintf(line, "# cases %u timed %u failed %u; elapsed %.0f us\n", ncases, done, fails, t_all);
    put(line);
    if (prev)
        free(prev);
    free(cs);
    free(data);
    f = fopen(outname, "wb");
    if (!f || fwrite(outbuf, 1, outlen, f) != outlen || fclose(f))
        return 2;
    return fails ? 1 : 0;

bad:
    /* input or memory error: release everything, write nothing */
    if (f)
        fclose(f);
    free(cur);
    free(prev);
    free(cs);
    free(data);
    return 2;
}
