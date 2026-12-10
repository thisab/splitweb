/* Splitweb Win32 client: coverage masks (mask.h, D-117). */
#include <string.h>
#include "mask.h"

#define ROP_DSPDXAX 0x00E20746UL   /* D ^ (S & (P ^ D)): P where S is 1 */
#define INKS 8

typedef BOOL (WINAPI *flush_fn)(void);

static int kind = MP_NONE;          /* band format */
static int pal8;                    /* a 256-colour palette device */
static int forced = -1;
static flush_fn gdi_flush;

static HDC sdc;                     /* the scratch pixel the inks are read from */
static HBITMAP sbm, sbm_old;
static mp_u8 *sbits;

static mp_ink inks[INKS];
static int ink_n, ink_next;

static HBRUSH brush;                /* palette band: the brush of the last colour */
static COLORREF brush_col;          /* ... as pal_color gave it */
static unsigned long brush_serial;  /* ... for this drawing palette: a PALETTEINDEX
                                       names another colour in another palette */

static mask_stats st;

static struct {
    BITMAPINFOHEADER h;
    DWORD masks[3];
} dibi;                             /* the band's and the scratch pixel's format */

static struct {
    BITMAPINFOHEADER h;
    RGBQUAD c[2];
} mono;                             /* 1-bit rows: 0 black, 1 white */

/* Windows 9x does not batch GDI calls; GdiFlush matters where it does
   (Windows NT), and is resolved at run time as in the 3.4a study */
static void flush(void)
{
    if (gdi_flush)
        gdi_flush();
}

static void dib_format(int w, int h)
{
    memset(&dibi, 0, sizeof(dibi));
    dibi.h.biSize = sizeof(BITMAPINFOHEADER);
    dibi.h.biWidth = w;
    dibi.h.biHeight = h;      /* bottom-up */
    dibi.h.biPlanes = 1;
    dibi.h.biBitCount = (WORD)(8 * mp_bytes(kind));
    dibi.h.biCompression = BI_RGB;
    if (kind == MP_565) {
        dibi.h.biCompression = BI_BITFIELDS;
        dibi.masks[0] = 0xF800UL;
        dibi.masks[1] = 0x07E0UL;
        dibi.masks[2] = 0x001FUL;
    }
}

/* Probe pixels: red, green, blue, white in a compatible bitmap, read raw. */
static int detect(HDC screen, int bits)
{
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bm = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, 8, 1)), old;
    mp_u8 raw[32];
    int k = MP_NONE;
    if (dc && bm) {
        old = (HBITMAP)SelectObject(dc, bm);
        SetPixel(dc, 0, 0, RGB(255, 0, 0));
        SetPixel(dc, 1, 0, RGB(0, 255, 0));
        SetPixel(dc, 2, 0, RGB(0, 0, 255));
        SetPixel(dc, 3, 0, RGB(255, 255, 255));
        flush();
        SelectObject(dc, old);
        memset(raw, 0, sizeof(raw));
        if (GetBitmapBits(bm, (LONG)sizeof(raw), raw) > 0)
            k = mp_classify(bits, raw);
        if (bits == 16 || bits == 24 || bits == 32) {
            int i, n = bits / 8;
            char hex[3 * 4 * 4 + 1];
            const char *dig = "0123456789abcdef";
            for (i = 0; i < 4 * n; i++) {
                hex[i * 2] = dig[raw[i] >> 4];
                hex[i * 2 + 1] = dig[raw[i] & 15];
            }
            hex[i * 2] = 0;
            log_line("masks: probe pixels (red, green, blue, white) %s", hex);
        }
    }
    gdi_delete(bm);
    if (dc)
        DeleteDC(dc);
    return k;
}

int mask_init(HDC screen)
{
    HMODULE gdi = GetModuleHandleA("GDI32.DLL");
    int bits = GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES);
    mask_free();
    memset(&st, 0, sizeof(st));
    gdi_flush = gdi ? (flush_fn)GetProcAddress(gdi, "GdiFlush") : 0;
    pal8 = bits == 8 && (GetDeviceCaps(screen, RASTERCAPS) & RC_PALETTE) != 0;
    kind = detect(screen, bits);
    memset(&mono, 0, sizeof(mono));
    mono.h.biSize = sizeof(BITMAPINFOHEADER);
    mono.h.biPlanes = 1;
    mono.h.biBitCount = 1;
    mono.h.biCompression = BI_RGB;
    mono.c[1].rgbRed = mono.c[1].rgbGreen = mono.c[1].rgbBlue = 255;
    if (kind != MP_NONE) {
        dib_format(1, 1);
        sdc = CreateCompatibleDC(screen);
        sbm = sdc ? (HBITMAP)gdi_new(CreateDIBSection(screen, (BITMAPINFO *)&dibi, DIB_RGB_COLORS,
                                                     (void **)&sbits, NULL, 0)) : 0;
        if (!sdc || !sbm || !sbits) {
            log_line("masks: the scratch pixel could not be created; no masks");
            mask_free();
            kind = MP_NONE;
        } else {
            sbm_old = (HBITMAP)SelectObject(sdc, sbm);
        }
    }
    log_line("masks: %d bits per pixel%s, band format %s", bits, pal8 ? " (palette)" : "", mp_name(kind));
    return kind;
}

void mask_free(void)
{
    if (sdc) {
        if (sbm_old)
            SelectObject(sdc, sbm_old);
        DeleteDC(sdc);
    }
    gdi_delete(sbm);
    gdi_delete(brush);
    sdc = 0;
    sbm = sbm_old = 0;
    sbits = 0;
    brush = 0;
    ink_n = ink_next = 0;
}

HBITMAP mask_band_create(HDC screen, int w, int h, mp_u8 **bits, long *stride)
{
    HBITMAP b = 0;
    *bits = 0;
    *stride = 0;
    if (kind != MP_NONE) {
        dib_format(w, h);
        b = (HBITMAP)gdi_new(CreateDIBSection(screen, (BITMAPINFO *)&dibi, DIB_RGB_COLORS,
                                             (void **)bits, NULL, 0));
        if (b && *bits) {
            *stride = ((long)w * 8L * mp_bytes(kind) + 31L) / 32L * 4L;
            return b;
        }
        gdi_delete(b);
        *bits = 0;
        log_line("masks: the band could not be a DIB section; no masks");
        mask_free();
        kind = MP_NONE;
    }
    return (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, w, h));
}

int mask_kind(void)
{
    return kind;
}

int mask_caps(void)
{
    if (forced >= 0)
        return forced;
    if (kind != MP_NONE)
        return MASK_CAP_1BPP | MASK_CAP_2BPP;
    if (pal8 && pal_active())
        return MASK_CAP_1BPP;
    return 0;
}

/* What the renderer can draw now, once the palette is set up (the palette
   path needs it): logged after drawing's initialization and after a palette
   change. Offered (HELLO) and enabled (HELLO_ACK) features are net.c's. */
void mask_log_caps(const char *when)
{
    int c = mask_caps();
    log_line("masks: renderer supports %s (%s%s)",
             (c & MASK_CAP_2BPP) ? "MASKS, MASKS_2BPP" : (c & MASK_CAP_1BPP) ? "MASKS" : "none", when,
             forced >= 0 ? ", forced by test" : "");
}

int mask_session_ok(unsigned long features, int caps)
{
    if ((features & SW_FEATURE_BIT(SW_FEAT_MASKS)) && !(caps & MASK_CAP_1BPP))
        return 0;
    if ((features & SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)) && !(caps & MASK_CAP_2BPP))
        return 0;
    return 1;
}

const mp_ink *mask_ink(int r, int g, int b)
{
    int i;
    mp_ink *k;
    RECT rc;
    for (i = 0; i < ink_n; i++)
        if (inks[i].r == r && inks[i].g == g && inks[i].b == b) {
            st.ink_hits++;
            return &inks[i];
        }
    if (!sdc)
        return 0;
    /* the pixel a solid fill of this colour gives, exactly as draw.c fills */
    rc.left = rc.top = 0;
    rc.right = rc.bottom = 1;
    SetBkColor(sdc, pal_color(r, g, b));
    ExtTextOutA(sdc, 0, 0, ETO_OPAQUE, &rc, "", 0, NULL);
    flush();
    k = &inks[ink_next];
    ink_next = (ink_next + 1) % INKS;
    if (ink_n < INKS)
        ink_n++;
    mp_ink_prepare(k, kind, r, g, b, sbits);
    st.ink_misses++;
    return k;
}

/* the palette band: MASK1 rows by GDI */
static void draw_mono(const mask_band *band, const sw_image *im, const sw_u8 *pix, const sw_drect *d,
                      const sw_drect *v, int r, int g, int b)
{
    COLORREF c = pal_color(r, g, b);
    sw_u32 stride = ((sw_u32)im->width + 31) / 32 * 4;
    sw_i32 ty0 = v->y0 - d->y0, ty1 = v->y1 - d->y0;
    HGDIOBJ old;
    if (!brush || c != brush_col || pal_serial() != brush_serial) {
        gdi_delete(brush);
        brush = (HBRUSH)gdi_new(CreateSolidBrush(c));
        brush_col = c;
        brush_serial = pal_serial();
        st.brushes++;
        if (!brush)
            return;
    }
    mono.h.biWidth = im->width;
    mono.h.biHeight = ty1 - ty0;
    old = SelectObject(band->dc, brush);
    StretchDIBits(band->dc, (int)v->x0, (int)v->y0, (int)(v->x1 - v->x0), (int)(ty1 - ty0),
                  (int)(v->x0 - d->x0), 0, (int)(v->x1 - v->x0), (int)(ty1 - ty0),
                  pix + (sw_u32)(im->height - ty1) * stride,
                  (BITMAPINFO *)&mono, DIB_RGB_COLORS, ROP_DSPDXAX);
    SelectObject(band->dc, old);
}

void mask_draw(const mask_band *band, const sw_image *im, const void *pix, const sw_drect *d,
               const sw_drect *v, int r, int g, int b)
{
    sw_u32 mstride;
    const mp_ink *ink;
    sw_i32 y;
    int bpp, n;
    if (!im || !pix || !sw_format_is_mask(im->format)) {
        st.missing++;
        return;
    }
    if (v->x0 >= v->x1 || v->y0 >= v->y1)
        return;
    n = (int)(v->x1 - v->x0);
    if (!band->bits) {
        if (!pal8 || !pal_active() || im->format != SW_PF_MASK1) {
            st.unsupported++;
            return;
        }
        draw_mono(band, im, (const sw_u8 *)pix, d, v, r, g, b);
        st.drawn++;
        st.pixels += (unsigned long)n * (unsigned long)(v->y1 - v->y0);
        return;
    }
    ink = mask_ink(r, g, b);
    if (!ink) {
        st.unsupported++;
        return;
    }
    flush();     /* GDI's pending drawing reaches the pixels first */
    bpp = mp_bytes(kind);
    mstride = ((sw_u32)im->width * (im->format == SW_PF_MASK1 ? 1U : 2U) + 31) / 32 * 4;
    for (y = v->y0; y < v->y1; y++) {
        sw_i32 j = y - d->y0;
        const sw_u8 *mrow = (const sw_u8 *)pix + (sw_u32)(im->height - 1 - j) * mstride;
        mp_u8 *dst = band->bits + (long)(band->h - 1 - (y - band->top)) * band->stride
                     + (long)(v->x0 - band->left) * bpp;
        mp_compose(ink, dst, mrow, im->format == SW_PF_MASK1 ? MP_MASK1 : MP_MASK2,
                   (mp_u32)(v->x0 - d->x0), n);
    }
    st.drawn++;
    st.pixels += (unsigned long)n * (unsigned long)(v->y1 - v->y0);
}

void mask_flush(void)
{
    flush();
}

const mask_stats *mask_get_stats(void)
{
    return &st;
}

void mask_test_force(int caps)
{
    forced = caps;
}

int mask_test_forced(void)
{
    return forced;
}
