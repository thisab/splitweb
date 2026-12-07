/* MASKB24.EXE: band formats for mask drawing (milestone 2 phase 3, study 3.4a.3).
 *
 * Experimental and isolated: not part of the client, no protocol involved. A follow-up
 * to MASKBENCH.EXE (3.4a, 3.4a.2) for machines whose display is not 32-bit: does 2-bpp
 * composition straight into a band in the display's own format (24-bit) avoid the cost
 * of the 32-bit band's conversion? Same MASKS.PAK, page layout and 16-row bands.
 *
 * Bands, each 640x16:
 *   ddb   compatible bitmap (the display's format), as the client paints;
 *   d32   32-bit DIB section (MASKBENCH's m2b band);
 *   d24   24-bit DIB section;
 *   m24   24-bit rows in plain memory, put on the window with SetDIBitsToDevice
 *         (no GDI object for the band).
 * Methods: rgb (RGB555, SetDIBitsToDevice), m1 (1-bpp, StretchDIBits ROP 0xE20746),
 * c32/c24 (2-bpp composed in a 32/24-bit DIB work area, copied to and from the band),
 * dir (2-bpp composed straight into the band's pixels).
 *
 * Per band, three phases are timed apart: fill (clear to white), content (the items
 * drawn or composed) and transfer (band to window), with GdiFlush before each
 * timestamp. Each configuration also runs once per pass without the phase timestamps
 * (total only). Output is validated in memory: every item over every background,
 * drawn in 16-row strips, transferred to a compatible bitmap and read back, against
 * the composition of maskcore.
 *
 * Storage: reads MASKS.PAK; writes only MASKB24.TXT (a few KB), once, at the end.
 * No stdio: results are kept in a memory buffer. Integer arithmetic only. Win32
 * functions of the original Windows 95; GdiFlush is looked up at run time. */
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

typedef unsigned __int64 u64;

/* ---------------------------------------------------------------- output, memory */

static char out[24576];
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
    HANDLE f = CreateFileA("MASKB24.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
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

/* microseconds of t ticks shared over n */
static unsigned long us(u64 t, long n)
{
    return (unsigned long)(t * 1000000 / ((u64)freq.QuadPart * (u64)n));
}

static void flush(void) { if (gdi_flush) gdi_flush(); }
static void gdi_new(void) { gdi_created++; if (++gdi_live > gdi_peak) gdi_peak = gdi_live; }
static void gdi_del(void) { gdi_live--; }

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

/* ---------------------------------------------------------------- surfaces */

enum { K_DDB, K_D32, K_D24, K_M24 };
static const char *const kname[] = {"ddb", "d32", "d24", "m24"};

typedef struct {
    int kind, w, h, px;
    long stride;
    HBITMAP bm, old;
    HDC dc;
    mc_u8 *bits;
} surf;

static int surf_make(surf *s, int kind, int w, int h, HDC ref)
{
    memset(s, 0, sizeof *s);
    s->kind = kind;
    s->w = w;
    s->h = h;
    s->px = kind == K_D32 ? 4 : 3;
    s->stride = (long)mc_stride(w, 8 * s->px);
    if (kind == K_M24) {
        s->bits = (mc_u8 *)halloc((mc_u32)s->stride * (mc_u32)h);
        return s->bits ? 0 : -1;
    }
    if (kind == K_DDB) {
        s->bm = CreateCompatibleBitmap(ref, w, h);
    } else {
        BITMAPINFOHEADER bh;
        bmi_init(&bh, w, h, 8 * s->px);
        s->bm = CreateDIBSection(ref, (BITMAPINFO *)&bh, DIB_RGB_COLORS, (void **)&s->bits, NULL, 0);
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

static void surf_free(surf *s)
{
    if (s->dc) {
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

static mc_u32 surf_bytes(const surf *s) { return (mc_u32)s->stride * (mc_u32)s->h; }

/* pixel (x, y) from the top of a bottom-up surface */
static mc_u8 *surf_at(surf *s, int x, int y) { return s->bits + s->stride * (long)(s->h - 1 - y) + (long)s->px * x; }

static void surf_white(surf *s)
{
    if (s->dc)
        PatBlt(s->dc, 0, 0, s->w, s->h, WHITENESS);
    else
        memset(s->bits, 0xFF, (size_t)surf_bytes(s));
}

/* copies rows [0, h) and columns [0, w) of s to (x, y) of dc */
static void surf_put(surf *s, HDC dc, int x, int y, int w, int h)
{
    if (s->dc) {
        BitBlt(dc, x, y, w, h, s->dc, 0, 0, SRCCOPY);
    } else {
        BITMAPINFOHEADER bh;
        bmi_init(&bh, s->w, s->h, 24);
        /* the source rectangle's origin is the bottom-left corner of the DIB */
        SetDIBitsToDevice(dc, x, y, (DWORD)w, (DWORD)h, 0, s->h - h, 0, (UINT)s->h, s->bits,
                          (BITMAPINFO *)&bh, DIB_RGB_COLORS);
    }
}

/* ---------------------------------------------------------------- drawing */

enum { M_NONE, M_RGB, M_M1, M_C32, M_C24, M_DIR };
static const char *const mname[] = {"empty", "rgb", "m1", "c32", "c24", "dir"};

static mc_pack pack;
static surf wk32, wk24;                 /* c32/c24 work areas, widest item x BAND_H */
static int maxw, maxh;

typedef struct { BITMAPINFOHEADER h; RGBQUAD pal[2]; } BMI1;

/* Draws rows [r0, r1) of it at (x, y) (its top-left corner) into s. */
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
    } else if (m == M_M1) {
        BMI1 b;
        HBRUSH br = CreateSolidBrush(RGB(it->r, it->g, it->b)), old;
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
    } else if (m == M_C32 || m == M_C24) {
        surf *wk = m == M_C32 ? &wk32 : &wk24;
        int r;
        for (r = r0; r < r1; r += BAND_H) {
            int k = r1 - r < BAND_H ? r1 - r : BAND_H;
            BitBlt(wk->dc, 0, 0, it->w, k, s->dc, x, y + r, SRCCOPY);
            flush();
            mc_compose_px(it, 2, r, r + k, surf_at(wk, 0, 0), -wk->stride, wk->px);
            BitBlt(s->dc, x, y + r, it->w, k, wk->dc, 0, 0, SRCCOPY);
        }
    } else if (m == M_DIR) {
        if (x < 0 || x + it->w > s->w || y + r0 < 0 || y + r1 > s->h)
            return;
        mc_compose_px(it, 2, r0, r1, surf_at(s, x, y + r0), -s->stride, s->px);
    }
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

typedef struct { int kind, m; } cfg;
static const cfg cfgs[] = {
    {K_DDB, M_NONE}, {K_DDB, M_RGB}, {K_DDB, M_M1}, {K_DDB, M_C32}, {K_DDB, M_C24},
    {K_D32, M_NONE}, {K_D32, M_DIR},
    {K_D24, M_NONE}, {K_D24, M_RGB}, {K_D24, M_M1}, {K_D24, M_DIR},
    {K_M24, M_NONE}, {K_M24, M_DIR},
};
#define NCFG (sizeof cfgs / sizeof cfgs[0])

static surf band[4];

/* One pass over the page. t[0..2]: fill, content, transfer ticks (phased only);
 * t[3]: the whole page. */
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

static unsigned long med3(unsigned long a, unsigned long b, unsigned long c)
{
    if (a > b) { unsigned long t = a; a = b; b = t; }
    if (b > c) b = c;
    return a > b ? a : b;
}

static void test_scroll(HWND wnd)
{
    static unsigned long r[NCFG][PASSES][5];
    HDC wdc = GetDC(wnd);
    unsigned i;
    int pass, j;
    say("\n[scroll] page %dx%d px, %d placed items, %d bands of %d rows; microseconds per band\n",
        PAGE_W, page_h, nplace, nbands, BAND_H);
    say("phased run: fill / content / transfer (sum); untimed run: total only\n");
    for (pass = 0; pass < PASSES; pass++)
        for (i = 0; i < NCFG; i++) {
            u64 t[4];
            scroll(&cfgs[i], wdc, 1, t);
            for (j = 0; j < 4; j++)
                r[i][pass][j] = us(t[j], nbands);
            scroll(&cfgs[i], wdc, 0, t);
            r[i][pass][4] = us(t[3], nbands);
            pump();
        }
    ReleaseDC(wnd, wdc);
    for (i = 0; i < NCFG; i++) {
        say("%s %-5s", kname[cfgs[i].kind], mname[cfgs[i].m]);
        for (pass = 0; pass < PASSES; pass++)
            say("  | %lu %lu %lu (%lu) %lu", r[i][pass][0], r[i][pass][1], r[i][pass][2], r[i][pass][3],
                r[i][pass][4]);
        say("\n");
    }
    say("\nmedian of %d passes:\n%-10s %8s %8s %8s %8s %8s\n", PASSES, "band", "fill", "content", "transfer",
        "sum", "total");
    for (i = 0; i < NCFG; i++) {
        say("%s %-5s ", kname[cfgs[i].kind], mname[cfgs[i].m]);
        for (j = 0; j < 5; j++)
            say(" %8lu", med3(r[i][0][j], r[i][1][j], r[i][2][j]));
        say("\n");
    }
}

/* ---------------------------------------------------------------- validation */

typedef struct { int kind, m, bits; } vcase;
static const vcase vcases[] = {
    {K_DDB, M_RGB, 0}, {K_DDB, M_M1, 1}, {K_DDB, M_C32, 2}, {K_DDB, M_C24, 2},
    {K_D32, M_DIR, 2}, {K_D24, M_RGB, 0}, {K_D24, M_M1, 1}, {K_D24, M_DIR, 2}, {K_M24, M_DIR, 2},
};
#define NVC (sizeof vcases / sizeof vcases[0])

static int expand5(int v) { return (v << 3) | (v >> 2); }

/* Returns the number of cells with a pixel off by more than tol. */
static long validate(HDC wdc, int tol)
{
    surf vs[4], proxy, rb;
    mc_u8 *bg24, *exp;
    mc_u32 bg_n = mc_stride(maxw, 24) * (mc_u32)maxh, exp_n = 4UL * (mc_u32)maxw * (mc_u32)maxh;
    long bad_cells = 0;
    unsigned v;
    int k, i;
    say("\n[validation] every item over every background, drawn in %d-row strips, transferred to a"
        " compatible bitmap and read back (32-bit DIB section); tolerance %d per channel\n", BAND_H, tol);
    say("%-10s %6s %10s %8s  %s\n", "band", "cells", "bad pixels", "largest", "notes");
    memset(vs, 0, sizeof vs);
    memset(&proxy, 0, sizeof proxy);
    memset(&rb, 0, sizeof rb);
    bg24 = (mc_u8 *)halloc(bg_n);
    exp = (mc_u8 *)halloc(exp_n);
    for (k = 0; k < 4; k++)
        if (surf_make(&vs[k], k, maxw, maxh, wdc))
            goto fail;
    if (!bg24 || !exp || surf_make(&proxy, K_DDB, maxw, maxh, wdc) || surf_make(&rb, K_D32, maxw, maxh, wdc))
        goto fail;
    for (v = 0; v < NVC; v++) {
        const vcase *c = &vcases[v];
        surf *s = &vs[c->kind];
        long cells = 0, badpx = 0, rep_eq = 0, shift_eq = 0, rgb_px = 0;
        int largest = 0;
        for (i = 0; i < pack.count; i++) {
            mc_item *it = &pack.item[i];
            mc_u32 bs = mc_stride(it->w, 24);
            int bgk;
            for (bgk = 0; bgk < MC_BG_COUNT; bgk++) {
                int r, x, cell_bad = 0;
                BITMAPINFOHEADER bh;
                /* background: 24-bit bottom-up rows; expected: 32-bit top-down */
                for (r = 0; r < it->h; r++)
                    for (x = 0; x < it->w; x++) {
                        mc_u8 *p = bg24 + bs * (mc_u32)(it->h - 1 - r) + 3L * x, *e = exp + 4L * ((long)r * it->w + x);
                        mc_bg_pixel(bgk, x, r, it->w, &p[2], &p[1], &p[0]);
                        e[0] = p[0]; e[1] = p[1]; e[2] = p[2]; e[3] = 0;
                    }
                if (s->dc) {
                    bmi_init(&bh, it->w, it->h, 24);
                    SetDIBitsToDevice(s->dc, 0, 0, (DWORD)it->w, (DWORD)it->h, 0, 0, 0, (UINT)it->h, bg24,
                                      (BITMAPINFO *)&bh, DIB_RGB_COLORS);
                    flush();
                } else {
                    for (r = 0; r < it->h; r++)
                        memcpy(surf_at(s, 0, r), bg24 + bs * (mc_u32)(it->h - 1 - r), 3 * (size_t)it->w);
                }
                for (r = 0; r < it->h; r += BAND_H)
                    draw(c->m, s, it, 0, 0, r, r + BAND_H < it->h ? r + BAND_H : it->h);
                flush();
                if (c->kind != K_DDB) {
                    if (c->kind == K_M24)
                        /* the whole surface goes; only the item's corner is read */
                        surf_put(s, proxy.dc, 0, 0, maxw, maxh);
                    else
                        surf_put(s, proxy.dc, 0, 0, it->w, it->h);
                }
                BitBlt(rb.dc, 0, 0, it->w, it->h, c->kind == K_DDB ? s->dc : proxy.dc, 0, 0, SRCCOPY);
                flush();
                if (c->bits)
                    mc_compose(it, c->bits, 0, it->h, exp, 4L * it->w);
                for (r = 0; r < it->h; r++)
                    for (x = 0; x < it->w; x++) {
                        mc_u8 *g = surf_at(&rb, x, r), *e = exp + 4L * ((long)r * it->w + x);
                        int ch, d = 0;
                        if (c->m == M_RGB) {
                            const mc_u8 *q = it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - 1 - r) + 2L * x;
                            unsigned w5 = (unsigned)q[0] | ((unsigned)q[1] << 8);
                            int cb = (int)(w5 & 31), cg = (int)((w5 >> 5) & 31), cr = (int)((w5 >> 10) & 31);
                            rgb_px++;
                            if (g[0] == expand5(cb) && g[1] == expand5(cg) && g[2] == expand5(cr))
                                rep_eq++;
                            if (g[0] == cb << 3 && g[1] == cg << 3 && g[2] == cr << 3)
                                shift_eq++;
                            e[0] = (mc_u8)expand5(cb);
                            e[1] = (mc_u8)expand5(cg);
                            e[2] = (mc_u8)expand5(cr);
                        }
                        for (ch = 0; ch < 3; ch++) {
                            int dd = g[ch] > e[ch] ? g[ch] - e[ch] : e[ch] - g[ch];
                            if (dd > d)
                                d = dd;
                        }
                        if (c->m == M_RGB && d <= 7)
                            d = 0;      /* either expansion of 5 bits is correct */
                        if (d > largest)
                            largest = d;
                        if (d > tol) {
                            badpx++;
                            cell_bad = 1;
                        }
                    }
                cells++;
                bad_cells += cell_bad;
            }
            pump();
        }
        say("%s %-5s %6ld %10ld %8d", kname[c->kind], mname[c->m], cells, badpx, largest);
        if (c->m == M_RGB)
            say("  RGB555 pixels %ld: %ld equal to v<<3|v>>2, %ld equal to v<<3", rgb_px, rep_eq, shift_eq);
        say("\n");
    }
    say("validation surfaces: %d x %d; %lu bytes of DIB sections and plain memory\n", maxw, maxh,
        (unsigned long)(surf_bytes(&vs[K_D32]) + surf_bytes(&vs[K_D24]) + surf_bytes(&vs[K_M24]) + surf_bytes(&rb)
                        + bg_n + exp_n));
    goto done;
fail:
    say("error: validation surfaces could not be created\n");
    bad_cells = -1;
done:
    for (k = 0; k < 4; k++)
        surf_free(&vs[k]);
    surf_free(&proxy);
    surf_free(&rb);
    hfree(exp, exp_n);
    hfree(bg24, bg_n);
    return bad_cells;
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
    int i, k, bpp, tol;
    long bad;
    u64 a, b = 0;
    (void)prev; (void)cmd;

    gdi_flush = (BOOL (WINAPI *)(void))GetProcAddress(GetModuleHandleA("GDI32.DLL"), "GdiFlush");
    memset(&ov, 0, sizeof ov);
    ov.dwOSVersionInfoSize = sizeof ov;
    GetVersionExA(&ov);
    sdc = GetDC(NULL);
    bpp = GetDeviceCaps(sdc, BITSPIXEL) * GetDeviceCaps(sdc, PLANES);
    ReleaseDC(NULL, sdc);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    avail0 = (unsigned long)(ms.dwAvailPhys / 1024);
    say("MASKB24 3.4a.3\nwindows %lu.%lu build %lu platform %lu; display %d bits per pixel; GdiFlush %s;"
        " physical memory %lu KB, available %lu KB\n", ov.dwMajorVersion, ov.dwMinorVersion,
        ov.dwBuildNumber & 0xFFFF, ov.dwPlatformId, bpp, gdi_flush ? "present" : "absent",
        (unsigned long)(ms.dwTotalPhys / 1024), avail0);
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
    wc.lpszClassName = "MaskB24";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(0, "MaskB24", "Mask band formats (3.4a.3)", WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE,
                          20, 20, PAGE_W + 8, VIEW_H + 27, NULL, NULL, inst, NULL);
    if (!wnd) {
        say("error: no window\n");
        return finish(1);
    }
    ShowWindow(wnd, show);
    UpdateWindow(wnd);
    pump();

    sdc = GetDC(wnd);
    for (k = 0; k < 4; k++)
        if (surf_make(&band[k], k, PAGE_W, BAND_H, sdc))
            break;
    if (k < 4 || surf_make(&wk32, K_D32, maxw, BAND_H, sdc) || surf_make(&wk24, K_D24, maxw, BAND_H, sdc)) {
        ReleaseDC(wnd, sdc);
        say("error: band surfaces could not be created\n");
        return finish(1);
    }
    say("\n[memory] bands %dx%d: ddb (display format), d32 %lu bytes, d24 %lu bytes, m24 %lu bytes (plain memory);"
        " work areas %dx%d: c32 %lu bytes, c24 %lu bytes\n", PAGE_W, BAND_H, (unsigned long)surf_bytes(&band[K_D32]),
        (unsigned long)surf_bytes(&band[K_D24]), (unsigned long)surf_bytes(&band[K_M24]), maxw, BAND_H,
        (unsigned long)surf_bytes(&wk32), (unsigned long)surf_bytes(&wk24));

    make_layout();
    test_scroll(wnd);
    tol = bpp >= 24 ? 0 : 8;
    if (bpp < 15) {
        say("\n[validation] skipped: a %d-bit display cannot hold the compositions\n", bpp);
        bad = 0;
    } else {
        bad = validate(sdc, tol);
    }
    ReleaseDC(wnd, sdc);

    say("\n[resources] heap: %lu bytes allocated in all, peak %lu; GDI objects created %ld, peak live %ld,"
        " live at the end of the tests %ld (bands and work areas); available physical memory %lu KB at start,"
        " %lu KB now\n", heap_bytes, heap_peak, gdi_created, gdi_peak, gdi_live, avail0, avail_kb());
    for (k = 0; k < 4; k++)
        surf_free(&band[k]);
    surf_free(&wk32);
    surf_free(&wk24);
    say("GDI objects live after release: %ld; run time %lu ms\n", gdi_live, (unsigned long)(GetTickCount() - start));
    DestroyWindow(wnd);
    if (bad < 0)
        return finish(1);
    say("validation: %ld cells off\n", bad);
    return finish(bad ? 2 : 0);
}
