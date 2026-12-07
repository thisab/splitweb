/* Host mock of the GDI and system calls MASKDEP.EXE uses (see windows.h here).
 *
 * The display format comes from MOCK_BPP: 16 (5-6-5), 15 (5-5-5), 24, 32 or 8 (indices
 * into a 6x6x6 halftone cube plus 20 static colours, nearest colour on write).
 * Surfaces convert through 8-bit RGB: packing truncates, unpacking replicates bits,
 * which is also maskcore's model, so the program's exact checks hold here when its
 * logic is right. Anything the program is not expected to do aborts. */
#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "windows.h"

enum { O_BITMAP, O_BRUSH, O_PALETTE };

struct mock_obj {
    int type;
    /* bitmap: */
    int w, h, bits, f565, bottomup;
    long stride;
    unsigned char *data;
    DWORD table[256];               /* 8-bit DIB colour table, 0x00RRGGBB */
    int dib;
    /* brush: */
    COLORREF colour;
    /* palette: */
    PALETTEENTRY pe[256];
    int n;
};

struct mock_dc {
    struct mock_obj *bm, *brush, *pal;
};

static int disp_bits = 16, disp_565 = 1, inited;
static struct mock_obj screen, white_brush, halftone;
static struct mock_dc screen_dc;

static void fail(const char *what)
{
    fprintf(stderr, "mock: %s\n", what);
    abort();
}

static void build_halftone(struct mock_obj *p)
{
    static const BYTE stat[20][3] = {
        {0, 0, 0}, {128, 0, 0}, {0, 128, 0}, {128, 128, 0}, {0, 0, 128}, {128, 0, 128}, {0, 128, 128},
        {192, 192, 192}, {192, 220, 192}, {166, 202, 240}, {255, 251, 240}, {160, 160, 164},
        {128, 128, 128}, {255, 0, 0}, {0, 255, 0}, {255, 255, 0}, {0, 0, 255}, {255, 0, 255},
        {0, 255, 255}, {255, 255, 255}};
    int i, r, g, b, k = 0;
    memset(p, 0, sizeof *p);
    p->type = O_PALETTE;
    for (i = 0; i < 10; i++, k++) {
        p->pe[k].peRed = stat[i][0]; p->pe[k].peGreen = stat[i][1]; p->pe[k].peBlue = stat[i][2];
    }
    for (r = 0; r < 6; r++)
        for (g = 0; g < 6; g++)
            for (b = 0; b < 6; b++, k++) {
                p->pe[k].peRed = (BYTE)(r * 51); p->pe[k].peGreen = (BYTE)(g * 51); p->pe[k].peBlue = (BYTE)(b * 51);
            }
    for (; k < 246; k++)
        p->pe[k].peRed = p->pe[k].peGreen = p->pe[k].peBlue = 0;
    for (i = 10; i < 20; i++, k++) {
        p->pe[k].peRed = stat[i][0]; p->pe[k].peGreen = stat[i][1]; p->pe[k].peBlue = stat[i][2];
    }
    p->n = 256;
}

static void bm_init(struct mock_obj *b, int w, int h, int bits, int f565, int bottomup)
{
    memset(b, 0, sizeof *b);
    b->type = O_BITMAP;
    b->w = w;
    b->h = h;
    b->bits = bits;
    b->f565 = f565;
    b->bottomup = bottomup;
    b->stride = ((long)w * bits + 31) / 32 * 4;
    b->data = (unsigned char *)calloc((size_t)b->stride, (size_t)h);
    if (!b->data)
        fail("out of memory");
}

static void init(void)
{
    const char *e = getenv("MOCK_BPP");
    int v = e ? atoi(e) : 16;
    if (inited)
        return;
    inited = 1;
    disp_bits = v == 15 ? 16 : v;
    disp_565 = v == 16;
    if (disp_bits != 8 && disp_bits != 16 && disp_bits != 24 && disp_bits != 32)
        fail("MOCK_BPP must be 8, 15, 16, 24 or 32");
    build_halftone(&halftone);
    bm_init(&screen, 1024, 768, disp_bits, disp_565, 0);
    screen.dib = 0;
    screen_dc.bm = &screen;
    screen_dc.brush = &white_brush;
    white_brush.type = O_BRUSH;
    white_brush.colour = RGB(255, 255, 255);
}

static unsigned char *px(struct mock_obj *b, int x, int y)
{
    int row = b->bottomup ? b->h - 1 - y : y;
    return b->data + b->stride * row + (long)x * b->bits / 8;
}

static int rep5(int v) { return (v << 3) | (v >> 2); }
static int rep6(int v) { return (v << 2) | (v >> 4); }

static void entry_rgb(const struct mock_obj *b, int i, int *r, int *g, int *bl)
{
    if (b->dib) {
        *r = (int)((b->table[i] >> 16) & 255); *g = (int)((b->table[i] >> 8) & 255); *bl = (int)(b->table[i] & 255);
    } else {
        *r = halftone.pe[i].peRed; *g = halftone.pe[i].peGreen; *bl = halftone.pe[i].peBlue;
    }
}

/* every colour table the program makes holds the halftone colours, so one cache serves */
static unsigned char *near_cache;

static int nearest(const struct mock_obj *b, int r, int g, int bl)
{
    int i, best = 0;
    long bd = -1, key = ((long)r << 16) | (g << 8) | bl;
    if (!near_cache && !(near_cache = (unsigned char *)calloc(1UL << 24, 2)))
        fail("out of memory");
    if (near_cache[2 * key + 1])
        return near_cache[2 * key];
    for (i = 0; i < 256; i++) {
        int er, eg, eb;
        long d;
        entry_rgb(b, i, &er, &eg, &eb);
        d = (long)(er - r) * (er - r) + (long)(eg - g) * (eg - g) + (long)(eb - bl) * (eb - bl);
        if (bd < 0 || d < bd) {
            bd = d;
            best = i;
        }
    }
    near_cache[2 * key] = (unsigned char)best;
    near_cache[2 * key + 1] = 1;
    return best;
}

static void get(struct mock_obj *b, int x, int y, int *r, int *g, int *bl)
{
    unsigned char *p = px(b, x, y);
    if (b->bits == 16) {
        unsigned v = p[0] | (p[1] << 8);
        if (b->f565) {
            *r = rep5((v >> 11) & 31); *g = rep6((v >> 5) & 63);
        } else {
            *r = rep5((v >> 10) & 31); *g = rep5((v >> 5) & 31);
        }
        *bl = rep5(v & 31);
    } else if (b->bits == 8) {
        entry_rgb(b, p[0], r, g, bl);
    } else {
        *r = p[2]; *g = p[1]; *bl = p[0];
    }
}

static void put(struct mock_obj *b, int x, int y, int r, int g, int bl)
{
    unsigned char *p = px(b, x, y);
    if (b->bits == 16) {
        unsigned v = b->f565 ? ((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3) : ((r >> 3) << 10) | ((g >> 3) << 5) | (bl >> 3);
        p[0] = (unsigned char)v;
        p[1] = (unsigned char)(v >> 8);
    } else if (b->bits == 8) {
        p[0] = (unsigned char)nearest(b, r, g, bl);
    } else {
        p[0] = (unsigned char)bl; p[1] = (unsigned char)g; p[2] = (unsigned char)r;
        if (b->bits == 32)
            p[3] = 0;
    }
}

static struct mock_obj *dc_bm(HDC dc)
{
    if (!dc || !dc->bm)
        fail("drawing on a DC without a bitmap");
    return dc->bm;
}

int BitBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, DWORD rop)
{
    struct mock_obj *db = dc_bm(d), *sb = dc_bm(s);
    int i, j;
    if (rop != SRCCOPY)
        fail("BitBlt rop");
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            int r, g, b;
            if (x + i < 0 || y + j < 0 || x + i >= db->w || y + j >= db->h)
                continue;
            if (sx + i < 0 || sy + j < 0 || sx + i >= sb->w || sy + j >= sb->h)
                fail("BitBlt source outside");
            if (db->bits == sb->bits && db->f565 == sb->f565 && db->bits != 8) {
                memcpy(px(db, x + i, y + j), px(sb, sx + i, sy + j), (size_t)db->bits / 8);
#ifdef MOCK_BREAK
                /* negative test: a DIB put on the display gets one pixel's low bit forced */
                if (i == 1 && j == 1 && sb->dib && !db->dib)
                    px(db, x + i, y + j)[0] |= 1;
#endif
                continue;
            }
            get(sb, sx + i, sy + j, &r, &g, &b);
            put(db, x + i, y + j, r, g, b);
        }
    return 1;
}

BOOL PatBlt(HDC d, int x, int y, int w, int h, DWORD rop)
{
    struct mock_obj *db = dc_bm(d);
    int i, j, v = rop == WHITENESS ? 255 : 0;
    if (rop != WHITENESS && rop != BLACKNESS)
        fail("PatBlt rop");
    for (j = y; j < y + h && j < db->h; j++)
        for (i = x; i < x + w && i < db->w; i++)
            put(db, i, j, v, v, v);
    return 1;
}

/* pixel (x, row from the bottom) of a DIB given by bmi and bits starting at scan line 0 */
static void dib_get(const BITMAPINFO *bmi, const unsigned char *bits, int x, int row, int *r, int *g, int *b)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    long stride = ((long)h->biWidth * h->biBitCount + 31) / 32 * 4;
    const unsigned char *p = bits + stride * row;
    if (h->biBitCount == 16) {
        unsigned v = p[2 * x] | (p[2 * x + 1] << 8);
        if (h->biCompression == BI_BITFIELDS) {
            if (bmi->bmiColors[0] != 0xF800 || bmi->bmiColors[1] != 0x07E0 || bmi->bmiColors[2] != 0x001F)
                fail("bitfields other than 5-6-5");
            *r = rep5((v >> 11) & 31); *g = rep6((v >> 5) & 63);
        } else {
            *r = rep5((v >> 10) & 31); *g = rep5((v >> 5) & 31);
        }
        *b = rep5(v & 31);
    } else if (h->biBitCount == 24 || h->biBitCount == 32) {
        int k = h->biBitCount / 8;
        *r = p[k * x + 2]; *g = p[k * x + 1]; *b = p[k * x];
    } else if (h->biBitCount == 8) {
        DWORD c = bmi->bmiColors[p[x]];
        *r = (int)((c >> 16) & 255); *g = (int)((c >> 8) & 255); *b = (int)(c & 255);
    } else {
        fail("DIB depth");
    }
}

int SetDIBitsToDevice(HDC d, int x, int y, DWORD w, DWORD h, int xs, int ys, UINT start, UINT lines,
                      const void *bits, const BITMAPINFO *bmi, UINT use)
{
    struct mock_obj *db = dc_bm(d);
    int i, j;
    (void)use;
    if (bmi->bmiHeader.biHeight <= 0)
        fail("top-down DIB");
    for (j = 0; j < (int)h; j++) {
        int row = ys + ((int)h - 1 - j);        /* from the bottom of the DIB */
        if (row < (int)start || row >= (int)(start + lines))
            fail("SetDIBitsToDevice row outside the scan lines given");
        for (i = 0; i < (int)w; i++) {
            int r, g, b;
            if (x + i < 0 || y + j < 0 || x + i >= db->w || y + j >= db->h)
                continue;
            if (xs + i >= bmi->bmiHeader.biWidth)
                fail("SetDIBitsToDevice column outside");
            dib_get(bmi, (const unsigned char *)bits, xs + i, row - (int)start, &r, &g, &b);
            put(db, x + i, y + j, r, g, b);
        }
    }
    return (int)h;
}

int StretchDIBits(HDC d, int x, int y, int w, int h, int xs, int ys, int ws, int hs, const void *bits,
                  const BITMAPINFO *bmi, UINT use, DWORD rop)
{
    struct mock_obj *db = dc_bm(d);
    const BITMAPINFOHEADER *bh = &bmi->bmiHeader;
    long stride = ((long)bh->biWidth + 31) / 32 * 4;
    int i, j, r, g, b;
    (void)use;
    if (rop != 0x00E20746UL || bh->biBitCount != 1 || w != ws || h != hs || xs || ys || h != bh->biHeight)
        fail("StretchDIBits use");
    if (!d->brush)
        fail("no brush");
    r = (int)(d->brush->colour & 255);
    g = (int)((d->brush->colour >> 8) & 255);
    b = (int)((d->brush->colour >> 16) & 255);
#ifdef MOCK_BREAK
    put(db, x, y, r, g, b);             /* negative test: one pixel drawn outside the mask */
#endif
    for (j = 0; j < h; j++) {
        const unsigned char *row = (const unsigned char *)bits + stride * (h - 1 - j);
        for (i = 0; i < w; i++)
            if ((row[i / 8] >> (7 - i % 8)) & 1) {
                if (x + i < 0 || y + j < 0 || x + i >= db->w || y + j >= db->h)
                    continue;
                put(db, x + i, y + j, r, g, b);
            }
    }
    return h;
}

HBITMAP CreateCompatibleBitmap(HDC dc, int w, int h)
{
    struct mock_obj *b = (struct mock_obj *)malloc(sizeof *b);
    (void)dc;
    init();
    if (!b)
        return NULL;
    bm_init(b, w, h, disp_bits, disp_565, 0);
    return b;
}

HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bmi, UINT use, void **bits, HANDLE sec, DWORD off)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    struct mock_obj *b = (struct mock_obj *)malloc(sizeof *b);
    int i, f565 = 0;
    (void)dc; (void)use; (void)sec; (void)off;
    if (!b)
        return NULL;
    if (h->biHeight <= 0)
        fail("top-down DIB section");
    if (h->biBitCount == 16 && h->biCompression == BI_BITFIELDS) {
        if (bmi->bmiColors[0] != 0xF800 || bmi->bmiColors[1] != 0x07E0 || bmi->bmiColors[2] != 0x001F)
            fail("bitfields other than 5-6-5");
        f565 = 1;
    }
    bm_init(b, h->biWidth, h->biHeight, h->biBitCount, f565, 1);
    b->dib = 1;
    if (h->biBitCount == 8)
        for (i = 0; i < 256; i++)
            b->table[i] = bmi->bmiColors[i];
    *bits = b->data;
    return b;
}

HDC CreateCompatibleDC(HDC dc)
{
    struct mock_dc *d = (struct mock_dc *)calloc(1, sizeof *d);
    (void)dc;
    init();
    if (d)
        d->brush = &white_brush;    /* a DC starts with a stock brush selected */
    return d;
}

HGDIOBJ SelectObject(HDC dc, HGDIOBJ o)
{
    struct mock_obj *old;
    if (!o)
        return NULL;
    if (o->type == O_BITMAP) {
        old = dc->bm;
        dc->bm = o;
    } else if (o->type == O_BRUSH) {
        old = dc->brush;
        dc->brush = o;
    } else {
        fail("SelectObject of a palette");
        return NULL;
    }
    return old;
}

BOOL DeleteObject(HGDIOBJ o)
{
    if (!o || o == &white_brush || o == &halftone)
        return 1;
    if (o->type == O_BITMAP)
        free(o->data);
    memset(o, 0xDD, sizeof *o);
    free(o);
    return 1;
}

BOOL DeleteDC(HDC dc)
{
    if (dc != &screen_dc)
        free(dc);
    return 1;
}

HBRUSH CreateSolidBrush(COLORREF c)
{
    struct mock_obj *b = (struct mock_obj *)calloc(1, sizeof *b);
    if (!b)
        return NULL;
    b->type = O_BRUSH;
    b->colour = c & 0xFFFFFF;
    return b;
}

HGDIOBJ GetStockObject(int i) { (void)i; init(); return &white_brush; }

LONG GetBitmapBits(HBITMAP b, LONG n, void *buf)
{
    long row = ((long)b->w * b->bits / 8 + 1) / 2 * 2, k = 0;
    int y;
    if (b->dib)
        fail("GetBitmapBits of a DIB section");
    for (y = 0; y < b->h && k < n; y++) {
        long c = row < n - k ? row : n - k;
        memcpy((char *)buf + k, px(b, 0, y), (size_t)c);
        k += c;
    }
    return k;
}

COLORREF SetPixel(HDC dc, int x, int y, COLORREF c)
{
    put(dc_bm(dc), x, y, (int)(c & 255), (int)((c >> 8) & 255), (int)((c >> 16) & 255));
    return c;
}

COLORREF GetNearestColor(HDC dc, COLORREF c)
{
    struct mock_obj *b = dc_bm(dc);
    int r = (int)(c & 255), g = (int)((c >> 8) & 255), bl = (int)((c >> 16) & 255);
    if (b->bits == 8 || b->bits == 16) {
        struct mock_obj t;
        unsigned char save[4];
        memcpy(save, px(b, 0, 0), 4 > b->bits / 8 ? (size_t)b->bits / 8 : 4);
        t = *b;
        put(&t, 0, 0, r, g, bl);
        get(&t, 0, 0, &r, &g, &bl);
        memcpy(px(b, 0, 0), save, (size_t)b->bits / 8);
    }
    return RGB(r, g, bl);
}

HPALETTE CreateHalftonePalette(HDC dc) { (void)dc; init(); return &halftone; }

UINT GetPaletteEntries(HPALETTE p, UINT first, UINT n, PALETTEENTRY *pe)
{
    UINT i;
    for (i = 0; i < n && first + i < (UINT)p->n; i++)
        pe[i] = p->pe[first + i];
    return i;
}

HPALETTE SelectPalette(HDC dc, HPALETTE p, BOOL bg)
{
    HPALETTE old = dc->pal;
    (void)bg;
    dc->pal = p;
    return old ? old : &halftone;
}

UINT RealizePalette(HDC dc) { (void)dc; return disp_bits == 8 ? 236 : 0; }

int GetDeviceCaps(HDC dc, int what)
{
    (void)dc;
    init();
    switch (what) {
    case BITSPIXEL: return disp_bits;
    case PLANES: return 1;
    case RASTERCAPS: return disp_bits == 8 ? RC_PALETTE : 0;
    case SIZEPALETTE: return disp_bits == 8 ? 256 : 0;
    case NUMRESERVED: return disp_bits == 8 ? 20 : 0;
    }
    return 0;
}

HDC GetDC(HWND w) { (void)w; init(); return &screen_dc; }
int ReleaseDC(HWND w, HDC dc) { (void)w; (void)dc; return 1; }
int GetSystemMetrics(int i) { return i == SM_CXSCREEN ? 1024 : 768; }
int RegisterClassA(const WNDCLASSA *c) { (void)c; return 1; }
HWND CreateWindowExA(DWORD a, LPCSTR b, LPCSTR c, DWORD d, int e, int f, int g, int h, HWND i, void *j,
                     HINSTANCE k, void *l)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; (void)k; (void)l;
    return (HWND)&screen;
}
BOOL ShowWindow(HWND w, int s) { (void)w; (void)s; return 1; }
BOOL UpdateWindow(HWND w) { (void)w; return 1; }
BOOL DestroyWindow(HWND w) { (void)w; return 1; }
LRESULT DefWindowProcA(HWND w, UINT m, WPARAM a, LPARAM b) { (void)w; (void)m; (void)a; (void)b; return 0; }
void PostQuitMessage(int c) { (void)c; }
HCURSOR LoadCursorA(HINSTANCE i, LPCSTR n) { (void)i; (void)n; return NULL; }
BOOL PeekMessageA(MSG *m, HWND w, UINT a, UINT b, UINT c) { (void)m; (void)w; (void)a; (void)b; (void)c; return 0; }
BOOL TranslateMessage(const MSG *m) { (void)m; return 0; }
LRESULT DispatchMessageA(const MSG *m) { (void)m; return 0; }

static long long now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000000LL + t.tv_nsec;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1193180; return 1; }
BOOL QueryPerformanceCounter(LARGE_INTEGER *c) { c->QuadPart = now_ns() / 1000 * 1193180 / 1000000; return 1; }
DWORD GetTickCount(void) { return (DWORD)(now_ns() / 1000000); }
BOOL GetVersionExA(OSVERSIONINFOA *v) { v->dwMajorVersion = 4; v->dwMinorVersion = 10; return 1; }
void GlobalMemoryStatus(MEMORYSTATUS *m) { m->dwTotalPhys = 64UL << 20; m->dwAvailPhys = 20UL << 20; }
HMODULE GetModuleHandleA(LPCSTR n) { (void)n; return NULL; }
FARPROC GetProcAddress(HMODULE m, LPCSTR n) { (void)m; (void)n; return NULL; }

HANDLE CreateFileA(LPCSTR name, DWORD acc, DWORD share, void *sec, DWORD disp, DWORD attr, HANDLE t)
{
    FILE *f = fopen(name, acc & GENERIC_WRITE ? "wb" : "rb");
    (void)share; (void)sec; (void)disp; (void)attr; (void)t;
    return f ? (HANDLE)f : INVALID_HANDLE_VALUE;
}
DWORD GetFileSize(HANDLE h, DWORD *hi)
{
    long n;
    (void)hi;
    fseek((FILE *)h, 0, SEEK_END);
    n = ftell((FILE *)h);
    fseek((FILE *)h, 0, SEEK_SET);
    return (DWORD)n;
}
BOOL ReadFile(HANDLE h, void *b, DWORD n, DWORD *got, void *o)
{
    (void)o;
    *got = (DWORD)fread(b, 1, n, (FILE *)h);
    return 1;
}
BOOL WriteFile(HANDLE h, const void *b, DWORD n, DWORD *put_n, void *o)
{
    (void)o;
    *put_n = (DWORD)fwrite(b, 1, n, (FILE *)h);
    return 1;
}
BOOL CloseHandle(HANDLE h) { fclose((FILE *)h); return 1; }
HANDLE GetProcessHeap(void) { return (HANDLE)&screen; }
void *HeapAlloc(HANDLE h, DWORD f, size_t n) { (void)h; (void)f; return malloc(n); }
BOOL HeapFree(HANDLE h, DWORD f, void *p) { (void)h; (void)f; free(p); return 1; }
int wvsprintfA(char *b, const char *f, va_list ap) { return vsprintf(b, f, ap); }
int wsprintfA(char *b, const char *f, ...)
{
    va_list ap;
    int n;
    va_start(ap, f);
    n = vsprintf(b, f, ap);
    va_end(ap);
    return n;
}

int PASCAL WinMain(HINSTANCE, HINSTANCE, LPSTR, int);
int main(void)
{
    static char none[] = "";
    return WinMain(NULL, NULL, none, 1);
}
