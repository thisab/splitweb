/* Splitweb Win32 client: the 8-bit identity palette (pal.h, D-108).
 *
 * Procedure (docs/clients/win32.md, "8-bit displays: identity palette"; the
 * measurements behind it are docs/m2/MASK_STUDY.md §13):
 * - the colours are the halftone palette's (CreateHalftonePalette, loaded at
 *   run time; where it is missing, the stand-in layout), with the system's
 *   20 static colours at the ends;
 * - the palette has those entries, the 236 middle ones PC_NOCOLLAPSE, so
 *   realized in the foreground index i lands on system entry i;
 * - in the foreground the identity palette is selected and realized, and a
 *   probe draws indices 0-255 through the index table into a 256x1 bitmap of
 *   the screen's format and reads them back: the index table is used only
 *   while every index shows its declared colour;
 * - in the background (WM_PALETTECHANGED from another window) Windows 98 never
 *   remaps the identity palette, whatever is tried (2.5e diagnosis, D-110), so
 *   the drawing DCs get a palette of the current system colours instead, with
 *   no flags: the colour table, RGB images and solid colours then resolve to
 *   the nearest colour available. The session's declared palette (ident) is
 *   not touched; the index table is not used in the background;
 * - solid colours are looked up in the drawing palette's entries (cur), and
 *   the lookup cache is emptied whenever the drawing palette changes.
 *
 * Nothing here runs on displays other than 8-bit palette devices. */
#include <string.h>
#include "pal.h"

#define PAL_MEMDCS 2

static int active, verified, halftone_used;
static unsigned long gen, gen_counter;
static HPALETTE hpal;
static HBITMAP probe;
static HDC memdc;
static HPALETTE mem_old;
static HDC extra[PAL_MEMDCS];
static HPALETTE extra_old[PAL_MEMDCS];
static pc_rgb ident[PC_N];
static HPALETTE bgpal;          /* the system-colour palette, in the background */
static int bg;                  /* bgpal is the drawing palette */
static pc_rgb cur[PC_N];        /* the drawing palette's entries */
static unsigned long serial;    /* changes whenever the drawing palette changes */
static pc_cache cache;
static pal_stats st;

static struct {
    BITMAPINFOHEADER h;
    WORD idx[PC_N];
} ibmi;
static struct {
    BITMAPINFOHEADER h;
    RGBQUAD c[PC_N];
} cbmi;
static BYTE row[PC_N];

typedef struct {
    WORD ver, n;
    PALETTEENTRY e[PC_N];
} pal_log;

typedef HPALETTE(WINAPI *halftone_fn)(HDC);

static void entries_rgb(const PALETTEENTRY *pe, pc_rgb *out, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        out[i].r = pe[i].peRed;
        out[i].g = pe[i].peGreen;
        out[i].b = pe[i].peBlue;
    }
}

/* variant 0: the colours c; 1: entries 10-245 in reverse order (the same
 * colours); 2: entries 10-245 replaced by other colours (tests); 3: the
 * colours c, no flags (the system-colour palette) */
static HPALETTE make_palette(const pc_rgb *c, int variant)
{
    static pal_log lp;
    int i;
    lp.ver = 0x300;
    lp.n = PC_N;
    for (i = 0; i < PC_N; i++) {
        const pc_rgb *s = &c[(variant == 1 && i >= 10 && i < 246) ? 255 - i : i];
        lp.e[i].peRed = s->r;
        lp.e[i].peGreen = s->g;
        lp.e[i].peBlue = s->b;
        if (variant == 2 && i >= 10 && i < 246) {
            lp.e[i].peRed = (BYTE)(i * 7 + 3);
            lp.e[i].peGreen = (BYTE)(i * 13 + 1);
            lp.e[i].peBlue = (BYTE)(i * 29 + 2);
        }
        lp.e[i].peFlags = (BYTE)(variant == 3 || i < 10 || i >= 246 ? 0 : PC_NOCOLLAPSE);
    }
    return (HPALETTE)gdi_new(CreatePalette((LOGPALETTE *)&lp));
}

int pal_init(HDC screen, HDC mdc, int force_fallback)
{
    static PALETTEENTRY pe[PC_N];
    pc_rgb statics[PC_STATIC], ht[PC_N];
    int bits = GetDeviceCaps(screen, BITSPIXEL) * GetDeviceCaps(screen, PLANES);
    int n = 0, i;
    if (active)
        pal_free();
    memdc = mdc;
    if (!(GetDeviceCaps(screen, RASTERCAPS) & RC_PALETTE) || GetDeviceCaps(screen, SIZEPALETTE) != PC_N
        || bits != 8) {
        log_line("palette: not a 256-colour palette display (%d bits); colours are RGB", bits);
        return 0;
    }
    if (GetSystemPaletteEntries(screen, 0, PC_N, pe) != PC_N) {
        log_line("palette: the system palette cannot be read; no identity palette");
        return 0;
    }
    entries_rgb(pe, statics, 10);
    entries_rgb(pe + 246, statics + 10, 10);
    if (!force_fallback) {
        HMODULE gdi = GetModuleHandleA("GDI32.DLL");
        halftone_fn f = gdi ? (halftone_fn)GetProcAddress(gdi, "CreateHalftonePalette") : 0;
        HPALETTE h = f ? (HPALETTE)gdi_new(f(screen)) : 0;
        if (h) {
            n = (int)GetPaletteEntries(h, 0, PC_N, pe);
            if (n == PC_N)
                entries_rgb(pe, ht, PC_N);
            gdi_delete(h);
        }
    }
    halftone_used = pc_identity(ident, n == PC_N ? ht : 0, n, statics);
    hpal = make_palette(ident, 0);
    probe = (HBITMAP)gdi_new(CreateCompatibleBitmap(screen, PC_N, 1));
    if (!hpal || !probe) {
        log_line("palette: the identity palette could not be created; colours are RGB");
        gdi_delete(hpal);
        gdi_delete(probe);
        hpal = 0;
        probe = 0;
        return 0;
    }
    mem_old = SelectPalette(memdc, hpal, TRUE);
    RealizePalette(memdc);
    memset(&ibmi, 0, sizeof(ibmi));
    ibmi.h.biSize = sizeof(BITMAPINFOHEADER);
    ibmi.h.biWidth = PC_N;
    ibmi.h.biHeight = 1;
    ibmi.h.biPlanes = 1;
    ibmi.h.biBitCount = 8;
    ibmi.h.biCompression = BI_RGB;
    ibmi.h.biClrUsed = PC_N;
    cbmi.h = ibmi.h;
    for (i = 0; i < PC_N; i++) {
        ibmi.idx[i] = (WORD)i;
        row[i] = (BYTE)i;
    }
    active = 1;
    verified = 0;
    bg = 0;
    memcpy(cur, ident, sizeof(cur));
    serial++;
    gen = ++gen_counter;
    pc_cache_reset(&cache);
    log_line("palette: identity palette from %s (%s), generation %lu",
             halftone_used ? "the halftone palette" : "the stand-in layout",
             force_fallback ? "fallback forced" : n == PC_N ? "CreateHalftonePalette" : "no halftone palette",
             gen);
    return 1;
}

/* the drawing palette p into the band's DC and the other memory DCs */
static void select_drawing(HPALETTE p)
{
    int i;
    SelectPalette(memdc, p, TRUE);
    RealizePalette(memdc);
    for (i = 0; i < PAL_MEMDCS; i++)
        if (extra[i]) {
            SelectPalette(extra[i], p, TRUE);
            RealizePalette(extra[i]);
        }
}

/* back to the identity palette as the drawing palette */
static void use_identity(void)
{
    if (!bg)
        return;
    select_drawing(hpal);
    gdi_delete(bgpal);
    bgpal = 0;
    bg = 0;
    memcpy(cur, ident, sizeof(cur));
    serial++;
    pc_cache_reset(&cache);
}

/* a palette of the current system colours as the drawing palette; kept if
 * the system colours have not changed since it was made */
static void use_background(void)
{
    static PALETTEENTRY pe[PC_N];
    pc_rgb sys[PC_N];
    HPALETTE p;
    HDC screen = GetDC(NULL);
    GetSystemPaletteEntries(screen, 0, PC_N, pe);
    ReleaseDC(NULL, screen);
    entries_rgb(pe, sys, PC_N);
    if (bg && !memcmp(sys, cur, sizeof(sys))) {
        st.bg_kept++;
        return;
    }
    p = make_palette(sys, 3);
    if (!p) {
        log_line("palette: no system-colour palette (out of GDI resources); colours may be stale");
        return;
    }
    select_drawing(p);
    gdi_delete(bgpal);           /* deselected from every DC above */
    bgpal = p;
    bg = 1;
    memcpy(cur, sys, sizeof(cur));
    serial++;
    pc_cache_reset(&cache);
    st.bg_built++;
}

void pal_free(void)
{
    int i;
    if (!active)
        return;
    use_identity();
    for (i = 0; i < PAL_MEMDCS; i++)
        pal_forget_memory(extra[i]);
    if (memdc)
        SelectPalette(memdc, mem_old ? mem_old : (HPALETTE)GetStockObject(DEFAULT_PALETTE), TRUE);
    gdi_delete(hpal);
    gdi_delete(probe);
    hpal = 0;
    probe = 0;
    mem_old = 0;
    active = verified = 0;
    gen = 0;
    pc_cache_reset(&cache);
}

int pal_active(void)
{
    return active;
}

COLORREF pal_color(int r, int g, int b)
{
    if (!active)
        return RGB(r, g, b);
    return PALETTEINDEX(pc_cache_get(&cache, cur, r, g, b));
}

int pal_verify(void)
{
    static PALETTEENTRY pe[PC_N];
    static BYTE raw[PC_N];
    pc_rgb sys[PC_N];
    HDC screen;
    HBITMAP old;
    POINT org;
    if (!active)
        return 0;
    screen = GetDC(NULL);
    GetSystemPaletteEntries(screen, 0, PC_N, pe);
    ReleaseDC(NULL, screen);
    entries_rgb(pe, sys, PC_N);
    if (bg) {
        /* the declared colours through the colour table: how many are exact */
        int i;
        for (i = 0; i < PC_N; i++) {
            cbmi.c[i].rgbRed = ident[i].r;
            cbmi.c[i].rgbGreen = ident[i].g;
            cbmi.c[i].rgbBlue = ident[i].b;
            cbmi.c[i].rgbReserved = 0;
        }
    }
    old = (HBITMAP)SelectObject(memdc, probe);
    SetViewportOrgEx(memdc, 0, 0, &org);
    SetDIBitsToDevice(memdc, 0, 0, PC_N, 1, 0, 0, 0, 1, row, bg ? (BITMAPINFO *)&cbmi : (BITMAPINFO *)&ibmi,
                      bg ? DIB_RGB_COLORS : DIB_PAL_COLORS);
    SetViewportOrgEx(memdc, org.x, org.y, NULL);
    SelectObject(memdc, old);
    if (GetBitmapBits(probe, PC_N, raw) != PC_N)
        memset(raw, 0, sizeof(raw));
    st.verifications++;
    st.same = pc_same_entries(ident, sys);
    st.ok = pc_correspond(ident, sys, raw, &st.strict);
    /* the index table only through the identity palette, never through the
       system-colour palette */
    verified = !bg && st.ok == PC_N;
    if (verified)
        st.verified_ok++;
    return verified;
}

int pal_realize(HWND w, int foreground)
{
    HDC dc;
    HPALETTE old;
    int was = verified, was_bg = bg;
    if (!active)
        return 0;
    if (foreground)
        use_identity();
    else
        use_background();
    dc = GetDC(w);
    old = SelectPalette(dc, bg ? bgpal : hpal, foreground ? FALSE : TRUE);
    st.mapped_last = (unsigned long)RealizePalette(dc);
    if (st.mapped_last)
        st.realized_changed++;
    SelectPalette(dc, old, TRUE);
    ReleaseDC(w, dc);
    RealizePalette(memdc);
    if (foreground)
        st.realized_fg++;
    else
        st.realized_bg++;
    pal_verify();
    if (was != verified || was_bg != bg)
        log_line("palette: %s realization, %s (%d of 256 declared colours exact, %d on their own entry)",
                 foreground ? "foreground" : "background",
                 verified ? "identity palette, index table in use"
                          : bg ? "system-colour palette, colour table" : "identity palette not verified, colour table",
                 st.ok, st.strict);
    return 1;
}

HPALETTE pal_paint_begin(HDC hdc)
{
    HPALETTE old;
    if (!active)
        return 0;
    old = SelectPalette(hdc, bg ? bgpal : hpal, bg ? TRUE : FALSE);
    RealizePalette(hdc);
    return old;
}

void pal_paint_end(HDC hdc, HPALETTE old)
{
    if (active && old)
        SelectPalette(hdc, old, TRUE);
}

void pal_select_memory(HDC dc)
{
    int i;
    if (!active || !dc)
        return;
    for (i = 0; i < PAL_MEMDCS; i++)
        if (!extra[i]) {
            extra[i] = dc;
            extra_old[i] = SelectPalette(dc, bg ? bgpal : hpal, TRUE);
            RealizePalette(dc);
            return;
        }
}

void pal_forget_memory(HDC dc)
{
    int i;
    if (!dc)
        return;
    for (i = 0; i < PAL_MEMDCS; i++)
        if (extra[i] == dc) {
            SelectPalette(dc, extra_old[i] ? extra_old[i] : (HPALETTE)GetStockObject(DEFAULT_PALETTE), TRUE);
            extra[i] = 0;
            extra_old[i] = 0;
        }
}

int pal_verified(void)
{
    return active && verified;
}

unsigned long pal_generation(void)
{
    return gen;
}

int pal_from_halftone(void)
{
    return halftone_used;
}

const pc_rgb *pal_entries(void)
{
    return ident;
}

const pc_rgb *pal_drawing_entries(void)
{
    return cur;
}

int pal_background(void)
{
    return active && bg;
}

unsigned long pal_serial(void)
{
    return serial;
}

const pal_stats *pal_get_stats(void)
{
    return &st;
}

const pc_cache *pal_get_cache(void)
{
    return &cache;
}

/* ------------------------------------------------------------------ tests */

int pal_test_draw(int table, const pc_rgb decl[PC_N], int *strict)
{
    static PALETTEENTRY pe[PC_N];
    static BYTE raw[PC_N];
    HDC screen;
    HBITMAP old;
    POINT org;
    int i, worst = 0, st_n = 0;
    if (!active)
        return -1;
    for (i = 0; i < PC_N; i++) {
        cbmi.c[i].rgbRed = decl[i].r;
        cbmi.c[i].rgbGreen = decl[i].g;
        cbmi.c[i].rgbBlue = decl[i].b;
        cbmi.c[i].rgbReserved = 0;
    }
    old = (HBITMAP)SelectObject(memdc, probe);
    SetViewportOrgEx(memdc, 0, 0, &org);
    SetDIBitsToDevice(memdc, 0, 0, PC_N, 1, 0, 0, 0, 1, row,
                      table == PC_TABLE_INDEX ? (BITMAPINFO *)&ibmi : (BITMAPINFO *)&cbmi,
                      table == PC_TABLE_INDEX ? DIB_PAL_COLORS : DIB_RGB_COLORS);
    SetViewportOrgEx(memdc, org.x, org.y, NULL);
    SelectObject(memdc, old);
    if (GetBitmapBits(probe, PC_N, raw) != PC_N)
        return -1;
    screen = GetDC(NULL);
    GetSystemPaletteEntries(screen, 0, PC_N, pe);
    ReleaseDC(NULL, screen);
    for (i = 0; i < PC_N; i++) {
        const PALETTEENTRY *s = &pe[raw[i]];
        int e = s->peRed - decl[i].r, k;
        if (e < 0)
            e = -e;
        k = s->peGreen - decl[i].g;
        if (k < 0)
            k = -k;
        if (k > e)
            e = k;
        k = s->peBlue - decl[i].b;
        if (k < 0)
            k = -k;
        if (k > e)
            e = k;
        if (e > worst)
            worst = e;
        st_n += raw[i] == i;
    }
    if (strict)
        *strict = st_n;
    return worst;
}

void pal_test_cache_reset(void)
{
    pc_cache_reset(&cache);
}

HPALETTE pal_test_handle(void)
{
    return active ? hpal : 0;
}

void pal_test_rebuild(void)
{
    if (bg)
        cur[0].r ^= 1;   /* differs from the system: the next background realization rebuilds */
}

static long sqd(const PALETTEENTRY *s, const pc_rgb *c)
{
    long dr = (long)s->peRed - c->r, dg = (long)s->peGreen - c->g, db = (long)s->peBlue - c->b;
    return dr * dr + dg * dg + db * db;
}

int pal_test_nearest(int table, const pc_rgb decl[PC_N], int *stale)
{
    static PALETTEENTRY pe[PC_N];
    static BYTE raw[PC_N];
    HDC screen;
    int i, k, best_n = 0, st_n = 0;
    if (pal_test_draw(table, decl, 0) < 0)
        return -1;
    /* the probe still holds what pal_test_draw drew */
    if (GetBitmapBits(probe, PC_N, raw) != PC_N)
        return -1;
    screen = GetDC(NULL);
    GetSystemPaletteEntries(screen, 0, PC_N, pe);
    ReleaseDC(NULL, screen);
    for (i = 0; i < PC_N; i++) {
        long shown = sqd(&pe[raw[i]], &decl[i]), best = shown;
        for (k = 0; k < PC_N; k++)
            if (sqd(&pe[k], &decl[i]) < best)
                best = sqd(&pe[k], &decl[i]);
        if (shown == best)
            best_n++;
        else if (raw[i] == i)
            st_n++;     /* kept its own entry although a closer colour exists */
    }
    if (stale)
        *stale = st_n;
    return best_n;
}

static HWND other;
static HPALETTE other_pal;

static LRESULT CALLBACK other_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

int pal_test_other(int on, HWND back)
{
    static int registered;
    if (!active)
        return 0;
    if (on && other)
        pal_test_other(0, 0);
    if (on) {
        WNDCLASSA wc;
        HDC dc;
        HPALETTE old;
        HINSTANCE inst = GetModuleHandleA(NULL);   /* every call, not only the first */
        if (!registered) {
            memset(&wc, 0, sizeof(wc));
            wc.lpfnWndProc = other_proc;
            wc.hInstance = inst;
            wc.lpszClassName = "SwPalOther";
            if (!RegisterClassA(&wc))
                return 0;
            registered = 1;
        }
        other_pal = make_palette(ident, on == 2 ? 1 : 2);
        other = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "SwPalOther", "", WS_POPUP | WS_VISIBLE,
                                GetSystemMetrics(SM_CXSCREEN) - 8, GetSystemMetrics(SM_CYSCREEN) - 8, 8, 8,
                                NULL, NULL, inst, NULL);
        if (!other || !other_pal) {
            pal_test_other(0, back);
            return 0;
        }
        SetForegroundWindow(other);
        dc = GetDC(other);
        old = SelectPalette(dc, other_pal, FALSE);
        RealizePalette(dc);
        SelectPalette(dc, old, TRUE);
        ReleaseDC(other, dc);
        return 1;
    }
    if (other)
        DestroyWindow(other);
    other = 0;
    gdi_delete(other_pal);
    other_pal = 0;
    if (back)
        SetForegroundWindow(back);
    return 1;
}
