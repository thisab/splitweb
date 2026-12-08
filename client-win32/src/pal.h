/* Splitweb Win32 client: the 8-bit identity palette (ROADMAP 2.5e, D-108).
 *
 * On a 256-colour palette display the client realizes an identity palette
 * (docs/clients/win32.md), declares its colours for PAL8, and draws PAL8
 * images with an index table only while a probe shows that every index still
 * shows its declared colour; otherwise with a colour table. Solid colours go
 * through PALETTEINDEX, cached per colour. On other displays nothing here is
 * active and colours stay plain RGB. */
#ifndef PAL_H
#define PAL_H

#include <windows.h>
#include "palcore.h"

/* from the client (draw.c, test.c); stubs in the host test */
HGDIOBJ gdi_new(HGDIOBJ o);
void gdi_delete(HGDIOBJ o);
void log_line(const char *fmt, ...);

typedef struct pal_stats {
    unsigned long realized_fg, realized_bg, verifications, verified_ok, changes_seen;
    int same, ok, strict;        /* last verification: system entries equal,
                                    indices showing their colour, on their own entry */
    unsigned long mapped_last;   /* entries the last window realization mapped */
    unsigned long realized_changed; /* realizations that mapped entries */
    unsigned long bg_built, bg_kept;  /* system-colour palettes made, and kept unchanged */
} pal_stats;

/* Creates the identity palette if the screen is a 256-colour palette device,
 * and selects it into memdc (the band's DC). force_fallback: the stand-in
 * layout even where CreateHalftonePalette exists (tests). 1 if active. */
int pal_init(HDC screen, HDC memdc, int force_fallback);
/* Deselects and deletes everything pal_init created. */
void pal_free(void);
int pal_active(void);

/* A solid colour for a DC holding the palette: PALETTEINDEX of the nearest
 * entry when active, RGB otherwise. */
COLORREF pal_color(int r, int g, int b);

/* Foreground: selects the identity palette into the drawing DCs, realizes it
 * through a DC of window w and verifies the correspondence. Background: the
 * drawing DCs get a palette of the current system colours (D-110). 1 if
 * active. */
int pal_realize(HWND w, int foreground);
/* For a paint: selects and realizes the palette in hdc; returns the palette
 * to select back before EndPaint (NULL: nothing selected). */
HPALETTE pal_paint_begin(HDC hdc);
void pal_paint_end(HDC hdc, HPALETTE old);
/* Another memory DC whose pixels must match the band's (the test shadow). */
void pal_select_memory(HDC dc);
void pal_forget_memory(HDC dc);

/* Draws indices 0-255 through the probe and verifies (pal_realize calls it). */
int pal_verify(void);
int pal_verified(void);
unsigned long pal_generation(void);   /* changes with every pal_init; 0 inactive */
int pal_from_halftone(void);
const pc_rgb *pal_entries(void);      /* the identity palette's colours (declared) */
const pc_rgb *pal_drawing_entries(void); /* the drawing palette's colours */
int pal_background(void);             /* the system-colour palette is in use */
unsigned long pal_serial(void);       /* changes whenever the drawing palette changes */
const pal_stats *pal_get_stats(void);
const pc_cache *pal_get_cache(void);

/* Tests: draw the 256 indices with the given table (PC_TABLE_*) and the
 * colours declared (decl), read them back, and give the largest channel error
 * against decl; *strict = indices on their own system entry. -1: not possible. */
int pal_test_draw(int table, const pc_rgb decl[PC_N], int *strict);
/* Tests: another window realizes a palette in the foreground: on = 1 with
 * other colours in entries 10-245, 2 with the same colours in another order;
 * 0: it goes away and back gets the foreground. */
int pal_test_other(int on, HWND back);
/* Tests: draw the indices with that table and count those showing the
 * nearest system colour to their declared colour; *stale = those still on
 * their own entry although a closer colour exists. -1: not possible. */
int pal_test_nearest(int table, const pc_rgb decl[PC_N], int *stale);
/* Tests: empty the lookup cache (a cold start). */
void pal_test_cache_reset(void);
/* Tests (2.5e diagnosis): the identity palette object. */
HPALETTE pal_test_handle(void);
/* Tests: make the next background realization build a new palette. */
void pal_test_rebuild(void);

#endif
