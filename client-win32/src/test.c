/* Splitweb Win32 client: log, test scripts, screenshots and measurements.
 *
 * Test mode (-t SCRIPT) runs one command per posted message, so the window
 * paints and handles input between commands, then exits with 0 if nothing
 * failed. Everything is written to the working directory only: SPLITWEB.LOG
 * and the screenshots, collected by the test runner.
 *
 * Commands (one per line, # for comments):
 *   size W H          resize the window so that the viewport is W x H
 *   go URL            open a fixture and read its first document
 *   next              read the next document of the fixture
 *   scroll Y | scrollby DY | pan X
 *   shot NAME         the viewport rendered offscreen, as NAME (24-bit BMP)
 *   wshot NAME        the viewport as the screen shows it, as NAME
 *   compare           the screen against an offscreen rendering, pixel by
 *                     pixel; a difference is a failure
 *   paint N           time N full repaints of the viewport
 *   scrolltime N DY   time N scrolls of DY rows, each repainted
 *   click X Y         hit test and click at a viewport pixel
 *   expect ok|fatal   the fixture's stream state; a mismatch is a failure
 *   cycle N URL       open and release a fixture N times (resource leaks)
 *   mem LABEL         memory and GDI counters
 *   info              display, fonts, timer, memory
 *   timeout S         the watchdog (default 300 s)
 *   quit
 *
 * Memory figures are kept apart (D-068, D-081): library charges (a model of
 * the heap), bytes this program requested from its heap, GDI objects it
 * holds and the computed size of its band bitmap, committed pages of the
 * process's private arena (VirtualQuery: neither the working set nor the
 * system's memory) and the system-wide GlobalMemoryStatus. */
#include <string.h>
#include <stdarg.h>
#include "sw_win.h"

static int screen_readable(void);
static HANDLE logf, out;
static char script[16384];
static char *line_at;
static LARGE_INTEGER freq;
static int have_qpc = -1;

/* ------------------------------------------------------------------ log */

void log_open(void)
{
    logf = CreateFileA("SPLITWEB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (logf == INVALID_HANDLE_VALUE)
        logf = 0;
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE)
        out = 0;
}

void log_close(void)
{
    if (logf)
        CloseHandle(logf);
    logf = 0;
}

void log_line(const char *fmt, ...)
{
    char b[1100];
    va_list ap;
    DWORD n, done;
    if (!logf && !out)
        return;
    va_start(ap, fmt);
    n = (DWORD)wvsprintfA(b, fmt, ap);
    va_end(ap);
    b[n++] = '\r';
    b[n++] = '\n';
    if (logf)
        WriteFile(logf, b, n, &done, NULL);
    if (out)
        WriteFile(out, b, n, &done, NULL);
}

/* ---------------------------------------------------------------- timing */

LONGLONG clock_now(void)
{
    LARGE_INTEGER c;
    if (have_qpc < 0)
        have_qpc = QueryPerformanceFrequency(&freq) && freq.QuadPart > 0;
    if (have_qpc && QueryPerformanceCounter(&c))
        return c.QuadPart;
    return (LONGLONG)GetTickCount();
}

unsigned long clock_us(LONGLONG since)
{
    LONGLONG d = clock_now() - since;
    if (have_qpc)
        return (unsigned long)(d * 1000000 / freq.QuadPart);
    return (unsigned long)(d * 1000);
}

/* ---------------------------------------------------------- measurements */

void test_info(void)
{
    HDC dc = GetDC(NULL);
    OSVERSIONINFOA v;
    MEMORYSTATUS ms;
    memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    log_line("info: windows %lu.%lu build %lu platform %lu \"%s\"", (unsigned long)v.dwMajorVersion,
             (unsigned long)v.dwMinorVersion, (unsigned long)(v.dwBuildNumber & 0xFFFF),
             (unsigned long)v.dwPlatformId, v.szCSDVersion);
    log_line("info: screen %dx%d, %d bits per pixel x %d planes, palette device %s (%d entries), %d dpi",
             GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES), GetDeviceCaps(dc, BITSPIXEL),
             GetDeviceCaps(dc, PLANES), (GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) ? "yes" : "no",
             GetDeviceCaps(dc, SIZEPALETTE), GetDeviceCaps(dc, LOGPIXELSY));
    ReleaseDC(NULL, dc);
    clock_now();
    log_line("info: performance counter %s, %lu Hz; ANSI code page %u", have_qpc ? "yes" : "no",
             have_qpc ? (unsigned long)freq.QuadPart : 0UL, GetACP());
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    log_line("info: physical memory %lu KiB, available %lu KiB (system-wide)",
             (unsigned long)(ms.dwTotalPhys / 1024), (unsigned long)(ms.dwAvailPhys / 1024));
    log_line("info: faces declared %d; band %dx%d at %d bits", G.faces, G.band_w, G.band_h, G.bpp);
    log_line("info: screen read-back %s", screen_readable() ? "yes" : "no (wshot and compare are skipped)");
}

/* Committed pages below 2 GiB (the private arena on Windows 9x), from
 * VirtualQuery: private pages, and all of them, image pages included. */
static void committed(unsigned long *priv, unsigned long *all)
{
    MEMORY_BASIC_INFORMATION mb;
    const char *p = (const char *)0x10000;
    *priv = *all = 0;
    while ((unsigned long)p < 0x7FFF0000UL && VirtualQuery(p, &mb, sizeof(mb)) == sizeof(mb)) {
        if (mb.RegionSize == 0)
            break;
        if (mb.State == MEM_COMMIT) {
            *all += (unsigned long)mb.RegionSize;
            if (mb.Type == MEM_PRIVATE)
                *priv += (unsigned long)mb.RegionSize;
        }
        p = (const char *)mb.BaseAddress + mb.RegionSize;
    }
}

void test_mem(const char *label)
{
    MEMORYSTATUS ms;
    unsigned long priv, all;
    unsigned long band = (unsigned long)G.band_w * (unsigned long)G.band_h
                         * (unsigned long)((G.bpp + 7) / 8);
    if (G.s)
        log_line("mem %s: library charged live %lu peak %lu bytes (model: 8-byte granule + 8 per block), %lu allocations",
                 label, (unsigned long)G.s->mem.live, (unsigned long)G.s->mem.peak,
                 (unsigned long)G.s->mem.allocations);
    log_line("mem %s: program heap requested live %lu peak %lu bytes, %lu allocations, %lu failures",
             label, G.heap_live, G.heap_peak, G.heap_count, G.heap_fail);
    log_line("mem %s: GDI objects live %ld peak %ld created %ld; fonts created %lu; band bitmap %lu bytes (computed)",
             label, G.gdi_live, G.gdi_peak, G.gdi_created, G.fonts_created, band);
    committed(&priv, &all);
    log_line("mem %s: committed below 2 GiB (VirtualQuery): private %lu KiB, all %lu KiB", label,
             priv / 1024, all / 1024);
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatus(&ms);
    log_line("mem %s: system available physical %lu KiB, load %lu%% (system-wide)", label,
             (unsigned long)(ms.dwAvailPhys / 1024), (unsigned long)ms.dwMemoryLoad);
}

/* ----------------------------------------------------------- screenshots */

#define CHUNK 16

static void put32(sw_u8 *b, unsigned long v)
{
    b[0] = (sw_u8)v;
    b[1] = (sw_u8)(v >> 8);
    b[2] = (sw_u8)(v >> 16);
    b[3] = (sw_u8)(v >> 24);
}

static unsigned long stride24(int w)
{
    return ((unsigned long)w * 3 + 3) & ~3UL;
}

/* Rows [0, n) of the band bitmap as 24-bit rows, top first, into buf. */
static int band_rows(sw_u8 *buf, int n)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD pad[4];
    } bi;
    HDC screen = GetDC(NULL);
    int k, ok = 1;
    unsigned long st = stride24(G.band_w);
    SelectObject(G.memdc, G.band_old);
    for (k = 0; k < n && ok; k += CHUNK) {
        int m = n - k < CHUNK ? n - k : CHUNK;
        memset(&bi, 0, sizeof(bi));
        bi.h.biSize = sizeof(BITMAPINFOHEADER);
        bi.h.biWidth = G.band_w;
        bi.h.biHeight = G.band_h;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 24;
        bi.h.biCompression = BI_RGB;
        /* scan lines count from the bottom: rows k .. k+m-1 from the top */
        if (GetDIBits(screen, G.band, (UINT)(G.band_h - k - m), (UINT)m, buf + (unsigned long)k * st,
                      (BITMAPINFO *)&bi, DIB_RGB_COLORS) != m)
            ok = 0;
        else {
            /* the m rows arrived bottom first: reverse them */
            int i;
            for (i = 0; i < m / 2; i++) {
                sw_u8 *a = buf + (unsigned long)(k + i) * st, *b = buf + (unsigned long)(k + m - 1 - i) * st;
                unsigned long j;
                for (j = 0; j < st; j++) {
                    sw_u8 t = a[j];
                    a[j] = b[j];
                    b[j] = t;
                }
            }
        }
    }
    SelectObject(G.memdc, G.band);
    ReleaseDC(NULL, screen);
    return ok;
}

/* The area x, y, w x n of the viewport (w <= band width) into the band:
 * rendered, or copied from the screen. */
static void fill_band(int x, int y, int w, int n, int from_screen)
{
    RECT a;
    a.left = x;
    a.top = y;
    a.right = x + w;
    a.bottom = y + n;
    if (from_screen) {
        HDC dc = GetDC(G.view);
        SetViewportOrgEx(G.memdc, -a.left, -a.top, NULL);
        BitBlt(G.memdc, a.left, a.top, w, n, dc, a.left, a.top, SRCCOPY);
        ReleaseDC(G.view, dc);
    } else {
        draw_area(&a);
    }
}

/* Width of the tile that starts at x: the band is narrower than the viewport
 * when the drawing-buffer cap is small (D-079). */
static int tile_w(int x)
{
    return G.vw - x < G.band_w ? G.vw - x : G.band_w;
}

static int shot(const char *name, int from_screen)
{
    sw_u8 hdr[54];
    unsigned long st = stride24(G.vw), bst = stride24(G.band_w), size;
    sw_u8 *buf, *rowbuf;
    HANDLE f;
    DWORD done;
    int y, ok = 1, rows = G.band_h < 64 ? G.band_h : 64;
    if (G.vw <= 0 || G.vh <= 0)
        return 0;
    if (from_screen)
        UpdateWindow(G.view);
    buf = (sw_u8 *)mem_alloc(0, bst * (unsigned long)rows);
    rowbuf = (sw_u8 *)mem_alloc(0, st * (unsigned long)rows);
    if (!buf || !rowbuf) {
        mem_free(0, buf, bst * (unsigned long)rows);
        mem_free(0, rowbuf, st * (unsigned long)rows);
        return 0;
    }
    f = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        mem_free(0, buf, bst * (unsigned long)rows);
        mem_free(0, rowbuf, st * (unsigned long)rows);
        return 0;
    }
    size = st * (unsigned long)G.vh;
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    put32(hdr + 2, 54 + size);
    put32(hdr + 10, 54);
    put32(hdr + 14, 40);
    put32(hdr + 18, (unsigned long)G.vw);
    put32(hdr + 22, (unsigned long)G.vh);
    hdr[26] = 1;
    hdr[28] = 24;
    put32(hdr + 34, size);
    WriteFile(f, hdr, 54, &done, NULL);
    memset(rowbuf, 0, st * (unsigned long)rows);
    for (y = 0; y < G.vh && ok; y += rows) {
        int n = G.vh - y < rows ? G.vh - y : rows, j, x;
        for (x = 0; x < G.vw && ok; x += G.band_w) {
            int w = tile_w(x);
            fill_band(x, y, w, n, from_screen);
            ok = band_rows(buf, n);
            for (j = 0; j < n && ok; j++)
                memcpy(rowbuf + (unsigned long)j * st + 3UL * x, buf + (unsigned long)j * bst, 3UL * w);
        }
        for (j = 0; j < n && ok; j++) {
            /* bottom-up file: image row y + j */
            SetFilePointer(f, (LONG)(54 + (unsigned long)(G.vh - 1 - (y + j)) * st), NULL, FILE_BEGIN);
            if (!WriteFile(f, rowbuf + (unsigned long)j * st, st, &done, NULL) || done != st)
                ok = 0;
        }
    }
    CloseHandle(f);
    mem_free(0, buf, bst * (unsigned long)rows);
    mem_free(0, rowbuf, st * (unsigned long)rows);
    return ok;
}

/* Whether the screen can be read back: a pixel of the viewport written, read
 * and restored. Some display drivers return black (GetPixel) or nothing
 * useful (BitBlt) from the screen; capture is then not available. */
static int screen_readable(void)
{
    HDC dc = GetDC(G.view);
    COLORREF old = GetPixel(dc, 0, 0), a, b;
    SetPixel(dc, 0, 0, RGB(0x12, 0x34, 0x56));
    a = GetPixel(dc, 0, 0);
    SetPixel(dc, 0, 0, RGB(0x65, 0x43, 0x21));
    b = GetPixel(dc, 0, 0);
    SetPixel(dc, 0, 0, old);
    ReleaseDC(G.view, dc);
    InvalidateRect(G.view, NULL, FALSE);
    UpdateWindow(G.view);
    /* within the display's color depth: 5-bit channels lose the low bits */
    return a != b && (a & 0xF8F8F8UL) == (RGB(0x12, 0x34, 0x56) & 0xF8F8F8UL);
}

/* The screen against an offscreen rendering; returns the number of
 * different pixels, or -1 if it could not compare. */
static long compare(int *fx, int *fy)
{
    unsigned long bst = stride24(G.band_w);
    sw_u8 *a, *b;
    long diff = 0;
    int y, rows = CHUNK;
    if (G.band_h < rows)
        return -1;
    UpdateWindow(G.view);
    a = (sw_u8 *)mem_alloc(0, bst * rows);
    b = (sw_u8 *)mem_alloc(0, bst * rows);
    if (!a || !b) {
        mem_free(0, a, bst * rows);
        mem_free(0, b, bst * rows);
        return -1;
    }
    *fx = *fy = -1;
    for (y = 0; y < G.vh; y += rows) {
        int n = G.vh - y < rows ? G.vh - y : rows, j, x, x0;
        for (x0 = 0; x0 < G.vw; x0 += G.band_w) {
            int w = tile_w(x0);
            fill_band(x0, y, w, n, 1);
            band_rows(a, n);
            fill_band(x0, y, w, n, 0);
            band_rows(b, n);
            for (j = 0; j < n; j++)
                for (x = 0; x < w; x++) {
                    const sw_u8 *p = a + (unsigned long)j * bst + 3UL * x, *q = b + (unsigned long)j * bst + 3UL * x;
                    if (p[0] != q[0] || p[1] != q[1] || p[2] != q[2]) {
                        if (diff == 0) {
                            *fx = x0 + x;
                            *fy = y + j;
                        }
                        diff++;
                    }
                }
        }
    }
    mem_free(0, a, bst * rows);
    mem_free(0, b, bst * rows);
    return diff;
}

/* ---------------------------------------------------------------- script */

int script_start(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    ReadFile(f, script, sizeof(script) - 1, &n, NULL);
    CloseHandle(f);
    script[n] = 0;
    line_at = script;
    SetTimer(G.frame, 1, 300000UL, NULL);
    PostMessageA(G.frame, WM_APP_SCRIPT, 0, 0);
    return 1;
}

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

static long num(char **p)
{
    char *w = word(p);
    long v = 0, sign = 1;
    if (!w)
        return 0;
    if (*w == '-') {
        sign = -1;
        w++;
    }
    while (*w >= '0' && *w <= '9')
        v = v * 10 + (*w++ - '0');
    return sign * v;
}

static void fail(const char *what)
{
    G.errors++;
    log_line("FAIL: %s", what);
}

static void open_fixture(const char *url)
{
    if (!sww_navigate(url)) {
        fail("fixture could not be opened");
        return;
    }
    doc_feed(1);
    UpdateWindow(G.view);
}

static void size_viewport(int w, int h)
{
    RECT fr, vr;
    GetWindowRect(G.frame, &fr);
    GetClientRect(G.view, &vr);
    SetWindowPos(G.frame, NULL, 0, 0, (fr.right - fr.left) + (w - vr.right),
                 (fr.bottom - fr.top) + (h - vr.bottom), SWP_NOZORDER);
    UpdateWindow(G.frame);
    log_line("size: viewport %dx%d (asked %dx%d)", G.vw, G.vh, w, h);
    if (G.vw != w || G.vh != h)
        log_line("note: the screen cannot hold the requested viewport");
}

static void run(char *line)
{
    char *p = line, *cmd = word(&p);
    LONGLONG t;
    long n, i;
    if (!cmd || cmd[0] == '#')
        return;
    log_line("> %s %s", cmd, p);
    if (!lstrcmpA(cmd, "size")) {
        long w = num(&p);
        size_viewport((int)w, (int)num(&p));
    } else if (!lstrcmpA(cmd, "go")) {
        char *u = word(&p);
        open_fixture(u ? u : "");
    } else if (!lstrcmpA(cmd, "next")) {
        doc_next();
        doc_feed(1);
        UpdateWindow(G.view);
    } else if (!lstrcmpA(cmd, "scroll")) {
        view_scroll_to(num(&p), 1);
        log_line("scroll: sy %ld", (long)G.sy);
    } else if (!lstrcmpA(cmd, "scrollby")) {
        view_scroll_to(G.sy + num(&p), 1);
        log_line("scroll: sy %ld", (long)G.sy);
    } else if (!lstrcmpA(cmd, "pan")) {
        view_pan_to(num(&p), 1);
        log_line("pan: sx %ld", (long)G.sx);
    } else if (!lstrcmpA(cmd, "shot") || !lstrcmpA(cmd, "wshot")) {
        char *name = word(&p);
        if (cmd[0] == 'w' && !screen_readable())
            log_line("wshot: skipped, the display cannot be read back");
        else if (!name || !shot(name, cmd[0] == 'w'))
            fail("screenshot not written");
        else
            log_line("shot: %s, viewport %dx%d, sy %ld, sx %ld", name, G.vw, G.vh, (long)G.sy, (long)G.sx);
    } else if (!lstrcmpA(cmd, "compare")) {
        int fx, fy;
        long d = screen_readable() ? compare(&fx, &fy) : -2;
        if (d == -2) {
            log_line("compare: skipped, the display cannot be read back");
            G.skipped++;
        } else if (d < 0)
            fail("compare: not possible");
        else if (d > 0) {
            log_line("compare: %ld pixels differ, first at %d,%d (sy %ld)", d, fx, fy, (long)G.sy);
            if (GetForegroundWindow() != G.frame)
                log_line("compare: the window was not in the foreground: the capture may be covered");
            fail("screen differs from the offscreen rendering");
        } else
            log_line("compare: identical (sy %ld, sx %ld)", (long)G.sy, (long)G.sx);
    } else if (!lstrcmpA(cmd, "paint")) {
        n = num(&p);
        if (n < 1)
            n = 1;
        t = clock_now();
        for (i = 0; i < n; i++) {
            InvalidateRect(G.view, NULL, FALSE);
            UpdateWindow(G.view);
        }
        log_line("paint: %ld full repaints, %lu us each; last: %lu bands, %lu records drawn, %lu culled, %lu text pieces",
                 n, clock_us(t) / (unsigned long)n, G.bands, G.drawn_records, G.culled_records,
                 G.text_pieces);
    } else if (!lstrcmpA(cmd, "scrolltime")) {
        long dy;
        n = num(&p);
        dy = num(&p);
        if (n < 1)
            n = 1;
        t = clock_now();
        for (i = 0; i < n; i++)
            view_scroll_to(G.sy + dy, 1);
        log_line("scrolltime: %ld scrolls of %ld rows, %lu us each, sy now %ld", n, dy,
                 clock_us(t) / (unsigned long)n, (long)G.sy);
    } else if (!lstrcmpA(cmd, "click")) {
        long x = num(&p);
        view_click((int)x, (int)num(&p));
        doc_feed(1);
        UpdateWindow(G.view);
    } else if (!lstrcmpA(cmd, "expect")) {
        char *w = word(&p);
        int want_fatal = w && !lstrcmpA(w, "fatal");
        if (want_fatal != G.fatal)
            fail(want_fatal ? "expected the stream to stop" : "the stream stopped");
        else
            log_line("expect: %s as expected", G.fatal ? "stopped" : "no stop");
    } else if (!lstrcmpA(cmd, "cycle")) {
        char *u;
        long gdi0;
        n = num(&p);
        u = word(&p);
        doc_release();
        view_document_changed();
        gdi0 = G.gdi_live;
        test_mem("before cycles");
        for (i = 0; i < n && u; i++) {
            open_fixture(u);
            InvalidateRect(G.view, NULL, FALSE);
            UpdateWindow(G.view);
            doc_release();
        }
        view_document_changed();
        UpdateWindow(G.view);
        test_mem("after cycles");
        if (G.heap_live != 0 || G.gdi_live != gdi0)
            fail("cycles left memory or GDI objects behind");
    } else if (!lstrcmpA(cmd, "mem")) {
        char *l = word(&p);
        test_mem(l ? l : "");
    } else if (!lstrcmpA(cmd, "info")) {
        test_info();
    } else if (!lstrcmpA(cmd, "timeout")) {
        SetTimer(G.frame, 1, (UINT)num(&p) * 1000U, NULL);
    } else if (!lstrcmpA(cmd, "quit")) {
        line_at = 0;
        DestroyWindow(G.frame);
    } else {
        fail("unknown command");
    }
}

void script_step(void)
{
    char *line, *end;
    if (!line_at)
        return;
    if (!*line_at) {
        line_at = 0;
        DestroyWindow(G.frame);
        return;
    }
    line = line_at;
    end = line;
    while (*end && *end != '\n' && *end != '\r')
        end++;
    line_at = end;
    while (*line_at == '\n' || *line_at == '\r')
        line_at++;
    *end = 0;
    run(line);
    if (line_at)
        PostMessageA(G.frame, WM_APP_SCRIPT, 0, 0);
}
