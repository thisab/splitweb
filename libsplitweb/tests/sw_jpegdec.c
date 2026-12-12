/* sw_jpegdec: decodes one JPEG or zlib stream with sw_image_decode and
 * reports the workspace it used (C2d, host tool; tests only).
 *
 *   sw_jpegdec [-f rgb888|rgb555|rgb565|pal8] [-n reps] [-o out] [-p pal] in.jpg
 *   sw_jpegdec -z width height [-f ...] [-n reps] in.zlib
 *
 * A JPEG's size comes from its frame header. With -o, an RGB888 decode is
 * written as R, G, B bytes per pixel (before 4.7, as PROTOCOL.md 4.6.4
 * judges it); any other format is written as its rows without padding
 * (RGB555/565 little-endian, PAL8 one index per pixel). -p reads the PAL8
 * palette from a file of 768 bytes (R, G, B per entry) instead of the built-in
 * test palette. One line goes to stdout:
 *   status reason width height format req_peak charged_peak allocs us
 * req_peak: the most bytes asked for at once (granule 1, no overhead);
 * charged_peak: the same decode under the Win32 client's charge rule
 * (granule 8, overhead 8); allocs: allocation calls of one decode; us: mean
 * host time per decode, for reference only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "splitweb.h"
#include "testalloc.h"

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

/* The frame size of a JPEG: the first SOFn. */
static int jpeg_size(const sw_u8 *p, sw_u32 n, unsigned *w, unsigned *h)
{
    sw_u32 i = 2;
    while (i + 9 < n && p[i] == 0xFF) {
        unsigned m = p[i + 1], len = (unsigned)p[i + 2] << 8 | p[i + 3];
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            *h = (unsigned)p[i + 5] << 8 | p[i + 6];
            *w = (unsigned)p[i + 7] << 8 | p[i + 8];
            return 1;
        }
        i += 2 + len;
    }
    return 0;
}

/* 6 x 6 x 6 cube and 40 greys. */
static void palette(sw_u8 *pal)
{
    unsigned i, k = 0;
    for (i = 0; i < 216; i++, k += 3) {
        pal[k] = (sw_u8)(i / 36 * 51);
        pal[k + 1] = (sw_u8)(i / 6 % 6 * 51);
        pal[k + 2] = (sw_u8)(i % 6 * 51);
    }
    for (i = 0; i < 40; i++, k += 3)
        pal[k] = pal[k + 1] = pal[k + 2] = (sw_u8)(i * 255 / 39);
}

static unsigned jopts;         /* -j: sw_decode_req.jpeg_opts (D5) */

static int decode(const sw_image_info *in, src *s, out *o, const sw_u8 *pal, sw_u32 granule,
                  sw_u32 overhead, sw_mem *w, sw_testalloc *ta, sw_decode_result *res)
{
    sw_allocator base;
    sw_decode_req q;
    sw_testalloc_init(ta, &base);
    sw_mem_init(w, &base, 0, granule, overhead);
    memset(&q, 0, sizeof(q));
    q.info = in;
    q.read = rd;
    q.read_user = s;
    q.row = row;
    q.row_user = o;
    q.ws = w;
    q.palette = pal;
    q.palette_n = 256;
    q.jpeg_opts = (sw_u8)jopts;
    return sw_image_decode(&q, res);
}

int main(int argc, char **argv)
{
    static sw_u8 pal[256 * 3];
    const char *fmtname = "rgb888", *outname = 0, *inname = 0, *palname = 0;
    unsigned w = 0, h = 0, fmt = SW_PF_RGB888, reps = 1, i;
    int zlib = 0, st;
    long len;
    FILE *f;
    sw_u8 *data;
    sw_image_info in;
    sw_wide ds;
    src s;
    out o;
    sw_mem m1, m2;
    sw_testalloc t1, t2;
    sw_decode_result res;
    clock_t c0;
    double us;
    for (i = 1; i < (unsigned)argc; i++) {
        if (strcmp(argv[i], "-f") == 0 && i + 1 < (unsigned)argc)
            fmtname = argv[++i];
        else if (strcmp(argv[i], "-n") == 0 && i + 1 < (unsigned)argc)
            reps = (unsigned)atoi(argv[++i]);
        else if (strcmp(argv[i], "-j") == 0 && i + 1 < (unsigned)argc)
            jopts = (unsigned)atoi(argv[++i]);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < (unsigned)argc)
            outname = argv[++i];
        else if (strcmp(argv[i], "-p") == 0 && i + 1 < (unsigned)argc)
            palname = argv[++i];
        else if (strcmp(argv[i], "-z") == 0 && i + 2 < (unsigned)argc) {
            zlib = 1;
            w = (unsigned)atoi(argv[++i]);
            h = (unsigned)atoi(argv[++i]);
        } else
            inname = argv[i];
    }
    if (strcmp(fmtname, "rgb555") == 0)
        fmt = SW_PF_RGB555;
    else if (strcmp(fmtname, "rgb565") == 0)
        fmt = SW_PF_RGB565;
    else if (strcmp(fmtname, "pal8") == 0)
        fmt = SW_PF_PAL8;
    else if (strcmp(fmtname, "rgb888") != 0)
        inname = 0;
    if (!inname || reps == 0) {
        fprintf(stderr, "usage: sw_jpegdec [-z w h] [-f rgb888|rgb555|rgb565|pal8] [-n reps] "
                        "[-j jpeg_opts] [-o out] [-p pal] file\n");
        return 2;
    }
    f = fopen(inname, "rb");
    if (!f || fseek(f, 0, SEEK_END) || (len = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET))
        return 2;
    data = (sw_u8 *)malloc((size_t)len);
    if (!data || fread(data, 1, (size_t)len, f) != (size_t)len)
        return 2;
    fclose(f);
    if (!zlib && !jpeg_size(data, (sw_u32)len, &w, &h))
        return 2;
    if (w == 0 || h == 0 || w > 65535U || h > 65535U)
        return 2;
    palette(pal);
    if (palname) {
        f = fopen(palname, "rb");
        if (!f || fread(pal, 1, sizeof(pal), f) != sizeof(pal))
            return 2;
        fclose(f);
    }
    memset(&in, 0, sizeof(in));
    in.image_id = 1;
    in.width = (sw_u16)w;
    in.height = (sw_u16)h;
    in.format = (sw_u8)fmt;
    in.codec = zlib ? SW_CODEC_DEFLATE : SW_CODEC_JPEG;
    in.stride = sw_image_data_size((sw_u16)w, 1, (sw_u8)fmt).lo;
    ds = sw_image_data_size((sw_u16)w, (sw_u16)h, (sw_u8)fmt);
    in.decoded_size = ds.lo;
    in.encoded_size = (sw_u32)len;
    o.stride = in.stride;
    o.buf = (sw_u8 *)malloc((size_t)in.decoded_size);
    if (ds.hi || !o.buf)
        return 2;
    s.p = data;
    s.n = (sw_u32)len;
    st = decode(&in, &s, &o, pal, 8, 8, &m2, &t2, &res);
    c0 = clock();
    for (i = 0; i < reps; i++)
        st = decode(&in, &s, &o, pal, 1, 0, &m1, &t1, &res);
    us = (double)(clock() - c0) * 1e6 / CLOCKS_PER_SEC / reps;
    printf("%d %d %u %u %s %lu %lu %lu %.0f\n", st, res.reason, w, h, fmtname,
           (unsigned long)m1.peak, (unsigned long)m2.peak, t2.attempts, us);
    if (st == SW_DEC_OK && outname && fmt == SW_PF_RGB888) {
        sw_u32 x, y;
        f = fopen(outname, "wb");
        if (!f)
            return 2;
        for (y = 0; y < h; y++) {
            const sw_u8 *r = o.buf + y * o.stride;
            for (x = 0; x < w; x++) {
                putc(r[3 * x + 2], f);
                putc(r[3 * x + 1], f);
                putc(r[3 * x], f);
            }
        }
        if (fclose(f))
            return 2;
    } else if (st == SW_DEC_OK && outname) {
        sw_u32 y, n = fmt == SW_PF_PAL8 ? w : 2 * w;
        f = fopen(outname, "wb");
        if (!f)
            return 2;
        for (y = 0; y < h; y++)
            if (fwrite(o.buf + y * o.stride, 1, n, f) != n)
                return 2;
        if (fclose(f))
            return 2;
    }
    free(o.buf);
    free(data);
    return st == SW_DEC_OK ? 0 : 1;
}
