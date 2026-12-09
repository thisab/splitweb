/* Host mock of the displays src/mask.c draws masks on (tests/test_mask.c).
 *
 * Modelled:
 * - GetDeviceCaps: BITSPIXEL, PLANES, RASTERCAPS (RC_PALETTE at 8 bits);
 * - compatible bitmaps in the display's raw format (16-bit words in the
 *   display's channel order, 24/32-bit BGR(X), 8-bit indices), top-down rows
 *   aligned to 16 bits, read with GetBitmapBits;
 * - SetPixel into a compatible bitmap (the probe pixels);
 * - DIB sections of 16 bits (BI_RGB: 5-5-5; BI_BITFIELDS F800/07E0/001F: 5-6-5),
 *   24 and 32 bits, bottom-up, 32-bit aligned rows;
 * - ExtTextOutA(ETO_OPAQUE) fills with the DC's background colour: RGB colours
 *   are truncated to 5 or 6 bits in 16-bit DIB sections (the DIB engine's
 *   rule; a driver may round otherwise, which rule 2 makes irrelevant), stored
 *   exactly at 24 and 32 bits; PALETTEINDEX(i) is index i at 8 bits;
 * - device variations a test can select: the display driver (compatible
 *   bitmaps) rounding to the nearest level instead (mock_driver_round; MASK
 *   STUDY 14 found driver levels that are not the DIB engine's), the DIB
 *   section fill rounding (mock_dib_round), CreateDIBSection failing after a
 *   number of successes (mock_dib_left: low memory), GdiFlush not exported;
 * - CreateSolidBrush and StretchDIBits of 1-bit DIBs (colour table black,
 *   white) 1:1 with ROP 0xE20746 into the 8-bit band: per pixel
 *   D ^ (S & (P ^ D)) on the indices, S = 0x00 or 0xFF, P the brush's index;
 * - the DC's viewport origin; objects and DCs counted; GdiFlush counted.
 * Not modelled: anything else (a palette, other ROPs, stretching). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "windows.h"

#define K_BMP 1
#define K_DIB 2
#define K_BRUSH 3

struct mock_obj {
    int kind, sel;
    int w, h, bits, fmt;    /* fmt: MOCK_* of the pixels */
    long stride;
    int bottom_up;
    BYTE *px;
    COLORREF col;
};
struct mock_dc {
    int used;
    struct mock_obj *bmp, *brush;
    COLORREF bk;
    long ox, oy;
};

int mock_display = MOCK_565, mock_no_dib, mock_no_flush, mock_driver_round, mock_dib_round;
int mock_dib_left = -1;
long mock_live_objs, mock_live_dcs, mock_flushes, mock_brushes_made, mock_rop_calls;
static struct mock_dc dcs[16];
static struct mock_dc screen_dc;
static struct mock_obj stock_bmp, stock_brush = { K_BRUSH, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

static void fail(const char *what)
{
    fflush(stdout);
    fprintf(stderr, "MOCK FAIL: %s\n", what);
    exit(2);
}

void mock_reset(int display)
{
    mock_display = display;
    mock_no_dib = mock_no_flush = mock_driver_round = mock_dib_round = 0;
    mock_dib_left = -1;
    mock_flushes = mock_brushes_made = mock_rop_calls = 0;
    if (mock_live_objs || mock_live_dcs)
        fail("objects or DCs left from the previous case");
    memset(dcs, 0, sizeof(dcs));
}

static int display_bits(void)
{
    switch (mock_display) {
    case MOCK_555: case MOCK_565: case MOCK_16_OTHER: return 16;
    case MOCK_24: return 24;
    case MOCK_32: return 32;
    case MOCK_PAL8: return 8;
    }
    return 4;
}

int GetDeviceCaps(HDC dc, int what)
{
    (void)dc;
    if (what == BITSPIXEL)
        return mock_display == MOCK_4 ? 4 : display_bits();
    if (what == PLANES)
        return 1;
    if (what == RASTERCAPS)
        return mock_display == MOCK_PAL8 || mock_display == MOCK_4 ? RC_PALETTE : 0;
    return 0;
}

static struct mock_obj *new_obj(int kind)
{
    struct mock_obj *o = (struct mock_obj *)calloc(1, sizeof(*o));
    if (!o)
        fail("calloc");
    o->kind = kind;
    mock_live_objs++;
    return o;
}

HBITMAP CreateCompatibleBitmap(HDC dc, int w, int h)
{
    struct mock_obj *o = new_obj(K_BMP);
    (void)dc;
    o->w = w;
    o->h = h;
    o->bits = display_bits();
    o->fmt = mock_display;
    o->stride = ((long)w * o->bits + 15) / 16 * 2;
    o->px = (BYTE *)calloc((size_t)(o->stride * h), 1);
    return o;
}

HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bi, UINT use, void **bits, HANDLE sec, DWORD off)
{
    const BITMAPINFOHEADER *h = &bi->bmiHeader;
    struct mock_obj *o;
    (void)dc;
    (void)sec;
    (void)off;
    *bits = 0;
    if (mock_no_dib || mock_dib_left == 0 || use != DIB_RGB_COLORS || h->biHeight <= 0)
        return 0;
    if (mock_dib_left > 0)
        mock_dib_left--;
    o = new_obj(K_DIB);
    o->w = (int)h->biWidth;
    o->h = (int)h->biHeight;
    o->bits = h->biBitCount;
    o->bottom_up = 1;
    if (o->bits == 16 && h->biCompression == BI_BITFIELDS) {
        const DWORD *m = (const DWORD *)(h + 1);
        if (m[0] != 0xF800UL || m[1] != 0x07E0UL || m[2] != 0x001FUL)
            fail("16-bit masks other than 5-6-5");
        o->fmt = MOCK_565;
    } else if (o->bits == 16 && h->biCompression == BI_RGB) {
        o->fmt = MOCK_555;
    } else if (o->bits == 24 && h->biCompression == BI_RGB) {
        o->fmt = MOCK_24;
    } else if (o->bits == 32 && h->biCompression == BI_RGB) {
        o->fmt = MOCK_32;
    } else {
        fail("DIB section format not modelled");
    }
    o->stride = ((long)o->w * o->bits + 31) / 32 * 4;
    o->px = (BYTE *)calloc((size_t)(o->stride * o->h), 1);
    *bits = o->px;
    return o;
}

HDC CreateCompatibleDC(HDC dc)
{
    int i;
    (void)dc;
    for (i = 0; i < 16; i++)
        if (!dcs[i].used) {
            memset(&dcs[i], 0, sizeof(dcs[i]));
            dcs[i].used = 1;
            dcs[i].bmp = &stock_bmp;
            mock_live_dcs++;
            return &dcs[i];
        }
    fail("too many DCs");
    return 0;
}

BOOL DeleteDC(HDC dc)
{
    if (!dc || !dc->used)
        fail("DeleteDC of no DC");
    if (dc->bmp && dc->bmp != &stock_bmp)
        dc->bmp->sel = 0;
    if (dc->brush)
        dc->brush->sel = 0;
    dc->used = 0;
    mock_live_dcs--;
    return TRUE;
}

HGDIOBJ SelectObject(HDC dc, HGDIOBJ o)
{
    struct mock_obj *old;
    if (!dc || !o)
        return 0;
    if (o->kind == K_BRUSH) {
        old = dc->brush;
        if (old)
            old->sel = 0;
        dc->brush = o == &stock_brush ? 0 : o;
        if (dc->brush)
            o->sel = 1;
        return old ? old : &stock_brush;
    }
    old = dc->bmp;
    if (old && old != &stock_bmp)
        old->sel = 0;
    if (o != &stock_bmp && o->sel)
        fail("a bitmap selected into two DCs");
    dc->bmp = o;
    if (o != &stock_bmp)
        o->sel = 1;
    return old;
}

BOOL DeleteObject(HGDIOBJ o)
{
    if (!o || o == &stock_bmp || o == &stock_brush)
        return FALSE;
    if (o->sel)
        fail("DeleteObject of a selected object");
    free(o->px);
    free(o);
    mock_live_objs--;
    return TRUE;
}

/* an 8-bit channel to n bits: truncated, or rounded to the nearest level */
static unsigned level(unsigned c, int n, int round)
{
    unsigned m = (1U << n) - 1;
    return round ? (2U * c * m + 255U) / 510U : c >> (8 - n);
}

/* the raw pixel of a colour in a format; 8 bits: PALETTEINDEX only */
static void encode(int fmt, COLORREF c, BYTE *p, int round)
{
    unsigned r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255, w;
    if (fmt == MOCK_PAL8) {
        if ((c >> 24) != 1)
            fail("an RGB colour on the palette band");
        p[0] = (BYTE)(c & 255);
        return;
    }
    if ((c >> 24) != 0)
        fail("a palette colour on a direct-colour surface");
    switch (fmt) {
    case MOCK_555:
        w = (level(r, 5, round) << 10) | (level(g, 5, round) << 5) | level(b, 5, round);
        p[0] = (BYTE)w;
        p[1] = (BYTE)(w >> 8);
        break;
    case MOCK_565:
        w = (level(r, 5, round) << 11) | (level(g, 6, round) << 5) | level(b, 5, round);
        p[0] = (BYTE)w;
        p[1] = (BYTE)(w >> 8);
        break;
    case MOCK_16_OTHER:
        w = (level(b, 5, round) << 11) | (level(g, 6, round) << 5) | level(r, 5, round);   /* blue high */
        p[0] = (BYTE)w;
        p[1] = (BYTE)(w >> 8);
        break;
    case MOCK_24:
    case MOCK_32:
        p[0] = (BYTE)b;
        p[1] = (BYTE)g;
        p[2] = (BYTE)r;
        if (fmt == MOCK_32)
            p[3] = 0;
        break;
    default:
        p[0] = 0;
    }
}

/* the fill rule of a surface: the driver's or the DIB engine's */
static int rounds(const struct mock_obj *o)
{
    return o->kind == K_DIB ? mock_dib_round : mock_driver_round;
}

static BYTE *at(struct mock_obj *o, long x, long y)
{
    long row = o->bottom_up ? o->h - 1 - y : y;
    return o->px + row * o->stride + x * (o->bits / 8);
}

COLORREF SetPixel(HDC dc, int x, int y, COLORREF c)
{
    struct mock_obj *o = dc->bmp;
    if (!o || o == &stock_bmp || x + dc->ox < 0 || y + dc->oy < 0 || x + dc->ox >= o->w || y + dc->oy >= o->h)
        return (COLORREF)-1;
    if (o->bits < 8)
        return c;
    if (o->fmt == MOCK_PAL8)
        c = PALETTEINDEX((c & 0xFFFFFFUL) == 0 ? 0 : 255);
    encode(o->fmt, c, at(o, x + dc->ox, y + dc->oy), rounds(o));
    return c;
}

LONG GetBitmapBits(HBITMAP b, LONG n, void *buf)
{
    long size;
    if (!b || b->kind != K_BMP)
        fail("GetBitmapBits of no compatible bitmap");
    size = b->stride * b->h;
    if (n > size)
        n = size;
    memcpy(buf, b->px, (size_t)n);
    return n;
}

COLORREF SetBkColor(HDC dc, COLORREF c)
{
    COLORREF old = dc->bk;
    dc->bk = c;
    return old;
}

BOOL ExtTextOutA(HDC dc, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const int *dx)
{
    struct mock_obj *o = dc->bmp;
    long i, j;
    BYTE pix[4];
    (void)x;
    (void)y;
    (void)s;
    (void)dx;
    if (!(opt & ETO_OPAQUE) || !rc || n)
        fail("only ETO_OPAQUE fills are modelled");
    if (!o || o == &stock_bmp)
        fail("fill without a bitmap");
    encode(o->fmt, dc->bk, pix, rounds(o));
    for (j = rc->top + dc->oy; j < rc->bottom + dc->oy; j++)
        for (i = rc->left + dc->ox; i < rc->right + dc->ox; i++)
            if (i >= 0 && j >= 0 && i < o->w && j < o->h)
                memcpy(at(o, i, j), pix, (size_t)(o->bits / 8));
    return TRUE;
}

HBRUSH CreateSolidBrush(COLORREF c)
{
    struct mock_obj *o = new_obj(K_BRUSH);
    o->col = c;
    mock_brushes_made++;
    return o;
}

int StretchDIBits(HDC dc, int x, int y, int w, int h, int sx, int sy, int sw, int sh, const void *bits,
                  const BITMAPINFO *bi, UINT use, DWORD rop)
{
    const BITMAPINFOHEADER *hd = &bi->bmiHeader;
    struct mock_obj *o = dc->bmp;
    long stride = ((long)hd->biWidth + 31) / 32 * 4;
    int i, j;
    BYTE pi;
    if (rop != 0x00E20746UL || hd->biBitCount != 1 || use != DIB_RGB_COLORS)
        fail("only 1-bit ROP 0xE20746 is modelled");
    if (w != sw || h != sh || sy != 0 || hd->biHeight != h)
        fail("only 1:1 row slices are modelled");
    if (bi->bmiColors[0].rgbRed || bi->bmiColors[0].rgbGreen || bi->bmiColors[0].rgbBlue
        || (&bi->bmiColors[0])[1].rgbRed != 255 || (&bi->bmiColors[0])[1].rgbGreen != 255
        || (&bi->bmiColors[0])[1].rgbBlue != 255)
        fail("the 1-bit colour table must be black, white");
    if (!o || o->fmt != MOCK_PAL8 || !dc->brush)
        fail("the ROP path is modelled on the palette band with a brush");
    if ((dc->brush->col >> 24) != 1)
        fail("the brush must be a PALETTEINDEX colour (a plain one would dither)");
    pi = (BYTE)(dc->brush->col & 255);
    mock_rop_calls++;
    for (j = 0; j < h; j++) {
        /* bottom-up source: destination row j is source row h - 1 - j */
        const BYTE *row = (const BYTE *)bits + (long)(h - 1 - j) * stride;
        for (i = 0; i < w; i++) {
            long dx = x + i + dc->ox, dy = y + j + dc->oy;
            int sbit = (row[(sx + i) >> 3] >> (7 - ((sx + i) & 7))) & 1;
            BYTE s = sbit ? 0xFF : 0x00, *d;
            if (dx < 0 || dy < 0 || dx >= o->w || dy >= o->h)
                continue;
            d = at(o, dx, dy);
            *d = (BYTE)(*d ^ (s & (pi ^ *d)));
        }
    }
    return h;
}

BOOL SetViewportOrgEx(HDC dc, int x, int y, POINT *old)
{
    if (old) {
        old->x = dc->ox;
        old->y = dc->oy;
    }
    dc->ox = x;
    dc->oy = y;
    return TRUE;
}

static BOOL WINAPI mock_flush(void)
{
    mock_flushes++;
    return TRUE;
}

HMODULE GetModuleHandleA(LPCSTR n)
{
    return n && !strcmp(n, "GDI32.DLL") ? (HMODULE)&screen_dc : 0;
}

FARPROC GetProcAddress(HMODULE m, LPCSTR n)
{
    if (m == (HMODULE)&screen_dc && !strcmp(n, "GdiFlush") && !mock_no_flush)
        return (FARPROC)mock_flush;
    return 0;
}

BYTE *mock_pixels(HBITMAP b, long *stride, int *bottom_up)
{
    *stride = b->stride;
    *bottom_up = b->bottom_up;
    return b->px;
}
