/* Splitweb Win32 client, test mode: coverage-mask checks (D-117).
 *
 * Every check reads the band's own pixels in memory (the DIB section's bits,
 * or the raw indices of the palette band) and writes nothing to disk:
 *   mask                 state and counters
 *   mask verify          the current document: each visible mask, band by
 *                        band, against the paint just before it (rules 1-3
 *                        of 9.9.5, the clip; overlaps and later records
 *                        included), and the area outside masks unchanged
 *   mask blit N          band transfer time to the window, the band against
 *                        a compatible bitmap (N x 10 viewports each)
 *   mask selftest        synthetic masks over solid fills on the real band:
 *                        every coverage value, odd alignments, clipping,
 *                        drawing in parts against drawing whole
 *   mask on | off        draw masks or not (timings with "paint N")
 *   mask mark            counters from now
 *   mask expect drawn | none   masks drawn since the mark, or none drawn
 *   mask force N | auto  renderer caps as if the display allowed N (0-3)
 *   mask display         the WM_DISPLAYCHANGE path, without a real change */
#include <string.h>
#include "sw_win.h"
#include "pal.h"

static mask_stats mark;

static char *word(char **p)
{
    char *s = *p, *a;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return 0;
    a = s;
    while (*s && *s != ' ' && *s != '\t')
        s++;
    if (*s)
        *s++ = 0;
    *p = s;
    return a;
}

/* bytes per pixel of the band, 0 if masks are never drawn in it */
static int band_bpp(void)
{
    if (G.band_bits)
        return mp_bytes(mask_kind());
    if (G.bpp == 8 && pal_active())
        return 1;
    return 0;
}

static unsigned long band_bst(void)
{
    return G.band_bits ? (unsigned long)G.band_stride : ((unsigned long)G.band_w + 1) & ~1UL;
}

/* rows [0, n) of the band, raw, top row first */
static void band_raw(sw_u8 *buf, int n)
{
    unsigned long bst = band_bst();
    int j;
    if (G.band_bits) {
        mask_flush();
        for (j = 0; j < n; j++)
            memcpy(buf + (unsigned long)j * bst, G.band_bits + (long)(G.band_h - 1 - j) * G.band_stride, bst);
    } else {
        GetBitmapBits(G.band, (LONG)(bst * (unsigned long)n), buf);
    }
}

/* the pixel a fill of the colour gives, at band pixel (0, 0) */
static void fill_pixel(int r, int g, int b, sw_u8 *out)
{
    sw_u8 raw[4];
    draw_test_fill(0, 0, 1, 1, r, g, b);
    if (G.band_bits) {
        mask_flush();
        memcpy(out, G.band_bits + (long)(G.band_h - 1) * G.band_stride, (size_t)band_bpp());
    } else {
        GetBitmapBits(G.band, 2, raw);
        out[0] = raw[0];
    }
}

/* One mask pixel: 0 ok, else 1. worst: largest level error. */
static int check_px(const mp_ink *ink, int format, int v, const sw_u8 *before, const sw_u8 *after,
                    const sw_u8 *fillpx, int bp, int *worst, unsigned long *unsup)
{
    int e;
    if (bp == 1) {
        /* palette band: MASK1 only; v = 1 is the fill's index */
        if (format == MP_MASK2) {
            (*unsup)++;
            return before[0] != after[0];
        }
        return v ? after[0] != fillpx[0] : after[0] != before[0];
    }
    e = mp_check(ink, format, v, before, after);
    if (e == 99)
        return 1;
    if (e > *worst)
        *worst = e;
    if (v == (format == MP_MASK1 ? 1 : 3) && memcmp(after, fillpx, (size_t)bp))
        return 1;      /* the ink is not this band's fill */
    return e > 1;
}

/* ------------------------------------------------------------ verify */

#define VMAX 160

/* Every visible mask of the document, band by band. Each mask k is checked
 * against what lies under it: the band painted up to just before k, then up
 * to and including k (draw_area's test stop). The difference is k's effect
 * alone, whatever masks it overlaps and whatever is painted over it later
 * (pixels covered later are not in these two paints). Separately, a paint
 * without masks and one with them must agree outside every mask. */
static void verify(void)
{
    const sw_doc *doc = G.s ? sw_session_document(G.s) : 0;
    unsigned long bst = band_bst(), pixels = 0, unsup = 0, nb = bst * (unsigned long)G.band_h;
    long bad = 0, outside = 0, overlapping = 0, missing = 0, masks = 0, more = 0;
    int bp = band_bpp(), worst = 0, y, x0;
    sw_u8 *a, *b, *map;
    static const sw_rec *rec_k[VMAX];
    static sw_drect dk[VMAX], vk[VMAX];
    if (!doc) {
        log_line("mask verify: no document");
        G.skipped++;
        return;
    }
    if (!bp) {
        log_line("mask verify: skipped, masks are not drawn on this display");
        G.skipped++;
        return;
    }
    a = (sw_u8 *)mem_alloc(0, nb);
    b = (sw_u8 *)mem_alloc(0, nb);
    map = (sw_u8 *)mem_alloc(0, (unsigned long)G.band_w * (unsigned long)G.band_h);
    if (!a || !b || !map) {
        mem_free(0, a, nb);
        mem_free(0, b, nb);
        mem_free(0, map, (unsigned long)G.band_w * (unsigned long)G.band_h);
        test_fail("mask verify: no memory for the band copies");
        return;
    }
    for (y = 0; y < G.vh; y += G.band_h) {
        int n = G.vh - y < G.band_h ? G.vh - y : G.band_h;
        for (x0 = 0; x0 < G.vw; x0 += G.band_w) {
            int w = G.vw - x0 < G.band_w ? G.vw - x0 : G.band_w, k, l, nm = 0, i, j;
            RECT ar;
            const sw_rec *rec;
            sw_iter it;
            ar.left = x0;
            ar.top = y;
            ar.right = x0 + w;
            ar.bottom = y + n;
            memset(map, 0, (size_t)((unsigned long)G.band_w * (unsigned long)n));
            draw_begin(&ar);       /* the area's images, as a paint has them */
            for (rec = sw_doc_first(doc, &it); rec; rec = sw_doc_next(&it)) {
                sw_drect d, v;
                if (rec->type != SW_REC_MASK || !draw_mask_place(rec, &ar, &d, &v))
                    continue;
                for (j = (int)v.y0; j < v.y1; j++)
                    memset(map + (unsigned long)(j - y) * G.band_w + (v.x0 - x0), 1, (size_t)(v.x1 - v.x0));
                if (nm < VMAX) {
                    rec_k[nm] = rec;
                    dk[nm] = d;
                    vk[nm] = v;
                    nm++;
                } else {
                    more++;     /* not checked; its pixels are not "outside" either */
                }
            }
            /* outside every mask: masks change nothing */
            G.mask_off = 1;
            draw_area(&ar);
            band_raw(a, n);
            G.mask_off = 0;
            draw_area(&ar);
            band_raw(b, n);
            for (j = 0; j < n; j++)
                for (i = 0; i < w; i++) {
                    unsigned long o = (unsigned long)j * bst + (unsigned long)i * bp;
                    if (!map[(unsigned long)j * G.band_w + i] && memcmp(a + o, b + o, (size_t)bp)) {
                        if (!outside)
                            log_line("mask verify: pixel %d,%d outside every mask changed", x0 + i, y + j);
                        outside++;
                    }
                }
            for (k = 0; k < nm; k++) {
                const sw_rec_mask *mb = (const sw_rec_mask *)sw_rec_body(rec_k[k]);
                const sw_image *im;
                const sw_u8 *pix = (const sw_u8 *)draw_pixels(mb->image_id, &im);
                const mp_ink *ink = 0;
                sw_u8 fillpx[4];
                sw_drect d = dk[k], v = vk[k];
                sw_u32 mst;
                int fmt;
                if (!im || !pix) {
                    missing++;
                    continue;
                }
                for (l = 0; l < k; l++)
                    if (vk[l].x0 < v.x1 && v.x0 < vk[l].x1 && vk[l].y0 < v.y1 && v.y0 < vk[l].y1) {
                        overlapping++;
                        break;
                    }
                masks++;
                G.paint_stop = rec_k[k];
                G.paint_stop_incl = 0;
                draw_area(&ar);
                band_raw(a, n);
                G.paint_stop_incl = 1;
                draw_area(&ar);
                band_raw(b, n);
                G.paint_stop = 0;
                fmt = im->format == SW_PF_MASK1 ? MP_MASK1 : MP_MASK2;
                mst = ((sw_u32)im->width * (fmt == MP_MASK1 ? 1U : 2U) + 31) / 32 * 4;
                if (G.band_bits)
                    ink = mask_ink(mb->r, mb->g, mb->b);
                /* the fill of this colour (rule 2), then the pixels */
                fill_pixel(mb->r, mb->g, mb->b, fillpx);
                for (j = (int)v.y0; j < v.y1; j++) {
                    const sw_u8 *mrow = pix + (sw_u32)(im->height - 1 - (j - d.y0)) * mst;
                    for (i = (int)v.x0; i < v.x1; i++) {
                        unsigned long o = (unsigned long)(j - y) * bst + (unsigned long)(i - x0) * bp;
                        int val = mp_value(mrow, fmt, (mp_u32)(i - d.x0));
                        pixels++;
                        if (check_px(ink, fmt, val, a + o, b + o, fillpx, bp, &worst, &unsup)) {
                            if (!bad)
                                log_line("mask verify: first wrong pixel at %d,%d (value %d, mask %lu)", i, j, val,
                                         (unsigned long)mb->image_id);
                            bad++;
                        }
                    }
                }
            }
            draw_end();
        }
    }
    G.paint_stop = 0;
    mem_free(0, a, nb);
    mem_free(0, b, nb);
    mem_free(0, map, (unsigned long)G.band_w * (unsigned long)G.band_h);
    InvalidateRect(G.view, NULL, FALSE);
    log_line("mask verify: %ld mask parts checked (%lu pixels; %ld over earlier masks), worst level error %d, "
             "%ld wrong, %ld changed outside, %ld not held, %ld past the list, %lu MASK2 pixels not drawable here",
             masks, pixels, overlapping, worst, bad, outside, missing, more, unsup);
    if (bad || outside || more)
        test_fail("mask verify: wrong or unchecked pixels");
}

/* The band's transfer to the window: the whole viewport band by band, from
 * the band (a DIB section where masks are composed, D-117) and from a
 * compatible bitmap of the same size, n times each; then a repaint. */
static void blit(int n)
{
    HDC wdc = GetDC(G.view), tdc = CreateCompatibleDC(wdc);
    HBITMAP tbm = (HBITMAP)gdi_new(CreateCompatibleBitmap(wdc, G.band_w, G.band_h)), old = 0;
    unsigned long us_band, us_ddb, bands = 0;
    LONGLONG t;
    int i, y, x;
    if (n < 1)
        n = 1;
    if (!wdc || !tdc || !tbm) {
        if (tdc)
            DeleteDC(tdc);
        gdi_delete(tbm);
        if (wdc)
            ReleaseDC(G.view, wdc);
        test_fail("mask blit: no DC or bitmap");
        return;
    }
    old = (HBITMAP)SelectObject(tdc, tbm);
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    mask_flush();
    t = clock_now();
    for (i = 0; i < n; i++)
        for (y = 0; y < G.vh; y += G.band_h)
            for (x = 0; x < G.vw; x += G.band_w) {
                BitBlt(wdc, x, y, G.vw - x < G.band_w ? G.vw - x : G.band_w, G.vh - y < G.band_h ? G.vh - y : G.band_h,
                       G.memdc, 0, 0, SRCCOPY);
                bands++;
            }
    mask_flush();
    us_band = clock_us(t);
    t = clock_now();
    for (i = 0; i < n; i++)
        for (y = 0; y < G.vh; y += G.band_h)
            for (x = 0; x < G.vw; x += G.band_w)
                BitBlt(wdc, x, y, G.vw - x < G.band_w ? G.vw - x : G.band_w, G.vh - y < G.band_h ? G.vh - y : G.band_h,
                       tdc, 0, 0, SRCCOPY);
    mask_flush();
    us_ddb = clock_us(t);
    SelectObject(tdc, old);
    DeleteDC(tdc);
    gdi_delete(tbm);
    ReleaseDC(G.view, wdc);
    log_line("mask blit: viewport %dx%d in %lu bands of %dx%d; per viewport: band (%s) %lu us, compatible bitmap %lu us",
             G.vw, G.vh, bands / (unsigned long)n, G.band_w, G.band_h,
             G.band_bits ? mp_name(mask_kind()) : "compatible bitmap", us_band / (unsigned long)n,
             us_ddb / (unsigned long)n);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
}

/* ---------------------------------------------------------- selftest */

#define SW_ 45
#define SH_ 6

static sw_u8 m1bits[SH_ * 8], m2bits[SH_ * 12];

static void make_masks(sw_image *i1, sw_image *i2)
{
    int x, y;
    sw_u32 s1 = (SW_ + 31) / 32 * 4, s2 = (2 * SW_ + 31) / 32 * 4;
    memset(m1bits, 0, sizeof(m1bits));
    memset(m2bits, 0, sizeof(m2bits));
    for (y = 0; y < SH_; y++)
        for (x = 0; x < SW_; x++) {
            /* stored as the sink stores: bottom-up */
            sw_u8 *r1 = m1bits + (SH_ - 1 - y) * s1, *r2 = m2bits + (SH_ - 1 - y) * s2;
            if ((x * 7 + y * 3) % 5 < 2)
                r1[x / 8] = (sw_u8)(r1[x / 8] | (0x80 >> (x % 8)));
            r2[x / 4] = (sw_u8)(r2[x / 4] | (((x + 2 * y) & 3) << (6 - 2 * (x % 4))));
        }
    memset(i1, 0, sizeof(*i1));
    memset(i2, 0, sizeof(*i2));
    i1->width = i2->width = SW_;
    i1->height = i2->height = SH_;
    i1->format = SW_PF_MASK1;
    i2->format = SW_PF_MASK2;
    i1->handle = m1bits;
    i2->handle = m2bits;
    i1->decoded_size = i1->encoded_size = i1->filled = s1 * SH_;
    i2->decoded_size = i2->encoded_size = i2->filled = s2 * SH_;
    i1->status = i2->status = SW_IS_AVAILABLE;
    i1->state = i2->state = SW_IMG_LIVE;
}

static void selftest(void)
{
    static const sw_u8 bg[5][3] = { { 255, 255, 255 }, { 0, 0, 0 }, { 128, 128, 128 }, { 200, 30, 90 }, { 17, 240, 130 } };
    static const sw_u8 fg[5][3] = { { 0, 0, 0 }, { 0, 0, 238 }, { 255, 0, 0 }, { 255, 255, 255 }, { 123, 45, 67 } };
    static const int xoff[3] = { 3, 8, 13 };
    unsigned long bst = band_bst(), pixels = 0, unsup = 0, cases = 0;
    long bad = 0, outside = 0, parts = 0;
    int bp = band_bpp(), worst = 0, gi, ci, f, xo, rows = SH_ + 2;
    sw_image im[2];
    sw_u8 *a, *b, *c;
    mask_band mb;
    if (!bp) {
        log_line("mask selftest: skipped, masks are not drawn on this display");
        G.skipped++;
        return;
    }
    if (G.band_h < rows || G.band_w < 13 + SW_ + 1) {
        log_line("mask selftest: skipped, the band is too small");
        G.skipped++;
        return;
    }
    make_masks(&im[0], &im[1]);
    a = (sw_u8 *)mem_alloc(0, bst * (unsigned long)rows);
    b = (sw_u8 *)mem_alloc(0, bst * (unsigned long)rows);
    c = (sw_u8 *)mem_alloc(0, bst * (unsigned long)rows);
    if (!a || !b || !c) {
        mem_free(0, a, bst * (unsigned long)rows);
        mem_free(0, b, bst * (unsigned long)rows);
        mem_free(0, c, bst * (unsigned long)rows);
        test_fail("mask selftest: no memory");
        return;
    }
    mb.dc = G.memdc;
    mb.bits = G.band_bits;
    mb.stride = G.band_stride;
    mb.h = G.band_h;
    mb.left = mb.top = 0;
    for (gi = 0; gi < 5; gi++)
        for (ci = 0; ci < 5; ci++)
            for (f = 0; f < 2; f++)
                for (xo = 0; xo < 3; xo++) {
                    const sw_image *m = &im[f];
                    const mp_ink *ink = G.band_bits ? mask_ink(fg[ci][0], fg[ci][1], fg[ci][2]) : 0;
                    int fmt = f ? MP_MASK2 : MP_MASK1, i, j;
                    sw_drect d, v, v1, v2;
                    sw_u8 fillpx[4];
                    d.x0 = xoff[xo];
                    d.y0 = 1;
                    d.x1 = d.x0 + SW_;
                    d.y1 = d.y0 + SH_;
                    v = d;
                    v.x0 += 2;      /* clipped: two columns on the left, one on the right */
                    v.x1 -= 1;
                    v1 = v2 = v;
                    v1.y1 = v.y0 + 2;
                    v2.y0 = v1.y1;
                    cases++;
                    /* drawn whole */
                    draw_test_fill(0, 0, G.band_w, rows, bg[gi][0], bg[gi][1], bg[gi][2]);
                    band_raw(a, rows);
                    SetViewportOrgEx(G.memdc, 0, 0, NULL);
                    mask_draw(&mb, m, m->handle, &d, &v, fg[ci][0], fg[ci][1], fg[ci][2]);
                    band_raw(c, rows);
                    /* drawn in two parts, as two bands would */
                    draw_test_fill(0, 0, G.band_w, rows, bg[gi][0], bg[gi][1], bg[gi][2]);
                    SetViewportOrgEx(G.memdc, 0, 0, NULL);
                    mask_draw(&mb, m, m->handle, &d, &v1, fg[ci][0], fg[ci][1], fg[ci][2]);
                    mask_draw(&mb, m, m->handle, &d, &v2, fg[ci][0], fg[ci][1], fg[ci][2]);
                    band_raw(b, rows);
                    if (memcmp(b, c, (size_t)(bst * (unsigned long)rows)))
                        parts++;
                    fill_pixel(fg[ci][0], fg[ci][1], fg[ci][2], fillpx);
                    for (j = 0; j < rows; j++)
                        for (i = 0; i < G.band_w; i++) {
                            unsigned long o = (unsigned long)j * bst + (unsigned long)i * bp;
                            if (i >= v.x0 && i < v.x1 && j >= v.y0 && j < v.y1) {
                                const sw_u8 *mrow = m1bits;
                                int val;
                                sw_u32 mst = ((sw_u32)SW_ * (f ? 2U : 1U) + 31) / 32 * 4;
                                mrow = (const sw_u8 *)m->handle + (sw_u32)(SH_ - 1 - (j - d.y0)) * mst;
                                val = mp_value(mrow, fmt, (mp_u32)(i - d.x0));
                                pixels++;
                                if (check_px(ink, fmt, val, a + o, b + o, fillpx, bp, &worst, &unsup)) {
                                    if (!bad)
                                        log_line("mask selftest: first wrong pixel: background %d, colour %d, %s, "
                                                 "offset %d, at %d,%d, value %d", gi, ci, f ? "MASK2" : "MASK1",
                                                 xoff[xo], i, j, val);
                                    bad++;
                                }
                            } else if (memcmp(a + o, b + o, (size_t)bp)) {
                                outside++;
                            }
                        }
                }
    mem_free(0, a, bst * (unsigned long)rows);
    mem_free(0, b, bst * (unsigned long)rows);
    mem_free(0, c, bst * (unsigned long)rows);
    InvalidateRect(G.view, NULL, FALSE);
    log_line("mask selftest: %s band, %lu cases, %lu pixels, worst level error %d, %ld wrong, %ld changed outside "
             "the clip, %ld differ in parts and whole, %lu MASK2 pixels not drawable here",
             G.band_bits ? mp_name(mask_kind()) : "palette", cases, pixels, worst, bad, outside, parts, unsup);
    if (bad || outside || parts)
        test_fail("mask selftest: wrong pixels");
}

/* ------------------------------------------------------------ command */

static void state(void)
{
    const mask_stats *s = mask_get_stats();
    log_line("mask: band %s, caps %d%s, masks %s; drawn %lu, not held %lu, not drawable %lu, pixels %lu, "
             "inks %lu read / %lu reused, brushes %lu", G.band_bits ? mp_name(mask_kind()) : "compatible bitmap",
             mask_caps(), mask_test_forced() >= 0 ? " (forced)" : "", G.mask_off ? "off" : "on", s->drawn,
             s->missing, s->unsupported, s->pixels, s->ink_misses, s->ink_hits, s->brushes);
}

void test_mask_cmd(char *p)
{
    char *w = word(&p);
    if (!w) {
        state();
    } else if (!lstrcmpA(w, "verify")) {
        UpdateWindow(G.view);
        verify();
    } else if (!lstrcmpA(w, "selftest")) {
        selftest();
    } else if (!lstrcmpA(w, "on") || !lstrcmpA(w, "off")) {
        G.mask_off = !lstrcmpA(w, "off");
        InvalidateRect(G.view, NULL, FALSE);
        log_line("mask: drawing %s", w);
    } else if (!lstrcmpA(w, "mark")) {
        mark = *mask_get_stats();
    } else if (!lstrcmpA(w, "expect")) {
        const mask_stats *s = mask_get_stats();
        char *e = word(&p);
        unsigned long drawn = s->drawn - mark.drawn;
        state();
        if (e && !lstrcmpA(e, "drawn") && drawn == 0)
            test_fail("mask expect: no mask drawn since the mark");
        else if (e && !lstrcmpA(e, "none") && drawn != 0)
            test_fail("mask expect: masks drawn since the mark");
    } else if (!lstrcmpA(w, "force")) {
        char *e = word(&p);
        mask_test_force(!e || !lstrcmpA(e, "auto") ? -1 : (e[0] - '0') & 3);
        log_line("mask: caps %d%s", mask_caps(), mask_test_forced() >= 0 ? " (forced)" : "");
    } else if (!lstrcmpA(w, "blit")) {
        char *e = word(&p);
        int k = 0;
        while (e && *e >= '0' && *e <= '9' && k < 1000)
            k = k * 10 + (*e++ - '0');
        blit(k > 0 ? k * 10 : 10);
    } else if (!lstrcmpA(w, "display")) {
        if (!draw_display_changed("test"))
            test_fail("mask display: the drawing resources were not made again");
        state();
    } else {
        log_line("mask: unknown subcommand %s", w);
        G.errors++;
    }
}
