/* Host test of the Win32 mask renderer (src/mask.c, D-117) against the GDI
 * mock in tests/maskmock and the reference pixels of tests/gen_maskref.py
 * (refclient/splitweb/masks.py).
 *
 * - detection of the display format and the caps offered, for every mock
 *   display, without DIB sections, with the band's DIB section refused;
 * - mask_session_ok: when a session must be renegotiated;
 * - inks: the pixel of the client's own fill, whatever the fill's rule;
 * - the reference list (overlapping, clipped, past every canvas edge) drawn
 *   band by band for many band and tile sizes, against the reference levels,
 *   with the band's pixels outside the painted area untouched;
 * - each mask alone over the background, checked pixel by pixel against
 *   rules 1-3 under a fill that rounds, and with the driver rounding;
 * - the palette band: MASK1 through the ROP, MASK2 not drawn;
 * - masks not held or incomplete, display changes, GdiFlush;
 * - GDI objects and DCs balanced after every case (the mock refuses to
 *   start a case otherwise). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mask.h"
#include "maskref.h"

static long checks, failures;

#define CHECK(c, what) do { checks++; if (!(c)) { failures++; if (failures < 40) \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)

/* ------------------------------------------------------- client stubs */

static int pal_on, verbose;
static unsigned long serial = 1;

unsigned long pal_serial(void)
{
    return serial;
}

HGDIOBJ gdi_new(HGDIOBJ o)
{
    return o;
}

void gdi_delete(HGDIOBJ o)
{
    if (o)
        DeleteObject(o);
}

void log_line(const char *fmt, ...)
{
    va_list ap;
    if (!verbose)
        return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

/* the palette index the client's fills use for a colour on the palette band */
static int pal_index(int r, int g, int b)
{
    return 10 + (r * 3 + g * 5 + b * 7) % 236;
}

/* as pal.c: active only with the identity palette on a palette device */
int pal_active(void)
{
    return pal_on && mock_display == MOCK_PAL8;
}

COLORREF pal_color(int r, int g, int b)
{
    return pal_active() ? PALETTEINDEX(pal_index(r, g, b)) : RGB(r, g, b);
}

/* ------------------------------------------------------------ helpers */

static const int kinds[4] = { MP_555, MP_565, MP_BGR24, MP_BGRX32 };
static const int displays[4] = { MOCK_555, MOCK_565, MOCK_24, MOCK_32 };
static const short *refs[4] = { ref_mp_555, ref_mp_565, ref_mp_bgr24, ref_mp_bgrx32 };

static sw_image ims[REF_N];
static sw_u8 *imdata[REF_N];

/* the reference masks as the client's sink stores them: bottom-up rows */
static void make_images(void)
{
    int i, y;
    for (i = 0; i < REF_N; i++) {
        const struct ref_item *it = &ref_items[i];
        sw_u32 st = ((sw_u32)it->w * (it->fmt == SW_PF_MASK1 ? 1U : 2U) + 31) / 32 * 4;
        imdata[i] = (sw_u8 *)malloc(st * (sw_u32)it->h);    /* exact size */
        if (!imdata[i])
            exit(3);
        for (y = 0; y < it->h; y++)
            memcpy(imdata[i] + (sw_u32)(it->h - 1 - y) * st, it->data + (sw_u32)y * st, st);
        memset(&ims[i], 0, sizeof(ims[i]));
        ims[i].id = (sw_u32)i + 1;
        ims[i].width = (sw_u16)it->w;
        ims[i].height = (sw_u16)it->h;
        ims[i].format = (sw_u8)it->fmt;
        ims[i].handle = imdata[i];
        ims[i].decoded_size = ims[i].encoded_size = ims[i].filled = st * (sw_u32)it->h;
        ims[i].status = SW_IS_AVAILABLE;
        ims[i].state = SW_IMG_LIVE;
    }
}

static sw_i32 fxr(long v)
{
    /* 2.3: halves towards +infinity; an arithmetic floor for negatives */
    long t = v + 32;
    return (sw_i32)(t >= 0 ? t / 64 : -((-t + 63) / 64));
}

static int isect(const sw_drect *a, const sw_drect *b, sw_drect *o)
{
    o->x0 = a->x0 > b->x0 ? a->x0 : b->x0;
    o->y0 = a->y0 > b->y0 ? a->y0 : b->y0;
    o->x1 = a->x1 < b->x1 ? a->x1 : b->x1;
    o->y1 = a->y1 < b->y1 ? a->y1 : b->y1;
    return o->x0 < o->x1 && o->y0 < o->y1;
}

/* the device rectangle and the part of it within the clip and the area */
static int place(int i, const sw_drect *area, sw_drect *d, sw_drect *v)
{
    const struct ref_item *it = &ref_items[i];
    sw_drect c, t;
    d->x0 = fxr(it->x);
    d->y0 = fxr(it->y);
    d->x1 = d->x0 + it->w;
    d->y1 = d->y0 + it->h;
    if (!isect(d, area, &t))
        return 0;
    if (!it->has_clip) {
        *v = t;
        return 1;
    }
    c.x0 = fxr(it->cx);
    c.y0 = fxr(it->cy);
    c.x1 = fxr(it->cx + it->cw);
    c.y1 = fxr(it->cy + it->ch);
    return isect(&t, &c, v);
}

/* the 16-bit levels of a fill by the given rule */
static void fill_levels(int kind, int r, int g, int b, int round, int q[3])
{
    int c[3], ch;
    c[0] = r;
    c[1] = g;
    c[2] = b;
    for (ch = 0; ch < 3; ch++) {
        int bits = mp_channel_bits(kind, ch), m = (1 << bits) - 1;
        q[ch] = round ? (2 * c[ch] * m + 255) / 510 : c[ch] >> (8 - bits);
    }
}

typedef struct band {
    HDC dc;
    HBITMAP bm, old;
    mp_u8 *bits;
    long stride;
    int w, h;
} band;

static int band_make(band *b, int w, int h)
{
    b->w = w;
    b->h = h;
    b->dc = CreateCompatibleDC(0);
    b->bm = mask_band_create(0, w, h, &b->bits, &b->stride);
    if (!b->dc || !b->bm)
        return 0;
    b->old = (HBITMAP)SelectObject(b->dc, b->bm);
    if (b->bits) {
        /* the DIB section itself, not what mask.c computes of it */
        long st;
        int bu;
        BYTE *px = mock_pixels(b->bm, &st, &bu);
        CHECK(px == b->bits && bu == 1, "band: the bottom-up DIB section's pixels");
        CHECK(st == b->stride, "band: its row stride");
        b->stride = st;
    }
    return 1;
}

static void band_free(band *b)
{
    SelectObject(b->dc, b->old);
    DeleteDC(b->dc);
    gdi_delete(b->bm);
}

/* a band pixel (x, y), top row 0 */
static mp_u8 *bpx(const band *b, int x, int y, int bpp)
{
    return b->bits + (long)(b->h - 1 - y) * b->stride + (long)x * bpp;
}

/* ------------------------------------------------------------- cases */

static void test_detect(void)
{
    static const int disp[7] = { MOCK_555, MOCK_565, MOCK_24, MOCK_32, MOCK_16_OTHER, MOCK_4, MOCK_PAL8 };
    static const int want[7] = { MP_555, MP_565, MP_BGR24, MP_BGRX32, MP_NONE, MP_NONE, MP_NONE };
    int i, k;
    for (i = 0; i < 7; i++)
        for (k = 0; k < 2; k++) {
            mock_reset(disp[i]);
            pal_on = k;
            mock_driver_round = k;   /* pure colours: the same either way */
            CHECK(mask_init(0) == want[i], "detected format");
            CHECK(mask_kind() == want[i], "mask_kind");
            if (want[i] != MP_NONE)
                CHECK(mask_caps() == 3, "direct colour: MASKS and MASKS_2BPP");
            else if (disp[i] == MOCK_PAL8)
                CHECK(mask_caps() == (k ? 1 : 0), "palette: MASKS only with the identity palette");
            else
                CHECK(mask_caps() == 0, "no masks on an unknown format or 16 colours");
            mask_free();
        }
    /* no DIB sections at all: no masks, the band is a compatible bitmap */
    mock_reset(MOCK_565);
    pal_on = 0;
    mock_no_dib = 1;
    CHECK(mask_init(0) == MP_NONE && mask_caps() == 0, "no DIB sections: no masks");
    {
        band b;
        CHECK(band_make(&b, 64, 8) && b.bits == 0, "compatible bitmap band");
        band_free(&b);
    }
    mask_free();
    /* the scratch pixel made, the band's DIB section refused */
    mock_reset(MOCK_24);
    mock_dib_left = 1;
    CHECK(mask_init(0) == MP_BGR24 && mask_caps() == 3, "scratch made");
    {
        band b;
        CHECK(band_make(&b, 64, 8) && b.bits == 0, "band falls back to a compatible bitmap");
        CHECK(mask_kind() == MP_NONE && mask_caps() == 0, "and offers no masks");
        band_free(&b);
    }
    mask_free();
    /* test forcing */
    mock_reset(MOCK_565);
    mask_init(0);
    mask_test_force(1);
    CHECK(mask_caps() == 1 && mask_test_forced() == 1, "forced caps");
    mask_test_force(-1);
    CHECK(mask_caps() == 3, "auto caps");
    mask_free();
}

static void test_session(void)
{
    unsigned long m1 = SW_FEATURE_BIT(SW_FEAT_MASKS), m2 = SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP);
    CHECK(mask_session_ok(0, 0) && mask_session_ok(0, 3), "no mask features: always");
    CHECK(mask_session_ok(m1, 1) && mask_session_ok(m1, 3), "MASKS with 1-bpp");
    CHECK(!mask_session_ok(m1, 0), "MASKS, no renderer: reconnect");
    CHECK(mask_session_ok(m1 | m2, 3), "both");
    CHECK(!mask_session_ok(m1 | m2, 1), "MASKS_2BPP on the palette renderer: reconnect, never fewer levels");
    CHECK(!mask_session_ok(m1 | m2, 0), "both, no renderer");
}

static void test_inks(void)
{
    int k, round, i;
    for (k = 0; k < 4; k++)
        for (round = 0; round < 2; round++) {
            mock_reset(displays[k]);
            pal_on = 0;
            mock_dib_round = round;
            mask_init(0);
            for (i = 0; i < 40; i++) {
                int r = (i * 37) & 255, g = (i * 101 + 7) & 255, b = 255 - ((i * 53) & 255), q[3];
                const mp_ink *ink = mask_ink(r, g, b);
                mp_u8 want[4] = { 0, 0, 0, 0 };
                fill_levels(kinds[k], r, g, b, round, q);
                mp_pack(kinds[k], want, q);
                CHECK(ink && ink->r == r && ink->g == g && ink->b == b, "ink colour");
                CHECK(ink && !memcmp(ink->full, want, (size_t)mp_bytes(kinds[k])), "ink = the fill's pixel");
                /* the ring keeps the last 8 */
                CHECK(mask_ink(r, g, b) == ink, "ink reused");
            }
            CHECK(mask_get_stats()->ink_misses == 40 && mask_get_stats()->ink_hits == 40, "ink counts");
            mask_free();
        }
}

/* The reference list, band by band. */
struct split { int bw, bh; };

static const struct split splits[] = {
    { REF_W, REF_H }, { REF_W, 1 }, { REF_W, 3 }, { REF_W, 7 }, { REF_W + 9, REF_H + 5 }, { 13, REF_H },
    { 16, 5 }, { 7, 4 }, { 1, REF_H }, { 64, 16 }, { 3, 2 }
};
#define NSPLIT ((int)(sizeof(splits) / sizeof(splits[0])))

static void test_reference(void)
{
    int k, s, i, x, y, ch;
    static short got[REF_W * REF_H * 3];
    for (k = 0; k < 4; k++) {
        int kind = kinds[k], bpp = mp_bytes(kind);
        for (s = 0; s < NSPLIT; s++) {
            band b;
            sw_drect area;
            long wrong = 0, outside = 0;
            mock_reset(displays[k]);
            pal_on = 0;
            mask_init(0);
            if (!band_make(&b, splits[s].bw, splits[s].bh) || !b.bits) {
                CHECK(0, "band");
                band_free(&b);
                mask_free();
                continue;
            }
            memset(got, 0, sizeof(got));
            for (area.y0 = 0; area.y0 < REF_H; area.y0 += b.h)
                for (area.x0 = 0; area.x0 < REF_W; area.x0 += b.w) {
                    mask_band mb;
                    int q[3], aw, ah;
                    area.x1 = area.x0 + b.w < REF_W ? area.x0 + b.w : REF_W;
                    area.y1 = area.y0 + b.h < REF_H ? area.y0 + b.h : REF_H;
                    aw = (int)(area.x1 - area.x0);
                    ah = (int)(area.y1 - area.y0);
                    /* the whole band: a sentinel, then the background in the area */
                    for (y = 0; y < b.h; y++)
                        memset(bpx(&b, 0, y, bpp), 0xA5, (size_t)(b.w * bpp));
                    for (y = 0; y < ah; y++)
                        for (x = 0; x < aw; x++) {
                            mp_u8 *p = bpx(&b, x, y, bpp);
                            for (ch = 0; ch < 3; ch++)
                                q[ch] = ref_background((int)area.x0 + x, (int)area.y0 + y, ch,
                                                       mp_channel_bits(kind, ch));
                            p[0] = p[1] = 0;
                            if (bpp == 4)
                                p[3] = 0;
                            mp_pack(kind, p, q);
                        }
                    mb.dc = b.dc;
                    mb.bits = b.bits;
                    mb.stride = b.stride;
                    mb.h = b.h;
                    mb.left = (int)area.x0;
                    mb.top = (int)area.y0;
                    SetViewportOrgEx(b.dc, -(int)area.x0, -(int)area.y0, NULL);
                    for (i = 0; i < REF_N; i++) {
                        sw_drect d, v;
                        if (place(i, &area, &d, &v))
                            mask_draw(&mb, &ims[i], ims[i].handle, &d, &v, ref_items[i].r, ref_items[i].g, ref_items[i].b);
                    }
                    for (y = 0; y < b.h; y++)
                        for (x = 0; x < b.w; x++) {
                            mp_u8 *p = bpx(&b, x, y, bpp);
                            if (x >= aw || y >= ah) {
                                int j;
                                for (j = 0; j < bpp; j++)
                                    if (p[j] != 0xA5)
                                        outside++;
                                continue;
                            }
                            mp_unpack(kind, p, q);
                            for (ch = 0; ch < 3; ch++)
                                got[(((int)area.y0 + y) * REF_W + (int)area.x0 + x) * 3 + ch] = (short)q[ch];
                            if ((bpp == 4 && p[3] != 0) || (kind == MP_555 && (p[1] & 0x80)))
                                wrong++;    /* bits that are not channels */
                        }
                }
            for (i = 0; i < REF_W * REF_H * 3; i++)
                if (got[i] != refs[k][i]) {
                    if (!wrong)
                        printf("  %s, band %dx%d: first difference at %d,%d channel %d: %d, reference %d\n",
                               mp_name(kind), b.w, b.h, i / 3 % REF_W, i / 3 / REF_W, i % 3, got[i], refs[k][i]);
                    wrong++;
                }
            CHECK(wrong == 0, "reference levels");
            CHECK(outside == 0, "band pixels outside the painted area untouched");
            CHECK(mask_get_stats()->missing == 0 && mask_get_stats()->unsupported == 0, "all drawn");
            band_free(&b);
            mask_free();
        }
    }
}

/* Each mask alone over the background, by the rules, under other fill rules. */
static void test_rules(void)
{
    int k, variant, i, x, y;
    for (k = 0; k < 4; k++)
        for (variant = 0; variant < 3; variant++) {
            int kind = kinds[k], bpp = mp_bytes(kind);
            band b;
            sw_drect area;
            long wrong = 0, worst = 0;
            mp_u8 *before;
            mock_reset(displays[k]);
            pal_on = 0;
            mock_dib_round = variant == 1;
            mock_driver_round = variant == 2;
            mock_no_flush = variant == 2;
            mask_init(0);
            band_make(&b, REF_W, REF_H);
            before = (mp_u8 *)malloc((size_t)(b.stride * b.h));
            if (!before || !b.bits)
                exit(3);
            area.x0 = area.y0 = 0;
            area.x1 = REF_W;
            area.y1 = REF_H;
            for (i = 0; i < REF_N; i++) {
                const struct ref_item *it = &ref_items[i];
                sw_drect d, v;
                mask_band mb;
                const mp_ink *ink;
                int fmt = it->fmt == SW_PF_MASK1 ? MP_MASK1 : MP_MASK2;
                sw_u32 st = ((sw_u32)it->w * (fmt == MP_MASK1 ? 1U : 2U) + 31) / 32 * 4;
                /* a background of every level: a fill per pixel would be slow;
                   raw levels are what earlier drawing leaves */
                for (y = 0; y < REF_H; y++)
                    for (x = 0; x < REF_W; x++) {
                        int q[3], ch;
                        mp_u8 *p = bpx(&b, x, y, bpp);
                        for (ch = 0; ch < 3; ch++)
                            q[ch] = (x * 11 + y * 17 + ch * 5 + i) % (1 << mp_channel_bits(kind, ch));
                        p[0] = (mp_u8)((x + y) & 1 ? 0x80 : 0);
                        p[1] = (mp_u8)((x + y) & 1 ? 0x80 : 0);    /* 5-5-5 bit 15 set in half */
                        if (bpp == 4)
                            p[3] = (mp_u8)(x ^ y);
                        mp_pack(kind, p, q);
                    }
                memcpy(before, b.bits, (size_t)(b.stride * b.h));
                if (!place(i, &area, &d, &v))
                    continue;
                mb.dc = b.dc;
                mb.bits = b.bits;
                mb.stride = b.stride;
                mb.h = b.h;
                mb.left = mb.top = 0;
                mask_draw(&mb, &ims[i], ims[i].handle, &d, &v, it->r, it->g, it->b);
                ink = mask_ink(it->r, it->g, it->b);
                for (y = 0; y < REF_H; y++)
                    for (x = 0; x < REF_W; x++) {
                        long o = (long)(b.h - 1 - y) * b.stride + (long)x * bpp;
                        int val = 0, e;
                        if (x >= v.x0 && x < v.x1 && y >= v.y0 && y < v.y1)
                            val = sw_mask_value(it->data + (sw_u32)(y - d.y0) * st, (sw_u8)it->fmt, (sw_u32)(x - d.x0));
                        e = mp_check(ink, fmt, val, before + o, b.bits + o);
                        if (e > worst)
                            worst = e;
                        if (e)
                            wrong++;
                    }
            }
            CHECK(wrong == 0, "rules 1-3, exact");
            if (wrong)
                printf("  %s variant %d: %ld wrong, worst %ld\n", mp_name(kind), variant, wrong, worst);
            CHECK(variant != 2 ? mock_flushes > 0 : mock_flushes == 0, "GdiFlush where exported");
            free(before);
            band_free(&b);
            mask_free();
        }
}

/* The 256-colour palette band: MASK1 by GDI with the fill's index. */
static void test_palette(void)
{
    int s, i, x, y;
    for (s = 0; s < NSPLIT; s++) {
        band b;
        sw_drect area;
        long wrong = 0, outside = 0, stride;
        int bu;
        static unsigned char got[REF_W * REF_H];
        BYTE *px;
        mock_reset(MOCK_PAL8);
        pal_on = 1;
        mask_init(0);
        CHECK(mask_caps() == 1, "palette caps");
        band_make(&b, splits[s].bw, splits[s].bh);
        CHECK(b.bits == 0, "palette band: compatible bitmap");
        px = mock_pixels(b.bm, &stride, &bu);
        for (area.y0 = 0; area.y0 < REF_H; area.y0 += b.h)
            for (area.x0 = 0; area.x0 < REF_W; area.x0 += b.w) {
                mask_band mb;
                int aw, ah;
                area.x1 = area.x0 + b.w < REF_W ? area.x0 + b.w : REF_W;
                area.y1 = area.y0 + b.h < REF_H ? area.y0 + b.h : REF_H;
                aw = (int)(area.x1 - area.x0);
                ah = (int)(area.y1 - area.y0);
                for (y = 0; y < b.h; y++)
                    for (x = 0; x < b.w; x++)
                        px[y * stride + x] = (BYTE)(x < aw && y < ah ? ((area.x0 + x) * 3 + (area.y0 + y) * 5) % 251 : 0xA5);
                mb.dc = b.dc;
                mb.bits = 0;
                mb.stride = 0;
                mb.h = b.h;
                mb.left = (int)area.x0;
                mb.top = (int)area.y0;
                SetViewportOrgEx(b.dc, -(int)area.x0, -(int)area.y0, NULL);
                for (i = 0; i < REF_N; i++) {
                    sw_drect d, v;
                    if (place(i, &area, &d, &v))
                        mask_draw(&mb, &ims[i], ims[i].handle, &d, &v, ref_items[i].r, ref_items[i].g, ref_items[i].b);
                }
                for (y = 0; y < b.h; y++)
                    for (x = 0; x < b.w; x++) {
                        if (x >= aw || y >= ah) {
                            outside += px[y * stride + x] != 0xA5;
                            continue;
                        }
                        got[(area.y0 + y) * REF_W + area.x0 + x] = px[y * stride + x];
                    }
            }
        for (y = 0; y < REF_H; y++)
            for (x = 0; x < REF_W; x++) {
                int o = ref_pal_owner[y * REF_W + x];
                int want = o < 0 ? (x * 3 + y * 5) % 251
                                 : pal_index(ref_items[o].r, ref_items[o].g, ref_items[o].b);
                if (got[y * REF_W + x] != want) {
                    if (!wrong)
                        printf("  palette band %dx%d: first difference at %d,%d: %d, want %d\n", b.w, b.h, x, y,
                               got[y * REF_W + x], want);
                    wrong++;
                }
            }
        CHECK(wrong == 0, "palette band: MASK1 indices, MASK2 untouched");
        CHECK(outside == 0, "palette band: nothing outside the area");
        CHECK(mock_rop_calls > 0 && mask_get_stats()->unsupported > 0, "ROP used, MASK2 counted as not drawable");
        /* one brush per change of colour, not per call */
        CHECK(mask_get_stats()->brushes <= mask_get_stats()->drawn, "brushes");
        if (s == 0) {
            /* the same colour twice: one brush; after a change of drawing
               palette (D-110), a new one */
            unsigned long n0;
            sw_drect d, v;
            mask_band mb;
            area.x0 = area.y0 = 0;
            area.x1 = REF_W;
            area.y1 = REF_H;
            mb.dc = b.dc;
            mb.bits = 0;
            mb.stride = 0;
            mb.h = b.h;
            mb.left = mb.top = 0;
            SetViewportOrgEx(b.dc, 0, 0, NULL);
            place(1, &area, &d, &v);
            mask_draw(&mb, &ims[1], ims[1].handle, &d, &v, 9, 9, 9);
            n0 = mask_get_stats()->brushes;
            mask_draw(&mb, &ims[1], ims[1].handle, &d, &v, 9, 9, 9);
            CHECK(mask_get_stats()->brushes == n0, "brush reused for the same colour");
            serial++;
            mask_draw(&mb, &ims[1], ims[1].handle, &d, &v, 9, 9, 9);
            CHECK(mask_get_stats()->brushes == n0 + 1, "brush made again after a palette change");
        }
        band_free(&b);
        mask_free();
    }
    /* no identity palette: nothing drawn */
    mock_reset(MOCK_PAL8);
    pal_on = 0;
    mask_init(0);
    CHECK(mask_caps() == 0, "palette inactive: no caps");
    {
        band b;
        mask_band mb;
        sw_drect area, d, v;
        band_make(&b, REF_W, REF_H);
        area.x0 = area.y0 = 0;
        area.x1 = REF_W;
        area.y1 = REF_H;
        mb.dc = b.dc;
        mb.bits = 0;
        mb.stride = 0;
        mb.h = b.h;
        mb.left = mb.top = 0;
        place(1, &area, &d, &v);
        mask_draw(&mb, &ims[1], ims[1].handle, &d, &v, 1, 2, 3);
        CHECK(mock_rop_calls == 0 && mask_get_stats()->unsupported == 1, "not drawn, counted");
        band_free(&b);
    }
    mask_free();
}

/* A mask not held, without pixels to draw, or a non-mask resource: nothing changes. */
static void test_missing(void)
{
    band b;
    mask_band mb;
    sw_drect area, d, v;
    sw_image im;
    mp_u8 *copy;
    mock_reset(MOCK_565);
    pal_on = 0;
    mask_init(0);
    band_make(&b, REF_W, REF_H);
    memset(b.bits, 0x3C, (size_t)(b.stride * b.h));
    copy = (mp_u8 *)malloc((size_t)(b.stride * b.h));
    if (!copy)
        exit(3);
    memcpy(copy, b.bits, (size_t)(b.stride * b.h));
    area.x0 = area.y0 = 0;
    area.x1 = REF_W;
    area.y1 = REF_H;
    mb.dc = b.dc;
    mb.bits = b.bits;
    mb.stride = b.stride;
    mb.h = b.h;
    mb.left = mb.top = 0;
    place(0, &area, &d, &v);
    mask_draw(&mb, 0, ims[0].handle, &d, &v, 0, 0, 0);
    im = ims[0];
    im.status = SW_IS_FAILED;      /* a held mask with no pixels to draw (sw_paint_get) */
    mask_draw(&mb, &im, 0, &d, &v, 0, 0, 0);
    im = ims[0];
    im.handle = 0;
    mask_draw(&mb, &im, im.handle, &d, &v, 0, 0, 0);
    im = ims[0];
    im.format = SW_PF_RGB555;
    mask_draw(&mb, &im, im.handle, &d, &v, 0, 0, 0);
    CHECK(!memcmp(copy, b.bits, (size_t)(b.stride * b.h)), "nothing drawn");
    CHECK(mask_get_stats()->missing == 4 && mask_get_stats()->drawn == 0, "counted as not held");
    /* an empty part draws nothing and counts nothing */
    v.x1 = v.x0;
    mask_draw(&mb, &ims[0], ims[0].handle, &d, &v, 0, 0, 0);
    CHECK(mask_get_stats()->drawn == 0 && !memcmp(copy, b.bits, (size_t)(b.stride * b.h)), "empty part");
    free(copy);
    band_free(&b);
    mask_free();
}

/* WM_DISPLAYCHANGE as draw.c handles it: everything freed, made again. */
static void test_display_change(void)
{
    static const int seq[5] = { MOCK_565, MOCK_PAL8, MOCK_24, MOCK_16_OTHER, MOCK_555 };
    static const int caps[5] = { 3, 1, 3, 0, 3 };
    unsigned long both = SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP);
    int i;
    mock_reset(MOCK_565);
    pal_on = 1;
    for (i = 0; i < 5; i++) {
        band b;
        mock_display = seq[i];      /* the display changes under live state */
        if (i)
            mask_free();
        CHECK(mock_live_objs == 0 && mock_live_dcs == 0, "nothing left after mask_free and the band");
        mask_init(0);
        CHECK(mask_caps() == caps[i], "caps after the change");
        CHECK(mask_session_ok(both, mask_caps()) == (caps[i] == 3), "renegotiate unless both drawable");
        band_make(&b, 32, 4);
        CHECK((b.bits != 0) == (caps[i] == 3), "band kind");
        if (b.bits) {
            mask_band mb;
            sw_drect area, d, v;
            area.x0 = area.y0 = 0;
            area.x1 = 32;
            area.y1 = 4;
            mb.dc = b.dc;
            mb.bits = b.bits;
            mb.stride = b.stride;
            mb.h = b.h;
            mb.left = mb.top = 0;
            if (place(0, &area, &d, &v))
                mask_draw(&mb, &ims[0], ims[0].handle, &d, &v, 255, 255, 255);
            CHECK(mask_get_stats()->drawn == 1, "drawn after the change");
        }
        band_free(&b);
    }
    mask_free();
    pal_on = 0;
}

int main(int argc, char **argv)
{
    int i;
    verbose = argc > 1;
    (void)argv;
    make_images();
    test_detect();
    test_session();
    test_inks();
    test_reference();
    test_rules();
    test_palette();
    test_missing();
    test_display_change();
    mock_reset(MOCK_565);   /* fails if anything is left */
    for (i = 0; i < REF_N; i++)
        free(imdata[i]);
    printf("test_mask: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
