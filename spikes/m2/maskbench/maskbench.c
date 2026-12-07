/* MASKBENCH.EXE: Win32 mask rendering benchmark (milestone 2 phase 3, study 3.4a).
 *
 * Experimental and isolated: not part of the client, no protocol involved. Reads
 * MASKS.PAK (extract.py) and measures, for each way of drawing an item:
 *   rgb    RGB555 opaque bitmap, SetDIBitsToDevice (the client's way, D-096);
 *   m1     1-bpp mask, StretchDIBits of a 1-bpp DIB with ROP 0xE20746 (DSPDxax:
 *          the brush where the mask is set, the destination elsewhere): no GDI
 *          object per mask;
 *   m1c    1-bpp mask held as a monochrome bitmap (CreateBitmap), BitBlt with the same
 *          ROP: one GDI object per mask;
 *   m2d    2-bpp mask dithered (2x2 ordered) to 1 bit at load, drawn as m1;
 *   m2     2-bpp coverage, software composition: the destination rows are copied
 *          into a bounded 32-bit DIB section (BitBlt), composed, copied back;
 *   m2b    2-bpp coverage composed directly into a band that is itself a 32-bit DIB
 *          section (no copies; the band's final blit converts to the screen format);
 *   m4     4-bpp coverage, as m2.
 * Tests:
 *   1. isolated draws of every item over white, repeated (time per draw);
 *   2. a scroll through a page of the items in 16-row bands, as the client paints
 *      after scrolling (band filled, items drawn clipped to it, band blitted to the
 *      window): time per band;
 *   3. fidelity sheets: every item over the five backgrounds, read back as 24-bit
 *      BMP files (SH_<method>.BMP) for analyze.py.
 * Log: MASKB.LOG. Win32 functions used are those of the original Windows 95;
 * GdiFlush is looked up at run time and skipped if absent. Integer arithmetic only.
 */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "maskcore.h"

#define ROP_DSPDXAX 0x00E20746L
#define BAND_H 16
#define PAGE_W 640
#define VIEW_H 400
#define GAP 8

enum { M_RGB, M_M1, M_M1C, M_M2D, M_M2, M_M2B, M_M4, M_COUNT };
static const char *const mname[M_COUNT] = {"rgb", "m1", "m1c", "m2d", "m2", "m2b", "m4"};

static FILE *logf;
static mc_pack pack;
static HBITMAP mono[MC_MAX_ITEMS];      /* m1c: one monochrome bitmap per item */
static HDC monodc;
static HBITMAP tmp_bm;                  /* m2/m4: bounded 32-bit work area */
static HDC tmp_dc;
static mc_u8 *tmp_bits;
static int tmp_w, tmp_h;
static long gdi_created, gdi_live, gdi_peak;
static BOOL (WINAPI *gdi_flush)(void);
static LARGE_INTEGER freq;
static int have_qpc;

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(logf, fmt, ap);
    va_end(ap);
    fflush(logf);
}

static void gdi_new(void) { gdi_created++; if (++gdi_live > gdi_peak) gdi_peak = gdi_live; }
static void gdi_del(void) { gdi_live--; }

static void flush(void) { if (gdi_flush) gdi_flush(); }

/* microseconds, from QueryPerformanceCounter or GetTickCount */
static double now_us(void)
{
    LARGE_INTEGER c;
    if (have_qpc && QueryPerformanceCounter(&c))
        return (double)c.QuadPart * 1000000.0 / (double)freq.QuadPart;
    return (double)GetTickCount() * 1000.0;
}

static void *alloc(mc_u32 n) { return malloc((size_t)n); }

/* ---------------------------------------------------------------- bitmap infos */

typedef struct { BITMAPINFOHEADER h; RGBQUAD pal[2]; } BMI1;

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

/* ---------------------------------------------------------------- drawing */

/* Draws rows [r0, r1) of item it at (x, y) (its top-left corner) into dc. */
static void draw(int m, HDC dc, mc_item *it, int idx, int x, int y, int r0, int r1)
{
    int n = r1 - r0;
    if (n <= 0)
        return;
    if (m == M_RGB) {
        BITMAPINFOHEADER h;
        bmi_init(&h, it->w, n, 16);
        SetDIBitsToDevice(dc, x, y + r0, (DWORD)it->w, (DWORD)n, 0, 0, 0, (UINT)n,
                          it->rgb555 + mc_stride(it->w, 16) * (mc_u32)(it->h - r1),
                          (BITMAPINFO *)&h, DIB_RGB_COLORS);
    } else if (m == M_M1 || m == M_M2D) {
        BMI1 b;
        HBRUSH br = CreateSolidBrush(RGB(it->r, it->g, it->b)), old;
        const mc_u8 *bits = m == M_M1 ? it->m1 : it->m2d;
        gdi_new();
        bmi_init(&b.h, it->w, n, 1);
        b.pal[0].rgbRed = b.pal[0].rgbGreen = b.pal[0].rgbBlue = 0;
        b.pal[1].rgbRed = b.pal[1].rgbGreen = b.pal[1].rgbBlue = 255;
        b.pal[0].rgbReserved = b.pal[1].rgbReserved = 0;
        old = (HBRUSH)SelectObject(dc, br);
        StretchDIBits(dc, x, y + r0, it->w, n, 0, 0, it->w, n,
                      bits + mc_stride(it->w, 1) * (mc_u32)(it->h - r1),
                      (BITMAPINFO *)&b, DIB_RGB_COLORS, ROP_DSPDXAX);
        SelectObject(dc, old);
        DeleteObject(br);
        gdi_del();
    } else if (m == M_M1C) {
        HBRUSH br = CreateSolidBrush(RGB(it->r, it->g, it->b)), old;
        HBITMAP ob;
        gdi_new();
        old = (HBRUSH)SelectObject(dc, br);
        ob = (HBITMAP)SelectObject(monodc, mono[idx]);
        SetTextColor(dc, RGB(0, 0, 0));         /* mono 0 -> black, 1 -> white */
        SetBkColor(dc, RGB(255, 255, 255));
        BitBlt(dc, x, y + r0, it->w, n, monodc, 0, r0, ROP_DSPDXAX);
        SelectObject(monodc, ob);
        SelectObject(dc, old);
        DeleteObject(br);
        gdi_del();
    } else if (m == M_M2 || m == M_M4) {
        int r;
        for (r = r0; r < r1; r += tmp_h) {
            int k = r1 - r < tmp_h ? r1 - r : tmp_h;
            BitBlt(tmp_dc, 0, 0, it->w, k, dc, x, y + r, SRCCOPY);
            flush();
            /* bottom-up DIB section: row 0 of the work area is its last row */
            mc_compose(it, m == M_M2 ? 2 : 4, r, r + k,
                       tmp_bits + mc_stride(tmp_w, 32) * (mc_u32)(tmp_h - 1), -(long)mc_stride(tmp_w, 32));
            BitBlt(dc, x, y + r, it->w, k, tmp_dc, 0, 0, SRCCOPY);
        }
    }
}

/* m2b: compose into a 32-bit bottom-up DIB section (bits, w x h) at (x, y). */
static void draw_dib(mc_item *it, mc_u8 *bits, int bw, int bh, int x, int y, int r0, int r1)
{
    long step = -(long)mc_stride(bw, 32);
    int yy = y + r0;
    flush();
    if (x < 0 || x + it->w > bw || yy < 0 || y + r1 > bh || r1 <= r0)
        return;
    mc_compose(it, 2, r0, r1, bits + mc_stride(bw, 32) * (mc_u32)(bh - 1 - yy) + 4L * x, step);
}

/* Fills (x, y, w, h) of dc with a background kind, as a 24-bit DIB row by row. */
static void fill_bg(HDC dc, int kind, int x, int y, int w, int h)
{
    static mc_u8 row[3 * 1024 + 4];
    BITMAPINFOHEADER bh;
    int r, c;
    if (w > 1024)
        return;
    bmi_init(&bh, w, 1, 24);
    for (r = 0; r < h; r++) {
        for (c = 0; c < w; c++)
            mc_bg_pixel(kind, c, r, w, &row[3 * c + 2], &row[3 * c + 1], &row[3 * c]);
        SetDIBitsToDevice(dc, x, y + r, (DWORD)w, 1, 0, 0, 0, 1, row, (BITMAPINFO *)&bh, DIB_RGB_COLORS);
    }
}

static HBITMAP dib32(int w, int h, mc_u8 **bits)
{
    BITMAPINFOHEADER bh;
    HDC sdc = GetDC(NULL);
    HBITMAP b;
    bmi_init(&bh, w, h, 32);
    b = CreateDIBSection(sdc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, (void **)bits, NULL, 0);
    ReleaseDC(NULL, sdc);
    if (b)
        gdi_new();
    return b;
}

/* ---------------------------------------------------------------- tests */

static void test_isolated(HDC memdc)
{
    int m, i, k, reps = 20;
    say("\n[isolated] %d draws of each item over white, microseconds per draw\n", reps);
    say("%-12s %5s %5s", "item", "w", "h");
    for (m = 0; m < M_COUNT; m++)
        if (m != M_M2B)
            say(" %8s", mname[m]);
    say("\n");
    for (i = 0; i < pack.count; i++) {
        mc_item *it = &pack.item[i];
        say("%-12s %5d %5d", it->name, it->w, it->h);
        for (m = 0; m < M_COUNT; m++) {
            double t0, t1;
            if (m == M_M2B)
                continue;
            PatBlt(memdc, 0, 0, PAGE_W, VIEW_H, WHITENESS);
            flush();
            t0 = now_us();
            for (k = 0; k < reps; k++)
                draw(m, memdc, it, i, 4, 4, 0, it->h);
            flush();
            t1 = now_us();
            say(" %8.1f", (t1 - t0) / reps);
        }
        say("\n");
    }
}

typedef struct { int idx, x, y; } place;
static place layout[512];
static int nplace, page_h;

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
}

/* Scrolls the whole page once, band by band: per band, the band is cleared, the
 * placed items that reach it are drawn clipped to its rows, and the band is copied to
 * the window. Returns microseconds per band. */
static double scroll(int m, HDC wdc, HDC bdc, mc_u8 *bbits, int with_items)
{
    int top, p;
    double t0 = now_us();
    for (top = 0; top < page_h; top += BAND_H) {
        PatBlt(bdc, 0, 0, PAGE_W, BAND_H, WHITENESS);
        if (with_items)
            for (p = 0; p < nplace; p++) {
                place *q = &layout[p];
                mc_item *it = &pack.item[q->idx];
                int r0 = top - q->y, r1 = top + BAND_H - q->y;
                if (r1 <= 0 || r0 >= it->h)
                    continue;
                if (r0 < 0) r0 = 0;
                if (r1 > it->h) r1 = it->h;
                if (m == M_M2B)
                    draw_dib(it, bbits, PAGE_W, BAND_H, q->x, q->y - top, r0, r1);
                else
                    draw(m, bdc, it, q->idx, q->x, q->y - top, r0, r1);
            }
        flush();
        BitBlt(wdc, 0, VIEW_H - BAND_H, PAGE_W, BAND_H, bdc, 0, 0, SRCCOPY);
    }
    flush();
    return (now_us() - t0) / ((page_h + BAND_H - 1) / BAND_H);
}

static void test_scroll(HWND wnd, HDC memdc)
{
    HDC wdc = GetDC(wnd);
    HDC ddc = CreateCompatibleDC(wdc);
    mc_u8 *bbits = NULL;
    HBITMAP band = dib32(PAGE_W, BAND_H, &bbits), old;
    int m, rep;
    gdi_new();
    say("\n[scroll] page %dx%d px, %d placed items, %d-row bands; microseconds per band\n",
        PAGE_W, page_h, nplace, BAND_H);
    say("band: compatible bitmap (all but m2b) or 32-bit DIB section (m2b, and 'dib' rows)\n");
    for (rep = 0; rep < 3; rep++) {
        say("pass %d: empty %.0f", rep, scroll(M_RGB, wdc, memdc, NULL, 0));
        for (m = 0; m < M_COUNT; m++)
            if (m != M_M2B)
                say("  %s %.0f", mname[m], scroll(m, wdc, memdc, NULL, 1));
        old = (HBITMAP)SelectObject(ddc, band);
        say("  dib-empty %.0f  dib-rgb %.0f  m2b %.0f\n", scroll(M_RGB, wdc, ddc, bbits, 0),
            scroll(M_RGB, wdc, ddc, bbits, 1), scroll(M_M2B, wdc, ddc, bbits, 1));
        SelectObject(ddc, old);
    }
    DeleteObject(band);
    gdi_del();
    DeleteDC(ddc);
    gdi_del();
    ReleaseDC(wnd, wdc);
}

/* ---------------------------------------------------------------- sheets */

static int cell_w, sheet_w, sheet_h;

static int write_bmp(const char *name, const mc_u8 *bits, int w, int h)
{
    /* bits: bottom-up 32-bit rows; written as 24-bit */
    FILE *f = fopen(name, "wb");
    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    mc_u32 s24 = mc_stride(w, 24), s32 = mc_stride(w, 32);
    mc_u8 *row = (mc_u8 *)malloc(s24);
    int r, c;
    if (!f || !row) {
        if (f) fclose(f);
        free(row);
        return -1;
    }
    memset(&fh, 0, sizeof fh);
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof ih;
    fh.bfSize = fh.bfOffBits + s24 * (mc_u32)h;
    bmi_init(&ih, w, h, 24);
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&ih, sizeof ih, 1, f);
    memset(row, 0, s24);
    for (r = 0; r < h; r++) {
        const mc_u8 *p = bits + s32 * (mc_u32)r;
        for (c = 0; c < w; c++) {
            row[3 * c] = p[4 * c];
            row[3 * c + 1] = p[4 * c + 1];
            row[3 * c + 2] = p[4 * c + 2];
        }
        fwrite(row, s24, 1, f);
    }
    free(row);
    fclose(f);
    return 0;
}

/* Every item over every background: item i in the row below item i-1 (4 px apart),
 * background k in column k (cell_w apart). */
static void sheets(void)
{
    HDC sdc = GetDC(NULL);
    HDC dc = CreateCompatibleDC(sdc);
    HDC ddc = CreateCompatibleDC(sdc);
    mc_u8 *dbits = NULL, *out = NULL;
    HBITMAP dib = dib32(sheet_w, sheet_h, &dbits);
    HBITMAP outb = dib32(sheet_w, sheet_h, &out);
    HBITMAP ddb = CreateCompatibleBitmap(sdc, sheet_w, sheet_h), o1, o2;
    int m, i, k, y;
    char name[16];
    gdi_new();
    gdi_new();
    gdi_new();
    ReleaseDC(NULL, sdc);
    if (!dib || !outb || !ddb) {
        say("sheets: bitmaps could not be created\n");
        return;
    }
    for (m = 0; m < M_COUNT; m++) {
        HDC target = m == M_M2B ? ddc : dc;
        o1 = (HBITMAP)SelectObject(dc, ddb);
        o2 = (HBITMAP)SelectObject(ddc, dib);
        PatBlt(target, 0, 0, sheet_w, sheet_h, WHITENESS);
        for (i = 0, y = 0; i < pack.count; i++) {
            mc_item *it = &pack.item[i];
            for (k = 0; k < MC_BG_COUNT; k++) {
                fill_bg(target, k, k * cell_w, y, it->w, it->h);
                if (m == M_M2B)
                    draw_dib(it, dbits, sheet_w, sheet_h, k * cell_w, y, 0, it->h);
                else
                    draw(m, dc, it, i, k * cell_w, y, 0, it->h);
            }
            y += it->h + 4;
        }
        flush();
        /* read back through a DIB section: what the device-format bitmap holds */
        SelectObject(ddc, outb);
        BitBlt(ddc, 0, 0, sheet_w, sheet_h, target == dc ? dc : ddc, 0, 0, SRCCOPY);
        if (m == M_M2B) {
            SelectObject(dc, ddb);
            SelectObject(ddc, dib);
            BitBlt(dc, 0, 0, sheet_w, sheet_h, ddc, 0, 0, SRCCOPY);   /* through the screen format */
            SelectObject(ddc, outb);
            BitBlt(ddc, 0, 0, sheet_w, sheet_h, dc, 0, 0, SRCCOPY);
        }
        flush();
        SelectObject(dc, o1);
        SelectObject(ddc, o2);
        sprintf(name, "SH_%s.BMP", mname[m]);
        if (write_bmp(name, out, sheet_w, sheet_h))
            say("sheet %s: not written\n", name);
    }
    DeleteObject(ddb);
    DeleteObject(dib);
    DeleteObject(outb);
    gdi_del();
    gdi_del();
    gdi_del();
    DeleteDC(dc);
    DeleteDC(ddc);
}

/* ---------------------------------------------------------------- setup */

static int make_mono(void)
{
    int i, r, c;
    for (i = 0; i < pack.count; i++) {
        mc_item *it = &pack.item[i];
        /* CreateBitmap rows: top-down, 16-bit aligned */
        int s16 = (it->w + 15) / 16 * 2;
        mc_u32 s32 = mc_stride(it->w, 1);
        mc_u8 *buf = (mc_u8 *)malloc((size_t)s16 * (size_t)it->h);
        if (!buf)
            return -1;
        for (r = 0; r < it->h; r++)
            for (c = 0; c < s16; c++)
                buf[r * s16 + c] = it->m1[s32 * (mc_u32)(it->h - 1 - r) + c];
        mono[i] = CreateBitmap(it->w, it->h, 1, 1, buf);
        free(buf);
        if (!mono[i])
            return -1;
        gdi_new();
    }
    return 0;
}

static void memory_report(void)
{
    mc_u32 b[M_COUNT];
    int i, m;
    memset(b, 0, sizeof b);
    for (i = 0; i < pack.count; i++) {
        mc_item *it = &pack.item[i];
        mc_u32 h = (mc_u32)it->h;
        b[M_RGB] += mc_stride(it->w, 16) * h;
        b[M_M1] += mc_stride(it->w, 1) * h;
        b[M_M1C] += (mc_u32)((it->w + 15) / 16 * 2) * h;
        b[M_M2D] += mc_stride(it->w, 1) * h;
        b[M_M2] += mc_stride(it->w, 2) * h;
        b[M_M2B] += mc_stride(it->w, 2) * h;
        b[M_M4] += mc_stride(it->w, 4) * h;
    }
    say("\n[memory] pixel storage of the %d items, bytes:", pack.count);
    for (m = 0; m < M_COUNT; m++)
        say(" %s %lu", mname[m], (unsigned long)b[m]);
    say("\ntemporary: m2/m4 work area %dx%d x 32 bit = %lu bytes; m2b band %dx%d x 32 bit = %lu bytes\n",
        tmp_w, tmp_h, (unsigned long)(mc_stride(tmp_w, 32) * (mc_u32)tmp_h), PAGE_W, BAND_H,
        (unsigned long)(mc_stride(PAGE_W, 32) * BAND_H));
    say("GDI objects: m1c holds %d monochrome bitmaps; m1/m1c/m2d create and delete one brush per draw;"
        " m2/m4 hold one DIB section + DC; created %ld, peak live %ld, live now %ld\n",
        pack.count, gdi_created, gdi_peak, gdi_live);
}

static LRESULT CALLBACK wndproc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc;
    HWND wnd;
    HDC sdc, memdc;
    HBITMAP membm, old;
    FILE *f;
    mc_u8 *data;
    long n;
    int i, maxw = 0, bpp;
    MEMORYSTATUS ms;
    OSVERSIONINFOA ov;
    (void)prev; (void)cmd;
    logf = fopen("MASKB.LOG", "w");
    if (!logf)
        return 1;
    gdi_flush = (BOOL (WINAPI *)(void))GetProcAddress(GetModuleHandleA("GDI32.DLL"), "GdiFlush");
    have_qpc = QueryPerformanceFrequency(&freq) && freq.QuadPart > 0;
    memset(&ov, 0, sizeof ov);
    ov.dwOSVersionInfoSize = sizeof ov;
    GetVersionExA(&ov);
    sdc = GetDC(NULL);
    bpp = GetDeviceCaps(sdc, BITSPIXEL) * GetDeviceCaps(sdc, PLANES);
    ReleaseDC(NULL, sdc);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    say("MASKBENCH 3.4a\nwindows %lu.%lu build %lu platform %lu; display %d bits per pixel;"
        " timer %s; GdiFlush %s; physical memory %lu KB\n",
        ov.dwMajorVersion, ov.dwMinorVersion, ov.dwBuildNumber & 0xFFFF, ov.dwPlatformId, bpp,
        have_qpc ? "QueryPerformanceCounter" : "GetTickCount", gdi_flush ? "present" : "absent",
        (unsigned long)(ms.dwTotalPhys / 1024));
    f = fopen("MASKS.PAK", "rb");
    if (!f) {
        say("error: MASKS.PAK not found\n");
        return 1;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (mc_u8 *)malloc((size_t)n);
    if (!data || fread(data, 1, (size_t)n, f) != (size_t)n || mc_parse(&pack, data, (mc_u32)n, alloc)) {
        say("error: MASKS.PAK unreadable or malformed\n");
        return 1;
    }
    fclose(f);
    for (i = 0; i < pack.count; i++)
        if (pack.item[i].w > maxw)
            maxw = pack.item[i].w;
    say("%d items\n", pack.count);
    cell_w = maxw + 4;
    sheet_w = cell_w * MC_BG_COUNT;
    for (i = 0, sheet_h = 0; i < pack.count; i++)
        sheet_h += pack.item[i].h + 4;

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = "MaskBench";
    RegisterClassA(&wc);
    wnd = CreateWindowExA(0, "MaskBench", "Mask benchmark (3.4a)", WS_OVERLAPPED | WS_CAPTION | WS_VISIBLE,
                          20, 20, PAGE_W + 8, VIEW_H + 27, NULL, NULL, inst, NULL);
    ShowWindow(wnd, show);
    UpdateWindow(wnd);

    sdc = GetDC(wnd);
    memdc = CreateCompatibleDC(sdc);
    membm = CreateCompatibleBitmap(sdc, PAGE_W, VIEW_H);
    ReleaseDC(wnd, sdc);
    gdi_new();
    gdi_new();
    tmp_dc = CreateCompatibleDC(NULL);
    tmp_w = maxw;
    tmp_h = BAND_H;
    tmp_bm = dib32(tmp_w, tmp_h, &tmp_bits);
    monodc = CreateCompatibleDC(NULL);
    if (!memdc || !membm || !tmp_dc || !tmp_bm || !monodc || make_mono()) {
        say("error: GDI resources could not be created\n");
        return 1;
    }
    gdi_new();
    gdi_new();
    SelectObject(tmp_dc, tmp_bm);
    old = (HBITMAP)SelectObject(memdc, membm);
    make_layout();
    test_isolated(memdc);
    test_scroll(wnd, memdc);
    SelectObject(memdc, old);
    sheets();
    memory_report();
    for (i = 0; i < pack.count; i++) {
        DeleteObject(mono[i]);
        gdi_del();
    }
    DeleteObject(membm);
    DeleteDC(memdc);
    DeleteDC(tmp_dc);
    DeleteObject(tmp_bm);
    DeleteDC(monodc);
    say("done\n");
    fclose(logf);
    DestroyWindow(wnd);
    return 0;
}
