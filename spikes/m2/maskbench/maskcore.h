/* Mask benchmark core (3.4a): pack parsing, coverage composition, dithering and the
 * test backgrounds. Portable C89, integer arithmetic only (486 baseline, D-064); used
 * by MASKBENCH.EXE and by the host test. Experimental: not part of the client. */
#ifndef MASKCORE_H
#define MASKCORE_H

typedef unsigned char mc_u8;
typedef unsigned short mc_u16;
typedef unsigned long mc_u32;

#define MC_MAX_ITEMS 64
#define MC_NAME 12

typedef struct {
    char name[MC_NAME + 1];
    int w, h;
    mc_u8 r, g, b, flags;           /* flags 1: single-coloured (a mask fits) */
    const mc_u8 *rgb555;            /* bottom-up DIB rows, 32-bit aligned */
    const mc_u8 *m1, *m2, *m4;      /* coverage masks, same layout, MSB first */
    mc_u8 *m2d;                     /* m2 dithered to 1 bit (made at load) */
} mc_item;

typedef struct {
    int count;
    mc_item item[MC_MAX_ITEMS];
} mc_pack;

/* Row stride in bytes of a w-pixel row at bpp bits, 32-bit aligned. */
mc_u32 mc_stride(int w, int bpp);

/* Parses a MASKS.PAK image of n bytes (kept by the caller). The dithered masks are
 * allocated with alloc. Returns 0 on success, -1 on a malformed pack. */
int mc_parse(mc_pack *p, const mc_u8 *data, mc_u32 n, void *(*alloc)(mc_u32));

/* Coverage of pixel x (0..w-1) in row r (0 = top) of a mask at bits per pixel. */
int mc_cov(const mc_u8 *mask, int w, int h, int bits, int x, int r);

/* Composes rows [r0, r1) of an item's mask (bits 1, 2 or 4) in colour (r, g, b) over
 * 32-bit BGRX pixels: dst points to the pixel of the item's top-left corner in row r0
 * of the destination, dst_step bytes from one destination row to the next (negative
 * for a bottom-up DIB). d = (d * (256 - w) + c * w) >> 8 with w = coverage * 256 / max. */
void mc_compose(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step);

/* The same over pixels of px bytes (4: BGRX, 3: BGR as in a 24-bit DIB). */
void mc_compose_px(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step, int px);

/* 16-bit pixels (little-endian words): MC_F555 x-r5-g5-b5, MC_F565 r5-g6-b5. Packing
 * truncates; unpacking replicates the top bits into the low ones (v << 3 | v >> 2). */
#define MC_F555 0
#define MC_F565 1
mc_u16 mc_pack16(int fmt, int r, int g, int b);
void mc_unpack16(int fmt, mc_u16 v, mc_u8 *r, mc_u8 *g, mc_u8 *b);

/* As mc_compose over 16-bit pixels of format fmt: a fully covered pixel takes the packed
 * colour; a partly covered one is unpacked, blended as in mc_compose and packed. */
void mc_compose16(const mc_item *it, int bits, int r0, int r1, mc_u8 *dst, long dst_step, int fmt);

/* 2x2 ordered dither of the 2-bpp mask into a 1-bpp mask, same layout: bit set where
 * coverage > {0, 2; 3, 1}[y % 2][x % 2] (rows from the top). */
void mc_dither(const mc_item *it, mc_u8 *out);

/* Background kinds of the study (same definitions as background() in extract.py),
 * at (x, y) of a cell w pixels wide. */
#define MC_BG_COUNT 5
extern const char *const mc_bg_name[MC_BG_COUNT];
void mc_bg_pixel(int kind, int x, int y, int w, mc_u8 *r, mc_u8 *g, mc_u8 *b);

#endif
