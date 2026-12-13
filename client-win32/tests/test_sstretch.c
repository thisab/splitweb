/* Host test of software stretching into strips (src/sstretch.c, D7 E5, D-167).
 *
 * References are independent of the code under test: the sampling from its definition
 * floor((2d + 1) sn / (2 dn)) in double precision (exact here: every operand is below 2^31), the
 * conversions from per-channel formulas, a whole-image reference frame built pixel by pixel, and a
 * plain scalar row builder for the packed 24-bit one. The visible part of an image is drawn through
 * random clips, band heights and phases (scroll), column tiles, strip sizes and repaints of random
 * dirty rectangles, and must equal the reference bit for bit. Negative controls (lost row or column
 * origin, an origin off by one, a mutated reference row builder, a write past the strip) must be
 * detected. The workspace is exercised through a counting allocator with fault injection; blocks are
 * allocated with their exact size plus a canary, so the sanitizer or the canary catches a write past
 * them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sstretch.h"

static long checks, failures;

#define CHECK(c, what) do { checks++; if (!(c)) { failures++; if (failures < 40) \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)

static unsigned long seed = 20261213UL;

static unsigned long rnd(unsigned long m)
{
    seed = seed * 1103515245UL + 12345UL;
    seed &= 0xFFFFFFFFUL;
    return m ? ((seed >> 8) & 0xFFFFFFUL) % m : 0;
}

/* ------------------------------------------------------------ references */

static unsigned long map_ref(unsigned long d, unsigned long sn, unsigned long dn)
{
    double q = ((2.0 * (double)d + 1.0) * (double)sn) / (2.0 * (double)dn);
    unsigned long f = (unsigned long)q;
    /* q is never within 2^-31 of an integer it does not equal; the floor is exact */
    return f;
}

static unsigned rep5(unsigned c)
{
    return (c << 3) | (c >> 2);
}

static void conv_ref(int kind, const unsigned char *srcpix, const unsigned char *pal, unsigned char *out)
{
    if (kind == SS_555_565 || kind == SS_555_888) {
        unsigned p = (unsigned)srcpix[0] | ((unsigned)srcpix[1] << 8);
        unsigned r = (p >> 10) & 31, g = (p >> 5) & 31, b = p & 31;
        if (kind == SS_555_565) {
            unsigned w = (r << 11) | (((g << 1) | (g >> 4)) << 5) | b;
            out[0] = (unsigned char)(w & 255);
            out[1] = (unsigned char)(w >> 8);
        } else {
            out[0] = (unsigned char)rep5(b);
            out[1] = (unsigned char)rep5(g);
            out[2] = (unsigned char)rep5(r);
        }
    } else {
        const unsigned char *e = pal + 3 * srcpix[0];      /* r, g, b */
        if (kind == SS_PAL_565) {
            unsigned w = ((unsigned)(e[0] >> 3) << 11) | ((unsigned)(e[1] >> 2) << 5) | (e[2] >> 3);
            out[0] = (unsigned char)(w & 255);
            out[1] = (unsigned char)(w >> 8);
        } else {
            out[0] = e[2];
            out[1] = e[1];
            out[2] = e[0];
        }
    }
}

/* a test image: bottom-up rows of the source stride; pal: 256 x r, g, b */
typedef struct img {
    int kind;
    unsigned long iw, ih, sstride, sbytes;
    unsigned char *pix;
    unsigned char pal[768];
} img;

static void img_make(img *m, int kind, unsigned long iw, unsigned long ih)
{
    unsigned long i;
    m->kind = kind;
    m->iw = iw;
    m->ih = ih;
    m->sbytes = ss_src_bits(kind) / 8;
    m->sstride = (iw * ss_src_bits(kind) + 31) / 32 * 4;
    m->pix = (unsigned char *)malloc(m->sstride * ih);
    for (i = 0; i < m->sstride * ih; i++)
        m->pix[i] = (unsigned char)rnd(256);
    for (i = 0; i < 768; i++)
        m->pal[i] = (unsigned char)rnd(256);
}

static const unsigned char *src_at(const img *m, unsigned long x, unsigned long y_top)
{
    return m->pix + (m->ih - 1 - y_top) * m->sstride + x * m->sbytes;
}

/* the whole destination, top row first, dw * bpp bytes a row */
static unsigned char *reference(const img *m, unsigned long dw, unsigned long dh)
{
    unsigned long bpp = ss_dst_bytes(m->kind), x, y;
    unsigned char *f = (unsigned char *)malloc(dw * dh * bpp);
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++)
            conv_ref(m->kind, src_at(m, map_ref(x, m->iw, dw), map_ref(y, m->ih, dh)), m->pal, f + (y * dw + x) * bpp);
    return f;
}

/* ------------------------------------------------------------ allocator */

static unsigned long al_calls, al_frees, al_live, al_fail_next;
#define CANARY 8

static void *t_alloc(void *user, sw_u32 n)
{
    unsigned char *p;
    (void)user;
    al_calls++;
    if (al_fail_next) {
        al_fail_next--;
        return 0;
    }
    p = (unsigned char *)malloc((size_t)n + CANARY);
    if (!p)
        return 0;
    memset(p + n, 0xC3, CANARY);
    al_live += n;
    return p;
}

static int canary_ok(const ss_ws *w)
{
    int i;
    for (i = 0; i < CANARY; i++)
        if (w->block[w->bytes + (unsigned long)i] != 0xC3)
            return 0;
    return 1;
}

static void t_free(void *user, void *p, sw_u32 n)
{
    (void)user;
    al_frees++;
    al_live -= n;
    free(p);
}

static void lut_fill(ss_ws *w, const img *m)
{
    unsigned i;
    if (m->kind == SS_PAL_565 || m->kind == SS_PAL_888)
        for (i = 0; i < 256; i++)
            ss_lut_set(w->lut, m->kind, i, m->pal[3 * i], m->pal[3 * i + 1], m->pal[3 * i + 2]);
}

/* ------------------------------------------------------------ drawing driver */

enum { MUT_NONE, MUT_XORIGIN, MUT_YORIGIN, MUT_XPLUS1, MUT_YPLUS1, MUT_N };

typedef struct emit_ctx {
    unsigned char *frame;
    unsigned long dw, bpp;
    const ss_plan *p;
    unsigned long fx0, fy0;    /* where the plan's visible part goes in the frame */
    int misaligned;
    unsigned long rows_out;
} emit_ctx;

static void emit(void *user, const sw_u8 *strip, sw_u32 y, sw_u32 nrows)
{
    emit_ctx *e = (emit_ctx *)user;
    unsigned long r;
    if (((unsigned long)strip) & 3UL)
        e->misaligned = 1;
    for (r = 0; r < nrows; r++)
        memcpy(e->frame + ((e->fy0 + y + r) * e->dw + e->fx0) * e->bpp, strip + (nrows - 1 - r) * e->p->dstride,
               e->p->n * e->bpp);
    e->rows_out += nrows;
}

/* the destination rectangle [x0, x1) x [y0, y1) (offsets inside the image) as the client draws it:
   one plan, one run. mut breaks one property. Returns 0 when not drawable (counted by the caller). */
static int draw_part(unsigned char *frame, const img *m, ss_ws *w, unsigned long dw, unsigned long dh,
                     unsigned long x0, unsigned long y0, unsigned long x1, unsigned long y1, int mut)
{
    ss_plan p;
    emit_ctx e;
    unsigned long mx = x0, my = y0;
    if (mut == MUT_XORIGIN)
        mx = 0;
    else if (mut == MUT_YORIGIN)
        my = 0;
    else if (mut == MUT_XPLUS1)
        mx = x1 < dw ? x0 + 1 : x0 ? x0 - 1 : x0;
    else if (mut == MUT_YPLUS1)
        my = y1 < dh ? y0 + 1 : y0 ? y0 - 1 : y0;
    if (ss_plan_make(&p, m->kind, m->iw, m->ih, dw, dh, mx, my, x1 - x0, y1 - y0, w->strip_bytes, w->cols) != SS_OK)
        return 0;
    e.frame = frame;
    e.dw = dw;
    e.bpp = ss_dst_bytes(m->kind);
    e.p = &p;
    e.fx0 = x0;
    e.fy0 = y0;
    e.misaligned = 0;
    e.rows_out = 0;
    ss_run(&p, w, m->pix, emit, &e);
    CHECK(!e.misaligned, "strip rows 4-byte aligned");
    CHECK(e.rows_out == y1 - y0, "every visible row emitted once");
    CHECK(canary_ok(w), "no write past the workspace");
    return 1;
}

static unsigned long rect_diff(const unsigned char *a, const unsigned char *b, unsigned long dw, unsigned long bpp,
                               unsigned long x0, unsigned long y0, unsigned long x1, unsigned long y1)
{
    unsigned long x, y, n = 0;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++)
            n += memcmp(a + (y * dw + x) * bpp, b + (y * dw + x) * bpp, bpp) != 0;
    return n;
}

static const int kinds[4] = { SS_555_565, SS_PAL_565, SS_555_888, SS_PAL_888 };

/* random geometry: clip, band height and phase, column tiles, strip size, then dirty repaints */
static void geometry_case(int kind, unsigned long iw, unsigned long ih, unsigned long dw, unsigned long dh,
                          unsigned long strip_bytes, unsigned long *caught, unsigned long *applicable)
{
    img m;
    ss_ws w;
    unsigned char *ref, *got;
    unsigned long bpp = ss_dst_bytes(kind), cx0, cx1, cy0, cy1, bh, phase, tw, y, x, k, dif;
    int mut;
    img_make(&m, kind, iw, ih);
    ref = reference(&m, dw, dh);
    got = (unsigned char *)malloc(dw * dh * bpp);
    memset(&w, 0, sizeof(w));
    cx0 = rnd(dw);
    cx1 = cx0 + 1 + rnd(dw - cx0);
    cy0 = rnd(dh);
    cy1 = cy0 + 1 + rnd(dh - cy0);
    if (rnd(4) == 0) {
        cx0 = 0;
        cx1 = dw;
        cy0 = 0;
        cy1 = dh;
    }
    bh = 1 + rnd(rnd(2) ? 64 : dh + 1);       /* band height */
    phase = rnd(bh);                          /* scroll position: band boundaries at (y + phase) % bh == 0 */
    tw = 1 + rnd(cx1 - cx0);                  /* column tile width (narrow bands, D-079) */
    if (tw > SS_MAXCOLS)
        tw = SS_MAXCOLS;
    CHECK(ss_ws_acquire(&w, tw, strip_bytes, t_alloc, 0) == 1, "workspace");
    lut_fill(&w, &m);
    for (mut = 0; mut < MUT_N; mut++) {
        unsigned long drawn = 0;
        memset(got, 0, dw * dh * bpp);
        for (y = cy0; y < cy1; y = k) {
            k = y + (bh - (y + phase) % bh);
            if (k > cy1)
                k = cy1;
            for (x = cx0; x < cx1; x += tw)
                drawn += (unsigned long)draw_part(got, &m, &w, dw, dh, x, y, x + tw < cx1 ? x + tw : cx1, k, mut);
        }
        dif = rect_diff(got, ref, dw, bpp, cx0, cy0, cx1, cy1);
        if (mut == MUT_NONE) {
            char msg[160];
            sprintf(msg, "kind %d %lux%lu -> %lux%lu clip %lu,%lu-%lu,%lu band %lu phase %lu tile %lu strip %lu: %lu px",
                    kind, iw, ih, dw, dh, cx0, cy0, cx1, cy1, bh, phase, tw, strip_bytes, dif);
            CHECK(dif == 0, msg);
            /* repeated rendering of random dirty rectangles, each its own draw, over the same frame */
            for (k = 0; k < 3; k++) {
                unsigned long a0 = cx0 + rnd(cx1 - cx0), b0 = cy0 + rnd(cy1 - cy0);
                unsigned long a1 = a0 + 1 + rnd(cx1 - a0), b1 = b0 + 1 + rnd(cy1 - b0);
                if (a1 - a0 > tw)
                    a1 = a0 + tw;
                draw_part(got, &m, &w, dw, dh, a0, b0, a1, b1, MUT_NONE);
            }
            CHECK(rect_diff(got, ref, dw, bpp, cx0, cy0, cx1, cy1) == 0, "dirty repaints change nothing");
        } else if (drawn) {
            /* applicable only where the mutation changes the origin of at least one part */
            int changes = (mut == MUT_XORIGIN && cx0 > 0) || (mut == MUT_YORIGIN && cy0 > 0) ||
                          mut == MUT_XPLUS1 || mut == MUT_YPLUS1 || bh < cy1 - cy0 || tw < cx1 - cx0;
            if (changes) {
                applicable[mut]++;
                if (dif)
                    caught[mut]++;
            }
        }
    }
    ss_ws_release(&w, t_free, 0);
    free(m.pix);
    free(ref);
    free(got);
}

/* ------------------------------------------------------------ tests */

static void test_map(void)
{
    static const unsigned long E[] = { 1, 2, 3, 4, 5, 7, 8, 255, 256, 1023, 1024, 32766, 32767 };
    unsigned i, j, t;
    unsigned long d, bad = 0, nonmono = 0, out = 0;
    for (i = 0; i < sizeof(E) / sizeof(E[0]); i++)
        for (j = 0; j < sizeof(E) / sizeof(E[0]); j++) {
            unsigned long sn = E[i], dn = E[j], prev = 0;
            for (d = 0; d < dn; d++) {
                unsigned long v = ss_map(d, sn, dn);
                bad += v != map_ref(d, sn, dn);
                out += v >= sn;
                nonmono += d && v < prev;
                prev = v;
            }
        }
    CHECK(bad == 0, "ss_map equals the definition at the extremes, every offset");
    CHECK(out == 0, "ss_map below the source size");
    CHECK(nonmono == 0, "ss_map non-decreasing");
    for (t = 0; t < 200000; t++) {
        unsigned long sn = 1 + rnd(32767), dn = 1 + rnd(32767);
        d = rnd(dn);
        if (ss_map(d, sn, dn) != map_ref(d, sn, dn)) {
            CHECK(0, "ss_map random");
            break;
        }
    }
    /* the largest intermediate: (2 * 32766 + 1) * 32767 */
    CHECK((2.0 * 32766.0 + 1.0) * 32767.0 < 2147483648.0, "intermediate below 2^31");
    CHECK(ss_map(32766, 32767, 32767) == 32766 && ss_map(0, 32767, 1) == 16383 && ss_map(32766, 1, 32767) == 0,
          "corners");
    /* identity, integer enlargement and reduction */
    for (t = 1; t <= 600; t++) {
        unsigned long k = 1 + t % 7;
        for (d = 0; d < t; d++) {
            CHECK(ss_map(d, t, t) == d, "identity");
            CHECK(ss_map(d * k + rnd(k), t, t * k) == d, "integer enlargement replicates");
            CHECK(ss_map(d, t * k, t) == d * k + k / 2, "integer reduction takes the centre");
        }
    }
}

static void test_xmap(void)
{
    unsigned long sn, dn, x0, i, t, bad = 0;
    sw_u16 *m = (sw_u16 *)malloc(2 * SS_MAXCOLS);
    for (sn = 1; sn <= 40; sn++)
        for (dn = 1; dn <= 40; dn++)
            for (x0 = 0; x0 < dn; x0++) {
                ss_xmap(m, x0, dn - x0, sn, dn);
                for (i = 0; i < dn - x0; i++)
                    bad += m[i] != map_ref(x0 + i, sn, dn);
            }
    CHECK(bad == 0, "xmap exhaustive to 40 x 40, every start");
    for (t = 0; t < 3000; t++) {
        unsigned long n;
        sn = t % 5 == 0 ? 32767 - rnd(3) : 1 + rnd(32767);
        dn = t % 7 == 0 ? 32767 - rnd(3) : t % 11 == 0 ? 1 + rnd(4) : 1 + rnd(32767);
        n = 1 + rnd(dn < SS_MAXCOLS ? dn : SS_MAXCOLS);
        x0 = t % 3 == 0 ? dn - n : rnd(dn - n + 1);
        ss_xmap(m, x0, n, sn, dn);
        for (i = 0; i < n; i++)
            if (m[i] != map_ref(x0 + i, sn, dn) || m[i] >= sn) {
                bad++;
                break;
            }
    }
    CHECK(bad == 0, "xmap random, extremes, ends of the span");
    free(m);
}

/* the left-edge model floor(d sn / dn): enlargement differs by at most one source pixel */
static void test_convention(void)
{
    unsigned long t, d, worst_up = 0, worst_down = 0, over = 0;
    for (t = 0; t < 3000; t++) {
        unsigned long sn = 1 + rnd(2000), dn = 1 + rnd(2000);
        for (d = 0; d < dn; d += 1 + rnd(7)) {
            unsigned long a = ss_map(d, sn, dn), b = (d * sn) / dn, df = a > b ? a - b : b - a;
            if (sn <= dn) {
                if (df > worst_up)
                    worst_up = df;
            } else {
                if (df > worst_down)
                    worst_down = df;
                over += df > (sn + dn - 1) / dn / 2 + 1;
            }
        }
    }
    printf("sampling convention against the left-edge model: enlargement max %lu source px, reduction max %lu\n",
           worst_up, worst_down);
    CHECK(worst_up <= 1, "enlargement within one source pixel of the left-edge model");
    CHECK(over == 0, "reduction within half a destination pixel");
}

static void ref_row(int kind, const unsigned char *srow, unsigned char *out, const sw_u16 *xm, unsigned long n,
                    const unsigned char *pal, int mut)
{
    unsigned long i, bpp = ss_dst_bytes(kind), sb = ss_src_bits(kind) / 8;
    for (i = 0; i < n; i++) {
        unsigned char px[3];
        conv_ref(kind, srow + xm[i] * sb, pal, px);
        if (mut == 1 && bpp == 3) {           /* R and B swapped */
            unsigned char c = px[0];
            px[0] = px[2];
            px[2] = c;
        }
        if (mut == 2 && i == n - 1 && n % 4) /* the tail's last pixel not written */
            continue;
        if (mut == 3 && bpp == 3) {           /* widening by shift instead of replication */
            unsigned p = (unsigned)srow[xm[i] * sb] | ((unsigned)srow[xm[i] * sb + 1] << 8);
            if (kind == SS_555_888) {
                px[0] = (unsigned char)((p & 31) << 3);
                px[1] = (unsigned char)(((p >> 5) & 31) << 3);
                px[2] = (unsigned char)(((p >> 10) & 31) << 3);
            }
        }
        memcpy(out + i * bpp, px, bpp);
    }
}

static void test_rows(void)
{
    sw_u32 *rowbuf = (sw_u32 *)malloc(4 * 80 + 16);
    unsigned char *out = (unsigned char *)rowbuf, ref[4 * 80 + 16], src[2 * 64], pal[768];
    sw_u8 *lut = (sw_u8 *)malloc(SS_LUT_BYTES);
    sw_u16 xm[80], *lut16 = (sw_u16 *)malloc(SS_LUT_BYTES);
    unsigned long n, v, i, bad = 0, padbad = 0, caught[4] = { 0, 0, 0, 0 }, tried[4] = { 0, 0, 0, 0 };
    int ki, mut;
    for (i = 0; i < 768; i++)
        pal[i] = (unsigned char)rnd(256);
    /* every 16-bit value (bit 15 clear and set) at every position of rows of 1 to 8 pixels: the packed
       loop and every tail length, against the scalar reference, and nothing written past the row */
    for (ki = 0; ki < 4; ki += 2) {
        int kind = kinds[ki];
        unsigned long rb;
        for (n = 1; n <= 8; n++) {
            rb = n * ss_dst_bytes(kind);
            for (i = 0; i < n; i++)
                xm[i] = (sw_u16)i;
            for (v = 0; v < 65536; v++) {
                for (i = 0; i < n; i++) {
                    unsigned long w = (v + i * 0x2B67UL) & 0xFFFFUL;     /* each position takes every value */
                    src[2 * i] = (unsigned char)(w & 255);
                    src[2 * i + 1] = (unsigned char)(w >> 8);
                }
                memset(out, 0xA5, rb + 8);
                ss_row(src, out, xm, n, kind, 0);
                ref_row(kind, src, ref, xm, n, pal, 0);
                bad += memcmp(out, ref, rb) != 0;
                for (i = rb; i < rb + 8; i++)
                    padbad += out[i] != 0xA5;
            }
        }
    }
    CHECK(bad == 0, "555 rows (packed and tails) equal the scalar reference for every value and position");
    /* every palette index at every position of rows of 1 to 8 pixels, both palette kinds */
    for (ki = 1; ki < 4; ki += 2) {
        int kind = kinds[ki];
        sw_u8 *l = kind == SS_PAL_565 ? (sw_u8 *)lut16 : lut;
        unsigned long rb;
        for (i = 0; i < 256; i++)
            ss_lut_set(l, kind, (unsigned)i, pal[3 * i], pal[3 * i + 1], pal[3 * i + 2]);
        for (n = 1; n <= 8; n++) {
            rb = n * ss_dst_bytes(kind);
            for (i = 0; i < n; i++)
                xm[i] = (sw_u16)i;
            for (v = 0; v < 256; v++) {
                for (i = 0; i < n; i++)
                    src[i] = (unsigned char)((v + i * 97UL) & 255UL);
                memset(out, 0xA5, rb + 8);
                ss_row(src, out, xm, n, kind, l);
                ref_row(kind, src, ref, xm, n, pal, 0);
                bad += memcmp(out, ref, rb) != 0;
                for (i = rb; i < rb + 8; i++)
                    padbad += out[i] != 0xA5;
            }
        }
    }
    CHECK(bad == 0, "PAL8 rows (packed and tails) equal the scalar reference for every index and position");
    CHECK(padbad == 0, "row builders write exactly n pixels");
    /* random rows 0..67 pixels, random column maps, every kind; and the mutated references must be caught */
    for (ki = 0; ki < 4; ki++) {
        int kind = kinds[ki];
        sw_u8 *l = kind == SS_PAL_565 ? (sw_u8 *)lut16 : lut;
        for (i = 0; i < 256; i++)
            ss_lut_set(l, kind, (unsigned)i, pal[3 * i], pal[3 * i + 1], pal[3 * i + 2]);
        for (v = 0; v < 20000; v++) {
            unsigned long sn = 1 + rnd(64);
            n = rnd(68);
            for (i = 0; i < 2 * 64; i++)
                src[i] = (unsigned char)rnd(256);
            for (i = 0; i < n; i++)
                xm[i] = (sw_u16)rnd(sn);
            memset(out, 0xA5, 4 * 80 + 16);
            ss_row(src, out, xm, n, kind, l);
            for (mut = 0; mut < 4; mut++) {
                memset(ref, 0xA5, sizeof(ref));
                ref_row(kind, src, ref, xm, n, pal, mut);
                if (mut == 0) {
                    bad += memcmp(out, ref, n * ss_dst_bytes(kind)) != 0;
                    for (i = n * ss_dst_bytes(kind); i < 4 * 80 + 16; i++)
                        padbad += out[i] != 0xA5;
                } else if (n && ss_dst_bytes(kind) == 3 && (mut != 2 || n % 4) && (mut != 3 || kind == SS_555_888)) {
                    tried[mut]++;
                    caught[mut] += memcmp(out, ref, n * 3) != 0;
                }
            }
        }
    }
    CHECK(bad == 0, "every kind equals the scalar reference on random rows");
    CHECK(padbad == 0, "no byte past the row");
    for (mut = 1; mut < 4; mut++) {
        printf("row negative control %d: detected in %lu of %lu rows\n", mut, caught[mut], tried[mut]);
        CHECK(tried[mut] > 1000 && caught[mut] * 100 >= tried[mut] * 95, "row negative control detected");
    }
    /* 1:1 maps are the identity on 5-6-5 words converted from every 5-5-5 value; white stays white */
    src[0] = 0xFF;
    src[1] = 0x7F;
    xm[0] = 0;
    ss_row(src, out, xm, 1, SS_555_565, 0);
    CHECK(out[0] == 0xFF && out[1] == 0xFF, "5-5-5 white is 5-6-5 white");
    ss_row(src, out, xm, 1, SS_555_888, 0);
    CHECK(out[0] == 255 && out[1] == 255 && out[2] == 255, "5-5-5 white is 24-bit white");
    free(rowbuf);
    free(lut);
    free(lut16);
}

static void test_plan(void)
{
    ss_plan p;
    CHECK(ss_plan_make(&p, 0, 10, 10, 20, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_KIND, "kind");
    CHECK(ss_plan_make(&p, 5, 10, 10, 20, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_KIND, "kind 5");
    CHECK(ss_plan_make(&p, SS_555_565, 0, 10, 20, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_DIM, "iw 0");
    CHECK(ss_plan_make(&p, SS_555_565, 32768, 10, 20, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_DIM, "iw max");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 32768, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_DIM, "dw max");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 32768, 20, 20, 0, 0, 20, 20, 8192, 1024) == SS_NO_DIM, "ih max");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 32768, 0, 0, 20, 20, 8192, 1024) == SS_NO_DIM, "dh max");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 0, 0, 0, 20, 8192, 1024) == SS_NO_RECT, "n 0");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 5, 0, 16, 20, 8192, 1024) == SS_NO_RECT, "past the right");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 0, 1, 20, 20, 8192, 1024) == SS_NO_RECT, "past the bottom");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 20, 0, 1, 20, 8192, 1024) == SS_NO_RECT, "vx0 at dw");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 1, 0, 0xFFFFFFFFUL, 20, 8192, 1024) == SS_NO_RECT, "n wraps");
    CHECK(ss_plan_make(&p, SS_555_565, 10, 10, 20, 20, 0, 0, 20, 20, 8192, 16) == SS_NO_COLS, "too wide");
    CHECK(ss_plan_make(&p, SS_555_888, 10, 10, 20, 20, 0, 0, 20, 20, 59, 1024) == SS_NO_STRIP, "strip below a row");
    CHECK(ss_plan_make(&p, SS_555_888, 10, 10, 20, 20, 0, 0, 20, 20, 60, 1024) == SS_OK && p.srows == 1, "one row");
    CHECK(ss_plan_make(&p, SS_555_565, 32767, 32767, 32767, 32767, 32766, 32766, 1, 1, 8192, 1024) == SS_OK,
          "the largest geometry");
    CHECK(ss_plan_make(&p, SS_555_888, 640, 427, 960, 640, 0, 0, 960, 640, 8192, 1024) == SS_OK &&
          p.dstride == 2880 && p.srows == 2 && p.sstride == 1280, "960 at 24 bits: 2 rows a strip");
    CHECK(ss_plan_make(&p, SS_555_565, 640, 427, 960, 640, 0, 0, 960, 640, 8192, 1024) == SS_OK &&
          p.dstride == 1920 && p.srows == 4, "960 at 16 bits: 4 rows a strip");
    CHECK(ss_plan_make(&p, SS_PAL_565, 3, 1, 7, 1, 0, 0, 7, 1, 8192, 1024) == SS_OK && p.sstride == 4 && p.dstride == 16,
          "PAL8 stride");
}

static void test_workspace(void)
{
    ss_ws w;
    int i;
    memset(&w, 0, sizeof(w));
    CHECK(ss_ws_size(0, 8192) == 0 && ss_ws_size(4097, 8192) == 0, "size bounds");
    CHECK(ss_ws_size(1024, 8192) == 11264UL, "1024 columns: 11,264 bytes");
    CHECK(ss_ws_size(4096, 8192) == 1024UL + 8192UL + 12288UL, "4096 columns: one 24-bit row");
    al_calls = al_frees = al_live = 0;
    /* lazily: nothing until the first acquire; a failure is tried once */
    CHECK(w.state == SS_WS_NONE && al_calls == 0, "nothing allocated before use");
    al_fail_next = 1;
    CHECK(ss_ws_acquire(&w, 1024, SS_STRIP_BYTES, t_alloc, 0) == 0, "injected failure");
    CHECK(w.state == SS_WS_FAILED && al_calls == 1 && w.block == 0 && w.strip == 0, "failed, nothing kept");
    for (i = 0; i < 100; i++)
        CHECK(ss_ws_acquire(&w, 1024, SS_STRIP_BYTES, t_alloc, 0) == 0, "stays unavailable");
    CHECK(al_calls == 1 && w.attempts == 1 && w.failures == 1, "no new attempt while failed");
    ss_ws_release(&w, t_free, 0);
    CHECK(w.state == SS_WS_NONE && al_frees == 0, "release after a failure frees nothing");
    /* recovery: one allocation, reused */
    CHECK(ss_ws_acquire(&w, 1024, SS_STRIP_BYTES, t_alloc, 0) == 1 && w.state == SS_WS_READY, "acquired");
    for (i = 0; i < 100; i++)
        CHECK(ss_ws_acquire(&w, 1024, SS_STRIP_BYTES, t_alloc, 0) == 1, "reused");
    CHECK(al_calls == 2 && al_live == 11264UL && w.bytes == 11264UL, "one block of 11,264 bytes");
    CHECK(w.lut == w.block && (sw_u8 *)w.xmap == w.block + 1024 && w.strip == w.block + 1024 + 2048 &&
          w.strip_bytes == 8192 && w.cols == 1024, "layout");
    CHECK(((unsigned long)w.strip & 3UL) == 0 && ((unsigned long)w.xmap & 1UL) == 0, "alignment");
    CHECK(w.strip + w.strip_bytes == w.block + w.bytes, "the strip ends the block");
    ss_ws_release(&w, t_free, 0);
    CHECK(al_frees == 1 && al_live == 0 && w.state == SS_WS_NONE && w.block == 0, "released");
    ss_ws_release(&w, t_free, 0);
    CHECK(al_frees == 1, "a second release frees nothing");
    /* an odd column count keeps the strip aligned; a narrow band still holds a 24-bit row */
    CHECK(ss_ws_acquire(&w, 1023, 100, t_alloc, 0) == 1 && ((unsigned long)w.strip & 3UL) == 0 &&
          w.strip_bytes == ss_stride(1023, 3), "odd columns, small strip raised to one row");
    ss_ws_release(&w, t_free, 0);
    /* an out-of-range column count fails without calling the allocator */
    al_calls = 0;
    CHECK(ss_ws_acquire(&w, 5000, SS_STRIP_BYTES, t_alloc, 0) == 0 && al_calls == 0 && w.state == SS_WS_FAILED,
          "out of range");
    ss_ws_release(&w, t_free, 0);
    /* negative control of the canary: a byte written past the strip is seen */
    CHECK(ss_ws_acquire(&w, 64, 256, t_alloc, 0) == 1, "acquired");
    CHECK(canary_ok(&w), "canary intact");
    w.strip[w.strip_bytes] = 0;
    CHECK(!canary_ok(&w), "negative control: a write past the strip is detected");
    w.block[w.bytes] = 0xC3;
    ss_ws_release(&w, t_free, 0);
    CHECK(al_live == 0, "no leak");
}

int main(void)
{
    unsigned long caught[MUT_N] = { 0 }, applicable[MUT_N] = { 0 }, t;
    int ki, mut;
    test_map();
    test_xmap();
    test_convention();
    test_rows();
    test_plan();
    test_workspace();
    al_live = 0;
    for (ki = 0; ki < 4; ki++) {
        static const unsigned long strips[] = { 1, 64, 300, 2048, SS_STRIP_BYTES };
        for (t = 0; t < 400; t++) {
            unsigned long iw = 1 + rnd(t % 9 == 0 ? 3 : 260), ih = 1 + rnd(t % 13 == 0 ? 3 : 260);
            unsigned long dw = 1 + rnd(t % 17 == 0 ? 3 : 420), dh = 1 + rnd(t % 19 == 0 ? 3 : 420);
            geometry_case(kinds[ki], iw, ih, dw, dh, strips[t % 5], caught, applicable);
        }
        /* the measured cells, whole and through a 960-wide band at the production strip */
        geometry_case(kinds[ki], 640, 427, 960, 640, SS_STRIP_BYTES, caught, applicable);
        geometry_case(kinds[ki], 213, 160, 320, 240, SS_STRIP_BYTES, caught, applicable);
        geometry_case(kinds[ki], 240, 160, 960, 640, SS_STRIP_BYTES, caught, applicable);
        geometry_case(kinds[ki], 1, 1, 37, 23, 1, caught, applicable);
        geometry_case(kinds[ki], 37, 23, 1, 1, 1, caught, applicable);
        geometry_case(kinds[ki], 1, 300, 5, 900, 64, caught, applicable);
    }
    CHECK(al_live == 0, "every workspace released");
    for (mut = 1; mut < MUT_N; mut++) {
        printf("geometry negative control %d: detected in %lu of %lu applicable geometries\n", mut, caught[mut],
               applicable[mut]);
        CHECK(applicable[mut] > 500 && caught[mut] * 100 >= applicable[mut] * 80, "geometry negative control detected");
    }
    printf("test_sstretch: %ld checks, %ld failures\n", checks, failures);
    return failures != 0;
}
