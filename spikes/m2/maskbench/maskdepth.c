/* MASKDEPTH.EXE: mask drawing at the display's actual depth (milestone 2 phase 3,
 * study 3.4a.4). Experimental and isolated: not part of the client, no protocol.
 *
 * Follows MASKB24.EXE (3.4a.3) with the same MASKS.PAK, page layout and 16-row bands,
 * for 16-bit and 8-bit displays (24- and 32-bit ones run a short set for reference).
 *
 * 1. Format: resolution, bits per pixel and palette from GetDeviceCaps; the colour
 *    masks from the raw bits (GetBitmapBits) of pure red, green, blue and white pixels
 *    set in a compatible bitmap; the effective levels per channel from a 256-step ramp
 *    written to a compatible bitmap and read back. The native composition format comes
 *    from the masks, not from the bit count.
 * 2. Scroll: per band, fill / content / transfer timed apart (GdiFlush before each
 *    timestamp), and once more untimed. Configurations by depth:
 *      16: compatible band (RGB555, 1-bpp, 2-bpp through a native work area), 16-bit
 *          DIB bands in 5-5-5 and 5-6-5 (RGB555, 1-bpp, 2-bpp composed), a plain
 *          memory band in the native format, and 24/32-bit DIB bands (2-bpp);
 *       8: compatible band with the default palette and with a halftone palette
 *          (RGB555; 1-bpp with a plain brush and with the nearest palette colour), an
 *          8-bit DIB band with the halftone colours, and a 24-bit DIB band (RGB555);
 *   24/32: compatible band and native DIB and memory bands.
 *    A configuration whose run takes longer than RUN_LIMIT_MS is not run again.
 * 3. Validation in memory: every item over every background, drawn in 16-row strips,
 *    read back before and after drawing in the display's raw format. Native 2-bpp
 *    composition must equal maskcore's over the pixels read before, bit for bit;
 *    mask methods must leave uncovered pixels untouched; the other paths report their
 *    error against the exact 8-bit composition.
 *
 * Storage: reads MASKS.PAK; writes only MASKDEP.TXT (a few KB), once, at the end.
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
    HANDLE f = CreateFileA("MASKDEP.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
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

/* ---------------------------------------------------------------- display format */

static int bpp, is_pal, native16 = -1;  /* native16: MC_F555, MC_F565 or -1 */
static int nat_kind = -1, nat_mem = -1; /* surface kinds composing in the display format */
static HPALETTE hpal;
static PALETTEENTRY hpe[256];
static int hpal_n;

/* ---------------------------------------------------------------- surfaces */

enum { K_DDB, K_D32, K_D24, K_D555, K_D565, K_D8, K_M24, K_M16, K_COUNT };
static const char *const kname[K_COUNT] = {"ddb", "d32", "d24", "d555", "d565", "d8", "m24", "m16"};

typedef struct {
    BITMAPINFOHEADER h;
    DWORD col[256];
} BMIX;

typedef struct {
    int kind, w, h, bypp, fmt;          /* fmt: MC_F555/MC_F565 for 16-bit kinds */
    long stride;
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

static int kind_bits(int k)
{
    switch (k) {
    case K_D32: return 32;
    case K_D24: case K_M24: return 24;
    case K_D555: case K_D565: case K_M16: return 16;
    case K_D8: return 8;
    }
    return bpp;
}

static int surf_make(surf *s, int kind, int w, int h, HDC ref)
{
    int bits = kind_bits(kind), i;
    memset(s, 0, sizeof *s);
    s->kind = kind;
    s->w = w;
    s->h = h;
    s->bypp = bits / 8;
    s->fmt = kind == K_D565 ? MC_F565 : kind == K_M16 ? native16 : MC_F555;
    s->stride = (long)mc_stride(w, bits);
    bmi_init(&s->bmi.h, w, h, bits);
    if (bits == 16 && s->fmt == MC_F565) {
        s->bmi.h.biCompression = BI_BITFIELDS;
        s->bmi.col[0] = 0xF800;
        s->bmi.col[1] = 0x07E0;
        s->bmi.col[2] = 0x001F;
    }
    if (kind == K_D8) {
        s->bmi.h.biClrUsed = 256;
        for (i = 0; i < 256; i++)
            s->bmi.col[i] = i < hpal_n ? ((DWORD)hpe[i].peRed << 16) | ((DWORD)hpe[i].peGreen << 8) | hpe[i].peBlue : 0;
    }
    if (kind == K_M24 || kind == K_M16) {
        if (kind == K_M16 && native16 < 0)
            return -1;
        s->bits = (mc_u8 *)halloc((mc_u32)s->stride * (mc_u32)h);
        return s->bits ? 0 : -1;
    }
    if (kind == K_DDB)
        s->bm = CreateCompatibleBitmap(ref, w, h);
    else
        s->bm = CreateDIBSection(ref, (BITMAPINFO *)&s->bmi, DIB_RGB_COLORS, (void **)&s->bits, NULL, 0);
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
    } else if (s->bits) {
        hfree(s->bits, (mc_u32)s->stride * (mc_u32)s->h);
    }
    memset(s, 0, sizeof *s);
}

static void surf_pal(surf *s, int on)
{
    if (!s->dc || !hpal)
        return;
    if (on && !s->oldpal) {
        s->oldpal = SelectPalette(s->dc, hpal, FALSE);
        RealizePalette(s->dc);
    } else if (!on && s->oldpal) {
        SelectPalette(s->dc, s->oldpal, FALSE);
        s->oldpal = NULL;
    }
}

static mc_u32 surf_bytes(const surf *s) { return (mc_u32)s->stride * (mc_u32)s->h; }
static mc_u8 *surf_at(surf *s, int x, int y) { return s->bits + s->stride * (long)(s->h - 1 - y) + (long)s->bypp * x; }

static void surf_white(surf *s)
{
    if (s->dc)
        PatBlt(s->dc, 0, 0, s->w, s->h, WHITENESS);
    else
        memset(s->bits, 0xFF, (size_t)surf_bytes(s));
}

static void surf_put(surf *s, HDC dc, int x, int y, int w, int h)
{
    if (s->dc)
        BitBlt(dc, x, y, w, h, s->dc, 0, 0, SRCCOPY);
    else
        SetDIBitsToDevice(dc, x, y, (DWORD)w, (DWORD)h, 0, s->h - h, 0, (UINT)s->h, s->bits,
                          (BITMAPINFO *)&s->bmi, DIB_RGB_COLORS);
}

/* composes rows [r0, r1) of it (2-bpp) at (x, y) into a surface with pixels in memory */
static void compose_s(surf *s, mc_item *it, int x, int y, int r0, int r1)
{
    mc_u8 *d;
    if (x < 0 || x + it->w > s->w || y + r0 < 0 || y + r1 > s->h || r1 <= r0)
        return;
    d = surf_at(s, x, y + r0);
    if (s->bypp == 2)
        mc_compose16(it, 2, r0, r1, d, -s->stride, s->fmt);
    else
        mc_compose_px(it, 2, r0, r1, d, -s->stride, s->bypp);
}

/* ---------------------------------------------------------------- drawing */

enum { M_NONE, M_RGB, M_M1, M_M1N, M_CN, M_DIR };
static const char *const mname[] = {"empty", "rgb", "m1", "m1near", "copy", "dir"};

static mc_pack pack;
static surf wk;                         /* M_CN: native work area, widest item x BAND_H */
static int maxw, maxh;

typedef struct { BITMAPINFOHEADER h; RGBQUAD pal[2]; } BMI1;

static void draw(int m, surf *s, mc_item *it, int x, int y, int r0, int r1)
{
    int n = r1 - r0;
    if (n <= 0)
        return;
    if (m == M_RGB) {
        BITMAPINFOHEADER h;
        bmi_init(&h, it->w, n, 16);
        SetDIBitsToDevice(s->dc, x, y + r0, (DWORD)it->w, (DWORD)n, 0, 0, 0, (UINT)n,
                          it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - r1),
                          (BITMAPINFO *)&h, DIB_RGB_COLORS);
    } else if (m == M_M1 || m == M_M1N) {
        BMI1 b;
        COLORREF c = RGB(it->r, it->g, it->b);
        HBRUSH br, old;
        if (m == M_M1N) {
            c = GetNearestColor(s->dc, c);
            if (is_pal)
                c |= 0x02000000UL;      /* PALETTERGB: a palette colour, not dithered */
        }
        br = CreateSolidBrush(c);
        gdi_new();
        bmi_init(&b.h, it->w, n, 1);
        b.pal[0].rgbRed = b.pal[0].rgbGreen = b.pal[0].rgbBlue = 0;
        b.pal[1].rgbRed = b.pal[1].rgbGreen = b.pal[1].rgbBlue = 255;
        b.pal[0].rgbReserved = b.pal[1].rgbReserved = 0;
        old = (HBRUSH)SelectObject(s->dc, br);
        StretchDIBits(s->dc, x, y + r0, it->w, n, 0, 0, it->w, n,
                      it->m1 + mc_stride(it->w, 1) * (mc_u32)(it->h - r1),
                      (BITMAPINFO *)&b, DIB_RGB_COLORS, ROP_DSPDXAX);
        SelectObject(s->dc, old);
        DeleteObject(br);
        gdi_del();
    } else if (m == M_CN) {
        int r;
        for (r = r0; r < r1; r += BAND_H) {
            int k = r1 - r < BAND_H ? r1 - r : BAND_H;
            BitBlt(wk.dc, 0, 0, it->w, k, s->dc, x, y + r, SRCCOPY);
            flush();
            compose_s(&wk, it, 0, -r, r, r + k);
            BitBlt(s->dc, x, y + r, it->w, k, wk.dc, 0, 0, SRCCOPY);
        }
    } else if (m == M_DIR) {
        compose_s(s, it, x, y, r0, r1);
    }
}

/* ---------------------------------------------------------------- configurations */

typedef struct { int kind, m, pal; } cfg;
static const cfg cfg16[] = {
    {K_DDB, M_NONE, 0}, {K_DDB, M_RGB, 0}, {K_DDB, M_M1, 0}, {K_DDB, M_CN, 0},
    {K_D555, M_NONE, 0}, {K_D555, M_RGB, 0}, {K_D555, M_M1, 0}, {K_D555, M_DIR, 0},
    {K_D565, M_NONE, 0}, {K_D565, M_RGB, 0}, {K_D565, M_M1, 0}, {K_D565, M_DIR, 0},
    {K_M16, M_NONE, 0}, {K_M16, M_DIR, 0},
    {K_D24, M_NONE, 0}, {K_D24, M_DIR, 0}, {K_D32, M_NONE, 0}, {K_D32, M_DIR, 0},
};
static const cfg cfg8[] = {
    {K_DDB, M_NONE, 0}, {K_DDB, M_RGB, 0}, {K_DDB, M_M1, 0}, {K_DDB, M_M1N, 0},
    {K_DDB, M_NONE, 1}, {K_DDB, M_RGB, 1}, {K_DDB, M_M1, 1}, {K_DDB, M_M1N, 1},
    {K_D8, M_NONE, 1}, {K_D8, M_RGB, 1}, {K_D8, M_M1, 1}, {K_D8, M_M1N, 1},
    {K_D24, M_NONE, 1}, {K_D24, M_RGB, 1},
};
static const cfg cfg24[] = {
    {K_DDB, M_NONE, 0}, {K_DDB, M_RGB, 0}, {K_DDB, M_M1, 0}, {K_DDB, M_CN, 0},
    {K_D24, M_NONE, 0}, {K_D24, M_DIR, 0}, {K_D32, M_NONE, 0}, {K_D32, M_DIR, 0},
    {K_M24, M_NONE, 0}, {K_M24, M_DIR, 0},
};
#define MAXCFG 18
static const cfg *cfgs;
static int ncfg;

static void cfg_name(const cfg *c, char *buf)
{
    wsprintfA(buf, "%s%s %s", kname[c->kind], c->pal ? "+hp" : "", mname[c->m]);
}

/* the method composes in the display's own format: its output is exactly maskcore's */
static int cfg_exact(const cfg *c)
{
    return (c->m == M_DIR && (c->kind == nat_kind || c->kind == nat_mem)) || c->m == M_CN;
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

static surf band[K_COUNT];
static int have_band[K_COUNT];

static void scroll(const cfg *c, HDC wdc, int phased, u64 t[4])
{
    surf *b = &band[c->kind];
    int top, p;
    u64 a = 0, s0 = ticks();
    t[0] = t[1] = t[2] = 0;
    for (top = 0; top < page_h; top += BAND_H) {
        if (phased)
            a = ticks();
        surf_white(b);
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
                draw(c->m, b, it, q->x, q->y - top, r0, r1);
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

static void pump(void)
{
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static HPALETTE wpal_old;

static void window_pal(HDC wdc, int on)
{
    if (!hpal)
        return;
    if (on && !wpal_old) {
        wpal_old = SelectPalette(wdc, hpal, FALSE);
        RealizePalette(wdc);
    } else if (!on && wpal_old) {
        SelectPalette(wdc, wpal_old, FALSE);
        RealizePalette(wdc);
        wpal_old = NULL;
    }
}

static void sort5(unsigned long *v, int n)
{
    int i, j;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && v[j - 1] > v[j]; j--) {
            unsigned long t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
}

static void test_scroll(HWND wnd)
{
    static unsigned long r[MAXCFG][PASSES][5];
    static int runs[MAXCFG], slow[MAXCFG];
    HDC wdc = GetDC(wnd);
    DWORD t_start = GetTickCount();
    int i, pass, j, stopped = 0;
    char nm[40];
    say("\n[scroll] page %dx%d px, %d placed items, %d bands of %d rows; microseconds per band\n",
        PAGE_W, page_h, nplace, nbands, BAND_H);
    say("+hp: halftone palette selected in the band and the window. Per pass: fill content transfer (sum)"
        " untimed-total\n");
    for (pass = 0; pass < PASSES && !stopped; pass++)
        for (i = 0; i < ncfg; i++) {
            const cfg *c = &cfgs[i];
            u64 t[4];
            DWORD t0;
            if (!have_band[c->kind] || (c->m == M_CN && !wk.bits) || slow[i] || runs[i] != pass)
                continue;           /* not available, or too slow before */
            if (GetTickCount() - t_start > SCROLL_LIMIT_MS) {
                stopped = 1;
                break;
            }
            window_pal(wdc, c->pal);
            surf_pal(&band[c->kind], c->pal);
            t0 = GetTickCount();
            scroll(c, wdc, 1, t);
            for (j = 0; j < 4; j++)
                r[i][pass][j] = us(t[j], nbands);
            scroll(c, wdc, 0, t);
            r[i][pass][4] = us(t[3], nbands);
            runs[i] = pass + 1;
            if (GetTickCount() - t0 > RUN_LIMIT_MS)
                slow[i] = 1;        /* recorded, not run again */
            surf_pal(&band[c->kind], 0);
            window_pal(wdc, 0);
            pump();
        }
    ReleaseDC(wnd, wdc);
    if (stopped)
        say("scroll tests stopped after %lu ms (limit)\n", SCROLL_LIMIT_MS);
    for (i = 0; i < ncfg; i++) {
        int n = runs[i];
        cfg_name(&cfgs[i], nm);
        say("%-16s", nm);
        if (!have_band[cfgs[i].kind])
            say("  (band not available)");
        for (pass = 0; pass < n; pass++)
            say("  | %lu %lu %lu (%lu) %lu", r[i][pass][0], r[i][pass][1], r[i][pass][2], r[i][pass][3],
                r[i][pass][4]);
        if (slow[i])
            say("  (over %lu ms per run: not repeated)", RUN_LIMIT_MS);
        say("\n");
    }
    say("\nmedian of the passes run:\n%-16s %8s %8s %8s %8s %8s\n", "band method", "fill", "content", "transfer",
        "sum", "total");
    for (i = 0; i < ncfg; i++) {
        int n = runs[i];
        if (!n)
            continue;
        cfg_name(&cfgs[i], nm);
        say("%-16s", nm);
        for (j = 0; j < 5; j++) {
            unsigned long v[PASSES];
            for (pass = 0; pass < n; pass++)
                v[pass] = r[i][pass][j];
            sort5(v, n);
            say(" %8lu", v[(n - 1) / 2]);
        }
        say("%s\n", n < PASSES ? "  (fewer passes)" : "");
    }
}

/* ---------------------------------------------------------------- format detection */

static void detect(HWND wnd)
{
    static const COLORREF probe[4] = {RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 255)};
    HDC wdc = GetDC(wnd);
    HDC mdc = CreateCompatibleDC(wdc);
    HBITMAP bm = CreateCompatibleBitmap(wdc, 256, 3), old;
    mc_u8 raw[64];
    int i, b, rc = GetDeviceCaps(wdc, RASTERCAPS);
    bpp = GetDeviceCaps(wdc, BITSPIXEL) * GetDeviceCaps(wdc, PLANES);
    is_pal = (rc & RC_PALETTE) != 0;
    say("display: %dx%d, %d bits per pixel (%d planes), raster caps 0x%x, palette %s", GetSystemMetrics(SM_CXSCREEN),
        GetSystemMetrics(SM_CYSCREEN), bpp, GetDeviceCaps(wdc, PLANES), rc, is_pal ? "yes" : "no");
    if (is_pal)
        say(" (size %d, reserved %d)", GetDeviceCaps(wdc, SIZEPALETTE), GetDeviceCaps(wdc, NUMRESERVED));
    say("\n");
    if (!mdc || !bm) {
        say("format: no compatible bitmap\n");
        goto out;
    }
    gdi_new();
    gdi_new();
    old = (HBITMAP)SelectObject(mdc, bm);
    PatBlt(mdc, 0, 0, 256, 3, BLACKNESS);
    for (i = 0; i < 4; i++)
        SetPixel(mdc, i, 0, probe[i]);
    flush();
    SelectObject(mdc, old);
    memset(raw, 0, sizeof raw);
    /* raw rows of a compatible bitmap are word aligned: row 0 holds the probes */
    GetBitmapBits(bm, (LONG)sizeof raw, raw);
    say("raw pixels of red, green, blue, white:");
    for (i = 0; i < 4; i++) {
        say(" ");
        if (bpp == 16)
            say("%04x", raw[2 * i] | (raw[2 * i + 1] << 8));
        else if (bpp >= 24)
            for (b = 0; b < bpp / 8; b++)
                say("%02x", raw[bpp / 8 * i + b]);
        else if (bpp == 8)
            say("%02x", raw[i]);
    }
    say("\n");
    if (bpp == 16) {
        unsigned rd = raw[0] | (raw[1] << 8), gr = raw[2] | (raw[3] << 8), bl = raw[4] | (raw[5] << 8);
        if (rd == 0xF800 && gr == 0x07E0 && bl == 0x001F)
            native16 = MC_F565;
        else if (rd == 0x7C00 && gr == 0x03E0 && bl == 0x001F)
            native16 = MC_F555;
        if (native16 >= 0) {
            nat_kind = native16 == MC_F565 ? K_D565 : K_D555;
            nat_mem = K_M16;
        }
    } else if (bpp == 24 && raw[2] == 0xFF && raw[0] == 0 && raw[5] == 0 && raw[4] == 0xFF && raw[6] == 0xFF) {
        nat_kind = K_D24;
        nat_mem = K_M24;
    } else if (bpp == 32 && raw[2] == 0xFF && raw[0] == 0 && raw[5] == 0xFF && raw[8] == 0xFF) {
        nat_kind = K_D32;
    }
    say("native composition: %s\n", native16 == MC_F565 ? "16-bit 5-6-5" : native16 == MC_F555 ? "16-bit 5-5-5"
        : nat_kind == K_D24 ? "24-bit BGR" : nat_kind == K_D32 ? "32-bit BGRX" : "none");
    /* effective levels: a 256-step ramp per channel written as a 24-bit DIB, read back */
    {
        static mc_u8 ramp[3 * 256 * 3], back[4 * 256 * 3];
        BITMAPINFOHEADER bh;
        int ch, x, levels[3];
        HDC rdc = CreateCompatibleDC(wdc);
        HBITMAP rb;
        mc_u8 *rbits = NULL;
        if (rdc)
            gdi_new();
        memset(ramp, 0, sizeof ramp);
        for (ch = 0; ch < 3; ch++)
            for (x = 0; x < 256; x++)
                ramp[(2 - ch) * 768 + 3 * x + (2 - ch)] = (mc_u8)x;   /* bottom-up: row 0 red */
        bmi_init(&bh, 256, 3, 24);
        if (hpal) {
            SelectPalette(mdc, hpal, FALSE);
            RealizePalette(mdc);
        }
        old = (HBITMAP)SelectObject(mdc, bm);
        SetDIBitsToDevice(mdc, 0, 0, 256, 3, 0, 0, 0, 3, ramp, (BITMAPINFO *)&bh, DIB_RGB_COLORS);
        bmi_init(&bh, 256, 3, 32);
        rb = rdc ? CreateDIBSection(wdc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, (void **)&rbits, NULL, 0) : NULL;
        if (rb) {
            HBITMAP o2 = (HBITMAP)SelectObject(rdc, rb);
            BitBlt(rdc, 0, 0, 256, 3, mdc, 0, 0, SRCCOPY);
            flush();
            memcpy(back, rbits, sizeof back);
            SelectObject(rdc, o2);
            DeleteObject(rb);
            gdi_new();
            gdi_del();
            for (ch = 0; ch < 3; ch++) {
                static mc_u8 seen[256];
                memset(seen, 0, sizeof seen);
                levels[ch] = 0;
                for (x = 0; x < 256; x++) {
                    mc_u8 v = back[(2 - ch) * 1024 + 4 * x + (2 - ch)];
                    if (!seen[v]++)
                        levels[ch]++;
                }
            }
            say("effective levels of a 256-step ramp%s: red %d, green %d, blue %d\n",
                hpal ? " (halftone palette selected)" : "", levels[0], levels[1], levels[2]);
        }
        SelectObject(mdc, old);
        if (rdc) {
            DeleteDC(rdc);
            gdi_del();
        }
    }
out:
    if (mdc)
        DeleteDC(mdc);
    if (bm)
        DeleteObject(bm);
    if (mdc && bm) {
        gdi_del();
        gdi_del();
    }
    ReleaseDC(wnd, wdc);
}

/* ---------------------------------------------------------------- validation */

static int rb_kind;                     /* readback format: the display's raw format */

/* pixel (x, y) of a readback image laid out as rb, at base */
static void rb_rgb(surf *rb, mc_u8 *base, int x, int y, int *r, int *g, int *b)
{
    mc_u8 *p = base + rb->stride * (long)(rb->h - 1 - y) + (long)rb->bypp * x;
    if (rb->bypp == 2) {
        mc_u8 rr, gg, bb;
        mc_unpack16(rb->fmt, (mc_u16)(p[0] | (p[1] << 8)), &rr, &gg, &bb);
        *r = rr; *g = gg; *b = bb;
    } else {
        *r = p[2]; *g = p[1]; *b = p[0];
    }
}

static int expand5(int v) { return (v << 3) | (v >> 2); }

/* Returns the number of failures: exact cases off, or uncovered pixels changed. */
static long validate(HDC wdc)
{
    surf own, proxy, rb, exv;
    mc_u8 *bg24 = NULL, *pre = NULL, *exb = NULL;
    mc_u32 bg_n = mc_stride(maxw, 24) * (mc_u32)maxh, pre_n = 0;
    long fails = 0;
    int v, i, tol = bpp == 8 ? 48 : 8;
    char nm[40];
    memset(&own, 0, sizeof own);
    memset(&proxy, 0, sizeof proxy);
    memset(&rb, 0, sizeof rb);
    rb_kind = nat_kind == K_D565 || nat_kind == K_D555 ? nat_kind : K_D32;
    if (surf_make(&proxy, K_DDB, maxw, maxh, wdc) || surf_make(&rb, rb_kind, maxw, maxh, wdc)) {
        say("error: validation surfaces could not be created\n");
        fails = -1;
        goto done;
    }
    pre_n = surf_bytes(&rb);
    bg24 = (mc_u8 *)halloc(bg_n);
    pre = (mc_u8 *)halloc(pre_n);
    exb = (mc_u8 *)halloc(pre_n);
    if (!bg24 || !pre || !exb) {
        say("error: validation buffers could not be allocated\n");
        fails = -1;
        goto done;
    }
    exv = rb;                           /* the expected pixels, laid out as the readback */
    exv.bits = exb;
    say("\n[validation] every item over the %d backgrounds in %d-row strips, read back before and after"
        " drawing as %s\n", MC_BG_COUNT, BAND_H, kname[rb_kind]);
    say("exact: pixels differing from maskcore's composition over the pixels read before (display-format"
        " composition only). untouched: uncovered pixels changed by a mask method. largest, mean10: channel"
        " error of drawn pixels against the exact 8-bit result (mean x10); over: pixels off by more than %d\n",
        tol);
    say("%-16s %5s %8s %9s %7s %7s %9s %s\n", "band method", "cells", "exact", "untouched", "largest", "mean10",
        "over", "pixels");
    for (v = 0; v < ncfg; v++) {
        const cfg *c = &cfgs[v];
        surf *sp = &proxy;
        long cells = 0, exact_bad = 0, untouched = 0, over = 0, npx = 0, uneven = 0;
        u64 sum = 0;
        int largest = 0, exact = cfg_exact(c);
        if (c->m == M_NONE || !have_band[c->kind] || (c->m == M_CN && !wk.bits))
            continue;
        cfg_name(c, nm);
        if (c->kind != K_DDB) {
            if (surf_make(&own, c->kind, maxw, maxh, wdc)) {
                surf_free(&own);
                say("%-16s surface not available\n", nm);
                continue;
            }
            sp = &own;
            surf_pal(sp, c->pal);
        }
        surf_pal(&proxy, c->pal);
        window_pal(wdc, c->pal);
        for (i = 0; i < pack.count; i++) {
            mc_item *it = &pack.item[i];
            mc_u32 bs = mc_stride(it->w, 24);
            int one = c->m == M_M1 || c->m == M_M1N;
            const mc_u8 *mask = c->m == M_RGB ? NULL : one ? it->m1 : it->m2;
            int mbits = one ? 1 : 2, bgk;
            for (bgk = 0; bgk < MC_BG_COUNT; bgk++) {
                int r, x;
                long first = -1;
                for (r = 0; r < it->h; r++)
                    for (x = 0; x < it->w; x++) {
                        mc_u8 *p = bg24 + bs * (mc_u32)(it->h - 1 - r) + 3L * x;
                        mc_bg_pixel(bgk, x, r, it->w, &p[2], &p[1], &p[0]);
                    }
                /* background into the source surface */
                if (sp->dc) {
                    BITMAPINFOHEADER bh;
                    bmi_init(&bh, it->w, it->h, 24);
                    SetDIBitsToDevice(sp->dc, 0, 0, (DWORD)it->w, (DWORD)it->h, 0, 0, 0, (UINT)it->h, bg24,
                                      (BITMAPINFO *)&bh, DIB_RGB_COLORS);
                    flush();
                } else {
                    for (r = 0; r < it->h; r++)
                        for (x = 0; x < it->w; x++) {
                            mc_u8 *p = bg24 + bs * (mc_u32)(it->h - 1 - r) + 3L * x, *d = surf_at(sp, x, r);
                            if (sp->bypp == 2) {
                                mc_u16 w16 = mc_pack16(sp->fmt, p[2], p[1], p[0]);
                                d[0] = (mc_u8)(w16 & 0xFF);
                                d[1] = (mc_u8)(w16 >> 8);
                            } else {
                                d[0] = p[0]; d[1] = p[1]; d[2] = p[2];
                            }
                        }
                }
                /* read before */
                if (sp != &proxy)
                    surf_put(sp, proxy.dc, 0, 0, sp->dc ? it->w : maxw, sp->dc ? it->h : maxh);
                BitBlt(rb.dc, 0, 0, it->w, it->h, proxy.dc, 0, 0, SRCCOPY);
                flush();
                memcpy(pre, rb.bits, (size_t)pre_n);
                /* draw, transfer, read after */
                for (r = 0; r < it->h; r += BAND_H)
                    draw(c->m, sp, it, 0, 0, r, r + BAND_H < it->h ? r + BAND_H : it->h);
                flush();
                if (sp != &proxy)
                    surf_put(sp, proxy.dc, 0, 0, sp->dc ? it->w : maxw, sp->dc ? it->h : maxh);
                BitBlt(rb.dc, 0, 0, it->w, it->h, proxy.dc, 0, 0, SRCCOPY);
                flush();
                if (exact) {
                    memcpy(exb, pre, (size_t)pre_n);
                    if (exv.bypp == 2)
                        mc_compose16(it, 2, 0, it->h, surf_at(&exv, 0, 0), -exv.stride, exv.fmt);
                    else
                        mc_compose_px(it, 2, 0, it->h, surf_at(&exv, 0, 0), -exv.stride, 4);
                }
                for (r = 0; r < it->h; r++)
                    for (x = 0; x < it->w; x++) {
                        mc_u8 *g = surf_at(&rb, x, r);
                        long off = (long)(g - rb.bits);
                        int cov = mask ? mc_cov(mask, it->w, it->h, mbits, x, r) : 1;
                        int gr, gg, gb, er, eg, eb, d, dd;
                        if (exact && memcmp(g, exb + off, (size_t)rb.bypp))
                            exact_bad++;
                        if (cov == 0) {
                            if (memcmp(g, pre + off, (size_t)rb.bypp))
                                untouched++;
                            continue;
                        }
                        rb_rgb(&rb, rb.bits, x, r, &gr, &gg, &gb);
                        if (c->m == M_RGB) {
                            const mc_u8 *q = it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - 1 - r) + 2L * x;
                            unsigned w5 = (unsigned)q[0] | ((unsigned)q[1] << 8);
                            er = expand5((int)((w5 >> 10) & 31));
                            eg = expand5((int)((w5 >> 5) & 31));
                            eb = expand5((int)(w5 & 31));
                        } else {
                            /* exact 8-bit composition over the background as read before */
                            int a = mbits == 1 ? 256 : cov == 1 ? 85 : cov == 2 ? 171 : 256, na = 256 - a, pr, pg, pb;
                            rb_rgb(&rb, pre, x, r, &pr, &pg, &pb);
                            er = (pr * na + it->r * a) >> 8;
                            eg = (pg * na + it->g * a) >> 8;
                            eb = (pb * na + it->b * a) >> 8;
                        }
                        d = gr > er ? gr - er : er - gr;
                        dd = gg > eg ? gg - eg : eg - gg;
                        if (dd > d) d = dd;
                        dd = gb > eb ? gb - eb : eb - gb;
                        if (dd > d) d = dd;
                        if (d > largest)
                            largest = d;
                        if (d > tol)
                            over++;
                        sum += (u64)d;
                        npx++;
                        if (one) {
                            /* a 1-bpp draw gives every covered pixel of a cell one colour, unless dithered */
                            long packed = ((long)gr << 16) | ((long)gg << 8) | gb;
                            if (first < 0)
                                first = packed;
                            else if (packed != first)
                                uneven++;
                        }
                    }
                cells++;
            }
            pump();
        }
        surf_pal(&proxy, 0);
        window_pal(wdc, 0);
        if (sp == &own)
            surf_free(&own);
        say("%-16s %5ld ", nm, cells);
        if (exact)
            say("%8ld", exact_bad);
        else
            say("%8s", "-");
        say(" %9ld %7d %7lu %9ld %ld", untouched, largest, npx ? (unsigned long)(sum * 10 / (u64)npx) : 0UL, over,
            npx);
        if (c->m == M_M1 || c->m == M_M1N)
            say("  (covered pixels unlike the cell's first: %ld)", uneven);
        say("\n");
        fails += exact_bad + untouched;
    }
    say("validation memory: %lu bytes of readback copies, %lu of backgrounds; surfaces %dx%d\n",
        (unsigned long)(2 * pre_n), (unsigned long)bg_n, maxw, maxh);
done:
    surf_free(&proxy);
    surf_free(&rb);
    hfree(exb, pre_n);
    hfree(pre, pre_n);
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

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    HWND wnd;
    HDC sdc;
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
    say("MASKDEPTH 3.4a.4\nwindows %lu.%lu build %lu platform %lu; GdiFlush %s; physical memory %lu KB,"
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
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "MaskDepth";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(0, "MaskDepth", "Mask display depths (3.4a.4)", WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE,
                          20, 20, PAGE_W + 8, VIEW_H + 27, NULL, NULL, inst, NULL);
    if (!wnd) {
        say("error: no window\n");
        return finish(1);
    }
    ShowWindow(wnd, show);
    UpdateWindow(wnd);
    pump();

    sdc = GetDC(wnd);
    if (GetDeviceCaps(sdc, RASTERCAPS) & RC_PALETTE) {
        hpal = CreateHalftonePalette(sdc);
        if (hpal) {
            gdi_new();
            hpal_n = (int)GetPaletteEntries(hpal, 0, 256, hpe);
        }
    }
    ReleaseDC(wnd, sdc);
    detect(wnd);
    if (hpal)
        say("halftone palette: %d entries\n", hpal_n);
    if (bpp == 16) {
        cfgs = cfg16;
        ncfg = sizeof cfg16 / sizeof cfg16[0];
    } else if (bpp == 8) {
        cfgs = cfg8;
        ncfg = sizeof cfg8 / sizeof cfg8[0];
    } else if (bpp >= 24) {
        cfgs = cfg24;
        ncfg = sizeof cfg24 / sizeof cfg24[0];
    } else {
        say("error: a %d-bit display is not covered\n", bpp);
        DestroyWindow(wnd);
        return finish(1);
    }

    sdc = GetDC(wnd);
    for (k = 0; k < K_COUNT; k++) {
        int used = 0;
        for (i = 0; i < ncfg; i++)
            used |= cfgs[i].kind == k;
        if (used && surf_make(&band[k], k, PAGE_W, BAND_H, sdc) == 0)
            have_band[k] = 1;
        else if (used)
            surf_free(&band[k]);
    }
    if (nat_kind >= 0 && surf_make(&wk, nat_kind, maxw, BAND_H, sdc)) {
        surf_free(&wk);
        nat_kind = -1;
    }
    if (!have_band[K_DDB]) {
        ReleaseDC(wnd, sdc);
        say("error: band surfaces could not be created\n");
        return finish(1);
    }
    say("\n[memory] bands %dx%d, bytes:", PAGE_W, BAND_H);
    for (k = 1; k < K_COUNT; k++)
        if (have_band[k])
            say(" %s %lu", kname[k], (unsigned long)surf_bytes(&band[k]));
    if (wk.bits)
        say("; native work area %dx%d: %lu", maxw, BAND_H, (unsigned long)surf_bytes(&wk));
    say("\n");

    make_layout();
    test_scroll(wnd);
    bad = validate(sdc);
    ReleaseDC(wnd, sdc);

    say("\n[resources] heap: %lu bytes allocated in all, peak %lu; GDI objects created %ld, peak live %ld,"
        " live at the end of the tests %ld; available physical memory %lu KB at start, %lu KB now\n",
        heap_bytes, heap_peak, gdi_created, gdi_peak, gdi_live, avail0, avail_kb());
    for (k = 0; k < K_COUNT; k++)
        if (have_band[k])
            surf_free(&band[k]);
    if (wk.bits)
        surf_free(&wk);
    if (hpal) {
        DeleteObject(hpal);
        gdi_del();
    }
    say("GDI objects live after release: %ld; run time %lu ms\n", gdi_live, (unsigned long)(GetTickCount() - start));
    DestroyWindow(wnd);
    if (bad < 0)
        return finish(1);
    say("validation: %ld failures\n", bad);
    return finish(bad ? 2 : 0);
}
