/* Splitweb Win32 client: software stretching into transient strips (D7 E5, D-167).
 * Portable C89, no Windows, no floating point: the host tests run it as the
 * client does.
 *
 * A stretched image draw whose GDI stretch is expensive on this display
 * (RGB555 or PAL8 sources on a verified 16-bit 5-6-5 or 24-bit BGR band) is
 * built here, a few rows at a time, into one small strip already at the
 * destination size and in the band's format; the caller draws each strip 1:1.
 *
 * Sampling (nearest neighbour, pixel centre): destination offset d of a span
 * of dn pixels made from sn source pixels reads source pixel
 *     floor((2d + 1) * sn / (2 dn)).
 * d is the offset inside the image's whole destination rectangle, never
 * inside a clip, band, strip or dirty rectangle, so the same destination
 * pixel always reads the same source pixel however the draw is cut up.
 * With sn, dn <= SS_MAXDIM every intermediate value is below 2^31.
 *
 * Conversions: 5-bit channels widen by replication ((c << 3) | (c >> 2) to
 * 8 bits, (g << 1) | (g >> 4) to the 6-bit green), the intensity c / 31 of
 * PROTOCOL.md 4.2; bit 15 of an RGB555 word is ignored. PAL8 goes through a
 * 256-entry table made from the session palette. */
#ifndef SSTRETCH_H
#define SSTRETCH_H

#include "splitweb.h"

#define SS_MAXDIM       32767UL   /* source and destination width and height */
#define SS_MAXCOLS      4096UL    /* visible columns (the band's width) */
#define SS_STRIP_BYTES  8192UL    /* the strip (raised to one row of the band at 24 bits if wider) */
#define SS_LUT_BYTES    1024UL    /* 256 x 32-bit B G R 0, or 256 x 16-bit 5-6-5 */

/* source format to band format */
#define SS_555_565 1
#define SS_PAL_565 2
#define SS_555_888 3
#define SS_PAL_888 4

/* ss_plan_make results */
#define SS_OK        0
#define SS_NO_KIND   1   /* not one of the kinds above */
#define SS_NO_DIM    2   /* a size is 0 or above SS_MAXDIM */
#define SS_NO_RECT   3   /* the visible part is empty or not inside the destination */
#define SS_NO_COLS   4   /* wider than the workspace's column map */
#define SS_NO_STRIP  5   /* one strip row does not fit the workspace's strip */

/* workspace states */
#define SS_WS_NONE   0   /* not allocated; the next ss_ws_acquire tries once */
#define SS_WS_READY  1
#define SS_WS_FAILED 2   /* the allocation failed; no new attempt until ss_ws_release */

sw_u32 ss_map(sw_u32 d, sw_u32 sn, sw_u32 dn);
/* xmap[i] = ss_map(x0 + i, sn, dn) for i < n (x0 + n <= dn), one division then exact steps */
void ss_xmap(sw_u16 *xmap, sw_u32 x0, sw_u32 n, sw_u32 sn, sw_u32 dn);

sw_u32 ss_src_bits(int kind);                  /* 16 or 8 */
sw_u32 ss_dst_bytes(int kind);                 /* 2 or 3 */
sw_u32 ss_stride(sw_u32 n, sw_u32 bytes);      /* DWORD-aligned row of n pixels of 'bytes' bytes */

/* Entry i of a palette table for kind (SS_PAL_565: a 5-6-5 word by truncation, as the display's own
   conversion of solid colours; SS_PAL_888: a 32-bit word B | G << 8 | R << 16). lut holds SS_LUT_BYTES,
   aligned for sw_u32. */
void ss_lut_set(sw_u8 *lut, int kind, unsigned i, unsigned r, unsigned g, unsigned b);

/* One destination row of n pixels from the source row srow through xmap. drow must be 4-byte aligned
   (the 24-bit kinds store four pixels as three 32-bit words, little-endian). Writes exactly
   n * ss_dst_bytes(kind) bytes. */
void ss_row(const sw_u8 *srow, sw_u8 *drow, const sw_u16 *xmap, sw_u32 n, int kind, const sw_u8 *lut);

/* One draw, validated before anything is drawn. */
typedef struct ss_plan {
    int kind;
    sw_u32 iw, ih, dw, dh;      /* source size; the image's whole destination size */
    sw_u32 vx0, vy0, n, rows;   /* the visible part: offset inside the destination, width, height */
    sw_u32 sstride;             /* source row bytes (bottom-up rows) */
    sw_u32 dstride, srows;      /* strip row bytes, rows per strip */
} ss_plan;

int ss_plan_make(ss_plan *p, int kind, sw_u32 iw, sw_u32 ih, sw_u32 dw, sw_u32 dh,
                 sw_u32 vx0, sw_u32 vy0, sw_u32 n, sw_u32 rows, sw_u32 strip_bytes, sw_u32 cols);

/* The renderer's workspace: one block holding the palette table, the column map and the strip. */
typedef void *(*ss_alloc_fn)(void *user, sw_u32 bytes);
typedef void (*ss_free_fn)(void *user, void *p, sw_u32 bytes);

typedef struct ss_ws {
    int state;                  /* SS_WS_* */
    sw_u8 *block;
    sw_u32 bytes;
    sw_u8 *lut;                 /* SS_LUT_BYTES at the start of the block */
    sw_u16 *xmap;               /* cols entries */
    sw_u32 cols;
    sw_u8 *strip;               /* strip_bytes, 4-byte aligned */
    sw_u32 strip_bytes;
    unsigned long lut_serial;   /* the palette generation the table holds; 0: none */
    int lut_kind;
    unsigned long attempts, failures;
} ss_ws;

sw_u32 ss_ws_size(sw_u32 cols, sw_u32 strip_bytes);   /* 0 when out of range */
/* 1 when ready. In SS_WS_NONE it allocates once (cols visible columns, at least one row of cols at
   24 bits in the strip); in SS_WS_FAILED it returns 0 without trying. */
int ss_ws_acquire(ss_ws *w, sw_u32 cols, sw_u32 strip_bytes, ss_alloc_fn fa, void *user);
void ss_ws_release(ss_ws *w, ss_free_fn ff, void *user);   /* back to SS_WS_NONE */

/* The strips of one planned draw: the column map from the plan's offset, then strips of up to
   p->srows rows, bottom-up; emit(user, strip, y, nrows) receives each, y counted from the visible
   part's first row. src: the whole bottom-up image. Returns the number of strips. */
typedef void (*ss_emit_fn)(void *user, const sw_u8 *strip, sw_u32 y, sw_u32 nrows);
unsigned long ss_run(const ss_plan *p, ss_ws *w, const sw_u8 *src, ss_emit_fn emit, void *user);

#endif
