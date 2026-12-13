/* Splitweb Win32 client: banded GDI drawing (D-079).
 *
 * One compatible bitmap of the screen width, in a memory DC, with a band
 * height chosen so that it fits the profile's drawing-buffer cap. A paint
 * draws the update rectangle band by band and copies each band to the
 * viewport, so every pixel reaches the screen once.
 *
 * Within a band, GDI coordinates are viewport coordinates (the memory DC's
 * origin is moved to the band). Every rectangle is intersected with the band
 * before a GDI call, so device coordinates stay far within the 16 bits of
 * Windows 9x GDI. Fills use ExtTextOut(ETO_OPAQUE): no brushes. Text goes
 * through the library's text cursor in pieces of SWW_TEXT_PIECE characters
 * (D-077). Images are the sink's bottom-up DIBs, drawn by row slices.
 *
 * On 256-colour palette displays (pal.c, D-108) solid colours are palette
 * indices, and PAL8 images use an index table only while the session declared
 * the identity palette and its correspondence is verified; otherwise the
 * colours the session declared. Elsewhere colours are plain RGB, as before.
 *
 * Coverage masks (mask.c, D-117): on a direct-colour display in a format the
 * client composes in, the band is a DIB section in that format, and masks are
 * composed into its pixels; on the palette display MASK1 is drawn by GDI. */
#include <string.h>
#include "sw_win.h"
#include "pal.h"
#include "sstretch.h"

typedef char sww_check_int[(sizeof(sw_i32) == sizeof(INT)) ? 1 : -1];

static struct {
    BITMAPINFOHEADER h;
    RGBQUAD pal[256];
} bmi;

static struct {
    BITMAPINFOHEADER h;
    WORD idx[256];
} ibmi;     /* PAL8 through the index table (DIB_PAL_COLORS) */

static RGBQUAD pal8[256];       /* the stand-in palette (D-079) */
static RGBQUAD sess_pal[256];   /* the palette the current session declared */
static int sess_ident;          /* it is the identity palette ... */
static unsigned long sess_gen;  /* ... of this generation */
static unsigned long sess_serial = 1;   /* changes with sess_pal: the software stretch's palette table follows it */

static void sess_changed(void)
{
    if (++sess_serial == 0)
        sess_serial = 1;
}

static void to_quads(RGBQUAD *q, const pc_rgb *c)
{
    int i;
    for (i = 0; i < 256; i++) {
        q[i].rgbRed = c[i].r;
        q[i].rgbGreen = c[i].g;
        q[i].rgbBlue = c[i].b;
        q[i].rgbReserved = 0;
    }
}

/* The palette of the session's PAL8 images: the identity palette (network
 * sessions on a palette display) or the stand-in (local fixtures, and every
 * other case). */
void draw_session_palette(int identity)
{
    sess_ident = identity && pal_active();
    sess_gen = sess_ident ? pal_generation() : 0;
    if (sess_ident)
        to_quads(sess_pal, pal_entries());
    else
        memcpy(sess_pal, pal8, sizeof(pal8));
    sess_changed();
}

/* The PALETTE to declare in HELLO (or, for a fixture, the stand-in it was
 * generated for), 3 bytes per entry; makes it the session's palette. Returns
 * 1 for the identity palette, 0 for the stand-in. */
int draw_declare_palette(sw_u8 *rgb, int identity)
{
    int i;
    draw_session_palette(identity);
    for (i = 0; i < 256; i++) {
        rgb[3 * i] = sess_pal[i].rgbRed;
        rgb[3 * i + 1] = sess_pal[i].rgbGreen;
        rgb[3 * i + 2] = sess_pal[i].rgbBlue;
    }
    return sess_ident;
}

/* PC_TABLE_INDEX or PC_TABLE_COLOURS: how PAL8 images are drawn now. */
int draw_pal8_table(void)
{
    return pc_table(sess_ident, sess_gen, pal_generation(), pal_verified());
}

/* Tests: the session's PAL8 colours. */
void draw_session_colours(pc_rgb *out)
{
    int i;
    for (i = 0; i < 256; i++) {
        out[i].r = sess_pal[i].rgbRed;
        out[i].g = sess_pal[i].rgbGreen;
        out[i].b = sess_pal[i].rgbBlue;
    }
}

/* software stretching (D-167): its state; the drawing itself is next to blit_dib */
static int ss_band;                   /* the band's strip format: 0 (none), 16 or 24; set by draw_init */
static ss_ws ssw;                     /* the renderer's workspace */
static int ss_gdi;                    /* tests: "stretch gdi", and the diagnostics of the GDI path */
static int ss_mut;                    /* tests (ssdiff): 1 row origin lost, 2 column origin lost, 3 row + 1 */
static unsigned ss_fail_next;         /* tests: the next n workspace allocations fail */
static struct {
    unsigned long draws, pixels, strips, gdi_nows, gdi_geom, injected;
} ssc;

static void *ss_alloc(void *user, sw_u32 n)
{
    void *p;
    (void)user;
    if (ss_fail_next) {
        ss_fail_next--;
        ssc.injected++;
        return 0;
    }
    p = HeapAlloc(G.heap, 0, n);
    if (!p) {
        G.heap_fail++;
        return 0;
    }
    G.heap_live += (unsigned long)n;
    if (G.heap_live > G.heap_peak)
        G.heap_peak = G.heap_live;
    G.heap_count++;
    return p;
}

static void ss_free(void *user, void *p, sw_u32 n)
{
    (void)user;
    HeapFree(G.heap, 0, p);
    G.heap_live -= (unsigned long)n;
}

void draw_stretch_release(void)
{
    ss_ws_release(&ssw, ss_free, 0);
}

/* ------------------------------------------------------------ GDI objects */

HGDIOBJ gdi_new(HGDIOBJ o)
{
    if (o) {
        G.gdi_live++;
        G.gdi_created++;
        if (G.gdi_live > G.gdi_peak)
            G.gdi_peak = G.gdi_live;
    }
    return o;
}

void gdi_delete(HGDIOBJ o)
{
    if (o && DeleteObject(o))
        G.gdi_live--;
}

/* The stand-in PAL8 palette of the reference client (refclient/splitweb/
 * palette.py). Local fixtures are generated for it. */
static void make_palette(void)
{
    pc_rgb c[256];
    pc_standin(c, 0);
    to_quads(pal8, c);
}

/* A 16-bit source in the 5-6-5 layout: BI_BITFIELDS with the three masks where the colour table
   would be (the header is followed by them; the table area of the caller's structure holds them). */
static void set_bitfields565(BITMAPINFOHEADER *h, RGBQUAD *masks)
{
    DWORD *m = (DWORD *)masks;
    h->biCompression = BI_BITFIELDS;
    m[0] = 0xF800UL;
    m[1] = 0x07E0UL;
    m[2] = 0x001FUL;
}

/* The 5-6-5 DIB path, verified once on this display before a session asks for RGB565 (D6.1): the band
   is a 5-6-5 DIB section whose bits can be read directly (not through GetDIBits, which failed on one
   driver), a 5-6-5 BITFIELDS source is drawn into it at 1:1 and at 2:1 with the calls draw_image
   makes, and every destination pixel must be exactly the source pixel. The area is first filled with
   a sentinel so that a call that draws nothing cannot pass. A stretch that is not an integer ratio
   must only produce source colours. Returns 1 when all of it holds. */
static int native565_check(void)
{
    static const WORD src[8] = {            /* 4 x 2, top row first: red, green, blue, white / black, grey, g+1, mixed */
        0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000, 0x8410, 0x8430, 0xA2D5
    };
    struct { BITMAPINFOHEADER h; DWORD m[3]; } bi;
    WORD rows[8];                           /* the source bottom-up: row 1 first */
    int x, y, ok = 1, why = 0;
    if (!G.band_bits || mask_kind() != MP_565 || G.band_w < 16 || G.band_h < 8 || G.band_stride < 32)
        return 0;
    memset(&bi, 0, sizeof(bi));
    bi.h.biSize = sizeof(BITMAPINFOHEADER);
    bi.h.biWidth = 4;
    bi.h.biHeight = 2;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 16;
    set_bitfields565(&bi.h, (RGBQUAD *)bi.m);
    for (x = 0; x < 4; x++) {
        rows[x] = src[4 + x];
        rows[4 + x] = src[x];
    }
    /* the band: row y (0 = top) is at band_bits + (band_h - 1 - y) * band_stride */
#define BAND_PX(px, py) (*(WORD *)((unsigned char *)G.band_bits + (long)(G.band_h - 1 - (py)) * G.band_stride + 2L * (px)))
    for (y = 0; y < 8; y++)
        for (x = 0; x < 16; x++)
            BAND_PX(x, y) = 0x5A5A;
    SelectClipRgn(G.memdc, NULL);
    if (SetDIBitsToDevice(G.memdc, 0, 0, 4, 2, 0, 0, 0, 2, rows, (BITMAPINFO *)&bi, DIB_RGB_COLORS) != 2)
        why = 1;
    for (y = 0; y < 2 && !why; y++)
        for (x = 0; x < 4; x++)
            if (BAND_PX(x, y) != src[y * 4 + x])
                why = 2;
    if (!why) {
        if (StretchDIBits(G.memdc, 8, 0, 8, 4, 0, 0, 4, 2, rows, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) <= 0)
            why = 3;
        for (y = 0; y < 4 && !why; y++)
            for (x = 0; x < 8; x++)
                if (BAND_PX(8 + x, y) != src[(y / 2) * 4 + x / 2])
                    why = 4;
    }
    if (!why) {
        /* 4 x 2 into 6 x 3 (nearest, as GDI chooses): only source colours may appear, and the corners are the source's */
        if (StretchDIBits(G.memdc, 0, 4, 6, 3, 0, 0, 4, 2, rows, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY) <= 0)
            why = 5;
        for (y = 0; y < 3 && !why; y++)
            for (x = 0; x < 6; x++) {
                int k, found = 0;
                for (k = 0; k < 8; k++)
                    if (BAND_PX(x, 4 + y) == src[k])
                        found = 1;
                if (!found)
                    why = 6;
            }
        if (!why && (BAND_PX(0, 4) != src[0] || BAND_PX(5, 6) != src[7]))
            why = 7;
    }
    if (!why && BAND_PX(7, 3) != 0x5A5A)
        why = 8;                            /* outside every draw: still the sentinel */
#undef BAND_PX
    if (why)
        ok = 0;
    if (ok)
        log_line("drawing: 5-6-5 DIB path check passed (1:1, 2:1 and 3:2 into the 5-6-5 band)");
    else
        log_line("drawing: 5-6-5 DIB path check FAILED at step %d: RGB565 sessions will not be offered", why);
    return ok;
}

static int native565_blit_check(void);
static int ss_check(int band);

int draw_init(void)
{
    HDC screen = GetDC(NULL);
    unsigned long bytes;
    int i;
    int sh = GetSystemMetrics(SM_CYSCREEN), kind;
    G.bpp = GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES);
    kind = mask_init(screen);
    G.band_w = GetSystemMetrics(SM_CXSCREEN);
    bytes = (unsigned long)G.band_w * (unsigned long)((G.bpp + 7) / 8);
    G.band_h = (int)(G.draw_cap / (bytes ? bytes : 1));
    if (G.band_h > sh)
        G.band_h = sh;
    if (G.band_h < 16) {
        /* a small cap: 16 rows, narrower than the screen; draw_paint tiles
         * horizontally (D-079) */
        G.band_h = 16;
        G.band_w = (int)(G.draw_cap / (16UL * (unsigned long)((G.bpp + 7) / 8)));
        G.band_w &= ~7;
        if (G.band_w < 64)
            G.band_w = 64;
        bytes = (unsigned long)G.band_w * (unsigned long)((G.bpp + 7) / 8);
    }
    G.memdc = CreateCompatibleDC(screen);
    if (G.memdc) {
        G.gdi_live++;
        G.gdi_created++;
    }
    /* a DIB section in the display's own format where masks are composed,
       else the compatible bitmap (D-117) */
    G.band = mask_band_create(screen, G.band_w, G.band_h, &G.band_bits, &G.band_stride);
    ReleaseDC(NULL, screen);
    G.rgn = (HRGN)gdi_new(CreateRectRgn(0, 0, 1, 1));
    if (!G.memdc || !G.band || !G.rgn) {
        log_line("error: drawing resources could not be created");
        return 0;
    }
    G.band_old = (HBITMAP)SelectObject(G.memdc, G.band);
    G.font_old = SelectObject(G.memdc, GetStockObject(SYSTEM_FONT));
    SetBkMode(G.memdc, TRANSPARENT);
    SetTextAlign(G.memdc, TA_BASELINE | TA_LEFT | TA_NOUPDATECP);
    SetStretchBltMode(G.memdc, COLORONCOLOR);
    G.native565 = native565_check();
    make_palette();
    memcpy(sess_pal, pal8, sizeof(pal8));
    sess_changed();
    memset(&bmi, 0, sizeof(bmi));
    bmi.h.biSize = sizeof(BITMAPINFOHEADER);
    bmi.h.biPlanes = 1;
    bmi.h.biCompression = BI_RGB;
    memset(&ibmi, 0, sizeof(ibmi));
    ibmi.h = bmi.h;
    ibmi.h.biBitCount = 8;
    ibmi.h.biClrUsed = 256;
    for (i = 0; i < 256; i++)
        ibmi.idx[i] = (WORD)i;
    G.odd565 = 0;
    if (G.native565) {
        int why = native565_blit_check();      /* first as the driver draws it, with no workaround */
        if (!why) {
            log_line("drawing: 5-6-5 blit check passed without the odd-column workaround (the driver draws odd columns exactly)");
        } else {
            G.odd565 = 1;
            log_line("drawing: 5-6-5 blit check without the workaround differs at case %d; trying the odd-column workaround", why);
            why = native565_blit_check();
            if (why) {
                log_line("drawing: 5-6-5 blit check FAILED with the workaround (case %d): RGB565 sessions will not be offered", why);
                G.odd565 = 0;
                G.native565 = 0;
            } else
                log_line("drawing: 5-6-5 blit check passed with the odd-column workaround (2:1 and 3:1 at both column parities, with clips, one column wide, at the band edge)");
        }
    }
    /* software stretching (D-167): on the band's actual format, after the 5-6-5 checks */
    ss_band = 0;
    {
        int cand = !G.band_bits ? 0 : (G.bpp == 16 && G.native565 && mask_kind() == MP_565) ? 16
                   : (G.bpp == 24 && mask_kind() == MP_BGR24) ? 24 : 0;
        if (cand) {
            int why = ss_check(cand);
            if (!why) {
                ss_band = cand;
                log_line("drawing: software stretch check passed (%s band): stretched RGB555 and PAL8 images are drawn in strips",
                         mp_name(mask_kind()));
            } else
                log_line("drawing: software stretch check %s (case %d): GDI stretches every image",
                         why == 1 ? "could not run" : "FAILED", why);
        } else
            log_line("drawing: software stretch not used (%s): GDI stretches every image",
                     G.bpp == 16 ? (G.band_bits && mask_kind() == MP_565 ? "the 5-6-5 path is not verified" : "not a 5-6-5 band")
                     : G.bpp == 24 ? "not a 24-bit BGR band" : G.bpp <= 8 ? "a palette display" : "display depth");
        memset(&ssc, 0, sizeof(ssc));
    }
    screen = GetDC(NULL);
    pal_init(screen, G.memdc, 0);
    ReleaseDC(NULL, screen);
    mask_log_caps(pal_active() ? "after drawing setup, palette active" : "after drawing setup");
    log_line("drawing: screen %dx%d at %d bits, band %dx%d (%lu bytes, cap %lu), %s",
             GetSystemMetrics(SM_CXSCREEN), sh, G.bpp, G.band_w, G.band_h,
             (unsigned long)G.band_h * bytes, G.draw_cap,
             G.band_bits ? mp_name(mask_kind()) : "compatible bitmap");
    (void)kind;
    return 1;
}

void draw_fonts_release(void)
{
    int i;
    if (G.memdc)
        SelectObject(G.memdc, GetStockObject(SYSTEM_FONT));
    for (i = 0; i < SW_MAX_FONT_IDS; i++) {
        if (G.fonts[i].h && !G.fonts[i].stock)
            gdi_delete(G.fonts[i].h);
        memset(&G.fonts[i], 0, sizeof(G.fonts[i]));
    }
}

void draw_free(void)
{
    draw_stretch_release();
    ss_band = 0;
    draw_fonts_release();
    pal_free();
    if (G.memdc) {
        SelectObject(G.memdc, G.font_old);
        SelectObject(G.memdc, G.band_old);
        if (DeleteDC(G.memdc))
            G.gdi_live--;
        G.memdc = 0;
    }
    gdi_delete(G.band);
    gdi_delete(G.rgn);
    mask_free();
    G.band = 0;
    G.rgn = 0;
    G.band_bits = 0;
    G.band_stride = 0;
}

/* WM_DISPLAYCHANGE (6.5): the band, palette and mask format follow the new
 * display; a session whose mask features the new renderer cannot draw is
 * renegotiated (net.c). */
int draw_display_changed(const char *why)
{
    int ok;
    HDC screen = GetDC(NULL);
    log_line("display changed (%s): %d bits per pixel; drawing resources made again", why,
             GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES));
    ReleaseDC(NULL, screen);
    test_display_changing(0);
    draw_free();
    ok = draw_init();
    test_display_changing(1);
    if (ok)
        sww_display_check(0);
    if (ok && pal_active() && G.view)
        pal_realize(G.view, GetForegroundWindow() == G.frame);
    if (G.view)
        InvalidateRect(G.view, NULL, FALSE);
    net_check_caps("the display changed");
    return ok;
}

/* ----------------------------------------------------------------- fonts */

static sww_font *font_get(sw_u16 id, const sw_font *f)
{
    sww_font *wf = &G.fonts[id - 1];
    TEXTMETRICA tm;
    HGDIOBJ old;
    const char *family;
    sw_u8 style = 0;
    sw_i32 px;
    if (wf->h)
        return wf;
    family = doc_face_family(f->face_id, &style);
    px = f->strike ? (sw_i32)f->strike : sw_fx_round(f->size);
    if (px < 1)
        px = 1;
    if (px > 2048)
        px = 2048;
    if (family)
        wf->h = (HFONT)gdi_new(CreateFontA(-(int)px, 0, 0, 0, (style & 1) ? FW_BOLD : FW_NORMAL,
                                           (style & 2) ? TRUE : FALSE, (f->decoration & 1) ? TRUE : FALSE,
                                           (f->decoration & 2) ? TRUE : FALSE, ANSI_CHARSET,
                                           OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                           NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                           family));
    if (wf->h) {
        G.fonts_created++;
    } else {
        /* the run is still drawn at the server's positions */
        wf->h = (HFONT)GetStockObject(ANSI_VAR_FONT);
        wf->stock = 1;
        log_line("font %u: CreateFont failed; a stock font is used", (unsigned)id);
    }
    old = SelectObject(G.memdc, wf->h);
    GetTextMetricsA(G.memdc, &tm);
    SelectObject(G.memdc, old);
    /* rows and columns glyphs can reach, with a margin: culling only */
    wf->above = tm.tmAscent + tm.tmHeight / 4 + 1;
    wf->below = tm.tmDescent + tm.tmHeight / 4 + 1;
    wf->margin = tm.tmMaxCharWidth + tm.tmOverhang + 2;
    return wf;
}

/* --------------------------------------------------------------- helpers */

static sw_drect band;   /* the viewport area being drawn */

static void shift(sw_drect *d, sw_i32 ox, sw_i32 oy)
{
    d->x0 = sw_sat_add(d->x0, ox);
    d->x1 = sw_sat_add(d->x1, ox);
    sw_drect_offset(d, oy);
}

static void fill(const sw_drect *d, sw_u8 r, sw_u8 g, sw_u8 b)
{
    RECT rc;
    rc.left = d->x0;
    rc.top = d->y0;
    rc.right = d->x1;
    rc.bottom = d->y1;
    SetBkColor(G.memdc, pal_color(r, g, b));
    ExtTextOutA(G.memdc, 0, 0, ETO_OPAQUE, &rc, "", 0, NULL);
}

static void fill_in(const sw_drect *d, const sw_drect *clip, sw_u8 r, sw_u8 g, sw_u8 b)
{
    sw_drect v;
    if (sw_drect_intersect(d, clip, &v))
        fill(&v, r, g, b);
}

/* The record's clip in viewport coordinates, within the band. */
static int clip_of(const sw_rec *rec, sw_i32 ox, sw_i32 oy, sw_drect *out)
{
    const sw_rect *c = sw_rec_clip(rec);
    sw_drect d;
    if (!c) {
        *out = band;
        return 1;
    }
    sw_rect_device(c, &d);
    shift(&d, ox, oy);
    return sw_drect_intersect(&d, &band, out);
}

static int rows_visible(sw_i32 top, sw_i32 bottom, sw_i32 oy)
{
    return sw_sat_add(top, oy) < band.y1 && sw_sat_add(bottom, oy) > band.y0;
}

/* ---------------------------------------------------------------- records */

static void draw_rect(const sw_rec *rec, sw_i32 ox, sw_i32 oy)
{
    const sw_rec_rect *b = (const sw_rec_rect *)sw_rec_body(rec);
    sw_drect d, cl, s;
    sw_rect_device(&b->bounds, &d);
    shift(&d, ox, oy);
    if (sw_drect_empty(&d) || !clip_of(rec, ox, oy, &cl))
        return;
    if (rec->flags & SW_RF_FILL)
        fill_in(&d, &cl, b->r, b->g, b->b);
    if (rec->flags & SW_RF_BORDERS) {
        /* top, right, bottom, left (§9.3), inside the bounds */
        const sw_rec_border *bd = sw_rec_borders(rec);
        sw_i32 w[4];
        int i;
        for (i = 0; i < 4; i++)
            w[i] = bd[i].style ? sw_border_px(bd[i].width) : 0;
        if (w[0]) {
            s = d;
            s.y1 = sw_sat_add(d.y0, w[0]) < d.y1 ? sw_sat_add(d.y0, w[0]) : d.y1;
            fill_in(&s, &cl, bd[0].r, bd[0].g, bd[0].b);
        }
        if (w[1]) {
            s = d;
            s.x0 = sw_sat_sub(d.x1, w[1]) > d.x0 ? sw_sat_sub(d.x1, w[1]) : d.x0;
            fill_in(&s, &cl, bd[1].r, bd[1].g, bd[1].b);
        }
        if (w[2]) {
            s = d;
            s.y0 = sw_sat_sub(d.y1, w[2]) > d.y0 ? sw_sat_sub(d.y1, w[2]) : d.y0;
            fill_in(&s, &cl, bd[2].r, bd[2].g, bd[2].b);
        }
        if (w[3]) {
            s = d;
            s.x1 = sw_sat_add(d.x0, w[3]) < d.x1 ? sw_sat_add(d.x0, w[3]) : d.x1;
            fill_in(&s, &cl, bd[3].r, bd[3].g, bd[3].b);
        }
    }
}

/* Rows of the document a drawn record can reach (text: with its font's
 * margins), before its layer offset; 0 if it draws nothing. */
int draw_rec_rows(const sw_rec *rec, sw_i32 *top, sw_i32 *bottom)
{
    if (rec->type == SW_REC_TEXT) {
        const sw_rec_text *t = (const sw_rec_text *)sw_rec_body(rec);
        const sw_font *f;
        sww_font *wf;
        if (!G.charset_ok || t->font_id < 1 || t->font_id > SW_MAX_FONT_IDS)
            return 0;
        f = &G.s->fonts[t->font_id - 1];
        if (!f->defined || !(wf = font_get(t->font_id, f)))
            return 0;
        return sw_text_rows(rec, wf->above, wf->below, top, bottom);
    }
    if (rec->type != SW_REC_RECT && rec->type != SW_REC_IMAGE && rec->type != SW_REC_MASK
        && rec->type != SW_REC_PLACEHOLDER)
        return 0;
    return sw_rec_rows(rec, top, bottom);
}

static void draw_text(const sw_rec *rec, sw_i32 ox, sw_i32 oy)
{
    static INT dx[SWW_TEXT_PIECE];
    const sw_rec_text *t = (const sw_rec_text *)sw_rec_body(rec);
    const sw_font *f;
    sww_font *wf;
    sw_text_cursor c;
    sw_drect cl;
    sw_i32 top, bottom, base;
    const sw_u8 *bytes = sw_rec_bytes(rec);
    sw_u16 n, at = 0, i;
    RECT rc;
    UINT opt;
    if (!G.charset_ok || t->font_id < 1 || t->font_id > SW_MAX_FONT_IDS)
        return;
    f = &G.s->fonts[t->font_id - 1];
    if (!f->defined || !(wf = font_get(t->font_id, f)))
        return;
    if (!sw_text_rows(rec, wf->above, wf->below, &top, &bottom) || !rows_visible(top, bottom, oy)
        || !clip_of(rec, ox, oy, &cl)) {
        G.culled_records++;
        return;
    }
    G.drawn_records++;
    base = sw_sat_add(sw_fx_round(t->baseline), oy);
    SelectObject(G.memdc, wf->h);
    SetTextColor(G.memdc, pal_color(t->r, t->g, t->b));
    rc.left = cl.x0;
    rc.top = cl.y0;
    rc.right = cl.x1;
    rc.bottom = cl.y1;
    opt = sw_rec_clip(rec) ? ETO_CLIPPED : 0;
    sw_text_begin(&c, rec, f);
    for (;;) {
        sw_i32 x = sw_sat_add(c.x, ox), pos = 0, lo = 0, hi = 0;
        n = sw_text_next(&c, (sw_i32 *)dx, SWW_TEXT_PIECE);
        if (n == 0)
            break;
        for (i = 0; i < n; i++) {
            pos = sw_sat_add(pos, dx[i]);
            if (pos < lo)
                lo = pos;
            if (pos > hi)
                hi = pos;
        }
        /* draw the piece if its glyphs can reach the band; its own extent
           and its origin stay well within 16-bit GDI coordinates */
        if (sw_sat_add(x, sw_sat_add(hi, wf->margin)) > cl.x0
            && sw_sat_sub(sw_sat_add(x, lo), wf->margin) < cl.x1
            && x > -30000L && x < 30000L && hi - lo < 30000L) {
            ExtTextOutA(G.memdc, (int)x, (int)base, opt, opt ? &rc : NULL,
                        (LPCSTR)(bytes + at), n, dx);
            G.text_pieces++;
        }
        at = (sw_u16)(at + n);   /* single-byte charset: one byte per character */
    }
}

/* Placeholders (PROTOCOL.md 9.10.2, C2F 5.6): the grey fill and border, and
 * the text of the reason centred across, repeated down the area at document
 * rows dest.y + top + k x 256 (top = 8, less for a short area), so that any
 * visible part of a tall placeholder carries it. When the text does not fit,
 * the fill and the border suffice. */
static const char *const ph_text[5] = {
    0, "Image too large", "Image cache full", "Image unavailable", "Image decoding failed"
};
static int ph_w[5], ph_h;

static void placeholder_text(const sw_drect *d, const sw_drect *v, int reason)
{
    const char *t;
    int n, k;
    sw_i32 dw, dh, top, x, base, y;
    HGDIOBJ oldf;
    UINT olda;
    int oldm;
    COLORREF oldc;
    RECT rc;
    if (reason < 1 || reason > 4 || !G.ui_font)
        return;
    t = ph_text[reason];
    n = lstrlenA(t);
    oldf = SelectObject(G.memdc, G.ui_font);
    if (!ph_w[reason]) {
        SIZE sz;
        if (GetTextExtentPoint32A(G.memdc, t, n, &sz) && sz.cx > 0 && sz.cy > 0) {
            ph_w[reason] = sz.cx;
            ph_h = sz.cy;
        }
    }
    dw = sw_sat_sub(d->x1, d->x0);
    dh = sw_sat_sub(d->y1, d->y0);
    if (!ph_w[reason] || ph_w[reason] + 4 > dw || ph_h + 2 > dh) {
        SelectObject(G.memdc, oldf);
        return;
    }
    top = (dh - ph_h) / 2 < 8 ? (dh - ph_h) / 2 : 8;
    x = sw_sat_add(d->x0, (dw - ph_w[reason]) / 2);
    base = sw_sat_add(d->y0, top);
    if (x > -30000L && x < 30000L) {
        rc.left = v->x0;
        rc.top = v->y0;
        rc.right = v->x1;
        rc.bottom = v->y1;
        olda = SetTextAlign(G.memdc, TA_LEFT | TA_TOP | TA_NOUPDATECP);
        oldm = SetBkMode(G.memdc, TRANSPARENT);
        oldc = SetTextColor(G.memdc, pal_color(0, 0, 0));
        /* the first label that can reach the visible rows */
        k = v->y0 > sw_sat_add(base, ph_h) ? (int)((v->y0 - base - ph_h) / 256) : 0;
        for (;; k++) {
            y = sw_sat_add(base, (sw_i32)k * 256);
            if (y >= v->y1 || sw_sat_add(y, ph_h) > d->y1 - 1)
                break;
            ExtTextOutA(G.memdc, (int)x, (int)y, ETO_CLIPPED, &rc, t, n, NULL);
        }
        SetTextColor(G.memdc, oldc);
        SetBkMode(G.memdc, oldm);
        SetTextAlign(G.memdc, olda);
    }
    SelectObject(G.memdc, oldf);
}

/* Logged once per image (local) or record (server) and document. */
#define PH_LOGGED 64
static struct {
    unsigned long session, doc;
    unsigned n;
    const void *rec[PH_LOGGED];     /* server: the record; local: NULL */
    sw_u32 id[PH_LOGGED];           /* local: the image */
} phl;

static void placeholder_log(int server, const sw_rec *rec, sw_u32 image_id, int reason)
{
    const void *key = server ? (const void *)rec : 0;
    unsigned i;
    if (phl.session != G.session_serial || phl.doc != G.docs) {
        phl.session = G.session_serial;
        phl.doc = G.docs;
        phl.n = 0;
    }
    for (i = 0; i < phl.n; i++)
        if (phl.rec[i] == key && (server || phl.id[i] == image_id))
            return;
    if (phl.n == PH_LOGGED)
        return;     /* the first 64 of a document */
    phl.rec[phl.n] = key;
    phl.id[phl.n++] = image_id;
    if (server)
        log_line("placeholder server:%s", reason >= 1 && reason <= 4 ? ph_text[reason] : "(reason?)");
    else
        log_line("placeholder local:%s (image %lu)", ph_text[reason], (unsigned long)image_id);
}

static void placeholder(const sw_drect *d, const sw_drect *v, int reason)
{
    sw_drect s;
    fill(v, 192, 192, 192);
    s = *d;
    s.y1 = d->y0 + 1;
    fill_in(&s, v, 128, 128, 128);
    s = *d;
    s.y0 = d->y1 - 1;
    fill_in(&s, v, 128, 128, 128);
    s = *d;
    s.x1 = d->x0 + 1;
    fill_in(&s, v, 128, 128, 128);
    s = *d;
    s.x0 = d->x1 - 1;
    fill_in(&s, v, 128, 128, 128);
    placeholder_text(d, v, reason);
}

/* IMAGE_PLACEHOLDER (9.10.1): drawn with the server's reason. */
static void draw_placeholder(const sw_rec *rec, sw_i32 ox, sw_i32 oy)
{
    const sw_rec_placeholder *b = (const sw_rec_placeholder *)sw_rec_body(rec);
    sw_drect d, cl, v;
    sw_rect_device(&b->dest, &d);
    shift(&d, ox, oy);
    if (sw_drect_empty(&d) || !clip_of(rec, ox, oy, &cl) || !sw_drect_intersect(&d, &cl, &v)) {
        G.culled_records++;
        return;
    }
    G.drawn_records++;
    placeholder(&d, &v, b->reason);
    perf_placeholder(1, b->reason);
    placeholder_log(1, rec, 0, b->reason);
}

static int image_bits(sw_u8 format)
{
    switch (format) {
    case SW_PF_PAL8: return 8;
    case SW_PF_RGB555: return 16;   /* a 16-bit BI_RGB DIB is 5-5-5 (D-035) */
    case SW_PF_RGB565: return 16;   /* 16-bit BI_BITFIELDS 5-6-5 (D6.1) */
    case SW_PF_RGB888: return 24;
    }
    return 0;   /* anything else: placeholder */
}

/* floor(a * b / c) for a, b >= 0 and c > 0, without overflow */
static int muldiv_floor(sw_i32 a, sw_i32 b, sw_i32 c)
{
    int q = MulDiv((int)a, (int)b, (int)c);
    if (q < 0)
        return 0;
    while (q > 0 && (sw_i32)MulDiv(q, (int)c, (int)b) > a)
        q--;
    return q;
}

static int muldiv_ceil(sw_i32 a, sw_i32 b, sw_i32 c, int max)
{
    int q = MulDiv((int)a, (int)b, (int)c);
    if (q < 0 || q > max)
        return max;
    while (q < max && (sw_i32)MulDiv(q, (int)c, (int)b) < a)
        q++;
    return q;
}

/* One decoded image of iw x ih pixels (bottom-up rows at pix, in a layout of 'bits' per pixel; format
   selects the 16-bit layout) drawn into the band: d is its destination rectangle, v the part of it that is
   visible (inside the clip), area the band's place in the viewport. At 1:1 the visible rows go through
   SetDIBitsToDevice; otherwise the source rows and columns that cover the visible part are stretched with
   StretchDIBits under the clip. Shared by draw_image and the test command "dibcheck" (D6.1). */
/* ---- D6.1: stretching a 5-6-5 source into the 5-6-5 band at an odd column
   The display driver's same-format stretch (verified on the P233, Windows 98: StretchDIBits with
   BI_BITFIELDS and StretchBlt from a 5-6-5 DIB section alike) steps horizontally one destination
   pixel late when the first pixel it writes, the larger of the destination's and the clip's left
   edge, is at an odd column of the band's bits (a 4-byte misalignment): the content is drawn one
   pixel to the right, the first source column one pixel wider and the last one narrower. With an
   even first column it is exact (the right edge does not matter). The visible part's left edge is
   that first pixel. When it is odd the stretch is drawn one pixel to the right (an even first
   pixel) and the result moved one pixel left inside the band; the column right of the visible
   part, which the shifted draw overwrites, is kept, and a visible part that reaches the band's
   last column recovers that column from a draw one pixel to the left. */
static int fix_force;                 /* test hook: apply the compensation to any 16-bit source (dibcheck) */

typedef struct strq {
    int ey0, ew, eh, sx0, sw, sh;
    const sw_u8 *pix;
    BITMAPINFO *info;
    UINT use;
} strq;

#define COLSAVE_MAX 4096
static WORD col_tail[COLSAVE_MAX], col_last[COLSAVE_MAX], col_orig[2 * COLSAVE_MAX];

static void stretch_clipped(const strq *q, int dx, int cx0, int cx1, int cy0, int cy1)
{
    SetRectRgn(G.rgn, cx0, cy0, cx1, cy1);
    SelectClipRgn(G.memdc, G.rgn);
    StretchDIBits(G.memdc, dx, q->ey0, q->ew, q->eh, q->sx0, 0, q->sw, q->sh, q->pix, q->info, q->use, SRCCOPY);
    SelectClipRgn(G.memdc, NULL);
}

static WORD band_dummy;               /* where an out-of-range access lands instead of outside the DIB section */

static WORD *band_px(int x, int y)
{
    if (x < 0 || y < 0 || x >= G.band_w || y >= G.band_h)
        return &band_dummy;
    return (WORD *)(G.band_bits + (long)(G.band_h - 1 - y) * G.band_stride + 2L * x);
}

/* n columns from x, rows y0.. (n x rows words, column-major) */
static void cols_get(int x, int n, int y0, int rows, WORD *dst)
{
    int i, c;
    mask_flush();
    for (c = 0; c < n; c++)
        for (i = 0; i < rows; i++)
            dst[c * rows + i] = *band_px(x + c, y0 + i);
}

static void cols_put(int x, int n, int y0, int rows, const WORD *src)
{
    int i, c;
    mask_flush();
    for (c = 0; c < n; c++)
        for (i = 0; i < rows; i++)
            *band_px(x + c, y0 + i) = src[c * rows + i];
}

/* v: the visible part (page coordinates), at an odd column of the band */
static void stretch565_odd(const strq *q, int ex0, const sw_drect *v, const RECT *area)
{
    int bw = G.band_w, vx0 = (int)(v->x0 - area->left), vx1 = (int)(v->x1 - area->left);
    int vy0 = (int)(v->y0 - area->top), vh = (int)(v->y1 - v->y0);
    int tail = vx1 < bw, cw = (tail ? vx1 + 1 : bw) - (vx0 + 1);
    int lc = (bw - 2) & ~1, ln = bw - 1 - lc;       /* the last-column draw's clip: an even first column */
    if (vh > COLSAVE_MAX || vy0 < 0 || vy0 + vh > G.band_h || vx0 < 0 || vx1 > bw) {
        stretch_clipped(q, ex0, vx0, vx1, vy0, vy0 + vh);        /* outside what the band holds: as the driver draws it */
        return;
    }
    if (tail) {
        cols_get(vx1, 1, vy0, vh, col_tail);                      /* the neighbour the shifted draw overwrites */
    } else {
        /* the content of the band's last column is, in a draw one pixel to the left, in column bw - 2 */
        cols_get(lc, ln, vy0, vh, col_orig);
        stretch_clipped(q, ex0 - 1, lc, bw - 1, vy0, vy0 + vh);
        cols_get(bw - 2, 1, vy0, vh, col_last);
        cols_put(lc, ln, vy0, vh, col_orig);
    }
    stretch_clipped(q, ex0 + 1, vx0 + 1, vx0 + 1 + cw, vy0, vy0 + vh);
    if (cw > 0)
        BitBlt(G.memdc, (int)v->x0, (int)v->y0, cw, vh, G.memdc, (int)v->x0 + 1, (int)v->y0, SRCCOPY);
    if (tail)
        cols_put(vx1, 1, vy0, vh, col_tail);
    else
        cols_put(bw - 1, 1, vy0, vh, col_last);
}

/* ---- D7 E5 (D-167): software stretching into transient strips (sstretch.c)
   Where the display's own stretch is slow (RGB555 sources, and PAL8 sources on a direct-colour
   display), and the band is a DIB section in a verified format (16-bit 5-6-5 with the native path
   verified, or 24-bit BGR) on which the strip draw passed ss_check at drawing setup, a stretched draw
   is built a few rows at a time at the destination size and drawn 1:1 with SetDIBitsToDevice. The
   path is chosen before anything is drawn, from the image, its destination size, the display and the
   workspace alone, never from the clip, so every part of an image is drawn with one sampling.
   The workspace is one block of this program's heap (counted in heap_live, outside the image budget),
   allocated at the first such draw of a session, released at the session's end and with the drawing
   resources. A failed allocation is not retried in that session (GDI stretches the rest of it); the
   next session or display change tries once more. */
/* The strip kind of a stretched draw of this source on this band, or 0 for GDI. */
static int ss_kind(sw_u8 format, int bits)
{
    if (!ss_band || ss_gdi)
        return 0;
    if (format == SW_PF_RGB555 && bits == 16)
        return ss_band == 16 ? SS_555_565 : SS_555_888;
    if (format == SW_PF_PAL8 && bits == 8 && draw_pal8_table() == PC_TABLE_COLOURS)
        return ss_band == 16 ? SS_PAL_565 : SS_PAL_888;
    return 0;
}

static struct {
    BITMAPINFOHEADER h;
    DWORD m[3];
} ssbmi;

typedef struct ss_dev {
    int x0, y0;
    DWORD n;
} ss_dev;

static void ss_emit(void *user, const sw_u8 *strip, sw_u32 y, sw_u32 nrows)
{
    const ss_dev *dv = (const ss_dev *)user;
    ssbmi.h.biHeight = (LONG)nrows;
    SetDIBitsToDevice(G.memdc, dv->x0, dv->y0 + (int)y, dv->n, (DWORD)nrows, 0, 0, 0, (UINT)nrows, strip,
                      (BITMAPINFO *)&ssbmi, DIB_RGB_COLORS);
}

/* The visible part v of an image of iw x ih pixels whose destination is d, through the workspace w.
   pal and serial: the palette of PAL8 sources and its generation (0: make the table again). Returns 1
   when drawn; 0 when the geometry is outside the routine's range, and then nothing has been drawn. */
static int ss_draw(ss_ws *w, int kind, const sw_drect *d, const sw_drect *v, sw_i32 iw, sw_i32 ih,
                   const sw_u8 *pix, const RGBQUAD *pal, unsigned long serial)
{
    ss_plan p;
    ss_dev dv;
    sw_i32 dw = sw_sat_sub(d->x1, d->x0), dh = sw_sat_sub(d->y1, d->y0);
    sw_u32 vx0, vy0, n, rows;
    if (iw <= 0 || ih <= 0 || dw <= 0 || dh <= 0 || v->x0 < d->x0 || v->y0 < d->y0 || v->x1 <= v->x0 || v->y1 <= v->y0)
        return 0;
    vx0 = (sw_u32)(v->x0 - d->x0);
    vy0 = (sw_u32)(v->y0 - d->y0);
    n = (sw_u32)(v->x1 - v->x0);
    rows = (sw_u32)(v->y1 - v->y0);
    if (ss_mut == 1)
        vy0 = 0;
    else if (ss_mut == 2)
        vx0 = 0;
    else if (ss_mut == 3)
        vy0 = vy0 + rows < (sw_u32)dh ? vy0 + 1 : vy0 ? vy0 - 1 : vy0;
    if (ss_plan_make(&p, kind, (sw_u32)iw, (sw_u32)ih, (sw_u32)dw, (sw_u32)dh, vx0, vy0, n, rows, w->strip_bytes,
                     w->cols) != SS_OK)
        return 0;
    if ((kind == SS_PAL_565 || kind == SS_PAL_888) && (!serial || w->lut_serial != serial || w->lut_kind != kind)) {
        int i;
        for (i = 0; i < 256; i++)
            ss_lut_set(w->lut, kind, (unsigned)i, pal[i].rgbRed, pal[i].rgbGreen, pal[i].rgbBlue);
        w->lut_serial = serial;
        w->lut_kind = kind;
    }
    memset(&ssbmi, 0, sizeof(ssbmi));
    ssbmi.h.biSize = sizeof(BITMAPINFOHEADER);
    ssbmi.h.biPlanes = 1;
    ssbmi.h.biWidth = (LONG)n;
    if (ss_dst_bytes(kind) == 3) {
        ssbmi.h.biBitCount = 24;
        ssbmi.h.biCompression = BI_RGB;
    } else {
        ssbmi.h.biBitCount = 16;
        set_bitfields565(&ssbmi.h, (RGBQUAD *)ssbmi.m);
    }
    dv.x0 = (int)v->x0;
    dv.y0 = (int)v->y0;
    dv.n = (DWORD)n;
    ssc.strips += ss_run(&p, w, pix, ss_emit, &dv);
    ssc.draws++;
    ssc.pixels += (unsigned long)n * (unsigned long)rows;
    return 1;
}

/* A stretched image draw of the session through the renderer's workspace; 0: GDI draws it. */
static int ss_image(int kind, const sw_drect *d, const sw_drect *v, sw_i32 iw, sw_i32 ih, const sw_u8 *pix)
{
    LONGLONG t = perf_on() ? clock_now() : 0;
    if (ssw.state != SS_WS_READY) {
        int was = ssw.state;
        if (!ss_ws_acquire(&ssw, (sw_u32)G.band_w, SS_STRIP_BYTES, ss_alloc, 0)) {
            if (was == SS_WS_NONE)
                log_line("drawing: software stretch workspace (%lu bytes) not available: GDI stretches the images of this session",
                         (unsigned long)ss_ws_size((sw_u32)G.band_w, SS_STRIP_BYTES));
            ssc.gdi_nows++;
            return 0;
        }
        log_line("drawing: software stretch workspace %lu bytes (strip %lu, %lu columns)", (unsigned long)ssw.bytes,
                 (unsigned long)ssw.strip_bytes, (unsigned long)ssw.cols);
    }
    if (!ss_draw(&ssw, kind, d, v, iw, ih, pix, sess_pal, sess_serial)) {
        ssc.gdi_geom++;
        return 0;
    }
    if (t)
        perf_gdi_dib(clock_us(t), 2);
    return 1;
}

/* The strip draw on this band, checked at drawing setup as the 5-6-5 path is (D6.1): 5 x 3 RGB555 and
   PAL8 sources drawn by ss_draw through a workspace of 3-row (16-bit) or 2-row (24-bit) strips into
   12 x 7 (a non-integer ratio) and 10 x 6 (2:1) destinations at band columns of both parities,
   unclipped, clipped on the left, right, top or bottom, one column wide, and over the band's right
   edge. Inside the visible part every pixel must be the converted source pixel ss_map selects; every
   other pixel of the window must keep the sentinel, which no conversion of these sources produces.
   Returns 0 when it holds, else a case number; 1 when it could not run. */
#define SSC_S16 0x5BFAU                 /* 6-bit green 011111: not a replicated 5-bit level */
#define SSC_S24 0x5B                    /* 91: not a replicated 5-bit level */
static int ss_check(int band)
{
    static const int cols[5] = { 4, 5, 6, 7, -1 };
    static const int dims[2][2] = { { 12, 7 }, { 10, 6 } };
    static const int clips[6][4] = { { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 },
                                     { -1, 0, 0, 0 } };   /* left, right, top, bottom insets; -1: one column wide */
    static const sw_u8 idx[5] = { 3, 77, 128, 200, 255 };
    RGBQUAD pal[256];
    sw_u16 s555[18];                    /* 5 x 3, 6 words a row, bottom-up */
    sw_u8 s8[24];                       /* 5 x 3, 8 bytes a row, bottom-up */
    union {
        sw_u32 w;
        sw_u16 h[2];
    } one;                              /* the expected pixel */
    sw_u16 xm0[1];
    ss_ws w;
    int fi, di, ci, cl, x, y, why = 0, bw = G.band_w;
    if (!G.band_bits || bw < 32 || G.band_h < 12)
        return 1;
    memset(&w, 0, sizeof(w));
    if (!ss_ws_acquire(&w, 16, 72, ss_alloc, 0))
        return 1;
    for (x = 0; x < 256; x++) {
        static const sw_u8 gl[4] = { 0, 64, 128, 255 };
        pal[x].rgbRed = (BYTE)((x * 37 + 11) & 255);
        pal[x].rgbGreen = gl[x & 3];
        pal[x].rgbBlue = (BYTE)((x * 101 + 7) & 255);
        pal[x].rgbReserved = 0;
        if (pal[x].rgbRed == SSC_S24)
            pal[x].rgbRed++;
        if (pal[x].rgbBlue == SSC_S24)
            pal[x].rgbBlue++;
    }
    memset(s555, 0, sizeof(s555));
    memset(s8, 0, sizeof(s8));
    for (y = 0; y < 3; y++)
        for (x = 0; x < 5; x++) {
            s555[y * 6 + x] = (sw_u16)((((y * 5 + x) * 0x1A5BU + 0x0123U) & 0x7FFFU) | (y == 1 && x == 2 ? 0x8000U : 0));
            s8[y * 8 + x] = idx[(y * 2 + x) % 5];
        }
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    SelectClipRgn(G.memdc, NULL);
    xm0[0] = 0;
    for (fi = 0; fi < 2 && !why; fi++) {
        int kind = band == 16 ? (fi ? SS_PAL_565 : SS_555_565) : (fi ? SS_PAL_888 : SS_555_888);
        for (di = 0; di < 2 && !why; di++)
            for (ci = 0; ci < 5 && !why; ci++)
                for (cl = 0; cl < 6 && !why; cl++) {
                    int dw = dims[di][0], dh = dims[di][1];
                    int bx = cols[ci] > 0 ? cols[ci] : bw - dw / 2;
                    sw_drect d, v;
                    d.x0 = bx;
                    d.y0 = 2;
                    d.x1 = bx + dw;
                    d.y1 = 2 + dh;
                    v = d;
                    if (clips[cl][0] < 0) {
                        v.x0 += 3;
                        v.x1 = v.x0 + 1;
                    } else {
                        v.x0 += clips[cl][0];
                        v.x1 -= clips[cl][1];
                        v.y0 += clips[cl][2];
                        v.y1 -= clips[cl][3];
                    }
                    if (v.x1 > bw)
                        v.x1 = bw;
                    for (y = 0; y < dh + 4; y++)
                        for (x = bx - 2; x < bx + dw + 2 && x < bw; x++) {
                            sw_u8 *b = G.band_bits + (long)(G.band_h - 1 - y) * G.band_stride;
                            if (band == 16)
                                *(WORD *)(b + 2L * x) = SSC_S16;
                            else
                                b[3L * x] = b[3L * x + 1] = b[3L * x + 2] = SSC_S24;
                        }
                    if (!ss_draw(&w, kind, &d, &v, 5, 3, fi ? s8 : (const sw_u8 *)s555, pal, 0)) {
                        why = 2;
                        break;
                    }
                    mask_flush();
                    for (y = 0; y < dh + 4 && !why; y++)
                        for (x = bx - 2; x < bx + dw + 2 && x < bw && !why; x++) {
                            const sw_u8 *b = G.band_bits + (long)(G.band_h - 1 - y) * G.band_stride;
                            int inside = x >= v.x0 && x < v.x1 && y >= v.y0 && y < v.y1;
                            const sw_u8 *want = (const sw_u8 *)one.h;
                            sw_u8 sent[3];
                            if (inside) {
                                sw_u32 sx = ss_map((sw_u32)(x - bx), 5, (sw_u32)dw), sy = ss_map((sw_u32)(y - 2), 3, (sw_u32)dh);
                                if (fi)
                                    ss_row(s8 + (2 - sy) * 8 + sx, (sw_u8 *)one.h, xm0, 1, kind, w.lut);
                                else
                                    ss_row((const sw_u8 *)(s555 + (2 - sy) * 6 + sx), (sw_u8 *)one.h, xm0, 1, kind, w.lut);
                            } else {
                                sent[0] = sent[1] = sent[2] = SSC_S24;
                                if (band == 16) {
                                    sent[0] = (sw_u8)(SSC_S16 & 255);
                                    sent[1] = (sw_u8)(SSC_S16 >> 8);
                                }
                                want = sent;
                            }
                            if (memcmp(b + (long)x * (band == 16 ? 2 : 3), want, band == 16 ? 2 : 3))
                                why = 10 + fi * 1000 + di * 100 + ci * 10 + cl;
                        }
                }
    }
    ss_ws_release(&w, ss_free, 0);
    return why;
}
#undef SSC_S16
#undef SSC_S24

static void blit_dib(const sw_drect *dp, const sw_drect *vp, const RECT *area, sw_i32 iw, sw_i32 ih,
                     sw_u8 format, int bits, const sw_u8 *pix)
{
    sw_drect d = *dp, v = *vp;
    sw_i32 dw = sw_sat_sub(d.x1, d.x0), dh = sw_sat_sub(d.y1, d.y0);
    sw_u32 stride;
    BITMAPINFO *info = (BITMAPINFO *)&bmi;
    UINT use = DIB_RGB_COLORS;
    int kind;
    stride = ((sw_u32)iw * (sw_u32)bits + 31) / 32 * 4;
    bmi.h.biWidth = iw;
    bmi.h.biBitCount = (WORD)bits;
    bmi.h.biClrUsed = bits == 8 ? 256 : 0;
    if (format == SW_PF_RGB565)
        set_bitfields565(&bmi.h, bmi.pal);
    else
        bmi.h.biCompression = BI_RGB;
    if (bits == 8) {
        if (draw_pal8_table() == PC_TABLE_INDEX) {
            info = (BITMAPINFO *)&ibmi;
            use = DIB_PAL_COLORS;
            G.pal8_index_draws++;
        } else {
            memcpy(bmi.pal, sess_pal, sizeof(sess_pal));
            G.pal8_colour_draws++;
        }
    }
    ibmi.h.biWidth = iw;
    if (dw == iw && dh == ih) {
        /* 1:1: the visible rows, as a slice of the bottom-up block */
        sw_i32 ty0 = v.y0 - d.y0, ty1 = v.y1 - d.y0;
        LONGLONG t = perf_on() ? clock_now() : 0;
        bmi.h.biHeight = ibmi.h.biHeight = ty1 - ty0;
        SetDIBitsToDevice(G.memdc, (int)v.x0, (int)v.y0, (DWORD)(v.x1 - v.x0), (DWORD)(ty1 - ty0),
                          (int)(v.x0 - d.x0), 0, 0, (UINT)(ty1 - ty0),
                          pix + (sw_u32)(ih - ty1) * stride, info, use);
        if (t)
            perf_gdi_dib(clock_us(t), 0);
    } else if ((kind = ss_kind(format, bits)) != 0 && ss_image(kind, &d, &v, iw, ih, pix)) {
        /* stretched in software, chosen before anything was drawn (D-167) */
    } else {
        /* stretched: the source rows and columns that cover the visible part,
           to their place in the destination, clipped to it */
        int sx0 = muldiv_floor(v.x0 - d.x0, iw, dw), sx1 = muldiv_ceil(v.x1 - d.x0, iw, dw, iw);
        int sy0 = muldiv_floor(v.y0 - d.y0, ih, dh), sy1 = muldiv_ceil(v.y1 - d.y0, ih, dh, ih);
        sw_i32 ex0 = d.x0 + MulDiv(sx0, (int)dw, (int)iw), ex1 = d.x0 + MulDiv(sx1, (int)dw, (int)iw);
        sw_i32 ey0 = d.y0 + MulDiv(sy0, (int)dh, (int)ih), ey1 = d.y0 + MulDiv(sy1, (int)dh, (int)ih);
        LONGLONG t;
        strq q;
        if (sx1 <= sx0 || sy1 <= sy0)
            return;
        bmi.h.biHeight = ibmi.h.biHeight = sy1 - sy0;
        q.ey0 = (int)ey0;
        q.ew = (int)(ex1 - ex0);
        q.eh = (int)(ey1 - ey0);
        q.sx0 = sx0;
        q.sw = sx1 - sx0;
        q.sh = sy1 - sy0;
        q.pix = pix + (sw_u32)(ih - sy1) * stride;
        q.info = info;
        q.use = use;
        t = perf_on() ? clock_now() : 0;
        if (((format == SW_PF_RGB565 && G.odd565) || fix_force) && G.native565 && G.band_bits && (((int)(v.x0 - area->left)) & 1))
            stretch565_odd(&q, (int)ex0, &v, area);
        else
            stretch_clipped(&q, (int)ex0, (int)(v.x0 - area->left), (int)(v.x1 - area->left),
                            (int)(v.y0 - area->top), (int)(v.y1 - area->top));
        if (t)
            perf_gdi_dib(clock_us(t), 1);
    }
}

/* The production blit itself (blit_dib), checked at start on this display after native565_check: a 6 x 3
   5-6-5 source drawn 2:1 and 3:1 at band columns of both parities, with and without clips on either
   side, a visible part one column wide, and against the band's right edge; every destination pixel
   must be the source pixel it replicates and everything outside the visible part (including the
   columns next to it) must keep the sentinel. Returns 0 when it holds, else a case number. The
   odd-column compensation is used according to G.odd565 at the time of the call. */
static int native565_blit_check(void)
{
    static const int cols[6] = { 4, 5, 6, 7, -1, -2 };      /* band columns; -1 and -2: against the band's right edge */
    static const int insets[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    WORD src[18], pix[18];
    RECT area;
    int ci, cl, k, i, x, y, why = 0, bw = G.band_w;
    for (i = 0; i < 18; i++) {
        src[i] = (WORD)((i * 0x2A5BU + 0x1235U) & 0xFFFFU);
        if (src[i] == 0x5A5A)
            src[i] ^= 0x1111;
    }
    for (y = 0; y < 3; y++)                 /* bottom-up */
        for (x = 0; x < 6; x++)
            pix[(2 - y) * 6 + x] = src[y * 6 + x];
    area.left = 0;
    area.top = 0;
    area.right = bw;
    area.bottom = G.band_h;
    SelectClipRgn(G.memdc, NULL);
    for (k = 2; k <= 3 && !why; k++)
        for (ci = 0; ci < 6 && !why; ci++)
            for (cl = 0; cl < 5 && !why; cl++) {
                int bx = cols[ci] > 0 ? cols[ci] : bw - 3 * k - 1 - (cols[ci] == -1 ? 0 : 1);   /* the last two overhang the band */
                int dw = 6 * k, dh = 3 * k;
                sw_drect d, v;
                d.x0 = bx;
                d.y0 = 2;
                d.x1 = bx + dw;
                d.y1 = 2 + dh;
                v = d;
                if (cl < 4) {
                    v.x0 += insets[cl][0];
                    v.x1 -= insets[cl][1];
                } else {
                    v.x0 += 3;                          /* one column wide */
                    v.x1 = v.x0 + 1;
                }
                if (v.x1 > bw)
                    v.x1 = bw;
                if (v.x1 <= v.x0)
                    continue;
                for (y = 0; y < 2 + dh + 2; y++)
                    for (x = bx - 2; x < bx + dw + 2 && x < bw; x++)
                        if (x >= 0)
                            *band_px(x, y) = 0x5A5A;
                blit_dib(&d, &v, &area, 6, 3, SW_PF_RGB565, 16, (const sw_u8 *)pix);
                mask_flush();
                for (y = 0; y < 2 + dh + 2 && !why; y++)
                    for (x = bx - 2; x < bx + dw + 2 && x < bw && !why; x++) {
                        int inside = x >= v.x0 && x < v.x1 && y >= 2 && y < 2 + dh;
                        WORD want = inside ? src[((y - 2) / k) * 6 + (x - bx) / k] : (WORD)0x5A5A;
                        if (x >= 0 && *band_px(x, y) != want)
                            why = 1 + (k - 2) * 100 + ci * 10 + cl;
                    }
            }
    return why;
}

static void draw_image(const sw_rec *rec, sw_i32 ox, sw_i32 oy, const RECT *area)
{
    const sw_rec_image *b = (const sw_rec_image *)sw_rec_body(rec);
    const sw_image *im;
    sw_draw dr;
    sw_drect d, cl, v;
    sw_i32 dw, dh;
    int bits;
    sw_rect_device(&b->dest, &d);
    shift(&d, ox, oy);
    if (sw_drect_empty(&d) || !clip_of(rec, ox, oy, &cl) || !sw_drect_intersect(&d, &cl, &v)) {
        G.culled_records++;
        return;
    }
    G.drawn_records++;
    sw_paint_get(G.s, b->image_id, &dr);
    im = dr.kind == SW_DRAW_PIXELS ? dr.img : 0;
    bits = im ? image_bits(im->format) : 0;
    dw = sw_sat_sub(d.x1, d.x0);
    dh = sw_sat_sub(d.y1, d.y0);
    if (!im || !dr.pixels || !bits || dw <= 0 || dh <= 0 || dw == 0x7FFFFFFFL || dh == 0x7FFFFFFFL) {
        /* a local reason (9.10.2): the store's, or unavailable */
        int reason = dr.kind == SW_DRAW_PLACEHOLDER ? dr.placeholder : SW_PH_UNAVAILABLE;
        placeholder(&d, &v, reason);
        perf_placeholder(0, reason);
        placeholder_log(0, rec, b->image_id, reason);
        return;
    }
    blit_dib(&d, &v, area, im->width, im->height, im->format, bits, (const sw_u8 *)dr.pixels);
}

/* A coverage mask (9.9.4): the device rectangle is the resource's size at
 * round(dest.x), round(dest.y); only pixels inside the clip and the band
 * change. A mask not held draws nothing (9.9.2). */
static void draw_mask(const sw_rec *rec, sw_i32 ox, sw_i32 oy, const RECT *area)
{
    const sw_rec_mask *b = (const sw_rec_mask *)sw_rec_body(rec);
    const sw_image *im;
    const void *pix;
    sw_drect d, cl, v;
    mask_band mb;
    sw_rect_device(&b->dest, &d);
    shift(&d, ox, oy);
    if (sw_drect_empty(&d) || !clip_of(rec, ox, oy, &cl) || !sw_drect_intersect(&d, &cl, &v)) {
        G.culled_records++;
        return;
    }
    G.drawn_records++;
    if (G.mask_off)
        return;
    pix = draw_pixels(b->image_id, &im);
    if (im && (sw_sat_sub(d.x1, d.x0) != im->width || sw_sat_sub(d.y1, d.y0) != im->height))
        return;     /* the decoder refuses such a document (9.9.3) */
    mb.dc = G.memdc;
    mb.bits = G.band_bits;
    mb.stride = G.band_stride;
    mb.h = G.band_h;
    mb.left = area->left;
    mb.top = area->top;
    mask_draw(&mb, im, pix, &d, &v, b->r, b->g, b->b);
}

/* Tests (mask verify): a mask record's device rectangle d and the part v a
 * paint of area draws, in viewport coordinates; 0 if none. */
int draw_mask_place(const sw_rec *rec, const RECT *area, sw_drect *d, sw_drect *v)
{
    const sw_doc *doc = G.s ? sw_session_document(G.s) : 0;
    const sw_rec_mask *b;
    sw_drect cl;
    sw_i32 oy;
    if (!doc || rec->type != SW_REC_MASK)
        return 0;
    b = (const sw_rec_mask *)sw_rec_body(rec);
    band.x0 = area->left;
    band.y0 = area->top;
    band.x1 = area->right;
    band.y1 = area->bottom;
    oy = sw_layer_offset(doc, rec->layer, G.sy);
    sw_rect_device(&b->dest, d);
    shift(d, -G.sx, oy);
    return !sw_drect_empty(d) && clip_of(rec, -G.sx, oy, &cl) && sw_drect_intersect(d, &cl, v);
}

/* Tests: a solid fill exactly as records are filled, in band pixels. */
void draw_test_fill(int x0, int y0, int x1, int y1, int r, int g, int b)
{
    sw_drect d;
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    d.x0 = x0;
    d.y0 = y0;
    d.x1 = x1;
    d.y1 = y1;
    fill(&d, (sw_u8)r, (sw_u8)g, (sw_u8)b);
}

/* ----------------------------------------------------------------- paint */

/* Draws the viewport area *r (at most one band) into the memory DC, whose
 * origin is moved so that GDI coordinates are viewport coordinates. */
/* Records that can reach the rows of the current paint, in paint order:
 * found once per paint, then drawn band by band. vis_n < 0: no list, every
 * band walks the whole document. */
#define VIS_MAX 1024
static const sw_rec *vis[VIS_MAX];
static int vis_n = -1;

static void visible_list(const RECT *rc)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    const sw_rec *rec;
    sw_iter it;
    sw_i32 top, bottom, oy;
    vis_n = -1;
    if (!d)
        return;
    vis_n = 0;
    for (rec = sw_doc_first(d, &it); rec; rec = sw_doc_next(&it)) {
        if (!draw_rec_rows(rec, &top, &bottom))
            continue;
        oy = sw_layer_offset(d, rec->layer, G.sy);
        if (sw_sat_add(top, oy) >= rc->bottom || sw_sat_add(bottom, oy) <= rc->top) {
            G.culled_records++;
            continue;
        }
        if (vis_n == VIS_MAX) {
            vis_n = -1; /* too many: the bands walk the document */
            return;
        }
        vis[vis_n++] = rec;
    }
}

void draw_area(const RECT *r)
{
    const sw_doc *d = G.s ? sw_session_document(G.s) : 0;
    const sw_rec *rec;
    sw_iter it;
    sw_i32 top, bottom;
    int i;
    SetViewportOrgEx(G.memdc, -r->left, -r->top, NULL);
    band.x0 = r->left;
    band.y0 = r->top;
    band.x1 = r->right;
    band.y1 = r->bottom;
    if (!d) {
        fill(&band, 128, 128, 128);
        return;
    }
    /* the canvas color covers the viewport (§9.1) */
    fill(&band, d->background.r, d->background.g, d->background.b);
    for (i = 0, rec = vis_n >= 0 ? (vis_n ? vis[0] : 0) : sw_doc_first(d, &it); rec;
         rec = vis_n >= 0 ? (++i < vis_n ? vis[i] : 0) : sw_doc_next(&it)) {
        sw_i32 oy, ox = -G.sx;
        if (rec->type != SW_REC_RECT && rec->type != SW_REC_TEXT && rec->type != SW_REC_IMAGE
            && rec->type != SW_REC_MASK && rec->type != SW_REC_PLACEHOLDER)
            continue;
        oy = sw_layer_offset(d, rec->layer, G.sy);
        if (rec == G.paint_stop) {
            /* tests (mask verify): what lies under one mask, then with it */
            if (G.paint_stop_incl)
                draw_mask(rec, ox, oy, r);
            break;
        }
        if (rec->type == SW_REC_TEXT) {
            draw_text(rec, ox, oy);
            continue;
        }
        if (!sw_rec_rows(rec, &top, &bottom) || !rows_visible(top, bottom, oy)) {
            G.culled_records++;
            continue;
        }
        if (rec->type == SW_REC_RECT) {
            G.drawn_records++;
            draw_rect(rec, ox, oy);
        } else if (rec->type == SW_REC_IMAGE) {
            draw_image(rec, ox, oy, r);
        } else if (rec->type == SW_REC_PLACEHOLDER) {
            draw_placeholder(rec, ox, oy);
        } else {
            draw_mask(rec, ox, oy, r);
        }
    }
}

/* ---------------------------------------------------- image pre-pass */

/* Every path that draws images opens a paint of the image store first
 * (IMAGES.md 5, D-134, C2f): the images the area can show are wanted in
 * paint order, then prepared (pinned; decoded if they fit), and only then are
 * the bands drawn, which never decode. draw_end closes it on every path and
 * collects its reports, which are sent from the message loop (D-135 F5). */
static pp_paint pp;

/* Decoding feedback (C2F 5.3, D-135 F6). The decodes run inside
 * sw_paint_prepare, so nothing a message would show appears before they end:
 * decoding() sets the wait cursor and, for a large image, draws the status
 * text straight onto the status strip. It dispatches no message and touches
 * no session state. draw_end restores the cursor and lets the strip repaint
 * its own text. The duration of each decode is logged. */
static int dec_cursor, dec_note;
static HCURSOR dec_prev;
static unsigned dec_n;
static DWORD dec_t0;
static sw_image_info dec_info;

static void decode_done(DWORD now)
{
    if (!dec_n)
        return;
    if (!G.img.last)
        log_line("image %lu: decode failed or copy not allocated (%ux%u, %lu bytes)",
                 (unsigned long)dec_info.image_id, (unsigned)dec_info.width,
                 (unsigned)dec_info.height, (unsigned long)dec_info.decoded_size);
    else
        log_line("image %lu: decoded %ux%u (%lu bytes) in %lu ms",
                 (unsigned long)dec_info.image_id, (unsigned)dec_info.width,
                 (unsigned)dec_info.height, (unsigned long)dec_info.decoded_size,
                 (unsigned long)(now - dec_t0));
}

static void status_note(const char *text)
{
    HDC dc;
    RECT r;
    HGDIOBJ old;
    if (!G.status || !IsWindowVisible(G.status) || !(dc = GetDC(G.status)))
        return;
    GetClientRect(G.status, &r);
    old = SelectObject(dc, G.ui_font);
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    ExtTextOutA(dc, 0, 0, ETO_OPAQUE | ETO_CLIPPED, &r, text, lstrlenA(text), NULL);
    SelectObject(dc, old);
    ReleaseDC(G.status, dc);
    dec_note = 1;
}

void draw_decoding(void *user, const sw_image_info *info)
{
    DWORD now = GetTickCount();
    (void)user;
    decode_done(now);
    perf_decode_begin(info);
    dec_info = *info;
    dec_t0 = now;
    dec_n++;
    if (!dec_cursor) {
        dec_prev = SetCursor(LoadCursorA(NULL, IDC_WAIT));
        dec_cursor = 1;
    }
    if (info->decoded_size > CAPS_DECODING_NOTE) {
        char t[64];
        wsprintfA(t, "Decoding image %ux%u ...", (unsigned)info->width, (unsigned)info->height);
        status_note(t);
    }
}

void draw_begin(const RECT *rc)
{
    sw_drect a;
    DWORD t0;
    if (!G.s || pp.open)
        return;
    doc_mem_check(0);
    a.x0 = rc->left;
    a.y0 = rc->top;
    a.x1 = rc->right;
    a.y1 = rc->bottom;
    dec_n = 0;
    t0 = GetTickCount();
    if (!pp_begin(&pp, G.s, &a, -G.sx, G.sy, (const sw_rec *const *)vis, vis_n, 0, 0)) {
        perf_decode_end();
        return;
    }
    perf_decode_end();
    if (dec_n) {
        DWORD now = GetTickCount();
        decode_done(now);
        log_line("paint: %u decodes, prepare %lu ms", dec_n, (unsigned long)(now - t0));
        dec_n = 0;
    }
}

void draw_end(void)
{
    if (!pp.open)
        return;
    doc_paint_end(&pp);     /* sw_paint_end, then its reports into the queue */
    doc_mem_check(0);
    if (dec_cursor) {
        SetCursor(dec_prev);
        dec_cursor = 0;
    }
    if (dec_note) {
        InvalidateRect(G.status, NULL, TRUE);  /* the strip draws its own text again */
        dec_note = 0;
    }
}

/* The pixels of an image to draw now (bottom-up), or NULL; *im the held
 * image, or NULL when not held. */
const void *draw_pixels(sw_u32 image_id, const sw_image **im)
{
    sw_draw dr;
    *im = G.s ? sw_session_image(G.s, image_id) : 0;
    if (!*im)
        return 0;
    sw_paint_get(G.s, image_id, &dr);
    return dr.kind == SW_DRAW_PIXELS ? dr.pixels : 0;
}

void draw_paint(HDC hdc, const RECT *rc)
{
    RECT a;
    int x, y;
    if (!G.memdc || !G.band)
        return;     /* the drawing resources could not be made again */
    visible_list(rc);
    draw_begin(rc);
    for (y = rc->top; y < rc->bottom; y += G.band_h) {
        for (x = rc->left; x < rc->right; x += G.band_w) {
            LONGLONG t;
            a.left = x;
            a.top = y;
            a.right = x + G.band_w < rc->right ? x + G.band_w : rc->right;
            a.bottom = y + G.band_h < rc->bottom ? y + G.band_h : rc->bottom;
            draw_area(&a);
            t = perf_on() ? clock_now() : 0;
            BitBlt(hdc, a.left, a.top, a.right - a.left, a.bottom - a.top, G.memdc, a.left, a.top,
                   SRCCOPY);
            if (t)
                perf_gdi_blit(clock_us(t));
            if (G.shadow_dc)
                BitBlt(G.shadow_dc, a.left, a.top, a.right - a.left, a.bottom - a.top, G.memdc, a.left,
                       a.top, SRCCOPY);
            G.bands++;
        }
    }
    draw_end();
    vis_n = -1;
    if (G.shadow_dc && rc->left <= 0 && rc->top <= 0 && rc->right >= G.vw && rc->bottom >= G.vh)
        G.shadow_pal = pal_serial();
}

/* ------------------------------------------- test: software stretching (D-167) */

unsigned long draw_stretch_bytes(void)
{
    return ssw.state == SS_WS_READY ? (unsigned long)ssw.bytes : 0UL;
}

/* "stretch [auto|gdi|report] [fail N]": the counters since the last call, then the mode (gdi < 0: kept);
   fail N releases the workspace and makes its next N allocations fail (fault injection). */
void draw_stretch_test(int gdi, unsigned fail_next, const char *tag)
{
    if (gdi < 0)
        gdi = ss_gdi;
    log_line("stretch %s: band %d, workspace %s %lu bytes (attempts %lu, failures %lu, injected %lu); %lu soft draws "
             "%lu px %lu strips; GDI instead: %lu without workspace, %lu by geometry; mode was %s, now %s",
             tag ? tag : "", ss_band, ssw.state == SS_WS_READY ? "ready" : ssw.state == SS_WS_FAILED ? "failed" : "none",
             (unsigned long)ssw.bytes, ssw.attempts, ssw.failures, ssc.injected, ssc.draws, ssc.pixels, ssc.strips,
             ssc.gdi_nows, ssc.gdi_geom, ss_gdi ? "gdi" : "auto", gdi ? "gdi" : "auto");
    memset(&ssc, 0, sizeof(ssc));
    ss_gdi = gdi;
    if (fail_next) {
        draw_stretch_release();
        ssw.attempts = ssw.failures = 0;
        ss_fail_next = fail_next;
    }
}

static void *ws_get(unsigned long size, const char *who);
static void ws_put(void *p);

/* "ssdiff [COLW ROWH [MUT]]": the viewport painted tile by tile (COLW x ROWH, default the band) twice,
   by GDI and then with software stretching (MUT: a negative control of ss_draw), each tile read back
   from the band's bits: pixels that differ at all, by more than 12 in a channel (8-bit scale), the
   largest difference, and the soft draws made, which must not be 0 for the comparison to mean
   anything. Report only: non-integer ratios differ by design (D7 7.4). */
void draw_ssdiff(int colw, int rowh, int mut)
{
    RECT rc, a;
    int x, y, saved = ss_gdi;
    unsigned long total = 0, any = 0, big = 0, mx = 0, tiles = 0, soft0 = ssc.draws, gdi0 = ssc.gdi_nows + ssc.gdi_geom;
    unsigned long histo[5] = { 0, 0, 0, 0, 0 };
    unsigned long bytes = (unsigned long)G.band_stride * (unsigned long)G.band_h;
    sw_u8 *ref;
    if (!G.memdc || !G.band || !G.band_bits || !G.s || !ss_band) {
        log_line("ssdiff: not available (software stretching is not used on this display)");
        return;
    }
    ref = (sw_u8 *)ws_get(bytes, "ssdiff");
    if (!ref)
        return;
    rc.left = 0;
    rc.top = 0;
    rc.right = G.vw;
    rc.bottom = G.vh;
    visible_list(&rc);
    draw_begin(&rc);
    if (colw < 1 || colw > G.band_w)
        colw = G.band_w;
    if (rowh < 1 || rowh > G.band_h)
        rowh = G.band_h;
    for (y = rc.top; y < rc.bottom; y += rowh)
        for (x = rc.left; x < rc.right; x += colw) {
            int px, py;
            a.left = x;
            a.top = y;
            a.right = x + colw < rc.right ? x + colw : rc.right;
            a.bottom = y + rowh < rc.bottom ? y + rowh : rc.bottom;
            ss_gdi = 1;
            ss_mut = 0;
            draw_area(&a);
            mask_flush();
            memcpy(ref, G.band_bits, (size_t)bytes);
            ss_gdi = 0;
            ss_mut = mut;
            draw_area(&a);
            ss_mut = 0;
            mask_flush();
            for (py = 0; py < a.bottom - a.top; py++) {
                const sw_u8 *r0 = ref + (long)(G.band_h - 1 - py) * G.band_stride;
                const sw_u8 *r1 = G.band_bits + (long)(G.band_h - 1 - py) * G.band_stride;
                for (px = 0; px < a.right - a.left; px++) {
                    int dr, dg, db;
                    if (ss_band == 16) {
                        unsigned p = (unsigned)r0[2 * px] | ((unsigned)r0[2 * px + 1] << 8);
                        unsigned q = (unsigned)r1[2 * px] | ((unsigned)r1[2 * px + 1] << 8);
                        dr = ((int)(p >> 11) - (int)(q >> 11)) * 8;
                        dg = ((int)((p >> 5) & 63) - (int)((q >> 5) & 63)) * 4;
                        db = ((int)(p & 31) - (int)(q & 31)) * 8;
                    } else {
                        db = (int)r0[3 * px] - (int)r1[3 * px];
                        dg = (int)r0[3 * px + 1] - (int)r1[3 * px + 1];
                        dr = (int)r0[3 * px + 2] - (int)r1[3 * px + 2];
                    }
                    total++;
                    if (dr || dg || db) {
                        unsigned long m;
                        any++;
                        dr = dr < 0 ? -dr : dr;
                        dg = dg < 0 ? -dg : dg;
                        db = db < 0 ? -db : db;
                        m = (unsigned long)(dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db));
                        if (m > mx)
                            mx = m;
                        histo[m <= 12 ? 0 : m <= 32 ? 1 : m <= 64 ? 2 : m <= 128 ? 3 : 4]++;
                        if (m > 12)
                            big++;
                    }
                }
            }
            tiles++;
        }
    draw_end();
    vis_n = -1;
    ss_gdi = saved;
    ws_put(ref);
    log_line("ssdiff: mut %d, %lu tiles, %lu pixels, %lu differ, %lu by more than 12, max %lu; <=12 %lu, <=32 %lu, "
             "<=64 %lu, <=128 %lu, more %lu; soft draws %lu, GDI fallbacks %lu",
             mut, tiles, total, any, big, mx, histo[0], histo[1], histo[2], histo[3], histo[4], ssc.draws - soft0,
             ssc.gdi_nows + ssc.gdi_geom - gdi0);
}

/* ------------------------------------------------- test: dibcheck (D6.1) */

/* The production blit (blit_dib) draws the same picture twice into the band, once as the canonical
   RGB555 source through BI_RGB (GDI converts it to the 5-6-5 band) and once as an RGB565 source
   through BI_BITFIELDS, for 1:1 and for integer and non-integer stretches, with a viewport origin
   that is not zero, partial clips and destinations that cross the top and bottom of the band. The
   whole 200 x 140 window of the band is read back directly (the DIB section's bits, never
   GetDIBits) after each draw: the two results must be equal in every pixel; no pixel inside the
   visible rectangle may keep the sentinel (the sentinel has an odd 6-bit green, which neither path
   can produce) and every pixel outside it must; at 1:1 and integer ratios the result must also
   equal an independent computation from the source words. A deliberately changed source pixel must
   be found (non-vacuity). Returns the number of failed checks, or 0 when the band is not 5-6-5. */
#define DC_W 37
#define DC_H 29
#define DC_PITCH 38            /* words per source row: 37 x 16 bits padded to a 32-bit boundary */
#define DC_WW 200
#define DC_WH 140
#define DC_SENT 0x7BEDU

/* The window read-backs, the edge tables and the sources of the diagnostics (dibcheck, dibmap): needed
   only while one of them runs. They are committed on entry and released on exit (E2, D-164), not kept
   as static data in the image; the pages come zeroed, as static storage started. */
#define DE_MAX_W 4096
struct dws {
    WORD ra[DC_WW * DC_WH], rb[DC_WW * DC_WH], rc[DC_WW * DC_WH], rd[DC_WW * DC_WH];
    WORD s[4][DE_MAX_W];
    WORD a[DC_PITCH * DC_H], b[DC_PITCH * DC_H];         /* dibcheck sources, bottom-up 5-5-5 and 5-6-5 */
    WORD ga[DC_PITCH * DC_H], gb[DC_PITCH * DC_H];       /* dibmap geometry sources */
    WORD fa[8 * 8], fb[8 * 8];   /* dibmap: a 4 x 4 flat source, 4 words padded to 4 (stride 8 bytes) */
};
static struct dws *diagws;
#define dc_ra (diagws->ra)
#define dc_rb (diagws->rb)
#define dc_rc (diagws->rc)
#define dc_rd (diagws->rd)
#define de_s (diagws->s)
#define dc_a (diagws->a)
#define dc_b (diagws->b)
#define dm_ga (diagws->ga)
#define dm_gb (diagws->gb)
#define dm_fa (diagws->fa)
#define dm_fb (diagws->fb)

static void *ws_get(unsigned long size, const char *who)
{
    void *p = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!p)
        log_line("%s: skipped (no memory for the %lu-byte diagnostic workspace)", who, size);
    return p;
}

static void ws_put(void *p)
{
    if (p)
        VirtualFree(p, 0, MEM_RELEASE);
}

static int dws_get(const char *who)
{
    diagws = (struct dws *)ws_get(sizeof(struct dws), who);
    return diagws != NULL;
}

static void dws_put(void)
{
    ws_put(diagws);
    diagws = NULL;
}

static void dc_source(void)
{
    int x, y;
    static const WORD ref[12] = {          /* 5-5-5: red, green, blue, white, black, grey, green 1..3, mixed */
        0x7C00, 0x03E0, 0x001F, 0x7FFF, 0x0000, 0x4210, 0x0020, 0x0040, 0x0060, 0x7FE0, 0x7C1F, 0x03FF
    };
    for (y = 0; y < DC_H; y++) {
        for (x = 0; x < DC_PITCH; x++) {
            WORD w = 0x1234;               /* padding: never drawn */
            if (x < DC_W) {
                int r = x * 31 / (DC_W - 1), g = y * 31 / (DC_H - 1), b = ((x + y) * 5 + (x ^ y)) & 31;
                w = (WORD)((r << 10) | (g << 5) | b);
                if (y == 0 && x < 12)
                    w = ref[x];
                if (y == 1 && x < 32)
                    w = (WORD)(x << 5);            /* every green level, the others 0 */
            }
            dc_a[(DC_H - 1 - y) * DC_PITCH + x] = w;
            if (x < DC_W)                  /* g6 = g5 << 1, as GDI converts (D6 stage 2) */
                w = (WORD)(((w & 0x7C00) << 1) | ((w & 0x03E0) << 1) | (w & 0x001F));
            dc_b[(DC_H - 1 - y) * DC_PITCH + x] = w;
        }
    }
}

static int dc_wx;                      /* the window's first column in the band */

static void dc_fill(const RECT *area)
{
    int x, y;
    for (y = 0; y < DC_WH; y++)
        for (x = 0; x < DC_WW; x++)
            *band_px(dc_wx + x, y) = DC_SENT;
    (void)area;
}

static void dc_read(WORD *dst)
{
    int x, y;
    mask_flush();
    for (y = 0; y < DC_WH; y++)
        for (x = 0; x < DC_WW; x++)
            dst[y * DC_WW + x] = *band_px(dc_wx + x, y);
}

static int dibedge(void);

/* ---- PAL8 (8 bits per pixel) check of the production blit (D6.1 regression of the refactored blit_dib):
   a 37 x 29 8-bit source drawn through blit_dib at even and odd band origins and offsets, with clips,
   stretched by integer and non-integer factors and 1:1, against the window's edges; the raw device
   indices are read back and every pixel of the window is checked. Inside the visible part an integer
   or 1:1 draw must be exactly the source pixel it replicates; a non-integer one must be a source pixel
   under the destination pixel's footprint in the source, widened by one source pixel; outside the visible part every pixel keeps the sentinel.
   Runs only while the session's index table is in use (identity palette), where a device pixel is the
   source index. */
#define P8_SENT 250
#define P8_PITCH 40                       /* bytes per source row: 37 padded to a 32-bit boundary */
struct p8ws {                             /* committed while the PAL8 check runs (D-164) */
    sw_u8 src[P8_PITCH * DC_H];           /* bottom-up */
    sw_u8 sent[DC_WW * DC_WH];            /* 1:1 fill of the window with the sentinel, bottom-up */
};
static struct p8ws *p8ws;
#define p8_src (p8ws->src)
#define p8_sent (p8ws->sent)

static int p8_at(int x, int y)            /* the source pixel (x, y), y from the top */
{
    if (x < 0) x = 0;
    if (x > DC_W - 1) x = DC_W - 1;
    if (y < 0) y = 0;
    if (y > DC_H - 1) y = DC_H - 1;
    return p8_src[(DC_H - 1 - y) * P8_PITCH + x];
}

static int p8_read(sw_u8 *buf, unsigned long n)
{
    LONG got;
    mask_flush();
    SelectObject(G.memdc, G.band_old);
    got = GetBitmapBits(G.band, (LONG)n, buf);
    SelectObject(G.memdc, G.band);
    return got == (LONG)n;
}

/* Bad pixels of the window in raw (top-first, stride bytes per row); *loose counts non-integer pixels
   that are outside the destination pixel's source footprint (within one source pixel of it), *outside those outside the visible part. */
static long p8_verify(const sw_u8 *raw, unsigned long stride, int wx, int ax, int ay, const sw_drect *d,
                      const sw_drect *v, int integer, long *loose, long *outside, long *checked)
{
    long bad = 0;
    int x, y, dw = (int)(d->x1 - d->x0), dh = (int)(d->y1 - d->y0);
    for (y = 0; y < DC_WH; y++)
        for (x = 0; x < DC_WW; x++) {
            int px = ax + wx + x, py = ay + y, got = raw[(unsigned long)y * stride + (unsigned)(wx + x)];
            int inside = px >= v->x0 && px < v->x1 && py >= v->y0 && py < v->y1;
            if (!inside) {
                if (got != P8_SENT) {
                    bad++;
                    (*outside)++;
                }
                continue;
            }
            (*checked)++;
            if (integer) {
                if (got != p8_at((int)(((long)(px - d->x0) * DC_W) / dw), (int)(((long)(py - d->y0) * DC_H) / dh)))
                    bad++;
            } else {
                /* the source columns and rows the destination pixel covers: [p * iw / dw, ((p + 1) * iw - 1) / dw] */
                int fx0 = (int)(((long)(px - d->x0) * DC_W) / dw), fx1 = (int)(((long)(px - d->x0 + 1) * DC_W - 1) / dw);
                int fy0 = (int)(((long)(py - d->y0) * DC_H) / dh), fy1 = (int)(((long)(py - d->y0 + 1) * DC_H - 1) / dh);
                int i, j, ok = 0, exact = 0;
                for (j = fy0; j <= fy1 && !ok; j++)
                    for (i = fx0; i <= fx1 && !ok; i++)
                        if (got == p8_at(i, j))
                            ok = exact = 1;
                for (j = fy0 - 1; j <= fy1 + 1 && !ok; j++)       /* next to the footprint */
                    for (i = fx0 - 1; i <= fx1 + 1 && !ok; i++)
                        if (got == p8_at(i, j))
                            ok = 1;
                if (!ok)
                    bad++;
                else if (!exact)
                    (*loose)++;
            }
        }
    return bad;
}

static int dibcheck8_in(void);
static int draw_dibcheck8(void)
{
    int r;
    if (G.bpp != 8 || !G.band || draw_pal8_table() != PC_TABLE_INDEX) {
        log_line("dibcheck: skipped (not a 256-colour display drawing through the index table)");
        return 0;
    }
    if (G.band_w < DC_WW || G.band_h < DC_WH) {
        log_line("dibcheck: skipped (the band is smaller than %d x %d)", DC_WW, DC_WH);
        return 0;
    }
    p8ws = (struct p8ws *)ws_get(sizeof(struct p8ws), "dibcheck");
    if (!p8ws)
        return 1;
    r = dibcheck8_in();
    ws_put(p8ws);
    p8ws = NULL;
    return r;
}

static int dibcheck8_in(void)
{
    static const int dims[][2] = {
        { 37, 29 }, { 74, 58 }, { 111, 87 }, { 148, 116 }, { 56, 44 }, { 25, 19 }, { 19, 15 }, { 74, 87 }, { 13, 9 }
    };
    static const int offs[][2] = { { 7, 5 }, { -3, -11 }, { 10, 90 }, { 128, 20 }, { 163, 3 }, { 150, 6 }, { 0, 0 }, { 1, 1 } };
    static const int clips[][4] = { { 0, 0, 0, 0 }, { 5, 3, 9, 7 }, { 4, 2, 6, 3 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 3, 0, 0, 0 } };
    static const int origins[] = { 40, 41 };
    sw_u8 *raw;
    unsigned long stride, rawsize;
    RECT area;
    int ai, wi, di, oi, ci, x, y, cases = 0, int_cases = 0, wrong_cases = 0, control = 0;
    long bad_px = 0, loose = 0, outside = 0, checked = 0, nonint_px = 0;
    const int ay = 24;
    stride = ((unsigned long)G.band_w + 1UL) & ~1UL;           /* a device bitmap's rows are a whole number of words */
    rawsize = stride * DC_WH;
    raw = (sw_u8 *)mem_alloc(0, rawsize);
    if (!raw) {
        log_line("dibcheck: no memory for the read-back");
        return 1;
    }
    for (y = 0; y < DC_H; y++)
        for (x = 0; x < P8_PITCH; x++)
            p8_src[(DC_H - 1 - y) * P8_PITCH + x] = (sw_u8)(x < DC_W ? 1 + (x * 7 + y * 13 + (x ^ y) * 3) % 200 : 0);
    memset(p8_sent, P8_SENT, sizeof(p8_sent));
    SelectClipRgn(G.memdc, NULL);
    for (ai = 0; ai < 2; ai++)
        for (wi = 0; wi < 2; wi++) {
            const int ax = origins[ai];
            const int wx = wi ? G.band_w - DC_WW : 0;     /* the window's first band column */
            const int wl = ax + wx;
            sw_drect all;
            area.left = ax;
            area.top = ay;
            area.right = ax + G.band_w;
            area.bottom = ay + G.band_h;
            SetViewportOrgEx(G.memdc, -ax, -ay, NULL);
            all.x0 = wl;
            all.y0 = ay;
            all.x1 = wl + DC_WW;
            all.y1 = ay + DC_WH;
            for (di = 0; di < (int)(sizeof(dims) / sizeof(dims[0])); di++)
                for (oi = 0; oi < (int)(sizeof(offs) / sizeof(offs[0])); oi++)
                    for (ci = 0; ci < (int)(sizeof(clips) / sizeof(clips[0])); ci++) {
                        int dw = dims[di][0], dh = dims[di][1];
                        int integer = dw % DC_W == 0 && dh % DC_H == 0;
                        sw_drect d, v;
                        long b, lo = 0, out0 = outside;
                        d.x0 = wl + offs[oi][0];
                        d.y0 = ay + offs[oi][1];
                        d.x1 = d.x0 + dw;
                        d.y1 = d.y0 + dh;
                        v = d;
                        v.x0 += clips[ci][0];
                        v.y0 += clips[ci][1];
                        v.x1 -= clips[ci][2];
                        v.y1 -= clips[ci][3];
                        if (v.x0 < all.x0) v.x0 = all.x0;
                        if (v.y0 < all.y0) v.y0 = all.y0;
                        if (v.x1 > all.x1) v.x1 = all.x1;
                        if (v.y1 > all.y1) v.y1 = all.y1;
                        if (v.x1 <= v.x0 || v.y1 <= v.y0)
                            continue;
                        cases++;
                        if (integer)
                            int_cases++;
                        blit_dib(&all, &all, &area, DC_WW, DC_WH, SW_PF_PAL8, 8, p8_sent);
                        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_PAL8, 8, p8_src);
                        if (!p8_read(raw, rawsize)) {
                            log_line("dibcheck: the band could not be read back");
                            mem_free(0, raw, rawsize);
                            SetViewportOrgEx(G.memdc, 0, 0, NULL);
                            return 1;
                        }
                        b = p8_verify(raw, stride, wx, ax, ay, &d, &v, integer, &lo, &outside, &checked);
                        if (!integer)
                            nonint_px += (long)(v.x1 - v.x0) * (long)(v.y1 - v.y0);
                        loose += lo;
                        if (b) {
                            wrong_cases++;
                            bad_px += b;
                            if (wrong_cases <= 8)
                                log_line("dibcheck: case %dx%d at (%d,%d) clip %d origin %d window %d: %ld wrong pixels (%ld outside the visible part)",
                                         dw, dh, offs[oi][0], offs[oi][1], ci, ax, wi, b, (long)(outside - out0));
                        } else if (!control) {
                            /* negative control: one visible pixel changed must be found */
                            long l2 = 0, o2 = 0, c2 = 0;
                            int cx = (int)(v.x0 - wl), cy = (int)(v.y0 - ay);
                            raw[(unsigned long)cy * stride + (unsigned)(wx + cx)] ^= 0x55;
                            control = p8_verify(raw, stride, wx, ax, ay, &d, &v, integer, &l2, &o2, &c2) == 1 ? 1 : -1;
                        }
                    }
        }
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    mem_free(0, raw, rawsize);
    log_line("dibcheck: PAL8 %d cases (%d integer or 1:1), %ld visible pixels checked against the source, %ld wrong in %d cases (%ld outside the visible part)",
             cases, int_cases, checked, bad_px, wrong_cases, outside);
    log_line("dibcheck: PAL8 non-integer ratios: %ld visible pixels, %ld are a source pixel next to the destination pixel's footprint (none farther)",
             nonint_px, loose);
    log_line("dibcheck: PAL8 negative control (one pixel changed): %s", control == 1 ? "found" : "NOT FOUND");
    return wrong_cases != 0 || control != 1;
}

static int draw_dibcheck_in(void);
int draw_dibcheck(void)
{
    int r, saved = ss_gdi;
    ss_gdi = 1;                         /* it checks the GDI path (D-167: software stretching has ssdiff) */
    if (G.bpp == 8)
        r = draw_dibcheck8();           /* its own, smaller workspace */
    else if (!dws_get("dibcheck"))
        r = 1;
    else {
        r = draw_dibcheck_in();
        dws_put();
    }
    ss_gdi = saved;
    return r;
}

static int draw_dibcheck_in(void)
{
    static const int dims[][2] = {
        { 37, 29 }, { 74, 58 }, { 111, 87 }, { 148, 116 }, { 56, 44 }, { 25, 19 }, { 19, 15 }, { 74, 87 }, { 13, 9 }
    };
    static const int offs[][2] = { { 7, 5 }, { -3, -11 }, { 10, 90 }, { 128, 20 }, { 163, 3 }, { 150, 6 } };
    /* the last three reach the window's right side: its last column (the band's, in the second window) */
    static const int clips[][4] = { { 0, 0, 0, 0 }, { 5, 3, 9, 7 }, { 4, 2, 6, 3 }, { 1, 0, 0, 0 } };     /* insets l, t, r, b of the destination */
    static const int origins[] = { 40, 41 };      /* the band's pixel (0, 0) in page coordinates: even and odd */
    RECT area;
    int cdiff, di, oi, ci, wi, ai, cases = 0, bad = 0, exact_cases = 0, exact_ok = 0, in_sent = 0, out_bad = 0, nonblank = 0;
    int same_cases = 0, lsb_cases = 0, other_cases = 0, fixbad = 0, edgebad = 0;
    long px = 0, differ_lsb = 0, differ_other = 0, differ_known = 0, ident = 0, stretched_px = 0, stretched_lsb = 0;
    const int ay = 24;
    if (!G.band_bits || mask_kind() != MP_565 || G.band_w < DC_WW || G.band_h < DC_WH) {
        log_line("dibcheck: skipped (the band is not a 5-6-5 DIB section of at least %d x %d)", DC_WW, DC_WH);
        return 0;
    }
    dc_source();
    SelectClipRgn(G.memdc, NULL);
    for (ai = 0; ai < 2; ai++)
        for (wi = 0; wi < 2; wi++) {
            const int ax = origins[ai];
            area.left = ax;
            area.top = ay;
            area.right = ax + G.band_w;
            area.bottom = ay + G.band_h;
            SetViewportOrgEx(G.memdc, -ax, -ay, NULL);
            dc_wx = wi ? G.band_w - DC_WW : 0;
    for (di = 0; di < (int)(sizeof(dims) / sizeof(dims[0])); di++)
        for (oi = 0; oi < (int)(sizeof(offs) / sizeof(offs[0])); oi++)
            for (ci = 0; ci < (int)(sizeof(clips) / sizeof(clips[0])); ci++) {
                int dw = dims[di][0], dh = dims[di][1];
                int wl = ax + dc_wx;                       /* the window's left edge in page coordinates */
                sw_drect d, v;
                int pass, x, y, integer = dw % DC_W == 0 && dh % DC_H == 0, cs = 0, co = 0;
                d.x0 = wl + offs[oi][0];
                d.y0 = ay + offs[oi][1];
                d.x1 = d.x0 + dw;
                d.y1 = d.y0 + dh;
                v = d;
                v.x0 += clips[ci][0];
                v.y0 += clips[ci][1];
                v.x1 -= clips[ci][2];
                v.y1 -= clips[ci][3];
                /* the window of the band is the clip as well (the area, as the band is) */
                if (v.x0 < wl) v.x0 = wl;
                if (v.y0 < ay) v.y0 = ay;
                if (v.x1 > wl + DC_WW) v.x1 = wl + DC_WW;
                if (v.y1 > ay + DC_WH) v.y1 = ay + DC_WH;
                if (v.x1 <= v.x0 || v.y1 <= v.y0)
                    continue;
                cases++;
                for (pass = 0; pass < 4; pass++) {
                    int keep = G.odd565;
                    dc_fill(&area);
                    if (pass == 0 || pass == 2) {
                        fix_force = pass == 2;         /* 2: the compensation on the 5-5-5 path, which has no defect */
                        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB555, 16, (const sw_u8 *)dc_a);
                        fix_force = 0;
                    } else {
                        G.odd565 = pass == 3 ? 1 : keep;    /* 3: the compensation on, whatever the init decided */
                        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dc_b);
                        G.odd565 = keep;
                    }
                    dc_read(pass == 0 ? dc_ra : pass == 1 ? dc_rb : pass == 2 ? dc_rc : dc_rd);
                }
                if (memcmp(dc_rc, dc_ra, sizeof(dc_ra)) != 0) {
                    log_line("dibcheck: case %dx%d at (%d,%d) clip %d origin %d window %d: the compensation changes the 5-5-5 result",
                             dw, dh, offs[oi][0], offs[oi][1], ci, ax, wi);
                    fixbad++;
                }
                if (memcmp(dc_rd, dc_rb, sizeof(dc_rb)) != 0) {
                    log_line("dibcheck: case %dx%d at (%d,%d) clip %d origin %d window %d: the forced compensation changes the 5-6-5 result",
                             dw, dh, offs[oi][0], offs[oi][1], ci, ax, wi);
                    fixbad++;
                }
                cdiff = 0;
                for (y = 0; y < DC_WH; y++)
                    for (x = 0; x < DC_WW; x++) {
                        WORD a = dc_ra[y * DC_WW + x], b = dc_rb[y * DC_WW + x];
                        int inside = x + wl >= v.x0 && x + wl < v.x1 && y + ay >= v.y0 && y + ay < v.y1;
                        px++;
                        if (a != b) {
                            if ((a ^ b) & ~0x0020) {
                                co++;
                                if (dw == 25)
                                    differ_known++;        /* the 37 -> 25 shrink: its first column (dibmap) */
                                else
                                    differ_other++;
                            }
                            else
                                cs++, differ_lsb++;
                            if ((((a ^ b) & ~0x0020) && dw != 25) || (dw == DC_W && dh == DC_H)) {
                                if (!cdiff)
                                    log_line("dibcheck: case %dx%d at (%d,%d) clip %d origin %d window %d: first difference at "
                                             "window (%d,%d): 5-5-5 path 0x%04x, 5-6-5 path 0x%04x", dw, dh, offs[oi][0],
                                             offs[oi][1], ci, ax, wi, x, y, (unsigned)a, (unsigned)b);
                                cdiff++;
                            }
                        } else if (inside) {
                            ident++;
                        }
                        if (inside && (dw != DC_W || dh != DC_H))
                            stretched_px++;
                        if (inside && a != b && !((a ^ b) & ~0x0020) && (dw != DC_W || dh != DC_H))
                            stretched_lsb++;
                        if (inside && (a == DC_SENT || b == DC_SENT))
                            in_sent++;
                        if (!inside && (a != DC_SENT || b != DC_SENT))
                            out_bad++;
                        if (inside && b != 0)
                            nonblank++;
                    }
                if (dw == DC_W && dh == DC_H && (cs || co))
                    bad++;                             /* 1:1 is exact */
                if (!co && !cs)
                    same_cases++;
                else if (!co)
                    lsb_cases++;
                else
                    other_cases++;
                if (integer) {
                    int kx = dw / DC_W, ky = dh / DC_H, wrong = 0;
                    exact_cases++;
                    for (y = v.y0; y < v.y1; y++)
                        for (x = v.x0; x < v.x1; x++) {
                            int sx = (x - (int)d.x0) / kx, sy = (y - (int)d.y0) / ky;
                            WORD want = dc_b[(DC_H - 1 - sy) * DC_PITCH + sx];
                            if (dc_rb[(y - ay) * DC_WW + (x - wl)] != want)
                                wrong++;
                        }
                    if (!wrong)
                        exact_ok++;
                    else
                        log_line("dibcheck: integer case %dx%d at (%d,%d) clip %d origin %d window %d: %d 5-6-5 pixels differ "
                                 "from the source words", dw, dh, offs[oi][0], offs[oi][1], ci, ax, wi, wrong);
                }
            }
        }
    /* non-vacuity: one source pixel changed (the green LSB of 5-6-5 pixel (10, 10)) must be found at 1:1 */
    {
        sw_drect d, v;
        int found = 0, x, y, k = (DC_H - 1 - 10) * DC_PITCH + 10;
        WORD keep;
        area.left = 40;
        area.top = ay;
        area.right = 40 + G.band_w;
        area.bottom = ay + G.band_h;
        SetViewportOrgEx(G.memdc, -40, -ay, NULL);
        dc_wx = 0;
        d.x0 = 40 + 7;
        d.y0 = ay + 5;
        d.x1 = d.x0 + DC_W;
        d.y1 = d.y0 + DC_H;
        v = d;
        dc_fill(&area);
        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dc_b);
        dc_read(dc_ra);
        keep = dc_b[k];
        dc_b[k] = (WORD)(keep ^ 0x0020);
        dc_fill(&area);
        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dc_b);
        dc_read(dc_rb);
        dc_b[k] = keep;
        for (y = 0; y < DC_WH; y++)
            for (x = 0; x < DC_WW; x++)
                if (dc_ra[y * DC_WW + x] != dc_rb[y * DC_WW + x])
                    found++;
        if (found != 1)
            bad++;
        log_line("dibcheck: negative control (one 5-6-5 green LSB changed): %d pixel(s) differ (expected 1)", found);
    }
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    dc_wx = 0;
    edgebad = dibedge();
    if (differ_other || in_sent || out_bad || exact_ok != exact_cases || !nonblank || fixbad || edgebad)
        bad++;
    log_line("dibcheck: the odd-column compensation (G.odd565 = %d in production): forced on, results differ from the "
             "uncompensated 5-5-5 path and from the production 5-6-5 path in %d case(s); edge cases failed: %d", G.odd565, fixbad, edgebad);
    log_line("dibcheck: %d cases (%d integer-ratio; band origins even and odd; windows at the band's left and right edges), "
             "%ld pixels compared over the whole window", cases, exact_cases, px);
    log_line("dibcheck: 5-5-5 via BI_RGB vs 5-6-5 via BI_BITFIELDS: cases identical %d, cases differing only in the 6-bit "
             "green's lowest bit %d, cases differing otherwise %d; pixels differing only in that bit %ld (%ld of %ld stretched "
             "visible pixels), pixels differing otherwise %ld (%ld of them in the 37 -> 25 shrink, whose first source column the two paths choose "
             "differently; unexpected %ld)",
             same_cases, lsb_cases, other_cases, differ_lsb, stretched_lsb, stretched_px, differ_other + differ_known, differ_known,
             differ_other);
    log_line("dibcheck: sentinel left inside the visible rectangle %d, changed outside it %d; integer-ratio 5-6-5 cases exact "
             "against the source words %d/%d; %d non-zero visible pixels; %ld visible pixels identical", in_sent, out_bad,
             exact_ok, exact_cases, nonblank, ident);
    return bad;
}

/* The boundary cases of the production blit, on the whole band (D6.1): visible parts one, two, three and nine
   columns wide at the band's left edge and at its right edge (the destination running past it), at odd and
   even columns for both parities of the band's origin in the page, one row and twenty rows high, stretched
   by 2, 3, 3:2 (non-integer), 2:3 (shrink, the 37 -> 25 class) and to a width past the band. After each draw the
   whole band is scanned: outside the visible part every pixel must still be the sentinel (neighbouring columns
   and rows, both band edges, every other row), inside none may be, the 5-5-5 result must equal the 5-5-5
   result with the compensation forced, the 5-6-5 result must equal the 5-6-5 result with it forced, and
   the 5-6-5 result must equal the 5-5-5 result but for the green's lowest bit (the 37 -> 25 class: its first
   column), and for integer ratios the source words replicated. Returns the number of failed cases. */
#define DE_MAX DE_MAX_W

/* scans the band; the visible part (band coordinates) goes to store, anything else that is not the sentinel is
   counted and put back; returns the count, and in *insent the visible pixels that are still the sentinel */
static long de_scan(int vx0, int vy0, int vx1, int vy1, WORD *store, int *insent)
{
    long out = 0;
    int x, y, n = 0;
    *insent = 0;
    mask_flush();
    for (y = 0; y < G.band_h; y++) {
        WORD *row = (WORD *)(G.band_bits + (long)(G.band_h - 1 - y) * G.band_stride);
        for (x = 0; x < G.band_w; x++) {
            int inside = x >= vx0 && x < vx1 && y >= vy0 && y < vy1;
            if (inside) {
                if (row[x] == DC_SENT)
                    (*insent)++;
                store[n++] = row[x];
                row[x] = DC_SENT;
            } else if (row[x] != DC_SENT) {
                out++;
                row[x] = DC_SENT;
            }
        }
    }
    return out;
}

static int dibedge(void)
{
    static const int sizes[][2] = { { 74, 58 }, { 111, 87 }, { 55, 43 }, { 25, 19 }, { 24, 19 }, { 2100, 58 } };
    static const int widths[] = { 1, 2, 3, 9 };
    static const int rows[][2] = { { 0, 20 }, { 7, 1 } };         /* first visible row, rows */
    static const int origins[] = { 40, 41 };
    int si, wi, ci, ri, ai, side, cases = 0, bad = 0, bw = G.band_w, keep = G.odd565;
    long total_px = 0, path_diff = 0, path_total = 0, farpx = 0;
    int ay = 24, fx, fy;
    int ins[4];
    long outs[4];
    if (!G.band_bits || mask_kind() != MP_565 || bw < 64 || bw > DE_MAX || G.band_h < 40)
        return 0;
    for (fy = 0; fy < G.band_h; fy++)
        for (fx = 0; fx < bw; fx++)
            *band_px(fx, fy) = DC_SENT;
    for (ai = 0; ai < 2; ai++)
        for (si = 0; si < (int)(sizeof(sizes) / sizeof(sizes[0])); si++)
            for (wi = 0; wi < (int)(sizeof(widths) / sizeof(widths[0])); wi++)
                for (side = 0; side < 2; side++)
                    for (ci = 0; ci < 4; ci++)
                        for (ri = 0; ri < 2; ri++) {
                            int ax = origins[ai], dw = sizes[si][0], dh = sizes[si][1], n = widths[wi];
                            int c0 = side == 0 ? ci : bw - n - ci;         /* visible columns [c0, c0 + n) of the band */
                            int vy0 = rows[ri][0], vh = rows[ri][1];
                            int pass, x, y, cnt, fail = 0, wide = dw > 1000;
                            int bx0, bx1, by0, by1, dx0, dy0;
                            sw_drect d, v;
                            RECT area;
                            if (wide && side == 0 && ci > 0)
                                continue;
                            if (wide) {                            /* wider than the band: the whole row is visible */
                                c0 = 0;
                                n = bw;
                            }
                            dx0 = wide ? -7 : c0 - 5;              /* the destination, in band coordinates */
                            dy0 = vy0 - 3;
                            bx0 = c0 > dx0 ? c0 : dx0;             /* the visible part: the intersection */
                            bx1 = c0 + n < dx0 + dw ? c0 + n : dx0 + dw;
                            by0 = vy0 > dy0 ? vy0 : dy0;
                            by1 = vy0 + vh < dy0 + dh ? vy0 + vh : dy0 + dh;
                            if (bx1 > bw) bx1 = bw;
                            if (bx0 < 0) bx0 = 0;
                            if (bx1 <= bx0 || by1 <= by0 || (bx1 - bx0) * (by1 - by0) > DE_MAX)
                                continue;
                            area.left = ax;
                            area.top = ay;
                            area.right = ax + bw;
                            area.bottom = ay + G.band_h;
                            SetViewportOrgEx(G.memdc, -ax, -ay, NULL);
                            d.x0 = ax + dx0;
                            d.x1 = d.x0 + dw;
                            d.y0 = ay + dy0;
                            d.y1 = d.y0 + dh;
                            v.x0 = ax + bx0;
                            v.x1 = ax + bx1;
                            v.y0 = ay + by0;
                            v.y1 = ay + by1;
                            cases++;
                            for (pass = 0; pass < 4; pass++) {
                                int sk = G.odd565;
                                if (pass == 0 || pass == 2) {
                                    fix_force = pass == 2;
                                    blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB555, 16, (const sw_u8 *)dc_a);
                                    fix_force = 0;
                                } else {
                                    G.odd565 = pass == 3 ? 1 : keep;
                                    blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dc_b);
                                    G.odd565 = sk;
                                }
                                outs[pass] = de_scan(bx0, by0, bx1, by1, de_s[pass], &ins[pass]);
                                if (outs[pass] || ins[pass])
                                    fail = 1;
                                total_px += (long)bw * G.band_h;
                            }
                            n = bx1 - bx0;
                            vh = by1 - by0;
                            cnt = n * vh;
                            if (memcmp(de_s[2], de_s[0], (size_t)cnt * 2) != 0 || memcmp(de_s[3], de_s[1], (size_t)cnt * 2) != 0)
                                fail = 1;
                            for (y = 0; y < vh; y++)
                                for (x = 0; x < n; x++) {
                                    WORD a5 = de_s[0][y * n + x], b6 = de_s[1][y * n + x];
                                    int px = bx0 + x - dx0, py = by0 + y - dy0;          /* in the destination */
                                    int sx = (int)(((2L * px + 1) * DC_W) / (2L * dw)), sy = (int)(((2L * py + 1) * DC_H) / (2L * dh));
                                    int nearpx = 0, i, j;
                                    path_total++;
                                    if ((a5 ^ b6) & ~0x0020) {
                                        path_diff++;
                                        if (dw % DC_W == 0 && dh % DC_H == 0 && !wide)
                                            fail = 1;                 /* integer ratios: the paths agree but for the green bit */
                                    }
                                    for (j = -1; j <= 1 && !nearpx; j++)
                                        for (i = -1; i <= 1 && !nearpx; i++) {
                                            int qx = sx + i, qy = sy + j;
                                            if (qx >= 0 && qx < DC_W && qy >= 0 && qy < DC_H && b6 == dc_b[(DC_H - 1 - qy) * DC_PITCH + qx])
                                                nearpx = 1;
                                        }
                                    if (!nearpx) {
                                        farpx++;
                                        fail = 1;                     /* a pixel that is none of the source pixels around its place */
                                    }
                                }
                            if (!wide && dw % DC_W == 0 && dh % DC_H == 0) {
                                int kx = dw / DC_W, ky = dh / DC_H;
                                for (y = 0; y < vh && !fail; y++)
                                    for (x = 0; x < n && !fail; x++) {
                                        int sx = (bx0 + x - dx0) / kx, sy = (by0 + y - dy0) / ky;
                                        if (de_s[1][y * n + x] != dc_b[(DC_H - 1 - sy) * DC_PITCH + sx])
                                            fail = 1;
                                    }
                            }
                            if (fail) {
                                bad++;
                                log_line("dibcheck: edge case %dx%d, visible columns %d..%d rows %d..%d, origin %d: failed "
                                         "(outside changed %ld/%ld/%ld/%ld, sentinel inside %d/%d/%d/%d)", dw, dh, bx0, bx1 - 1, by0,
                                         by1 - 1, ax, outs[0], outs[1], outs[2], outs[3], ins[0], ins[1], ins[2], ins[3]);
                            }
                        }
    G.odd565 = keep;
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    log_line("dibcheck: %d edge cases (visible parts 1-9 columns wide at both band edges, both origin parities, 1 and 20 rows, "
             "stretched 2:1, 3:1, 3:2, 2:3 and past the band's width), the whole band scanned after each of 4 draws "
             "(%ld pixels); failed: %d", cases, total_px, bad);
    log_line("dibcheck: edge cases, visible pixels %ld: the 5-6-5 and 5-5-5 paths differ beyond the green's lowest bit in %ld "
             "(non-integer ratios only), pixels that are none of the source pixels around their place: %ld", path_total, path_diff, farpx);
    return bad;
}

/* Diagnosis behind dibcheck (D6.1): which source pixel each destination pixel shows (geometry, from
   sources that encode their own x and y), and what the colour conversion does to each channel level
   (flat sources), for the 5-5-5 BI_RGB path and the 5-6-5 BITFIELDS path, at 1:1 and stretched. */
static int draw_dibmap_in(void);
int draw_dibmap(void)
{
    int r, saved = ss_gdi;
    if (!dws_get("dibmap"))
        return 1;
    ss_gdi = 1;                         /* the GDI path's mapping */
    r = draw_dibmap_in();
    ss_gdi = saved;
    dws_put();
    return r;
}

static int draw_dibmap_in(void)
{
    static const int ratios[][2] = { { 2, 1 }, { 3, 1 }, { 3, 2 }, { 2, 3 }, { 1, 2 } };   /* dest : source */
    RECT area;
    int ri, x, y, k, bad_total = 0;
    const int ax = 40, ay = 24;
    if (!G.band_bits || mask_kind() != MP_565 || G.band_w < DC_WW || G.band_h < DC_WH) {
        log_line("dibmap: skipped (the band is not a 5-6-5 DIB section)");
        return 0;
    }
    for (y = 0; y < DC_H; y++)
        for (x = 0; x < DC_PITCH; x++) {
            WORD xx = (WORD)(x < DC_W ? x : 0), yy = (WORD)y;
            dm_ga[(DC_H - 1 - y) * DC_PITCH + x] = (WORD)(((xx & 31) << 10) | ((xx >> 5) << 5) | (yy & 31));
            dm_gb[(DC_H - 1 - y) * DC_PITCH + x] = (WORD)(((xx & 31) << 11) | ((xx >> 5) << 6) | (yy & 31));
        }
    area.left = ax;
    area.top = ay;
    area.right = ax + G.band_w;
    area.bottom = ay + G.band_h;
    SetViewportOrgEx(G.memdc, -ax, -ay, NULL);
    SelectClipRgn(G.memdc, NULL);
    for (ri = 0; ri < 2 * (int)(sizeof(ratios) / sizeof(ratios[0])); ri++) {
        int xo = 7 + ri / (int)(sizeof(ratios) / sizeof(ratios[0]));
        int rr_ = ri % (int)(sizeof(ratios) / sizeof(ratios[0]));
        int dw = DC_W * ratios[rr_][0] / ratios[rr_][1], dh = DC_H * ratios[rr_][0] / ratios[rr_][1];
        sw_drect d, v;
        int pass, mx = 0, my = 0, cnt_x[2][4], line = 0;
        char s[2][160];
        int sxs[2][DC_WW], sys_[2][DC_WH];
        d.x0 = ax + xo;
        d.y0 = ay + 5;
        d.x1 = d.x0 + dw;
        d.y1 = d.y0 + dh;
        v = d;
        memset(cnt_x, 0, sizeof(cnt_x));
        for (pass = 0; pass < 2; pass++) {
            dc_fill(&area);
            if (pass == 0)
                blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB555, 16, (const sw_u8 *)dm_ga);
            else
                blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dm_gb);
            dc_read(pass ? dc_rb : dc_ra);
            /* decode along the middle row (x) and the middle column (y) */
            for (x = 0; x < dw; x++) {
                WORD w = (pass ? dc_rb : dc_ra)[(5 + dh / 2) * DC_WW + 7 + x];
                sxs[pass][x] = ((w >> 11) & 31) | ((((w >> 5) & 63) >> 1) << 5);
            }
            for (y = 0; y < dh; y++) {
                WORD w = (pass ? dc_rb : dc_ra)[(5 + y) * DC_WW + 7 + dw / 2];
                sys_[pass][y] = w & 31;
            }
        }
        {   /* raw words around both horizontal edges of the middle row, both paths (outside = sentinel or older content) */
            int pp;
            for (pp = 0; pp < 2; pp++) {
                char eb[200];
                const WORD *rr = pp ? dc_rb : dc_ra;
                int base = (5 + dh / 2) * DC_WW + 7;
                eb[0] = 0;
                for (x = -2; x < 4; x++)
                    wsprintfA(eb + lstrlenA(eb), " %04x", rr[base + x]);
                wsprintfA(eb + lstrlenA(eb), " |");
                for (x = dw - 4; x < dw + 2; x++)
                    wsprintfA(eb + lstrlenA(eb), " %04x", rr[base + x]);
                log_line("dibmap: %d:%d edges (x=-2..3 | dw-4..dw+1) %s:%s", ratios[rr_][0], ratios[rr_][1], pp ? "5-6-5" : "5-5-5", eb);
            }
        }
        for (x = 0; x < dw; x++)
            if (sxs[0][x] != sxs[1][x])
                mx++;
        for (y = 0; y < dh; y++)
            if (sys_[0][y] != sys_[1][y])
                my++;
        for (pass = 0; pass < 2; pass++) {
            s[pass][0] = 0;
            for (k = 0; k < 14 && k < dw; k++)
                wsprintfA(s[pass] + lstrlenA(s[pass]), "%d,", sxs[pass][k]);
        }
        log_line("dibmap: x0 %d, %d:%d (%dx%d): columns whose source x differs %d of %d, rows whose source y differs %d of %d; "
                 "first source x: 5-5-5 [%s] 5-6-5 [%s]", xo, ratios[rr_][0], ratios[rr_][1], dw, dh, mx, dw, my, dh, s[0], s[1]);
        bad_total += mx + my;
        (void)line;
    }
    /* full source column and row sequences of non-integer shrinks, both paths, even x0 */
    {
        static const int sz[][2] = { { 25, 19 }, { 24, 19 }, { 26, 20 }, { 19, 15 }, { 13, 9 }, { 56, 44 } };
        int zi;
        for (zi = 0; zi < (int)(sizeof(sz) / sizeof(sz[0])); zi++) {
            int pass, dw = sz[zi][0], dh = sz[zi][1];
            char sq[2][2][200];
            for (pass = 0; pass < 2; pass++) {
                sw_drect d, v;
                d.x0 = ax + 8;
                d.y0 = ay + 6;
                d.x1 = d.x0 + dw;
                d.y1 = d.y0 + dh;
                v = d;
                dc_fill(&area);
                if (pass == 0)
                    blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB555, 16, (const sw_u8 *)dm_ga);
                else
                    blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dm_gb);
                dc_read(dc_ra);
                sq[pass][0][0] = sq[pass][1][0] = 0;
                for (x = 0; x < dw; x++) {
                    WORD w = dc_ra[(6 + dh / 2) * DC_WW + 8 + x];
                    int sx = ((w >> 11) & 31) | ((((w >> 5) & 63) >> 1) << 5);          /* the band is 5-6-5 either way */
                    wsprintfA(sq[pass][0] + lstrlenA(sq[pass][0]), "%d,", sx);
                }
                for (y = 0; y < dh; y++) {
                    WORD w = dc_ra[(6 + y) * DC_WW + 8 + dw / 2];
                    wsprintfA(sq[pass][1] + lstrlenA(sq[pass][1]), "%d,", w & 31);
                }
            }
            log_line("dibmap: %dx%d columns 5-5-5 [%s]", dw, dh, sq[0][0]);
            log_line("dibmap: %dx%d columns 5-6-5 [%s]", dw, dh, sq[1][0]);
            log_line("dibmap: %dx%d rows    5-5-5 [%s]", dw, dh, sq[0][1]);
            log_line("dibmap: %dx%d rows    5-6-5 [%s]", dw, dh, sq[1][1]);
        }
    }
    /* does the horizontal placement depend on the destination x (alignment) or on the destination width? */
    {
        static const int dws[] = { 74, 75, 111, 55, 18, 37, 38, 148 };
        int wi, x0;
        for (wi = 0; wi < (int)(sizeof(dws) / sizeof(dws[0])); wi++) {
            char o[2][64];
            int pass;
            for (pass = 0; pass < 2; pass++) o[pass][0] = 0;
            for (x0 = 0; x0 < 8; x0++) {
                sw_drect d, v;
                for (pass = 0; pass < 2; pass++) {
                    int lead = 0, trail = 0, xx;
                    WORD last, first;
                    const WORD *rr;
                    d.x0 = ax + x0;
                    d.y0 = ay + 5;
                    d.x1 = d.x0 + dws[wi];
                    d.y1 = d.y0 + 58;
                    v = d;
                    dc_fill(&area);
                    if (pass == 0)
                        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB555, 16, (const sw_u8 *)dm_ga);
                    else
                        blit_dib(&d, &v, &area, DC_W, DC_H, SW_PF_RGB565, 16, (const sw_u8 *)dm_gb);
                    dc_read(pass ? dc_rb : dc_ra);
                    rr = (pass ? dc_rb : dc_ra) + (5 + 29) * DC_WW + x0;
                    first = rr[0];
                    last = rr[dws[wi] - 1];
                    while (lead < dws[wi] && rr[lead] == first) lead++;
                    while (trail < dws[wi] && rr[dws[wi] - 1 - trail] == last) trail++;
                    xx = lstrlenA(o[pass]);
                    if (xx < 50) wsprintfA(o[pass] + xx, " %d/%d", lead, trail);
                }
            }
            log_line("dibmap: dest width %d, x0 0..7, leading/trailing run of the edge columns: 5-5-5:%s  5-6-5:%s", dws[wi], o[0], o[1]);
        }
    }
    /* request start parity x clip-left parity (5-6-5, 2:1, 74 wide): what the visible pixels show */
    {
        int s0, cd, pass;
        for (pass = 1; pass >= 0; pass--)
            for (s0 = 0; s0 < 2; s0++)
                for (cd = 0; cd < 5; cd++) {
                    int bad = 0, i, nvis = 74 - cd, shown;
                    char o[120];
                    sw_drect d, v;
                    RECT ar;
                    ar = area;
                    d.x0 = ax + 10 + s0;
                    d.y0 = ay + 5;
                    d.x1 = d.x0 + 74;
                    d.y1 = d.y0 + 58;
                    v = d;
                    v.x0 += cd;
                    dc_fill(&ar);
                    /* a full-height clip, drawn the same way the production path draws a stretch */
                    SetRectRgn(G.rgn, (int)(v.x0 - ax), (int)(v.y0 - ay), (int)(v.x1 - ax), (int)(v.y1 - ay));
                    SelectClipRgn(G.memdc, G.rgn);
                    {
                        BITMAPINFO *info = (BITMAPINFO *)&bmi;
                        bmi.h.biWidth = DC_W;
                        bmi.h.biBitCount = 16;
                        bmi.h.biClrUsed = 0;
                        bmi.h.biHeight = DC_H;
                        if (pass) set_bitfields565(&bmi.h, bmi.pal); else bmi.h.biCompression = BI_RGB;
                        StretchDIBits(G.memdc, (int)d.x0, (int)d.y0, 74, 58, 0, 0, DC_W, DC_H, pass ? (const sw_u8 *)dm_gb : (const sw_u8 *)dm_ga,
                                      info, DIB_RGB_COLORS, SRCCOPY);
                    }
                    SelectClipRgn(G.memdc, NULL);
                    dc_read(dc_ra);
                    o[0] = 0;
                    for (i = 0; i < nvis; i++) {
                        WORD w = dc_ra[(5 + 29) * DC_WW + 10 + s0 + cd + i];
                        int sx = pass ? (((w >> 11) & 31) | (((w >> 5) & 63) >> 1 << 5)) : (((w >> 10) & 31) | (((w >> 5) & 31) << 5));
                        int want = (cd + i) / 2;
                        if (sx != want) bad++;
                        if (i < 5) wsprintfA(o + lstrlenA(o), "%d,", sx);
                    }
                    shown = nvis;
                    log_line("dibmap: %s, request x %s, clip left +%d (%s): visible %d pixels, %d not at their ideal source column; first: %s",
                             pass ? "5-6-5" : "5-5-5", s0 ? "odd" : "even", cd, ((s0 + cd) & 1) ? "odd" : "even", shown, bad, o);
                }
    }
    /* colour: flat sources, every level of each channel, centre pixel of the result */
    {
        static const struct { int dw; const char *name; } sc[3] = { { 4, "1:1" }, { 8, "2:1" }, { 6, "3:2" } };
        int ch, si, lv;
        for (ch = 0; ch < 3; ch++) {
            for (si = 0; si < 3; si++) {
                char row[200];
                int diffs = 0;
                row[0] = 0;
                for (lv = 0; lv < 32; lv++) {
                    WORD w5 = (WORD)(ch == 0 ? lv << 10 : ch == 1 ? lv << 5 : lv);
                    WORD w6 = (WORD)(ch == 0 ? lv << 11 : ch == 1 ? lv << 6 : lv);
                    sw_drect d, v;
                    int px;
                    WORD ra, rb;
                    for (k = 0; k < 16; k++)
                        dm_fa[k] = w5, dm_fb[k] = w6;
                    d.x0 = ax + 3;
                    d.y0 = ay + 2;
                    d.x1 = d.x0 + sc[si].dw;
                    d.y1 = d.y0 + sc[si].dw;
                    v = d;
                    dc_fill(&area);
                    blit_dib(&d, &v, &area, 4, 4, SW_PF_RGB555, 16, (const sw_u8 *)dm_fa);
                    dc_read(dc_ra);
                    dc_fill(&area);
                    blit_dib(&d, &v, &area, 4, 4, SW_PF_RGB565, 16, (const sw_u8 *)dm_fb);
                    dc_read(dc_rb);
                    px = (2 + sc[si].dw / 2) * DC_WW + 3 + sc[si].dw / 2;
                    ra = dc_ra[px];
                    rb = dc_rb[px];
                    if (ra != rb)
                        diffs++;
                    /* the channel's level as the band holds it */
                    if (lv == 1 || lv == 5 || lv == 16 || lv == 30 || lv == 31) {
                        int la = ch == 0 ? ra >> 11 : ch == 1 ? (ra >> 5) & 63 : ra & 31;
                        int lb = ch == 0 ? rb >> 11 : ch == 1 ? (rb >> 5) & 63 : rb & 31;
                        wsprintfA(row + lstrlenA(row), " %d->%d/%d", lv, la, lb);
                    }
                }
                log_line("dibmap: %s channel at %s: levels where the 5-5-5 and 5-6-5 results differ %d of 32; "
                         "level->5-5-5 result/5-6-5 result:%s", ch == 0 ? "red" : ch == 1 ? "green" : "blue", sc[si].name,
                         diffs, row);
                bad_total += diffs;
            }
        }
    }
    SetViewportOrgEx(G.memdc, 0, 0, NULL);
    return 0;
}
