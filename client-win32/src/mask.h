/* Splitweb Win32 client: coverage masks (PROTOCOL.md 9.9, D-117).
 *
 * Direct-colour displays whose format is one of the four this client composes
 * in (maskpx.h) get a band that is a DIB section in that format; MASK1 and
 * MASK2 are composed into its pixels in software, full coverage with the
 * pixel this client's own solid fill gives (the "ink", read once per colour).
 * On a 256-colour palette display with the identity palette (pal.c) the band
 * stays the compatible bitmap, and MASK1 is drawn by GDI: StretchDIBits of
 * the 1-bit rows with ROP 0xE20746 and a brush of the same PALETTEINDEX
 * colour a fill uses; MASK2 is not offered there (D-103). Every other display
 * offers no mask feature.
 *
 * The module holds no memory of its own beyond static tables: masks are
 * drawn from the image sink's compact rows, with no expanded copy. */
#ifndef MASK_H
#define MASK_H

#include <windows.h>
#include "splitweb.h"
#include "maskpx.h"

/* from the client (draw.c, pal.c, test.c); stubs in the host test */
HGDIOBJ gdi_new(HGDIOBJ o);
void gdi_delete(HGDIOBJ o);
void log_line(const char *fmt, ...);
COLORREF pal_color(int r, int g, int b);
int pal_active(void);
unsigned long pal_serial(void);

#define MASK_CAP_1BPP 1   /* MASKS (feature 9) */
#define MASK_CAP_2BPP 2   /* MASKS_2BPP (feature 10) */

/* The band being drawn. */
typedef struct mask_band {
    HDC dc;           /* the band's memory DC, origin moved to the area */
    mp_u8 *bits;      /* its DIB section's pixels; NULL: the compatible bitmap */
    long stride;      /* bytes per row of the DIB section */
    int h;            /* rows of the DIB section (bottom-up) */
    int left, top;    /* viewport position of the band's pixel (0, 0) */
} mask_band;

typedef struct mask_stats {
    unsigned long drawn;        /* DRAW_MASK records drawn */
    unsigned long missing;      /* not held: nothing drawn (9.9.2) */
    unsigned long unsupported;  /* a format this display cannot draw (local fixtures) */
    unsigned long pixels;       /* mask pixels composed or blitted */
    unsigned long ink_hits, ink_misses, brushes;
} mask_stats;

/* Detects the display's format from probe pixels (screen: a screen DC) and
 * prepares the module. Returns the band format (MP_*; MP_NONE: the band is a
 * compatible bitmap). */
int mask_init(HDC screen);
/* Deletes everything mask_init and the drawing created. */
void mask_free(void);
/* The band for drawing: a DIB section in the detected format, or a
 * compatible bitmap (MP_NONE, or if the DIB section cannot be made). */
HBITMAP mask_band_create(HDC screen, int w, int h, mp_u8 **bits, long *stride);
int mask_kind(void);
/* MASK_CAP_* the renderer supports now. */
void mask_log_caps(const char *when);
int mask_caps(void);
/* 1 if a session with these enabled features (SW_FEATURE_BIT) can be drawn
 * by a renderer with caps; 0 means reconnect (6.5): a client never draws
 * MASK2 with fewer levels. */
int mask_session_ok(unsigned long features, int caps);
/* The ink of a colour in the band's format (direct colour only). */
const mp_ink *mask_ink(int r, int g, int b);
/* Draws a mask resource: pix its pixels in bottom-up layout (sw_paint_get;
 * NULL: not drawable, nothing drawn), d its device rectangle and v the part
 * to draw (within d, the clip and the band), in viewport coordinates. */
void mask_draw(const mask_band *band, const sw_image *im, const void *pix, const sw_drect *d,
               const sw_drect *v, int r, int g, int b);

const mask_stats *mask_get_stats(void);
/* GdiFlush where it exists: GDI's pending drawing reaches DIB pixels. */
void mask_flush(void);
/* Tests: caps as if the display allowed only these (-1: detected). */
void mask_test_force(int caps);
int mask_test_forced(void);

#endif
