/* Host test of src/pal.c against the palette display mock (tests/palmock):
 * realization, verification, activation and palette changes, the generation
 * rule, the fallback layout, the lookup cache and GDI object balance (D-108).
 * The frame procedure below handles the palette messages as src/main.c does. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "pal.h"

static int fails, checks;
static long gdi_live;
static int repaints;
static int deaf;      /* the frame ignores WM_PALETTECHANGED (to see the stale mapping) */
static HWND frame;

HGDIOBJ gdi_new(HGDIOBJ o)
{
    if (o)
        gdi_live++;
    return o;
}

void gdi_delete(HGDIOBJ o)
{
    if (o && DeleteObject(o))
        gdi_live--;
}

void log_line(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  log: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        printf("FAIL: %s\n", what);
    }
}

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_QUERYNEWPALETTE && pal_active()) {
        pal_realize(h, 1);
        repaints++;
        return TRUE;
    }
    if (m == WM_PALETTECHANGED && pal_active() && (HWND)w != h && !deaf) {
        pal_realize(h, 0);
        repaints++;
    }
    return 0;
}

/* The table draw.c would use for a session that declared generation g. */
static int table_for(unsigned long g)
{
    return pc_table(1, g, pal_generation(), pal_verified());
}

int main(void)
{
    WNDCLASSA wc;
    HDC screen, mem;
    HBITMAP band, old;
    pc_rgb decl1[PC_N];
    const pal_stats *st;
    const pc_cache *c;
    unsigned long g1, g2;
    int strict, err, i, rep0;

    /* 16 bits: nothing active, colours stay RGB, no GDI object */
    mock_bpp = 16;
    mock_reset();
    screen = GetDC(0);
    mem = CreateCompatibleDC(screen);
    check(pal_init(screen, mem, 0) == 0, "16 bits: inactive");
    check(!pal_active() && pal_color(1, 2, 3) == RGB(1, 2, 3), "16 bits: RGB colours");
    check(pal_generation() == 0 && !pal_verified(), "16 bits: no generation, not verified");
    check(pal_test_draw(PC_TABLE_INDEX, pal_entries(), &strict) == -1, "16 bits: no probe");
    check(gdi_live == 0, "16 bits: no GDI objects");
    pal_free();
    DeleteDC(mem);
    ReleaseDC(0, screen);

    /* 8 bits, halftone available */
    mock_bpp = 8;
    mock_reset();
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = frame_proc;
    wc.lpszClassName = "SwFrame";
    RegisterClassA(&wc);
    frame = CreateWindowExA(0, "SwFrame", "", 0, 0, 0, 640, 480, 0, 0, 0, 0);
    screen = GetDC(0);
    mem = CreateCompatibleDC(screen);
    band = CreateCompatibleBitmap(screen, 64, 16);
    old = (HBITMAP)SelectObject(mem, band);
    check(pal_init(screen, mem, 0) == 1 && pal_active() && pal_from_halftone(), "8 bits: identity from the halftone");
    g1 = pal_generation();
    check(g1 != 0, "8 bits: a generation");
    check(gdi_live == 2, "8 bits: palette and probe held, halftone deleted");
    check(!pal_verified(), "8 bits: not verified before realization");
    check(table_for(g1) == PC_TABLE_COLOURS, "before activation: colour table");

    /* activation: WM_QUERYNEWPALETTE realizes in the foreground */
    rep0 = repaints;
    SetForegroundWindow(frame);
    st = pal_get_stats();
    check(repaints == rep0 + 1 && st->realized_fg == 1, "activation: realized in the foreground, repaint");
    check(pal_verified() && st->ok == 256 && st->strict == 256 && st->same == 256,
          "activation: index i on system entry i, all 256 colours");
    check(table_for(g1) == PC_TABLE_INDEX, "activation: index table");
    memcpy(decl1, pal_entries(), sizeof(decl1));
    err = pal_test_draw(PC_TABLE_INDEX, decl1, &strict);
    check(err == 0 && strict == 256, "activation: index table exact");
    err = pal_test_draw(PC_TABLE_COLOURS, decl1, &strict);
    check(err == 0, "activation: colour table exact");

    /* solid colours: palette indices, cached, nearest entry */
    c = pal_get_cache();
    check(pal_color(0, 0, 0) == PALETTEINDEX(0), "colour: black is index 0");
    check(pal_color(decl1[100].r, decl1[100].g, decl1[100].b)
              == PALETTEINDEX(pc_nearest(decl1, decl1[100].r, decl1[100].g, decl1[100].b)),
          "colour: an entry's colour gives the first entry of that colour");
    for (i = 0; i < 1000; i++)
        pal_color(i % 50, 0, 255 - i % 50);
    check(c->misses == 52 && c->hits == 950, "colour: cache misses once per colour");

    /* Windows 98 as observed: a background realization without UnrealizeObject
       keeps the old mapping; every index stays on its own entry, which now
       holds the other window's colour (20 of 256 right: the statics) */
    deaf = 1;
    check(pal_test_other(1, frame), "stale: other window created");
    check(RealizePalette(mem) == 0, "stale: a realization without UnrealizeObject maps nothing");
    pal_verify();
    check(st->strict == 256 && st->ok == 20, "stale: indices on their own entries, 20 colours right");
    err = pal_test_draw(PC_TABLE_COLOURS, decl1, &strict);
    /* the hardware also kept all 256 on their own entries with the colour
       table; the mock sends duplicate colours to the first equal entry */
    check(err == 255, "stale: the colour table goes through the same stale mapping");
    {
        int stale = 0;
        pal_test_nearest(PC_TABLE_COLOURS, decl1, &stale);
        check(stale > 0, "stale: the nearest check reports the stale indices");
    }
    deaf = 0;
    pal_test_other(0, frame);
    check(pal_verified(), "stale: reactivation restores the identity");

    /* another window realizes other colours: background, not verified */
    rep0 = repaints;
    check(pal_test_other(1, frame), "other colours: window created");
    check(repaints == rep0 + 1 && st->realized_bg == 1, "other colours: WM_PALETTECHANGED, background realization");
    check(!pal_verified() && st->ok < 256, "other colours: correspondence lost");
    check(table_for(g1) == PC_TABLE_COLOURS, "other colours: colour table");
    err = pal_test_draw(PC_TABLE_COLOURS, decl1, &strict);
    check(err > 0 && err < 255, "other colours: nearest colours, not the stale ones");
    check(strict < 256, "other colours: indices remapped (no stale index)");
    {
        int e2, s2;
        e2 = pal_test_draw(PC_TABLE_INDEX, decl1, &s2);
        check(e2 == err && s2 == strict, "other colours: index and colour tables give the same remapped colours");
    }
    {
        int stale = -1, nb = pal_test_nearest(PC_TABLE_COLOURS, decl1, &stale);
        check(nb == 256 && stale == 0, "other colours: every index shows the nearest available colour, none stale");
    }
    {
        /* the colour table shows, for every index, the nearest system colour */
        const PALETTEENTRY *sys = mock_system_palette();
        pc_rgb s[PC_N];
        const BYTE *raw;
        int bad = 0;
        for (i = 0; i < PC_N; i++) {
            s[i].r = sys[i].peRed;
            s[i].g = sys[i].peGreen;
            s[i].b = sys[i].peBlue;
        }
        /* draw again into the band to read the pixels from the mock */
        {
            static struct {
                BITMAPINFOHEADER h;
                RGBQUAD q[PC_N];
            } b;
            static BYTE row[PC_N];
            HBITMAP wide = CreateCompatibleBitmap(screen, PC_N, 1), was;
            memset(&b, 0, sizeof(b));
            b.h.biWidth = PC_N;
            b.h.biHeight = 1;
            b.h.biBitCount = 8;
            for (i = 0; i < PC_N; i++) {
                row[i] = (BYTE)i;
                b.q[i].rgbRed = decl1[i].r;
                b.q[i].rgbGreen = decl1[i].g;
                b.q[i].rgbBlue = decl1[i].b;
            }
            was = (HBITMAP)SelectObject(mem, wide);
            SetDIBitsToDevice(mem, 0, 0, PC_N, 1, 0, 0, 0, 1, row, (BITMAPINFO *)&b, DIB_RGB_COLORS);
            SelectObject(mem, was);
            raw = mock_bits(wide);
            for (i = 0; i < PC_N; i++) {
                int k = pc_nearest(s, decl1[i].r, decl1[i].g, decl1[i].b);
                if (s[raw[i]].r != s[k].r || s[raw[i]].g != s[k].g || s[raw[i]].b != s[k].b)
                    bad++;
            }
            DeleteObject(wide);
        }
        check(bad == 0, "other colours: colour table gives the nearest system colour");
    }

    /* back in the foreground: identity again */
    rep0 = repaints;
    check(pal_test_other(0, frame), "other colours: window gone");
    check(repaints == rep0 + 1 && pal_verified() && table_for(g1) == PC_TABLE_INDEX,
          "reactivation: verified, index table back");

    /* the same colours in another order: still verified (exact mapping) */
    check(pal_test_other(2, frame), "rearranged: window created");
    check(pal_verified() && st->strict < 256 && st->ok == 256,
          "rearranged: every index still shows its colour, not on its own entry");
    err = pal_test_draw(PC_TABLE_INDEX, decl1, &strict);
    check(err == 0, "rearranged: index table exact");
    check(pal_test_other(0, frame) && pal_verified() && st->strict == 256, "rearranged: identity again");

    /* a new generation (fallback layout): a session that declared the old
       palette must not use the index table */
    check(pal_init(screen, mem, 1) == 1 && !pal_from_halftone(), "fallback: stand-in layout");
    g2 = pal_generation();
    check(g2 != g1, "fallback: new generation");
    check(c->n == 0 && c->resets >= 2, "fallback: lookup cache reset");
    pal_realize(frame, 1);
    check(pal_verified(), "fallback: verified in the foreground");
    check(table_for(g1) == PC_TABLE_COLOURS, "fallback: old session uses the colour table");
    check(table_for(g2) == PC_TABLE_INDEX, "fallback: new session uses the index table");
    err = pal_test_draw(PC_TABLE_INDEX, decl1, &strict);
    check(err > 0, "fallback: the index table would show the new palette's colours for the old session");
    check(gdi_live == 2, "fallback: the old palette and probe deleted");
    check(pal_init(screen, mem, 0) == 1 && pal_from_halftone(), "halftone again");
    pal_realize(frame, 1);
    check(pal_verified(), "halftone again: verified");

    /* no halftone exported: the fallback layout, verified too */
    pal_free();
    mock_no_halftone = 1;
    check(pal_init(screen, mem, 0) == 1 && !pal_from_halftone(), "no CreateHalftonePalette: stand-in layout");
    pal_realize(frame, 1);
    check(pal_verified(), "no CreateHalftonePalette: verified");
    mock_no_halftone = 0;

    /* a second memory DC (the shadow) and release */
    {
        HDC sh = CreateCompatibleDC(screen);
        pal_select_memory(sh);
        pal_free();
        check(gdi_live == 0, "release: no GDI object left (palette deselected from both DCs)");
        DeleteDC(sh);
    }
    check(!pal_active() && pal_color(9, 8, 7) == RGB(9, 8, 7), "release: RGB colours again");

    (void)old;
    DeleteDC(mem);
    DeleteObject(band);
    ReleaseDC(0, screen);
    check(mock_live_dcs == 0, "DCs released");
    printf("pal: %d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
