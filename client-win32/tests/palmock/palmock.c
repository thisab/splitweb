/* Host mock of an 8-bit palette display for src/pal.c (tests/test_pal.c).
 *
 * Modelled: a 256-entry system palette with the 20 static colours at 0-9 and
 * 246-255; logical palettes with a logical-to-system map; realization in the
 * foreground (only from a DC of the foreground window, without the background
 * flag), which takes entries 10-245 in order for its entries and broadcasts
 * WM_PALETTECHANGED to the other windows when the system palette changed;
 * realization in the background or in a memory DC, which never changes the
 * palette's mapping, with or without UnrealizeObject (as measured on Windows
 * 98, D-110); a new palette maps its PC_NOCOLLAPSE entries to their own index
 * (as measured: a fresh copy of the identity palette stayed the identity) and
 * its other entries to the nearest system colour; 8-bit compatible bitmaps
 * holding system indices; DIB_PAL_COLORS (through the DC's palette map) and
 * DIB_RGB_COLORS, 8-bit or RGB555 sources (nearest logical entry, then its
 * map); WM_QUERYNEWPALETTE on SetForegroundWindow;
 * objects that cannot be deleted while selected. Not modelled: anything else. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "windows.h"

#define K_PAL 1
#define K_BMP 2

struct mock_obj {
    int kind, sel, stock, unrealized;
    PALETTEENTRY e[256];
    int n, map[256];
    int w, h;
    BYTE *px;
};
struct mock_dc {
    int used, window, bg;
    HWND w;
    struct mock_obj *pal, *bmp;
    long ox, oy;
};
struct mock_win {
    int used;
    WNDPROC proc;
};
struct cls {
    char name[32];
    WNDPROC proc;
    HINSTANCE inst;
};

int mock_bpp = 8, mock_no_halftone;
long mock_live_dcs;
static PALETTEENTRY sysp[256];
static struct mock_obj defpal, halftone_src;
static struct mock_dc dcs[16];
static struct mock_win wins[8];
static struct cls classes[8];
static HWND fg;

static const BYTE stat[20][3] = {
    { 0, 0, 0 }, { 128, 0, 0 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 0, 128 },
    { 128, 0, 128 }, { 0, 128, 128 }, { 192, 192, 192 }, { 192, 220, 192 }, { 166, 202, 240 },
    { 255, 251, 240 }, { 160, 160, 164 }, { 128, 128, 128 }, { 255, 0, 0 }, { 0, 255, 0 },
    { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 } };

static void fail(const char *what)
{
    printf("MOCK FAILURE: %s\n", what);
    exit(3);
}

static int sys_slot(int k)   /* static k (0-19) -> system index */
{
    return k < 10 ? k : 236 + k;
}

void mock_reset(void)
{
    int i;
    memset(dcs, 0, sizeof(dcs));
    memset(wins, 0, sizeof(wins));
    memset(classes, 0, sizeof(classes));
    fg = 0;
    mock_live_dcs = 0;
    for (i = 0; i < 256; i++) {
        sysp[i].peRed = sysp[i].peGreen = sysp[i].peBlue = (BYTE)i;   /* a gray ramp, free */
        sysp[i].peFlags = 0;
    }
    for (i = 0; i < 20; i++) {
        PALETTEENTRY *e = &sysp[sys_slot(i)];
        e->peRed = stat[i][0];
        e->peGreen = stat[i][1];
        e->peBlue = stat[i][2];
    }
    memset(&defpal, 0, sizeof(defpal));
    defpal.kind = K_PAL;
    defpal.stock = 1;
    defpal.n = 20;
    for (i = 0; i < 20; i++) {
        defpal.e[i] = sysp[sys_slot(i)];
        defpal.map[i] = sys_slot(i);
    }
    /* the halftone palette: statics at the ends, a 6x6x6 cube with 20 grays
       in a different order from the stand-in */
    memset(&halftone_src, 0, sizeof(halftone_src));
    halftone_src.kind = K_PAL;
    halftone_src.n = 256;
    for (i = 0; i < 256; i++) {
        PALETTEENTRY *e = &halftone_src.e[i];
        if (i < 10 || i >= 246)
            *e = sysp[i];
        else if (i < 226) {
            int k = i - 10;
            e->peRed = (BYTE)(51 * (k % 6));
            e->peGreen = (BYTE)(51 * ((k / 6) % 6));
            e->peBlue = (BYTE)(51 * (k / 36));
        } else {
            e->peRed = e->peGreen = e->peBlue = (BYTE)(8 + (i - 226) * 12);
        }
    }
}

const PALETTEENTRY *mock_system_palette(void)
{
    return sysp;
}

const BYTE *mock_bits(HBITMAP b)
{
    return b->px;
}

static int dist(const PALETTEENTRY *a, int r, int g, int b)
{
    int dr = a->peRed - r, dg = a->peGreen - g, db = a->peBlue - b;
    return dr * dr + dg * dg + db * db;
}

static int nearest_sys(int r, int g, int b)
{
    int i, k = 0, best = 1 << 30;
    for (i = 0; i < 256; i++) {
        int d = dist(&sysp[i], r, g, b);
        if (d < best) {
            best = d;
            k = i;
        }
    }
    return k;
}

static int nearest_logical(const struct mock_obj *p, int r, int g, int b)
{
    int i, k = 0, best = 1 << 30;
    for (i = 0; i < p->n; i++) {
        int d = dist(&p->e[i], r, g, b);
        if (d < best) {
            best = d;
            k = i;
        }
    }
    return k;
}

static void broadcast(HWND from, UINT msg)
{
    int i;
    for (i = 0; i < 8; i++)
        if (wins[i].used && &wins[i] != from && wins[i].proc)
            wins[i].proc(&wins[i], msg, (WPARAM)from, 0);
}

/* ----------------------------------------------------------------- GDI */

int GetDeviceCaps(HDC dc, int what)
{
    (void)dc;
    switch (what) {
    case BITSPIXEL: return mock_bpp;
    case PLANES: return 1;
    case RASTERCAPS: return mock_bpp == 8 ? RC_PALETTE : 0;
    case SIZEPALETTE: return mock_bpp == 8 ? 256 : 0;
    }
    return 0;
}

UINT GetSystemPaletteEntries(HDC dc, UINT first, UINT n, PALETTEENTRY *pe)
{
    (void)dc;
    if (mock_bpp != 8)
        return 0;
    memcpy(pe, sysp + first, n * sizeof(PALETTEENTRY));
    return n;
}

UINT GetPaletteEntries(HPALETTE p, UINT first, UINT n, PALETTEENTRY *pe)
{
    UINT i;
    for (i = 0; i < n && first + i < (UINT)p->n; i++)
        pe[i] = p->e[first + i];
    return i;
}

HPALETTE CreatePalette(const LOGPALETTE *lp)
{
    struct mock_obj *p = calloc(1, sizeof(*p));
    int i;
    if (!p)
        fail("calloc");
    p->kind = K_PAL;
    p->n = lp->palNumEntries;
    for (i = 0; i < p->n; i++) {
        p->e[i] = lp->palPalEntry[i];
        p->map[i] = (p->e[i].peFlags & PC_NOCOLLAPSE) ? i
                                                      : nearest_sys(p->e[i].peRed, p->e[i].peGreen, p->e[i].peBlue);
    }
    return p;
}

static HPALETTE create_halftone(HDC dc)
{
    struct mock_obj *p = calloc(1, sizeof(*p));
    (void)dc;
    if (!p)
        fail("calloc");
    *p = halftone_src;
    return p;
}

HPALETTE SelectPalette(HDC dc, HPALETTE p, BOOL bg)
{
    struct mock_obj *old = dc->pal ? dc->pal : &defpal;
    if (!p || p->kind != K_PAL)
        fail("SelectPalette: not a palette");
    old->sel--;
    p->sel++;
    dc->pal = p;
    dc->bg = bg;
    return old;
}

UINT RealizePalette(HDC dc)
{
    struct mock_obj *p = dc->pal ? dc->pal : &defpal;
    int i, changed = 0, next = 10;
    if (p == &defpal || mock_bpp != 8)
        return 0;
    if (dc->window && dc->w == fg && !dc->bg) {
        PALETTEENTRY before[256];
        memcpy(before, sysp, sizeof(sysp));
        for (i = 0; i < p->n; i++) {
            int k, r = p->e[i].peRed, g = p->e[i].peGreen, b = p->e[i].peBlue, found = -1;
            if (!(p->e[i].peFlags & PC_NOCOLLAPSE)) {
                for (k = 0; k < 20 && found < 0; k++)
                    if (!dist(&sysp[sys_slot(k)], r, g, b))
                        found = sys_slot(k);
                for (k = 10; k < next && found < 0; k++)
                    if (!dist(&sysp[k], r, g, b))
                        found = k;
            }
            if (found < 0) {
                if (next >= 246)
                    found = nearest_sys(r, g, b);
                else {
                    found = next++;
                    sysp[found].peRed = (BYTE)r;
                    sysp[found].peGreen = (BYTE)g;
                    sysp[found].peBlue = (BYTE)b;
                }
            }
            p->map[i] = found;
        }
        p->unrealized = 0;
        changed = memcmp(before, sysp, sizeof(sysp)) != 0;
        if (changed)
            broadcast(dc->w, WM_PALETTECHANGED);
        return (UINT)(next - 10);
    }
    /* background or memory DC, as measured on Windows 98 (2.5e diagnosis,
       D-110): the mapping is never changed, whatever another window did to
       the system palette, and UnrealizeObject makes no difference */
    return 0;
}

BOOL UnrealizeObject(HGDIOBJ o)
{
    if (!o || o->kind != K_PAL)
        return FALSE;
    o->unrealized = 1;   /* recorded only: it changes nothing (D-110) */
    return TRUE;
}

HBITMAP CreateCompatibleBitmap(HDC dc, int w, int h)
{
    struct mock_obj *b = calloc(1, sizeof(*b));
    (void)dc;
    if (!b || !(b->px = calloc((size_t)w * h, 1)))
        fail("calloc");
    b->kind = K_BMP;
    b->w = w;
    b->h = h;
    return b;
}

static HDC new_dc(int window, HWND w)
{
    int i;
    for (i = 0; i < 16; i++)
        if (!dcs[i].used) {
            memset(&dcs[i], 0, sizeof(dcs[i]));
            dcs[i].used = 1;
            dcs[i].window = window;
            dcs[i].w = w;
            dcs[i].pal = &defpal;
            defpal.sel++;
            mock_live_dcs++;
            return &dcs[i];
        }
    fail("too many DCs");
    return 0;
}

static void free_dc(HDC dc)
{
    if (dc->pal)
        dc->pal->sel--;
    if (dc->bmp)
        dc->bmp->sel--;
    dc->used = 0;
    mock_live_dcs--;
}

HDC CreateCompatibleDC(HDC dc)
{
    (void)dc;
    return new_dc(0, 0);
}

BOOL DeleteDC(HDC dc)
{
    free_dc(dc);
    return TRUE;
}

HGDIOBJ SelectObject(HDC dc, HGDIOBJ o)
{
    struct mock_obj *old = dc->bmp;
    if (!o || o->kind != K_BMP)
        fail("SelectObject: only bitmaps are modelled");
    if (old)
        old->sel--;
    o->sel++;
    dc->bmp = o;
    return old;
}

BOOL DeleteObject(HGDIOBJ o)
{
    if (!o || o->stock)
        return FALSE;
    if (o->sel)
        return FALSE;   /* selected into a DC: GDI refuses */
    free(o->px);
    free(o);
    return TRUE;
}

HGDIOBJ GetStockObject(int i)
{
    if (i != DEFAULT_PALETTE)
        fail("GetStockObject: only DEFAULT_PALETTE");
    return &defpal;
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

int SetDIBitsToDevice(HDC dc, int x, int y, DWORD w, DWORD h, int xs, int ys, UINT start, UINT lines,
                      const void *bits, const BITMAPINFO *bmi, UINT use)
{
    const BYTE *src = bits;
    struct mock_obj *p = dc->pal ? dc->pal : &defpal, *b = dc->bmp;
    int bpp = bmi->bmiHeader.biBitCount;
    long stride = ((long)bmi->bmiHeader.biWidth * bpp / 8 + 3) & ~3L;
    DWORD i, j;
    (void)start;
    (void)lines;
    if (!b || (bpp != 8 && !(bpp == 16 && use == DIB_RGB_COLORS)) || bmi->bmiHeader.biHeight <= 0)
        fail("SetDIBitsToDevice: only 8-bit or RGB555 bottom-up sources into a bitmap");
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            long dx = x + (long)i + dc->ox, dy = y + (long)j + dc->oy;
            long sr = bmi->bmiHeader.biHeight - 1 - (ys + (long)j);
            int v, out;
            if (dx < 0 || dy < 0 || dx >= b->w || dy >= b->h)
                continue;
            if (bpp == 16) {
                const BYTE *q = src + sr * stride + (xs + (long)i) * 2;
                unsigned w = q[0] | (q[1] << 8);
                int r = (int)((w >> 10) & 31), g = (int)((w >> 5) & 31), bl = (int)(w & 31);
                r = (r << 3) | (r >> 2);
                g = (g << 3) | (g >> 2);
                bl = (bl << 3) | (bl >> 2);
                b->px[dy * b->w + dx] = (BYTE)p->map[nearest_logical(p, r, g, bl)];
                continue;
            }
            v = src[sr * stride + xs + (long)i];
            if (use == DIB_PAL_COLORS) {
                int li = ((const WORD *)bmi->bmiColors)[v];
                out = li < p->n ? p->map[li] : 0;
            } else {
                const RGBQUAD *q = &bmi->bmiColors[v];
                out = p->map[nearest_logical(p, q->rgbRed, q->rgbGreen, q->rgbBlue)];
            }
            b->px[dy * b->w + dx] = (BYTE)out;
        }
    return (int)h;
}

LONG GetBitmapBits(HBITMAP b, LONG n, void *buf)
{
    LONG all = (LONG)b->w * b->h;
    if (n > all)
        n = all;
    memcpy(buf, b->px, (size_t)n);
    return n;
}

/* --------------------------------------------------------------- USER */

HDC GetDC(HWND w)
{
    return new_dc(w != 0, w);
}

int ReleaseDC(HWND w, HDC dc)
{
    (void)w;
    free_dc(dc);
    return 1;
}

HMODULE GetModuleHandleA(LPCSTR n)
{
    (void)n;
    return (HMODULE)&defpal;
}

FARPROC GetProcAddress(HMODULE m, LPCSTR n)
{
    (void)m;
    if (!strcmp(n, "CreateHalftonePalette") && !mock_no_halftone)
        return (FARPROC)create_halftone;
    return 0;
}

int RegisterClassA(const WNDCLASSA *c)
{
    int i;
    for (i = 0; i < 8; i++)
        if (!classes[i].name[0]) {
            strncpy(classes[i].name, c->lpszClassName, sizeof(classes[i].name) - 1);
            classes[i].proc = c->lpfnWndProc;
            classes[i].inst = c->hInstance;
            return 1;
        }
    return 0;
}

HWND CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int h, HWND parent,
                     HMENU menu, HINSTANCE inst, void *param)
{
    int i, k;
    (void)ex; (void)title; (void)style; (void)x; (void)y; (void)w; (void)h; (void)parent; (void)menu;
    (void)param;
    /* an application class is found by name and instance, as in Windows */
    for (k = 0; k < 8 && (strcmp(classes[k].name, cls) || classes[k].inst != inst); k++)
        ;
    if (k == 8)
        return 0;
    for (i = 0; i < 8; i++)
        if (!wins[i].used) {
            wins[i].used = 1;
            wins[i].proc = classes[k].proc;
            return &wins[i];
        }
    return 0;
}

BOOL DestroyWindow(HWND w)
{
    w->used = 0;
    if (fg == w)
        fg = 0;
    return TRUE;
}

BOOL SetForegroundWindow(HWND w)
{
    fg = w;
    if (w && w->proc)
        w->proc(w, WM_QUERYNEWPALETTE, 0, 0);
    return TRUE;
}

HWND GetForegroundWindow(void)
{
    return fg;
}

int GetSystemMetrics(int i)
{
    return i == SM_CXSCREEN ? 1024 : 768;
}

LRESULT DefWindowProcA(HWND w, UINT m, WPARAM a, LPARAM b)
{
    (void)w; (void)m; (void)a; (void)b;
    return 0;
}
