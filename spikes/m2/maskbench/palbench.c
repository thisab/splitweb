/* MASKPAL.EXE: palettes, PAL8 images and brush colours (milestone 2 phase 3, study
 * 3.4a.5). Experimental and isolated: not part of the client, no protocol change.
 *
 * Same MASKS.PAK, page layout and 16-row bands as MASKDEP.EXE (3.4a.4). The set depends
 * on the detected display:
 *
 * 8 bits (palette device):
 *  1. Palette steps, timed: the halftone palette realized in the window, the system
 *     palette read back, the identity palette of docs/clients/win32.md built from it
 *     and realized, and its steady-state realization. Checks that PAL8 index i lands
 *     on system entry i (DIB_PAL_COLORS, and DIB_RGB_COLORS with the identity colours).
 *  2. Storage of the workload as RGB555 and PAL8 (data_size, image_cost and wire bytes
 *     by PROTOCOL.md 4.2, 4.3, 7.1 and 9.4) and the PAL8 copies held in memory.
 *  3. Scroll timing, fill / content / transfer apart and once untimed, in three palette
 *     states: none (the window's default palette, as the client draws today), the
 *     identity palette realized, and (validation only) a shifted palette with the same
 *     colours in another order, so the image's palette no longer matches the realized
 *     one. PAL8 images are made in memory from the RGB555 items by the server's rule
 *     (exact nearest entry, first on ties) for two palettes: the client's stand-in
 *     (D-079) and the identity palette. Methods: RGB555; PAL8 with its colour table
 *     (DIB_RGB_COLORS, as the client draws today); PAL8 with an index table
 *     (DIB_PAL_COLORS, D-035); 1-bpp with a PALETTEINDEX brush, a PALETTERGB brush and
 *     a plain brush of the exact palette colour, on the compatible bitmap and on an
 *     8-bit DIB band with the identity colours.
 * 16 bits (prepared separately): 1-bpp brush colours on the compatible bitmap and on a
 *  DIB band in the detected format: plain, GetNearestColor, and the colour snapped to
 *  the display's levels by bit replication and by shifting.
 *
 * Validation in memory: every item drawn in 16-row strips over the backgrounds (one for
 * opaque images, five for masks) and read back raw (GetBitmapBits of a compatible
 * bitmap: system palette indices at 8 bits, pixel words at 16). A mask method that
 * changes an uncovered pixel is a failure; everything else is reported: index
 * exactness, colour uniformity per cell, error against the intended colour and against
 * the source.
 *
 * Storage: reads MASKS.PAK; writes only MASKPAL.TXT (a few KB), once, at the end.
 * Integer arithmetic only. Win32 functions of the original Windows 95; GdiFlush is
 * looked up at run time. */
#include <windows.h>
#include <stdarg.h>
#include <string.h>
#include "maskcore.h"

#define ROP_DSPDXAX 0x00E20746L
#define BAND_H 16
#define PAGE_W 640
#define VIEW_H 400
#define GAP 8
#define PASSES 3
#define RUN_LIMIT_MS 4000UL
#define SCROLL_LIMIT_MS 150000UL
#define COL_PALINDEX 0x01000000UL       /* PALETTEINDEX(i) */
#define COL_PALRGB 0x02000000UL         /* PALETTERGB(r, g, b) */
#define FLAG_NOCOLLAPSE 0x04            /* PC_NOCOLLAPSE */
#define USE_PAL_COLORS 1                /* DIB_PAL_COLORS */

typedef unsigned __int64 u64;

/* ---------------------------------------------------------------- output, memory */

static char out[32768];
static int out_n, out_full;

static void say(const char *fmt, ...)
{
    char buf[1100];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = wvsprintfA(buf, fmt, ap);
    va_end(ap);
    if (n < 0 || out_n + n >= (int)sizeof out) {
        out_full = 1;
        return;
    }
    memcpy(out + out_n, buf, (size_t)n);
    out_n += n;
}

static int write_out(void)
{
    DWORD w = 0;
    HANDLE f = CreateFileA("MASKPAL.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return -1;
    if (out_full)
        say("(output truncated)\n");
    WriteFile(f, out, (DWORD)out_n, &w, NULL);
    CloseHandle(f);
    return w == (DWORD)out_n ? 0 : -1;
}

static unsigned long heap_bytes, heap_peak, heap_now;

static void *halloc(mc_u32 n)
{
    void *p = HeapAlloc(GetProcessHeap(), 0, n);
    if (p) {
        heap_bytes += n;
        heap_now += n;
        if (heap_now > heap_peak)
            heap_peak = heap_now;
    }
    return p;
}

static void hfree(void *p, mc_u32 n)
{
    if (p) {
        HeapFree(GetProcessHeap(), 0, p);
        heap_now -= n;
    }
}

/* ---------------------------------------------------------------- timing, GDI */

static LARGE_INTEGER freq;
static BOOL (WINAPI *gdi_flush)(void);
static long gdi_created, gdi_live, gdi_peak;

static u64 ticks(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (u64)c.QuadPart;
}

static unsigned long us(u64 t, long n)
{
    return (unsigned long)(t * 1000000 / ((u64)freq.QuadPart * (u64)n));
}

static void flush(void) { if (gdi_flush) gdi_flush(); }
static void gdi_new(void) { gdi_created++; if (++gdi_live > gdi_peak) gdi_peak = gdi_live; }
static void gdi_del(void) { gdi_live--; }

static void sort_ul(unsigned long *v, int n)
{
    int i, j;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && v[j - 1] > v[j]; j--) {
            unsigned long t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

/* ---------------------------------------------------------------- display, palettes */

static HWND wnd;
static int bpp, is_pal, native16 = -1;  /* native16: MC_F555, MC_F565 or -1 */

typedef struct {
    WORD ver, n;
    PALETTEENTRY e[256];
} LOGPAL256;

static PALETTEENTRY sysp[256];          /* the system palette, as last read */
static PALETTEENTRY idp[256];           /* identity palette: what the client would send */
static PALETTEENTRY stp[256];           /* the client's stand-in palette (draw.c, D-079) */
static HPALETTE hht, hid, hsh;          /* halftone, identity, shifted (mismatch) */

enum { S_NONE, S_ID, S_SHIFT };
static const char *const sname[3] = {"none", "id", "shift"};

static void make_standin(void)
{
    static const unsigned char lo[10][3] = {
        {0, 0, 0}, {128, 0, 0}, {0, 128, 0}, {128, 128, 0}, {0, 0, 128},
        {128, 0, 128}, {0, 128, 128}, {192, 192, 192}, {192, 220, 192}, {166, 202, 240}};
    static const unsigned char hi[10][3] = {
        {255, 251, 240}, {160, 160, 164}, {128, 128, 128}, {255, 0, 0}, {0, 255, 0},
        {255, 255, 0}, {0, 0, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255}};
    int i, n = 0, r, g, b;
    for (i = 0; i < 10; i++, n++) {
        stp[n].peRed = lo[i][0]; stp[n].peGreen = lo[i][1]; stp[n].peBlue = lo[i][2];
    }
    for (r = 0; r < 6; r++)
        for (g = 0; g < 6; g++)
            for (b = 0; b < 6; b++, n++) {
                stp[n].peRed = (BYTE)(51 * r); stp[n].peGreen = (BYTE)(51 * g); stp[n].peBlue = (BYTE)(51 * b);
            }
    for (i = 1; i <= 20; i++, n++)
        stp[n].peRed = stp[n].peGreen = stp[n].peBlue = (BYTE)((i * 512 + 21) / 42);
    for (i = 0; i < 10; i++, n++) {
        stp[n].peRed = hi[i][0]; stp[n].peGreen = hi[i][1]; stp[n].peBlue = hi[i][2];
    }
    for (i = 0; i < 256; i++)
        stp[i].peFlags = 0;
}

static int same_pe(const PALETTEENTRY *a, const PALETTEENTRY *b)
{
    return a->peRed == b->peRed && a->peGreen == b->peGreen && a->peBlue == b->peBlue;
}

/* nearest entry of pal (n entries) to (r, g, b): squared distance, first on ties (the
 * server's rule, browsing/convert.py pack()) */
static int nearest(const PALETTEENTRY *pal, int n, int r, int g, int b)
{
    int i, best = 0;
    long bd = -1;
    for (i = 0; i < n; i++) {
        long dr = pal[i].peRed - r, dg = pal[i].peGreen - g, db = pal[i].peBlue - b;
        long d = dr * dr + dg * dg + db * db;
        if (bd < 0 || d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static int chan_err(int r, int g, int b, int er, int eg, int eb)
{
    int d = r > er ? r - er : er - r, e = g > eg ? g - eg : eg - g;
    if (e > d) d = e;
    e = b > eb ? b - eb : eb - b;
    return e > d ? e : d;
}

static int expand5(int v) { return (v << 3) | (v >> 2); }

/* ---------------------------------------------------------------- surfaces */

enum { K_DDB, K_D8, K_N16, K_COUNT };
static const char *const kname[K_COUNT] = {"ddb", "d8", "n16"};

typedef struct {
    BITMAPINFOHEADER h;
    DWORD col[256];
} BMIX;

typedef struct {
    int kind, w, h;
    BMIX bmi;
    HBITMAP bm, old;
    HPALETTE oldpal;
    HDC dc;
    mc_u8 *bits;
} surf;

static void bmi_init(BITMAPINFOHEADER *h, int w, int rows, int bits)
{
    memset(h, 0, sizeof *h);
    h->biSize = sizeof *h;
    h->biWidth = w;
    h->biHeight = rows;
    h->biPlanes = 1;
    h->biBitCount = (WORD)bits;
    h->biCompression = BI_RGB;
}

static DWORD pe_dword(const PALETTEENTRY *p)
{
    return ((DWORD)p->peRed << 16) | ((DWORD)p->peGreen << 8) | p->peBlue;
}

static int surf_make(surf *s, int kind, int w, int h, HDC ref)
{
    int i;
    memset(s, 0, sizeof *s);
    s->kind = kind;
    s->w = w;
    s->h = h;
    if (kind == K_DDB) {
        s->bm = CreateCompatibleBitmap(ref, w, h);
    } else {
        bmi_init(&s->bmi.h, w, h, kind == K_D8 ? 8 : 16);
        if (kind == K_D8) {
            s->bmi.h.biClrUsed = 256;
            for (i = 0; i < 256; i++)
                s->bmi.col[i] = pe_dword(&idp[i]);
        } else if (native16 == MC_F565) {
            s->bmi.h.biCompression = BI_BITFIELDS;
            s->bmi.col[0] = 0xF800;
            s->bmi.col[1] = 0x07E0;
            s->bmi.col[2] = 0x001F;
        } else if (native16 != MC_F555) {
            return -1;
        }
        s->bm = CreateDIBSection(ref, (BITMAPINFO *)&s->bmi, DIB_RGB_COLORS, (void **)&s->bits, NULL, 0);
    }
    if (!s->bm)
        return -1;
    gdi_new();
    s->dc = CreateCompatibleDC(ref);
    if (!s->dc)
        return -1;
    gdi_new();
    s->old = (HBITMAP)SelectObject(s->dc, s->bm);
    return 0;
}

/* selects p (NULL: the DC's own palette back) into dc and realizes it */
static void dc_pal(HDC dc, HPALETTE *old, HPALETTE p)
{
    if (!dc || !is_pal)
        return;
    if (p) {
        HPALETTE o = SelectPalette(dc, p, FALSE);
        if (!*old)
            *old = o;
    } else if (*old) {
        SelectPalette(dc, *old, FALSE);
        *old = NULL;
    }
    RealizePalette(dc);
}

static void surf_free(surf *s)
{
    if (s->dc) {
        if (s->oldpal)
            SelectPalette(s->dc, s->oldpal, FALSE);
        SelectObject(s->dc, s->old);
        DeleteDC(s->dc);
        gdi_del();
    }
    if (s->bm) {
        DeleteObject(s->bm);
        gdi_del();
    }
    memset(s, 0, sizeof *s);
}

static void surf_put(surf *s, HDC dc, int x, int y, int w, int h)
{
    BitBlt(dc, x, y, w, h, s->dc, 0, 0, SRCCOPY);
}

/* ---------------------------------------------------------------- the workload */

static mc_pack pack;
static int maxw, maxh;
static mc_u8 *p8[2][MC_MAX_ITEMS];      /* PAL8 copies: [0] stand-in, [1] identity */
static mc_u32 p8_bytes;
enum { I_ST, I_ID };
static const char *const iname[2] = {"st", "id"};

/* PAL8 copies of the RGB555 items for palette pal, bottom-up rows like the source */
static int make_p8(int which, const PALETTEENTRY *pal)
{
    static mc_u8 idx[32768], known[4096];
    int i, x, r;
    memset(known, 0, sizeof known);
    for (i = 0; i < pack.count; i++) {
        mc_item *it = &pack.item[i];
        mc_u32 s8 = mc_stride(it->w, 8), s16 = mc_stride(it->w, 16), n = s8 * (mc_u32)it->h;
        mc_u8 *d = (mc_u8 *)halloc(n);
        if (!d)
            return -1;
        memset(d, 0, (size_t)n);
        p8[which][i] = d;
        p8_bytes += n;
        for (r = 0; r < it->h; r++)
            for (x = 0; x < it->w; x++) {
                const mc_u8 *q = it->rgb555 + s16 * (mc_u32)r + 2L * x;
                unsigned w5 = ((unsigned)q[0] | ((unsigned)q[1] << 8)) & 0x7FFF;
                if (!(known[w5 >> 3] & (1 << (w5 & 7)))) {
                    idx[w5] = (mc_u8)nearest(pal, 256, expand5((int)(w5 >> 10) & 31), expand5((int)(w5 >> 5) & 31),
                                             expand5((int)w5 & 31));
                    known[w5 >> 3] |= (mc_u8)(1 << (w5 & 7));
                }
                d[s8 * (mc_u32)r + (mc_u32)x] = idx[w5];
            }
    }
    return 0;
}

static void free_p8(void)
{
    int w, i;
    for (w = 0; w < 2; w++)
        for (i = 0; i < pack.count; i++)
            if (p8[w][i]) {
                hfree(p8[w][i], mc_stride(pack.item[i].w, 8) * (mc_u32)pack.item[i].h);
                p8[w][i] = NULL;
            }
}

/* ---------------------------------------------------------------- drawing */

enum { M_NONE, M_RGB, M_P8T, M_P8I, M_M1, M_M1PI, M_M1PR, M_M1X, M_M1N, M_M1SR, M_M1SS };
static const char *const mname[] = {"empty", "rgb555", "pal8-table", "pal8-index", "m1-plain", "m1-palindex",
                                    "m1-palrgb", "m1-exact", "m1-nearest", "m1-snaprep", "m1-snapshift"};

static struct { BITMAPINFOHEADER h; DWORD c[256]; } tab[2];   /* colour tables: stand-in, identity */
static struct { BITMAPINFOHEADER h; WORD c[256]; } itab;         /* index table 0..255 */

static void make_tables(void)
{
    int w, i;
    const PALETTEENTRY *p;
    for (w = 0; w < 2; w++) {
        p = w ? idp : stp;
        bmi_init(&tab[w].h, 1, 1, 8);
        tab[w].h.biClrUsed = 256;
        for (i = 0; i < 256; i++)
            tab[w].c[i] = pe_dword(&p[i]);      /* an RGBQUAD in memory: blue, green, red, 0 */
    }
    bmi_init(&itab.h, 1, 1, 8);
    itab.h.biClrUsed = 256;
    for (i = 0; i < 256; i++)
        itab.c[i] = (WORD)i;
}

static int snap(int v, int bits, int rep)
{
    int k = v >> (8 - bits);
    return rep ? (k << (8 - bits)) | (k >> (2 * bits - 8)) : k << (8 - bits);
}

/* the brush colour of a 1-bpp method, as the client would choose it */
static COLORREF brush_colour(int m, HDC dc, const mc_item *it)
{
    COLORREF c = RGB(it->r, it->g, it->b);
    UINT i;
    int g6 = native16 == MC_F565 ? 6 : 5;
    switch (m) {
    case M_M1PI:
        return COL_PALINDEX | GetNearestPaletteIndex(hid, c);
    case M_M1PR:
        return COL_PALRGB | c;
    case M_M1X:
        i = GetNearestPaletteIndex(hid, c);
        return RGB(idp[i & 255].peRed, idp[i & 255].peGreen, idp[i & 255].peBlue);
    case M_M1N:
        return GetNearestColor(dc, c);
    case M_M1SR:
    case M_M1SS:
        return RGB(snap(it->r, 5, m == M_M1SR), snap(it->g, g6, m == M_M1SR), snap(it->b, 5, m == M_M1SR));
    }
    return c;
}

typedef struct { BITMAPINFOHEADER h; RGBQUAD pal[2]; } BMI1;

static void draw(int m, int img, surf *s, int i, int x, int y, int r0, int r1)
{
    mc_item *it = &pack.item[i];
    int n = r1 - r0;
    if (n <= 0)
        return;
    if (m == M_RGB) {
        BITMAPINFOHEADER h;
        bmi_init(&h, it->w, n, 16);
        SetDIBitsToDevice(s->dc, x, y + r0, (DWORD)it->w, (DWORD)n, 0, 0, 0, (UINT)n,
                          it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - r1), (BITMAPINFO *)&h,
                          DIB_RGB_COLORS);
    } else if (m == M_P8T) {
        /* as the client: the colour table copied in before each draw (draw.c) */
        static struct { BITMAPINFOHEADER h; DWORD c[256]; } b;
        memcpy(&b, &tab[img], sizeof b);
        b.h.biWidth = it->w;
        b.h.biHeight = n;
        SetDIBitsToDevice(s->dc, x, y + r0, (DWORD)it->w, (DWORD)n, 0, 0, 0, (UINT)n,
                          p8[img][i] + mc_stride(it->w, 8) * (mc_u32)(it->h - r1), (BITMAPINFO *)&b,
                          DIB_RGB_COLORS);
    } else if (m == M_P8I) {
        itab.h.biWidth = it->w;
        itab.h.biHeight = n;
        SetDIBitsToDevice(s->dc, x, y + r0, (DWORD)it->w, (DWORD)n, 0, 0, 0, (UINT)n,
                          p8[img][i] + mc_stride(it->w, 8) * (mc_u32)(it->h - r1), (BITMAPINFO *)&itab,
                          USE_PAL_COLORS);
    } else if (m != M_NONE) {
        BMI1 b;
        HBRUSH br, old;
        br = CreateSolidBrush(brush_colour(m, s->dc, it));
        gdi_new();
        bmi_init(&b.h, it->w, n, 1);
        b.pal[0].rgbRed = b.pal[0].rgbGreen = b.pal[0].rgbBlue = 0;
        b.pal[1].rgbRed = b.pal[1].rgbGreen = b.pal[1].rgbBlue = 255;
        b.pal[0].rgbReserved = b.pal[1].rgbReserved = 0;
        old = (HBRUSH)SelectObject(s->dc, br);
        StretchDIBits(s->dc, x, y + r0, it->w, n, 0, 0, it->w, n,
                      it->m1 + mc_stride(it->w, 1) * (mc_u32)(it->h - r1), (BITMAPINFO *)&b, DIB_RGB_COLORS,
                      ROP_DSPDXAX);
        SelectObject(s->dc, old);
        DeleteObject(br);
        gdi_del();
    }
}

static int is_mask(int m) { return m >= M_M1; }

/* ---------------------------------------------------------------- configurations */

typedef struct { int kind, m, st, img; } cfg;
static const cfg scroll8[] = {
    {K_DDB, M_NONE, S_NONE, 0}, {K_DDB, M_RGB, S_NONE, 0}, {K_DDB, M_P8T, S_NONE, I_ST},
    {K_DDB, M_NONE, S_ID, 0}, {K_DDB, M_RGB, S_ID, 0}, {K_DDB, M_P8I, S_ID, I_ID}, {K_DDB, M_P8T, S_ID, I_ID},
    {K_DDB, M_P8T, S_ID, I_ST}, {K_DDB, M_M1PI, S_ID, 0}, {K_DDB, M_M1PR, S_ID, 0}, {K_DDB, M_M1X, S_ID, 0},
    {K_D8, M_NONE, S_ID, 0}, {K_D8, M_M1X, S_ID, 0},
};
static const cfg extra8[] = {           /* validation only */
    {K_DDB, M_M1, S_ID, 0}, {K_DDB, M_P8T, S_NONE, I_ID}, {K_DDB, M_P8I, S_SHIFT, I_ID},
    {K_DDB, M_P8T, S_SHIFT, I_ID},
};
static const cfg scroll16[] = {
    {K_DDB, M_NONE, S_NONE, 0}, {K_DDB, M_M1, S_NONE, 0}, {K_DDB, M_M1N, S_NONE, 0},
    {K_DDB, M_M1SR, S_NONE, 0}, {K_DDB, M_M1SS, S_NONE, 0},
    {K_N16, M_NONE, S_NONE, 0}, {K_N16, M_M1, S_NONE, 0}, {K_N16, M_M1N, S_NONE, 0},
    {K_N16, M_M1SR, S_NONE, 0}, {K_N16, M_M1SS, S_NONE, 0},
};
#define MAXCFG 16
static const cfg *cfgs, *extras;
static int ncfg, nextra;

static void cfg_name(const cfg *c, char *buf)
{
    if (c->m == M_P8T || c->m == M_P8I)
        wsprintfA(buf, "%s %s %s-%s", kname[c->kind], sname[c->st], mname[c->m], iname[c->img]);
    else if (bpp == 8)
        wsprintfA(buf, "%s %s %s", kname[c->kind], sname[c->st], mname[c->m]);
    else
        wsprintfA(buf, "%s %s", kname[c->kind], mname[c->m]);
}

/* ---------------------------------------------------------------- palette states */

static surf band[K_COUNT];
static int have_band[K_COUNT];
static HDC wdc;
static HPALETTE wpal_old;

static HPALETTE state_pal(int st) { return st == S_ID ? hid : st == S_SHIFT ? hsh : NULL; }

/* the palette of state st in the window and in s (and the band surfaces) */
static void set_state(int st, surf *s)
{
    int k;
    if (!is_pal)
        return;
    dc_pal(wdc, &wpal_old, state_pal(st));
    for (k = 0; k < K_COUNT; k++)
        if (have_band[k])
            dc_pal(band[k].dc, &band[k].oldpal, state_pal(st));
    if (s)
        dc_pal(s->dc, &s->oldpal, state_pal(st));
    GetSystemPaletteEntries(wdc, 0, 256, sysp);
}

/* ---------------------------------------------------------------- scroll */

typedef struct { int idx, x, y; } place;
static place layout[512];
static int nplace, page_h, nbands;

static void make_layout(void)
{
    int x = GAP, y = GAP, rowh = 0, i = 0;
    while (y < 2400 && nplace < 512) {
        mc_item *it = &pack.item[i % pack.count];
        if (x + it->w + GAP > PAGE_W) {
            x = GAP;
            y += rowh + GAP;
            rowh = 0;
        }
        layout[nplace].idx = i % pack.count;
        layout[nplace].x = x;
        layout[nplace].y = y;
        nplace++;
        x += it->w + GAP;
        if (it->h > rowh)
            rowh = it->h;
        i++;
    }
    page_h = y + rowh + GAP;
    nbands = (page_h + BAND_H - 1) / BAND_H;
}

static void scroll(const cfg *c, int phased, u64 t[4])
{
    surf *b = &band[c->kind];
    int top, p;
    u64 a = 0, s0 = ticks();
    t[0] = t[1] = t[2] = 0;
    for (top = 0; top < page_h; top += BAND_H) {
        if (phased)
            a = ticks();
        PatBlt(b->dc, 0, 0, b->w, b->h, WHITENESS);
        flush();
        if (phased) {
            u64 z = ticks();
            t[0] += z - a;
            a = z;
        }
        if (c->m != M_NONE)
            for (p = 0; p < nplace; p++) {
                place *q = &layout[p];
                mc_item *it = &pack.item[q->idx];
                int r0 = top - q->y, r1 = top + BAND_H - q->y;
                if (r1 <= 0 || r0 >= it->h)
                    continue;
                if (r0 < 0) r0 = 0;
                if (r1 > it->h) r1 = it->h;
                draw(c->m, c->img, b, q->idx, q->x, q->y - top, r0, r1);
            }
        flush();
        if (phased) {
            u64 z = ticks();
            t[1] += z - a;
            a = z;
        }
        surf_put(b, wdc, 0, VIEW_H - BAND_H, PAGE_W, BAND_H);
        flush();
        if (phased)
            t[2] += ticks() - a;
    }
    t[3] = ticks() - s0;
}

static void test_scroll(void)
{
    static unsigned long r[MAXCFG][PASSES][5];
    static int runs[MAXCFG], slow[MAXCFG];
    DWORD t_start = GetTickCount();
    int i, pass, j, stopped = 0;
    char nm[48];
    say("\n[scroll] page %dx%d px, %d placed items, %d bands of %d rows; microseconds per band\n",
        PAGE_W, page_h, nplace, nbands, BAND_H);
    say("Per pass: fill content transfer (sum) untimed-total\n");
    for (pass = 0; pass < PASSES && !stopped; pass++)
        for (i = 0; i < ncfg; i++) {
            const cfg *c = &cfgs[i];
            u64 t[4];
            DWORD t0;
            if (!have_band[c->kind] || slow[i] || runs[i] != pass)
                continue;
            if (GetTickCount() - t_start > SCROLL_LIMIT_MS) {
                stopped = 1;
                break;
            }
            set_state(c->st, NULL);
            t0 = GetTickCount();
            scroll(c, 1, t);
            for (j = 0; j < 4; j++)
                r[i][pass][j] = us(t[j], nbands);
            scroll(c, 0, t);
            r[i][pass][4] = us(t[3], nbands);
            runs[i] = pass + 1;
            if (GetTickCount() - t0 > RUN_LIMIT_MS)
                slow[i] = 1;
            pump();
        }
    set_state(S_NONE, NULL);
    if (stopped)
        say("scroll tests stopped after %lu ms (limit)\n", SCROLL_LIMIT_MS);
    for (i = 0; i < ncfg; i++) {
        cfg_name(&cfgs[i], nm);
        say("%-26s", nm);
        if (!have_band[cfgs[i].kind])
            say("  (band not available)");
        for (pass = 0; pass < runs[i]; pass++)
            say(" | %lu %lu %lu (%lu) %lu", r[i][pass][0], r[i][pass][1], r[i][pass][2], r[i][pass][3],
                r[i][pass][4]);
        if (slow[i])
            say("  (over %lu ms per run: not repeated)", RUN_LIMIT_MS);
        say("\n");
    }
    say("\nmedian of the passes run:\n%-26s %8s %8s %8s %8s %8s\n", "band state method", "fill", "content",
        "transfer", "sum", "total");
    for (i = 0; i < ncfg; i++) {
        int n = runs[i];
        if (!n)
            continue;
        cfg_name(&cfgs[i], nm);
        say("%-26s", nm);
        for (j = 0; j < 5; j++) {
            unsigned long v[PASSES];
            for (pass = 0; pass < n; pass++)
                v[pass] = r[i][pass][j];
            sort_ul(v, n);
            say(" %8lu", v[(n - 1) / 2]);
        }
        say("%s\n", n < PASSES ? "  (fewer passes)" : "");
    }
}

/* ---------------------------------------------------------------- format detection */

static void detect(void)
{
    static const COLORREF probe[3] = {RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255)};
    HDC mdc = CreateCompatibleDC(wdc);
    HBITMAP bm = CreateCompatibleBitmap(wdc, 8, 1), old;
    mc_u8 raw[16];
    int i, rc = GetDeviceCaps(wdc, RASTERCAPS);
    bpp = GetDeviceCaps(wdc, BITSPIXEL) * GetDeviceCaps(wdc, PLANES);
    is_pal = (rc & RC_PALETTE) != 0;
    say("display: %dx%d, %d bits per pixel, raster caps 0x%x, palette %s", GetSystemMetrics(SM_CXSCREEN),
        GetSystemMetrics(SM_CYSCREEN), bpp, rc, is_pal ? "yes" : "no");
    if (is_pal)
        say(" (size %d, reserved %d)", GetDeviceCaps(wdc, SIZEPALETTE), GetDeviceCaps(wdc, NUMRESERVED));
    say("\n");
    if (!mdc || !bm) {
        if (mdc)
            DeleteDC(mdc);
        if (bm)
            DeleteObject(bm);
        return;
    }
    old = (HBITMAP)SelectObject(mdc, bm);
    PatBlt(mdc, 0, 0, 8, 1, BLACKNESS);
    for (i = 0; i < 3; i++)
        SetPixel(mdc, i, 0, probe[i]);
    flush();
    SelectObject(mdc, old);
    memset(raw, 0, sizeof raw);
    GetBitmapBits(bm, (LONG)sizeof raw, raw);
    if (bpp == 16) {
        unsigned rd = raw[0] | (raw[1] << 8), gr = raw[2] | (raw[3] << 8), bl = raw[4] | (raw[5] << 8);
        if (rd == 0xF800 && gr == 0x07E0 && bl == 0x001F)
            native16 = MC_F565;
        else if (rd == 0x7C00 && gr == 0x03E0 && bl == 0x001F)
            native16 = MC_F555;
        say("raw pixels of red, green, blue: %04x %04x %04x: %s\n", rd, gr, bl,
            native16 == MC_F565 ? "5-6-5" : native16 == MC_F555 ? "5-5-5" : "other");
    } else if (bpp == 8) {
        say("raw pixels of red, green, blue: %02x %02x %02x\n", raw[0], raw[1], raw[2]);
    }
    DeleteDC(mdc);
    DeleteObject(bm);
}

/* ---------------------------------------------------------------- raw readback */

/* raw rows of a compatible bitmap from GetBitmapBits: top row first, word aligned */
static long raw_stride(int w) { return ((long)w * (bpp / 8) + 1) / 2 * 2; }

static void read_raw(surf *s, mc_u8 *buf, mc_u32 n)
{
    flush();
    SelectObject(s->dc, s->old);
    GetBitmapBits(s->bm, (LONG)n, buf);
    SelectObject(s->dc, s->bm);
}

static unsigned raw_key(const mc_u8 *buf, long stride, int x, int y)
{
    const mc_u8 *p = buf + stride * (long)y + (long)(bpp / 8) * x;
    return bpp == 8 ? p[0] : (unsigned)(p[0] | (p[1] << 8));
}

static void key_rgb(unsigned k, int *r, int *g, int *b)
{
    if (bpp == 8) {
        *r = sysp[k & 255].peRed; *g = sysp[k & 255].peGreen; *b = sysp[k & 255].peBlue;
    } else {
        mc_u8 rr, gg, bb;
        mc_unpack16(native16, (mc_u16)k, &rr, &gg, &bb);
        *r = rr; *g = gg; *b = bb;
    }
}

/* ---------------------------------------------------------------- palette steps (8 bits) */

static unsigned long ms_x100(u64 t) { return (unsigned long)(t * 100000 / (u64)freq.QuadPart); }

static int palette_steps(void)
{
    static LOGPAL256 lp;
    PALETTEENTRY tmp[256];
    surf t;
    mc_u8 raw[260];
    u64 a;
    UINT n;
    int i, j, bad_pal = 0, bad_rgb = 0, bad_col = 0, dup = 0, same = 0;
    unsigned long v[20];
    long se = 0;
    int sl = 0;
    BOOL fg = SetForegroundWindow(wnd);
    say("\n[palette] window foreground: %s (SetForegroundWindow %s)\n", GetForegroundWindow() == wnd ? "yes" : "no",
        fg ? "succeeded" : "failed");
    GetSystemPaletteEntries(wdc, 0, 256, sysp);
    a = ticks();
    hht = CreateHalftonePalette(wdc);
    a = ticks() - a;
    if (!hht) {
        say("error: CreateHalftonePalette failed\n");
        return -1;
    }
    gdi_new();
    say("CreateHalftonePalette: %lu.%02lu ms, %u entries\n", ms_x100(a) / 100, ms_x100(a) % 100,
        GetPaletteEntries(hht, 0, 256, tmp));
    a = ticks();
    wpal_old = SelectPalette(wdc, hht, FALSE);
    n = RealizePalette(wdc);
    a = ticks() - a;
    say("halftone selected and realized in the window: %lu.%02lu ms, %u entries mapped\n", ms_x100(a) / 100,
        ms_x100(a) % 100, n);
    a = ticks();
    GetSystemPaletteEntries(wdc, 0, 256, sysp);
    a = ticks() - a;
    for (i = 0; i < 256; i++)
        same += same_pe(&sysp[i], &tmp[i]);
    say("GetSystemPaletteEntries: %lu us; system entries equal to the halftone entry of the same index: %d of 256\n",
        (unsigned long)(a * 1000000 / (u64)freq.QuadPart), same);
    lp.ver = 0x300;
    lp.n = 256;
    for (i = 0; i < 256; i++) {
        lp.e[i] = sysp[i];
        lp.e[i].peFlags = (BYTE)(i < 10 || i >= 246 ? 0 : FLAG_NOCOLLAPSE);
        idp[i] = sysp[i];
        idp[i].peFlags = 0;
    }
    a = ticks();
    hid = CreatePalette((LOGPALETTE *)&lp);
    a = ticks() - a;
    if (!hid) {
        say("error: CreatePalette failed\n");
        return -1;
    }
    gdi_new();
    say("identity palette created: %lu us\n", (unsigned long)(a * 1000000 / (u64)freq.QuadPart));
    a = ticks();
    SelectPalette(wdc, hid, FALSE);
    n = RealizePalette(wdc);
    a = ticks() - a;
    say("identity selected and realized in the window: %lu.%02lu ms, %u entries mapped\n", ms_x100(a) / 100,
        ms_x100(a) % 100, n);
    for (i = 0; i < 20; i++) {
        a = ticks();
        n = RealizePalette(wdc);
        v[i] = (unsigned long)((ticks() - a) * 1000000 / (u64)freq.QuadPart);
    }
    sort_ul(v, 20);
    say("RealizePalette again (steady state), 20 calls: median %lu us, largest %lu us, %u entries mapped by the last\n",
        v[9], v[19], n);
    GetSystemPaletteEntries(wdc, 0, 256, sysp);
    same = 0;
    for (i = 0; i < 256; i++)
        same += same_pe(&sysp[i], &idp[i]);
    for (i = 0; i < 256; i++)
        for (j = 0; j < i; j++)
            if (same_pe(&idp[i], &idp[j])) {
                dup++;
                break;
            }
    say("system palette after: %d of 256 entries as sent; identity entries repeating an earlier colour: %d\n", same,
        dup);
    a = ticks();
    for (i = 0; i < 1000; i++) {
        const mc_item *it = &pack.item[i % pack.count];
        GetNearestPaletteIndex(hid, RGB(it->r + i % 7, it->g, it->b));
    }
    a = (ticks() - a) * 100000 / (u64)freq.QuadPart;     /* microseconds x100 per call, over 1000 */
    say("GetNearestPaletteIndex: %lu.%02lu us per call\n", (unsigned long)(a / 100), (unsigned long)(a % 100));
    /* stand-in against identity: how far each stand-in colour is from its nearest
     * identity colour, the error a stand-in PAL8 image gets from colour matching */
    for (i = 0; i < 256; i++) {
        int k = nearest(idp, 256, stp[i].peRed, stp[i].peGreen, stp[i].peBlue);
        int e = chan_err(stp[i].peRed, stp[i].peGreen, stp[i].peBlue, idp[k].peRed, idp[k].peGreen, idp[k].peBlue);
        se += e;
        if (e > sl)
            sl = e;
    }
    say("stand-in palette against the identity palette: largest channel error %d, mean x10 %ld\n", sl, se * 10 / 256);
    /* index i of a PAL8 row lands on system entry i */
    if (surf_make(&t, K_DDB, 256, 1, wdc)) {
        surf_free(&t);
        say("error: identity check surface\n");
        return -1;
    }
    {
        static mc_u8 row[256];
        static struct { BITMAPINFOHEADER h; DWORD c[256]; } b;
        for (i = 0; i < 256; i++)
            row[i] = (mc_u8)i;
        dc_pal(t.dc, &t.oldpal, hid);
        make_tables();
        itab.h.biWidth = 256;
        itab.h.biHeight = 1;
        SetDIBitsToDevice(t.dc, 0, 0, 256, 1, 0, 0, 0, 1, row, (BITMAPINFO *)&itab, USE_PAL_COLORS);
        read_raw(&t, raw, sizeof raw);
        for (i = 0; i < 256; i++)
            bad_pal += raw[i] != i;
        memcpy(&b, &tab[I_ID], sizeof b);
        b.h.biWidth = 256;
        b.h.biHeight = 1;
        SetDIBitsToDevice(t.dc, 0, 0, 256, 1, 0, 0, 0, 1, row, (BITMAPINFO *)&b, DIB_RGB_COLORS);
        read_raw(&t, raw, sizeof raw);
        for (i = 0; i < 256; i++) {
            bad_rgb += raw[i] != i;
            bad_col += !same_pe(&sysp[raw[i]], &idp[i]);
        }
    }
    surf_free(&t);
    say("identity check, a row of indices 0..255: DIB_PAL_COLORS %d pixels not on their own system entry;"
        " DIB_RGB_COLORS with the identity colours %d not on their own entry, %d of another colour\n",
        bad_pal, bad_rgb, bad_col);
    /* the shifted palette: the same colours, entries 10..245 in reverse order */
    for (i = 10; i < 246; i++) {
        lp.e[i] = idp[255 - i];
        lp.e[i].peFlags = FLAG_NOCOLLAPSE;
    }
    hsh = CreatePalette((LOGPALETTE *)&lp);
    if (hsh)
        gdi_new();
    say("shifted palette (validation only): %s\n", hsh ? "created" : "not created");
    return 0;
}

/* ---------------------------------------------------------------- storage */

static void storage(void)
{
    static const int fbits[4] = {16, 8, 1, 2};
    static const char *const fname[4] = {"RGB555", "PAL8", "1-bpp mask", "2-bpp mask"};
    static const unsigned long maxmsg[2] = {16384, 65536};
    int f, i, k;
    say("\n[storage] the %d items, once each (the page places them %d times)\n", pack.count, nplace);
    say("%-12s %10s %12s %14s %14s\n", "format", "data_size", "image_cost", "wire, 16 KiB", "wire, 64 KiB");
    for (f = 0; f < 4; f++) {
        unsigned long data = 0, cost = 0, wire[2] = {0, 0};
        for (i = 0; i < pack.count; i++) {
            mc_u32 ds = mc_stride(pack.item[i].w, fbits[f]) * (mc_u32)pack.item[i].h;
            data += ds;
            cost += 64 + ds;
            for (k = 0; k < 2; k++) {
                unsigned long chunk = maxmsg[k] - 14 < 32768 ? maxmsg[k] - 14 : 32768;
                /* REGISTER_IMAGE: 6-byte frame header + 14; IMAGE_DATA: 6 + 8 + chunk */
                wire[k] += 20 + ds + 14 * ((ds + chunk - 1) / chunk);
            }
        }
        say("%-12s %10lu %12lu %14lu %14lu%s\n", fname[f], data, cost, wire[0], wire[1],
            f >= 2 ? "  (not a wire format: same accounting assumed)" : "");
    }
    say("PAL8 also needs the PALETTE capability in HELLO once: 6 + 2 + 768 = 776 bytes; the client keeps a"
        " 1024-byte colour table (DIB_RGB_COLORS) or a 512-byte index table (DIB_PAL_COLORS)\n");
}

/* ---------------------------------------------------------------- validation */

typedef struct {
    long cells, px, untouched, uneven, idx_bad, exp_bad, exp_px, over_i, over_s;
    int large_i, large_s;
    u64 sum_i, sum_s;
} vres;

static long validate_one(const cfg *c, surf *proxy, mc_u8 *pre, mc_u8 *post, mc_u32 rn, mc_u8 *bg24, int tol,
                         vres *v)
{
    surf own, *sp = proxy;
    long rs = raw_stride(maxw);
    int i, nbg = is_mask(c->m) ? MC_BG_COUNT : 1;
    memset(v, 0, sizeof *v);
    memset(&own, 0, sizeof own);
    if (c->kind != K_DDB) {
        if (surf_make(&own, c->kind, maxw, maxh, wdc)) {
            surf_free(&own);
            return -1;
        }
        sp = &own;
    }
    set_state(c->st, sp == proxy ? NULL : sp);
    dc_pal(proxy->dc, &proxy->oldpal, state_pal(c->st));
    for (i = 0; i < pack.count; i++) {
        mc_item *it = &pack.item[i];
        mc_u32 bs = mc_stride(it->w, 24);
        int bgk;
        /* the colour a mask method is meant to give, where one is defined */
        int has_exp = 0, er = it->r, eg = it->g, eb = it->b;
        unsigned ekey = 0;
        if (bpp == 8 && (c->m == M_M1PI || c->m == M_M1PR || c->m == M_M1X)) {
            UINT k = GetNearestPaletteIndex(hid, RGB(it->r, it->g, it->b)) & 255;
            er = idp[k].peRed; eg = idp[k].peGreen; eb = idp[k].peBlue;
            has_exp = 1;
        } else if (bpp == 16 && is_mask(c->m)) {
            ekey = mc_pack16(native16, it->r, it->g, it->b);
            has_exp = 2;
        }
        for (bgk = 0; bgk < nbg; bgk++) {
            int r, x;
            long first = -1;
            BITMAPINFOHEADER bh;
            for (r = 0; r < it->h; r++)
                for (x = 0; x < it->w; x++) {
                    mc_u8 *p = bg24 + bs * (mc_u32)(it->h - 1 - r) + 3L * x;
                    mc_bg_pixel(bgk, x, r, it->w, &p[2], &p[1], &p[0]);
                }
            bmi_init(&bh, it->w, it->h, 24);
            SetDIBitsToDevice(sp->dc, 0, 0, (DWORD)it->w, (DWORD)it->h, 0, 0, 0, (UINT)it->h, bg24,
                              (BITMAPINFO *)&bh, DIB_RGB_COLORS);
            if (sp != proxy)
                surf_put(sp, proxy->dc, 0, 0, it->w, it->h);
            read_raw(proxy, pre, rn);
            for (r = 0; r < it->h; r += BAND_H)
                draw(c->m, c->img, sp, i, 0, 0, r, r + BAND_H < it->h ? r + BAND_H : it->h);
            if (sp != proxy)
                surf_put(sp, proxy->dc, 0, 0, it->w, it->h);
            read_raw(proxy, post, rn);
            for (r = 0; r < it->h; r++)
                for (x = 0; x < it->w; x++) {
                    unsigned k = raw_key(post, rs, x, r);
                    int cov = is_mask(c->m) ? mc_cov(it->m1, it->w, it->h, 1, x, r) : 1;
                    int gr, gg, gb, ir, ig, ib, sr, sg, sb, d;
                    if (!cov) {
                        if (k != raw_key(pre, rs, x, r))
                            v->untouched++;
                        continue;
                    }
                    v->px++;
                    key_rgb(k, &gr, &gg, &gb);
                    if (c->m == M_RGB || c->m == M_P8T || c->m == M_P8I) {
                        const mc_u8 *q = it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - 1 - r) + 2L * x;
                        unsigned w5 = (unsigned)q[0] | ((unsigned)q[1] << 8);
                        sr = expand5((int)(w5 >> 10) & 31);
                        sg = expand5((int)(w5 >> 5) & 31);
                        sb = expand5((int)w5 & 31);
                        if (c->m == M_RGB) {
                            ir = sr; ig = sg; ib = sb;
                        } else {
                            int pi = p8[c->img][i][mc_stride(it->w, 8) * (mc_u32)(it->h - 1 - r) + (mc_u32)x];
                            const PALETTEENTRY *pal = c->img == I_ID ? idp : stp;
                            ir = pal[pi].peRed; ig = pal[pi].peGreen; ib = pal[pi].peBlue;
                            if (c->m == M_P8I && (int)k != pi)
                                v->idx_bad++;
                        }
                    } else {
                        sr = it->r; sg = it->g; sb = it->b;
                        ir = er; ig = eg; ib = eb;
                        if (first < 0)
                            first = (long)k;
                        else if ((long)k != first)
                            v->uneven++;
                        if (has_exp == 1) {
                            v->exp_px++;
                            v->exp_bad += gr != er || gg != eg || gb != eb;
                        } else if (has_exp == 2) {
                            v->exp_px++;
                            v->exp_bad += k != ekey;
                        }
                    }
                    d = chan_err(gr, gg, gb, ir, ig, ib);
                    v->sum_i += (u64)d;
                    if (d > v->large_i) v->large_i = d;
                    if (d > tol) v->over_i++;
                    d = chan_err(gr, gg, gb, sr, sg, sb);
                    v->sum_s += (u64)d;
                    if (d > v->large_s) v->large_s = d;
                    if (d > tol) v->over_s++;
                }
            v->cells++;
        }
        pump();
    }
    dc_pal(proxy->dc, &proxy->oldpal, NULL);
    if (sp == &own)
        surf_free(&own);
    set_state(S_NONE, NULL);
    return 0;
}

static long validate(void)
{
    surf proxy;
    mc_u8 *bg24 = NULL, *pre = NULL, *post = NULL;
    mc_u32 bg_n = mc_stride(maxw, 24) * (mc_u32)maxh, rn = (mc_u32)raw_stride(maxw) * (mc_u32)maxh;
    long fails = 0;
    int v, tol = bpp == 8 ? 48 : 8;
    char nm[48];
    memset(&proxy, 0, sizeof proxy);
    if (surf_make(&proxy, K_DDB, maxw, maxh, wdc)) {
        say("error: validation surface could not be created\n");
        fails = -1;
        goto done;
    }
    bg24 = (mc_u8 *)halloc(bg_n);
    pre = (mc_u8 *)halloc(rn);
    post = (mc_u8 *)halloc(rn);
    if (!bg24 || !pre || !post) {
        say("error: validation buffers could not be allocated\n");
        fails = -1;
        goto done;
    }
    say("\n[validation] every item drawn in %d-row strips (opaque images over 1 background, masks over %d), read"
        " back raw from a compatible bitmap\n", BAND_H, MC_BG_COUNT);
    say("untouched: uncovered pixels changed (a failure). uneven: covered pixels unlike the cell's first."
        " index: PAL8 pixels not on their own system entry (DIB_PAL_COLORS). expected: covered pixels not of"
        " the colour the method means to give (8 bits: the nearest identity colour; 16 bits: the pixel word of"
        " the colour, truncated). intended: error against the colour meant (PAL8: the image palette's entry;"
        " masks: as expected, or the item's colour). source: error against the RGB555 source or the item's"
        " colour. largest / mean x10 / pixels over %d\n", tol);
    say("%-26s %5s %7s %9s %6s %6s %13s %16s %16s\n", "band state method", "cells", "pixels", "untouched",
        "uneven", "index", "expected", "intended", "source");
    for (v = 0; v < ncfg + nextra; v++) {
        const cfg *c = v < ncfg ? &cfgs[v] : &extras[v - ncfg];
        vres r;
        if (c->m == M_NONE || !have_band[c->kind] || (c->st == S_SHIFT && !hsh))
            continue;
        cfg_name(c, nm);
        if (validate_one(c, &proxy, pre, post, rn, bg24, tol, &r)) {
            say("%-26s surface not available\n", nm);
            continue;
        }
        say("%-26s %5ld %7ld %9ld %6ld", nm, r.cells, r.px, r.untouched, r.uneven);
        if (c->m == M_P8I)
            say(" %6ld", r.idx_bad);
        else
            say(" %6s", "-");
        if (r.exp_px)
            say(" %6ld/%6ld", r.exp_bad, r.exp_px);
        else
            say(" %13s", "-");
        say(" %4d %4lu %6ld %4d %4lu %6ld%s\n", r.large_i, r.px ? (unsigned long)(r.sum_i * 10 / (u64)r.px) : 0UL,
            r.over_i, r.large_s, r.px ? (unsigned long)(r.sum_s * 10 / (u64)r.px) : 0UL, r.over_s,
            v >= ncfg ? "  (validation only)" : "");
        if (is_mask(c->m))
            fails += r.untouched;
    }
    say("validation memory: %lu bytes of raw copies, %lu of backgrounds; surfaces %dx%d\n",
        (unsigned long)(2 * rn), (unsigned long)bg_n, maxw, maxh);
done:
    surf_free(&proxy);
    hfree(post, rn);
    hfree(pre, rn);
    hfree(bg24, bg_n);
    return fails;
}

/* ---------------------------------------------------------------- setup */

static LRESULT CALLBACK wndproc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

static unsigned long avail_kb(void)
{
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    return (unsigned long)(ms.dwAvailPhys / 1024);
}

static int finish(int code)
{
    say("exit %d\n", code);
    return write_out() ? 3 : code;
}

static void release_all(void)
{
    int k;
    for (k = 0; k < K_COUNT; k++)
        if (have_band[k]) {
            surf_free(&band[k]);
            have_band[k] = 0;
        }
    if (wdc) {
        if (wpal_old) {
            SelectPalette(wdc, wpal_old, FALSE);
            RealizePalette(wdc);
            wpal_old = NULL;
        }
        ReleaseDC(wnd, wdc);
        wdc = NULL;
    }
    if (hsh) { DeleteObject(hsh); gdi_del(); hsh = NULL; }
    if (hid) { DeleteObject(hid); gdi_del(); hid = NULL; }
    if (hht) { DeleteObject(hht); gdi_del(); hht = NULL; }
    free_p8();
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    HANDLE f;
    mc_u8 *data;
    DWORD n, got = 0;
    OSVERSIONINFOA ov;
    MEMORYSTATUS ms;
    DWORD start = GetTickCount();
    unsigned long avail0;
    int i, k;
    long bad;
    u64 a, b = 0;
    (void)prev; (void)cmd;

    gdi_flush = (BOOL (WINAPI *)(void))GetProcAddress(GetModuleHandleA("GDI32.DLL"), "GdiFlush");
    memset(&ov, 0, sizeof ov);
    ov.dwOSVersionInfoSize = sizeof ov;
    GetVersionExA(&ov);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    avail0 = (unsigned long)(ms.dwAvailPhys / 1024);
    say("MASKPAL 3.4a.5\nwindows %lu.%lu build %lu platform %lu; GdiFlush %s; physical memory %lu KB,"
        " available %lu KB\n", ov.dwMajorVersion, ov.dwMinorVersion, ov.dwBuildNumber & 0xFFFF, ov.dwPlatformId,
        gdi_flush ? "present" : "absent", (unsigned long)(ms.dwTotalPhys / 1024), avail0);
    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart == 0) {
        say("error: no QueryPerformanceCounter\n");
        return finish(1);
    }
    a = ticks();
    for (i = 0; i < 1000; i++)
        b = ticks();
    say("QueryPerformanceCounter %lu Hz, %lu ns per call\n", (unsigned long)freq.QuadPart,
        (unsigned long)((b - a) * 1000000 / (u64)freq.QuadPart));

    f = CreateFileA("MASKS.PAK", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        say("error: MASKS.PAK not found\n");
        return finish(1);
    }
    n = GetFileSize(f, NULL);
    data = n != 0xFFFFFFFFUL ? (mc_u8 *)halloc(n) : NULL;
    if (!data || !ReadFile(f, data, n, &got, NULL) || got != n || mc_parse(&pack, data, n, halloc)) {
        CloseHandle(f);
        say("error: MASKS.PAK unreadable or malformed\n");
        return finish(1);
    }
    CloseHandle(f);
    for (i = 0; i < pack.count; i++) {
        if (pack.item[i].w > maxw)
            maxw = pack.item[i].w;
        if (pack.item[i].h > maxh)
            maxh = pack.item[i].h;
    }
    say("MASKS.PAK %lu bytes, %d items, largest %dx%d\n", (unsigned long)n, pack.count, maxw, maxh);

    memset(&wc, 0, sizeof wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "MaskPal";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(0, "MaskPal", "Palettes and brush colours (3.4a.5)", WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE,
                          20, 20, PAGE_W + 8, VIEW_H + 27, NULL, NULL, inst, NULL);
    if (!wnd) {
        say("error: no window\n");
        return finish(1);
    }
    ShowWindow(wnd, show);
    UpdateWindow(wnd);
    pump();
    wdc = GetDC(wnd);
    detect();
    make_layout();
    if (bpp == 8 && is_pal) {
        cfgs = scroll8;
        ncfg = sizeof scroll8 / sizeof scroll8[0];
        extras = extra8;
        nextra = sizeof extra8 / sizeof extra8[0];
        make_standin();
        if (palette_steps()) {
            release_all();
            DestroyWindow(wnd);
            return finish(1);
        }
        make_tables();
        if (make_p8(I_ST, stp) || make_p8(I_ID, idp)) {
            say("error: PAL8 copies could not be allocated\n");
            release_all();
            DestroyWindow(wnd);
            return finish(1);
        }
        storage();
        say("PAL8 copies in memory (stand-in and identity): %lu bytes\n", (unsigned long)p8_bytes);
        set_state(S_NONE, NULL);
    } else if (bpp == 16 && native16 >= 0) {
        cfgs = scroll16;
        ncfg = sizeof scroll16 / sizeof scroll16[0];
        say("[brush] 1-bpp colours at 16 bits: snaprep = the colour truncated to the display's levels and"
            " widened by bit replication, snapshift = truncated with zero low bits\n");
    } else {
        say("error: this program covers 8-bit palette displays and 16-bit 5-6-5 or 5-5-5 displays\n");
        release_all();
        DestroyWindow(wnd);
        return finish(1);
    }
    for (k = 0; k < K_COUNT; k++) {
        int used = 0;
        for (i = 0; i < ncfg; i++)
            used |= cfgs[i].kind == k;
        if (used && surf_make(&band[k], k, PAGE_W, BAND_H, wdc) == 0)
            have_band[k] = 1;
        else if (used)
            surf_free(&band[k]);
    }
    if (!have_band[K_DDB]) {
        say("error: band surfaces could not be created\n");
        release_all();
        DestroyWindow(wnd);
        return finish(1);
    }
    say("\n[memory] bands %dx%d, bytes:", PAGE_W, BAND_H);
    for (k = 1; k < K_COUNT; k++)
        if (have_band[k])
            say(" %s %lu", kname[k], (unsigned long)mc_stride(PAGE_W, k == K_D8 ? 8 : 16) * BAND_H);
    say("\n");

    test_scroll();
    bad = validate();

    say("\n[resources] heap: %lu bytes allocated in all, peak %lu; GDI objects created %ld, peak live %ld,"
        " live at the end of the tests %ld; available physical memory %lu KB at start, %lu KB now\n",
        heap_bytes, heap_peak, gdi_created, gdi_peak, gdi_live, avail0, avail_kb());
    release_all();
    say("GDI objects live after release: %ld; run time %lu ms\n", gdi_live, (unsigned long)(GetTickCount() - start));
    DestroyWindow(wnd);
    if (bad < 0)
        return finish(1);
    say("validation: %ld failures\n", bad);
    return finish(bad ? 2 : 0);
}
