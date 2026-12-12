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
    make_palette();
    memcpy(sess_pal, pal8, sizeof(pal8));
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
    case SW_PF_RGB888: return 24;
    }
    return 0;   /* RGB565 is not declared by this client: placeholder */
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

static void draw_image(const sw_rec *rec, sw_i32 ox, sw_i32 oy, const RECT *area)
{
    const sw_rec_image *b = (const sw_rec_image *)sw_rec_body(rec);
    const sw_image *im;
    sw_draw dr;
    sw_drect d, cl, v;
    sw_i32 dw, dh, iw, ih;
    sw_u32 stride;
    int bits;
    const sw_u8 *pix;
    BITMAPINFO *info = (BITMAPINFO *)&bmi;
    UINT use = DIB_RGB_COLORS;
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
    iw = im->width;
    ih = im->height;
    stride = ((sw_u32)iw * (sw_u32)bits + 31) / 32 * 4;
    pix = (const sw_u8 *)dr.pixels;
    bmi.h.biWidth = iw;
    bmi.h.biBitCount = (WORD)bits;
    bmi.h.biClrUsed = bits == 8 ? 256 : 0;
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
    } else {
        /* stretched: the source rows and columns that cover the visible part,
           to their place in the destination, clipped to it */
        int sx0 = muldiv_floor(v.x0 - d.x0, iw, dw), sx1 = muldiv_ceil(v.x1 - d.x0, iw, dw, iw);
        int sy0 = muldiv_floor(v.y0 - d.y0, ih, dh), sy1 = muldiv_ceil(v.y1 - d.y0, ih, dh, ih);
        sw_i32 ex0 = d.x0 + MulDiv(sx0, (int)dw, (int)iw), ex1 = d.x0 + MulDiv(sx1, (int)dw, (int)iw);
        sw_i32 ey0 = d.y0 + MulDiv(sy0, (int)dh, (int)ih), ey1 = d.y0 + MulDiv(sy1, (int)dh, (int)ih);
        LONGLONG t;
        if (sx1 <= sx0 || sy1 <= sy0)
            return;
        bmi.h.biHeight = ibmi.h.biHeight = sy1 - sy0;
        SetRectRgn(G.rgn, (int)(v.x0 - area->left), (int)(v.y0 - area->top),
                   (int)(v.x1 - area->left), (int)(v.y1 - area->top));
        SelectClipRgn(G.memdc, G.rgn);
        t = perf_on() ? clock_now() : 0;
        StretchDIBits(G.memdc, (int)ex0, (int)ey0, (int)(ex1 - ex0), (int)(ey1 - ey0), sx0, 0,
                      sx1 - sx0, sy1 - sy0, pix + (sw_u32)(ih - sy1) * stride,
                      info, use, SRCCOPY);
        if (t)
            perf_gdi_dib(clock_us(t), 1);
        SelectClipRgn(G.memdc, NULL);
    }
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
