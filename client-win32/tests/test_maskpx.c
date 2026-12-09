/* Host test of the portable mask composition (src/maskpx.c, D-117).
 *
 * The references are independent of the code under test: level widening and
 * quantization from their definitions (PROTOCOL.md 4.2 and 9.9.5) in floating
 * point, which only this host test uses; the channel reference value from
 * libsplitweb's sw_mask_mix and coverage values from sw_mask_value (both
 * checked against the Python reference in M1). Mask rows and destination
 * rows are allocated with their exact size, so a read or write past either
 * is caught by the address sanitizer. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "maskpx.h"
#include "splitweb.h"

static long checks, failures;

#define CHECK(c, what) do { checks++; if (!(c)) { failures++; if (failures < 30) \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)

static unsigned long seed = 20261209UL;

static unsigned rnd(void)
{
    seed = seed * 1103515245UL + 12345UL;
    return (unsigned)((seed >> 16) & 0x7FFFU);
}

static int ref_widen(int bits, int q)
{
    double m = (double)((1 << bits) - 1);
    return (int)floor(q * 255.0 / m + 0.5);
}

static int ref_quantize(int bits, int r)
{
    double m = (double)((1 << bits) - 1);
    return (int)floor(r * m / 255.0 + 0.5);
}

static const int kinds[4] = { MP_555, MP_565, MP_BGR24, MP_BGRX32 };

static void test_levels(void)
{
    int bits, q, r, prev;
    static const int bl[3] = { 5, 6, 8 };
    int i;
    for (i = 0; i < 3; i++) {
        bits = bl[i];
        for (q = 0; q < (1 << bits); q++) {
            CHECK(mp_widen(bits, q) == ref_widen(bits, q), "widen");
            CHECK(mp_quantize(bits, mp_widen(bits, q)) == q, "quantize(widen(q)) == q");
        }
        CHECK(mp_widen(bits, 0) == 0 && mp_widen(bits, (1 << bits) - 1) == 255, "widen ends");
        prev = 0;
        for (r = 0; r < 256; r++) {
            int k = mp_quantize(bits, r);
            CHECK(k == ref_quantize(bits, r), "quantize");
            CHECK(k >= prev && k < (1 << bits), "quantize monotonic, in range");
            prev = k;
        }
    }
}

static void put16(mp_u8 *p, unsigned w)
{
    p[0] = (mp_u8)(w & 255);
    p[1] = (mp_u8)(w >> 8);
}

static void test_classify(void)
{
    mp_u8 raw[32];
    /* what GetBitmapBits returns for red, green, blue, white */
    memset(raw, 0, sizeof(raw));
    put16(raw, 0xF800U); put16(raw + 2, 0x07E0U); put16(raw + 4, 0x001FU); put16(raw + 6, 0xFFFFU);
    CHECK(mp_classify(16, raw) == MP_565, "565");
    CHECK(mp_classify(15, raw) == MP_NONE, "565 bytes at 15 bits per pixel");
    put16(raw, 0x7C00U); put16(raw + 2, 0x03E0U); put16(raw + 4, 0x001FU); put16(raw + 6, 0x7FFFU);
    CHECK(mp_classify(16, raw) == MP_555, "555");
    put16(raw + 6, 0xFFFFU);
    CHECK(mp_classify(16, raw) == MP_555, "555, bit 15 set by the driver");
    put16(raw, 0x001FU); put16(raw + 2, 0x07E0U); put16(raw + 4, 0xF800U); put16(raw + 6, 0xFFFFU);
    CHECK(mp_classify(16, raw) == MP_NONE, "16-bit, blue in the high bits");
    put16(raw, 0xF800U); put16(raw + 2, 0x07E0U); put16(raw + 4, 0x001FU); put16(raw + 6, 0xF7DEU);
    CHECK(mp_classify(16, raw) == MP_NONE, "565 whose white is not all ones");
    memset(raw, 0, sizeof(raw));
    raw[2] = 255; raw[4] = 255; raw[6] = 255; raw[9] = raw[10] = raw[11] = 255;
    CHECK(mp_classify(24, raw) == MP_BGR24, "24-bit BGR");
    memset(raw, 0, sizeof(raw));
    raw[2] = 255; raw[5] = 255; raw[8] = 255; raw[12] = raw[13] = raw[14] = 255; raw[3] = 0x55;
    CHECK(mp_classify(32, raw) == MP_BGRX32, "32-bit BGRX, any X");
    memset(raw, 0, sizeof(raw));
    raw[0] = 255; raw[4] = 255; raw[10] = 255; raw[12] = raw[13] = raw[14] = 255;
    CHECK(mp_classify(32, raw) == MP_NONE, "32-bit RGBX");
    memset(raw, 0xFF, sizeof(raw));
    CHECK(mp_classify(8, raw) == MP_NONE && mp_classify(4, raw) == MP_NONE, "palette depths");
}

static void test_pack(void)
{
    unsigned w;
    int q[3], k;
    mp_u8 p[4], o[4];
    for (k = 0; k < 2; k++)
        for (w = 0; w < 65536U; w++) {
            put16(p, w);
            mp_unpack(kinds[k], p, q);
            put16(o, w ^ (kinds[k] == MP_555 ? 0x7FFFU : 0xFFFFU));   /* other bits, same bit 15 */
            mp_pack(kinds[k], o, q);
            if (o[0] != p[0] || o[1] != p[1]) {
                CHECK(0, "16-bit unpack/pack round trip");
                break;
            }
        }
    p[0] = 1; p[1] = 2; p[2] = 3; p[3] = 0xA5;
    mp_unpack(MP_BGRX32, p, q);
    CHECK(q[0] == 3 && q[1] == 2 && q[2] == 1, "BGRX unpack");
    q[0] = 9; q[1] = 8; q[2] = 7;
    mp_pack(MP_BGRX32, p, q);
    CHECK(p[0] == 7 && p[1] == 8 && p[2] == 9 && p[3] == 0xA5, "BGRX pack keeps X");
    for (k = 0; k < 4; k++)
        CHECK(mp_channel_bits(kinds[k], 1) == (kinds[k] == MP_565 ? 6 : kinds[k] == MP_555 ? 5 : 8)
              && mp_channel_bits(kinds[k], 0) == (k < 2 ? 5 : 8), "channel bits");
}

/* The expected level of one channel: bits per channel, coverage v of max,
 * colour c, destination level q, the fill's level f. */
static int expect_level(int bits, int v, int max, int c, int q, int f)
{
    if (v == 0)
        return q;
    if (v == max)
        return f;
    return ref_quantize(bits, sw_mask_mix((sw_u8)v, (sw_u8)c, (sw_u8)ref_widen(bits, q)));
}

/* A plausible solid-fill pixel of colour c: truncated (the DIB engine), or for
 * the "other" rule, rounded; rule 2 only requires the client to store it. */
static void fill_px(int kind, const int c[3], int round, mp_u8 *p)
{
    int q[3], ch;
    for (ch = 0; ch < 3; ch++) {
        int bits = mp_channel_bits(kind, ch);
        q[ch] = round ? ref_quantize(bits, c[ch]) : c[ch] >> (8 - bits);
    }
    p[0] = p[1] = p[2] = p[3] = 0;
    mp_pack(kind, p, q);
    if (kind == MP_BGRX32)
        p[3] = 0;
}

/* Every colour value against every destination level, per channel, MASK2. */
static void test_compose_exhaustive(void)
{
    int k, c, v, n, q, ch, i;
    mp_ink ink;
    for (k = 0; k < 4; k++) {
        int kind = kinds[k], bpp = mp_bytes(kind), lv1 = 1 << mp_channel_bits(kind, 1);
        int levels = kind == MP_565 ? 64 : kind == MP_555 ? 32 : 256;
        long bad = 0;
        for (c = 0; c < 256; c++) {
            int col[3];
            mp_u8 full[4], *row, mrow[256];
            col[0] = c;
            col[1] = (c * 7 + 3) & 255;
            col[2] = 255 - c;
            fill_px(kind, col, c & 1, full);
            mp_ink_prepare(&ink, kind, col[0], col[1], col[2], full);
            CHECK(memcmp(ink.full, full, (size_t)bpp) == 0, "ink keeps the fill pixel");
            /* one row: a pixel per (destination level, coverage); coverage
               cycles 0..3 so every value meets every level */
            n = levels * 4;
            row = (mp_u8 *)malloc((size_t)(n * bpp));
            if (!row)
                exit(3);
            memset(mrow, 0, sizeof(mrow));
            for (i = 0; i < n; i++) {
                int qq[3];
                q = i / 4;
                v = i & 3;
                qq[0] = q % (1 << mp_channel_bits(kind, 0));
                qq[1] = (q * 5 + 1) % lv1;
                qq[2] = ((1 << mp_channel_bits(kind, 2)) - 1) - q % (1 << mp_channel_bits(kind, 2));
                row[i * bpp] = row[i * bpp + 1] = 0;
                if (bpp > 2)
                    row[i * bpp + 2] = 0;
                if (bpp > 3)
                    row[i * bpp + 3] = (mp_u8)(0x80 | (i & 127));
                if (kind == MP_555)
                    row[i * bpp + 1] = (mp_u8)((i & 1) << 7);
                mp_pack(kind, row + i * bpp, qq);
                mrow[i / 4] = (mp_u8)(mrow[i / 4] | (v << (6 - 2 * (i & 3))));
            }
            {
                mp_u8 *before = (mp_u8 *)malloc((size_t)(n * bpp));
                if (!before)
                    exit(3);
                memcpy(before, row, (size_t)(n * bpp));
                mp_compose(&ink, row, mrow, MP_MASK2, 0, n);
                for (i = 0; i < n; i++) {
                    int qb[3], qa[3], fq[3];
                    v = i & 3;
                    mp_unpack(kind, before + i * bpp, qb);
                    mp_unpack(kind, row + i * bpp, qa);
                    mp_unpack(kind, full, fq);
                    for (ch = 0; ch < 3; ch++)
                        if (qa[ch] != expect_level(mp_channel_bits(kind, ch), v, 3, col[ch], qb[ch], fq[ch]))
                            bad++;
                    if (v == 3) {
                        if (memcmp(row + i * bpp, full, (size_t)bpp))
                            bad++;
                    } else {
                        if (kind == MP_555 && ((row[i * bpp + 1] ^ before[i * bpp + 1]) & 0x80))
                            bad++;
                        if (kind == MP_BGRX32 && row[i * bpp + 3] != before[i * bpp + 3])
                            bad++;
                        if (v == 0 && memcmp(row + i * bpp, before + i * bpp, (size_t)bpp))
                            bad++;
                    }
                    if (mp_check(&ink, MP_MASK2, v, before + i * bpp, row + i * bpp) != 0)
                        bad++;
                }
                free(before);
            }
            free(row);
        }
        CHECK(bad == 0, "MASK2 composition, every colour against every level");
        if (bad)
            printf("  %s: %ld wrong channels\n", mp_name(kind), bad);
    }
}

/* MASK1 and MASK2 rows at every start column and length: values from
 * sw_mask_value, exact-size buffers, nothing outside [mx, mx + n). */
static void test_edges(void)
{
    int k, f, mx, n, i;
    mp_ink ink;
    for (k = 0; k < 4; k++) {
        int kind = kinds[k], bpp = mp_bytes(kind);
        mp_u8 full[4];
        int col[3];
        col[0] = 200; col[1] = 30; col[2] = 90;
        fill_px(kind, col, 0, full);
        mp_ink_prepare(&ink, kind, col[0], col[1], col[2], full);
        for (f = 0; f < 2; f++) {
            int fmt = f ? MP_MASK2 : MP_MASK1, ppb = f ? 4 : 8;
            long bad = 0;
            for (mx = 0; mx < 19; mx++)
                for (n = 1; n <= 47; n++) {
                    int nb = (mx + n - 1) / ppb + 1, pass;
                    for (pass = 0; pass < 3; pass++) {
                        mp_u8 *mrow = (mp_u8 *)malloc((size_t)nb), *dst = (mp_u8 *)malloc((size_t)(n * bpp)),
                              *before = (mp_u8 *)malloc((size_t)(n * bpp));
                        if (!mrow || !dst || !before)
                            exit(3);
                        for (i = 0; i < nb; i++)
                            /* random; all zero (the skip path); all ones */
                            mrow[i] = (mp_u8)(pass == 0 ? rnd() & 255 : pass == 1 ? 0 : 255);
                        if (pass == 0 && nb > 2)
                            mrow[1] = 0;      /* a zero byte between others */
                        for (i = 0; i < n * bpp; i++)
                            dst[i] = (mp_u8)(rnd() & 255);
                        memcpy(before, dst, (size_t)(n * bpp));
                        mp_compose(&ink, dst, mrow, fmt, (mp_u32)mx, n);
                        for (i = 0; i < n; i++) {
                            int v = sw_mask_value(mrow, f ? SW_PF_MASK2 : SW_PF_MASK1, (sw_u32)(mx + i));
                            if (v != mp_value(mrow, fmt, (mp_u32)(mx + i)))
                                bad++;
                            if (mp_check(&ink, fmt, v, before + i * bpp, dst + i * bpp) != 0)
                                bad++;
                        }
                        free(mrow);
                        free(dst);
                        free(before);
                    }
                }
            CHECK(bad == 0, "row edges");
            if (bad)
                printf("  %s %s: %ld wrong\n", mp_name(kind), f ? "MASK2" : "MASK1", bad);
        }
    }
    /* n <= 0 and MP_NONE: nothing touched */
    {
        mp_u8 m[1] = { 0xFF }, d[4] = { 1, 2, 3, 4 };
        mp_ink_prepare(&ink, MP_565, 0, 0, 0, d);
        mp_compose(&ink, d, m, MP_MASK1, 0, 0);
        mp_compose(&ink, d, m, MP_MASK1, 0, -3);
        CHECK(d[0] == 1 && d[1] == 2, "n <= 0 draws nothing");
    }
}

/* The checker itself: it must reject what the rules reject. */
static void test_checker(void)
{
    mp_ink ink;
    mp_u8 full[4] = { 0, 0, 0, 0 }, b[4], a[4];
    int q[3];
    int col[3];
    col[0] = 200; col[1] = 100; col[2] = 50;
    fill_px(MP_565, col, 0, full);
    mp_ink_prepare(&ink, MP_565, 200, 100, 50, full);
    put16(b, 0x1234U);
    memcpy(a, b, 2);
    CHECK(mp_check(&ink, MP_MASK2, 0, b, a) == 0, "v 0 unchanged");
    a[0] ^= 1;
    CHECK(mp_check(&ink, MP_MASK2, 0, b, a) == 99, "v 0 changed");
    CHECK(mp_check(&ink, MP_MASK1, 1, b, full) == 0 && mp_check(&ink, MP_MASK2, 3, b, full) == 0, "full = fill");
    memcpy(a, full, 2);
    a[0] ^= 1;
    CHECK(mp_check(&ink, MP_MASK2, 3, b, a) == 99, "full differs from the fill");
    memcpy(a, b, 2);
    mp_compose(&ink, a, (const mp_u8 *)"\x40", MP_MASK2, 0, 1);    /* v = 1 */
    CHECK(mp_check(&ink, MP_MASK2, 1, b, a) == 0, "partial exact");
    mp_unpack(MP_565, a, q);
    q[1] = q[1] < 63 ? q[1] + 1 : q[1] - 1;
    mp_pack(MP_565, a, q);
    CHECK(mp_check(&ink, MP_MASK2, 1, b, a) == 1, "one level off: tolerated, reported");
    q[1] = q[1] < 62 ? q[1] + 1 : q[1] - 2;
    mp_pack(MP_565, a, q);
    CHECK(mp_check(&ink, MP_MASK2, 1, b, a) >= 2, "two levels off");
    mp_ink_prepare(&ink, MP_555, 200, 100, 50, full);
    put16(b, 0x1234U);
    memcpy(a, b, 2);
    mp_compose(&ink, a, (const mp_u8 *)"\x80", MP_MASK2, 0, 1);    /* v = 2 */
    a[1] ^= 0x80;
    CHECK(mp_check(&ink, MP_MASK2, 2, b, a) == 99, "5-5-5 bit 15 changed");
    full[3] = 0;
    mp_ink_prepare(&ink, MP_BGRX32, 1, 2, 3, full);
    b[0] = 10; b[1] = 20; b[2] = 30; b[3] = 0x77;
    memcpy(a, b, 4);
    mp_compose(&ink, a, (const mp_u8 *)"\x40", MP_MASK2, 0, 1);
    CHECK(mp_check(&ink, MP_MASK2, 1, b, a) == 0 && a[3] == 0x77, "X byte kept");
    a[3] = 0;
    CHECK(mp_check(&ink, MP_MASK2, 1, b, a) == 99, "X byte changed");
}

int main(void)
{
    test_levels();
    test_classify();
    test_pack();
    test_compose_exhaustive();
    test_edges();
    test_checker();
    printf("test_maskpx: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
