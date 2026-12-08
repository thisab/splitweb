/* Splitweb Win32 client: coverage-mask composition in the display's own pixel
 * format (PROTOCOL.md 9.9, D-117). Portable C89, no Windows: the host tests
 * run it as the client does.
 *
 * The band of a direct-colour display is a DIB section in the format the
 * display itself uses (MASK_STUDY.md 15): 16-bit 5-5-5 or 5-6-5, 24-bit BGR or
 * 32-bit BGRX, detected from probe pixels, not from the bit count. A mask is
 * composed straight into the band's pixels:
 * - coverage 0: the pixel is not touched;
 * - full coverage: the pixel becomes the "ink", the bytes this client's own
 *   solid fill of the colour leaves in a pixel of that format (rule 2);
 * - MASK2 coverage 1 and 2: each channel level q of the pixel is widened to
 *   8 bits, the reference value R computed, and R quantized back to the
 *   format's levels (rule 3): the level stored is q_ref itself.
 * Integer arithmetic only: the client is built for the 486 without x87 use. */
#ifndef MASKPX_H
#define MASKPX_H

#define MP_NONE   0   /* no direct-colour format this client composes in */
#define MP_555    1   /* 16-bit, x-5-5-5 */
#define MP_565    2   /* 16-bit, 5-6-5 */
#define MP_BGR24  3   /* 24-bit, B G R bytes */
#define MP_BGRX32 4   /* 32-bit, B G R X bytes */

#define MP_MASK1  8   /* the protocol's coverage formats (9.9.1) */
#define MP_MASK2  9

typedef unsigned char mp_u8;
typedef unsigned long mp_u32;

/* A colour prepared for one format. */
typedef struct mp_ink {
    mp_u8 r, g, b;
    mp_u8 kind;           /* MP_* */
    mp_u8 full[4];        /* the pixel of a solid fill of (r, g, b) */
    mp_u8 lut[2][3][64];  /* 16-bit formats: level of each channel for coverage
                             1 and 2, by destination level */
    unsigned vc[2][3];    /* 24 and 32 bits: v x c for coverage 1 and 2 */
} mp_ink;

/* Bytes per pixel of a format (0 for MP_NONE). */
int mp_bytes(int kind);
const char *mp_name(int kind);

/* The format of a display from its bit count and the raw bytes a compatible
 * bitmap holds for four probe pixels drawn red (255,0,0), green (0,255,0),
 * blue (0,0,255) and white, in that order at the start of row 0 (as
 * GetBitmapBits returns them). MP_NONE if none of the four formats. */
int mp_classify(int bits, const mp_u8 *raw);

/* Channel levels (0 .. 2^n - 1) of a pixel, and the pixel of given levels.
 * mp_pack keeps the bits that are not channels (5-5-5 bit 15, the X byte)
 * from *p. */
void mp_unpack(int kind, const mp_u8 *p, int q[3]);
void mp_pack(int kind, mp_u8 *p, const int q[3]);
/* Bits of each channel (5, 6 or 8). */
int mp_channel_bits(int kind, int ch);

/* An n-bit level widened to 8 bits as 4.2 reads it: round(q x 255 / (2^n - 1));
 * and R quantized to n bits: floor(R x (2^n - 1) / 255 + 1/2) (9.9.5). */
int mp_widen(int bits, int q);
int mp_quantize(int bits, int r);

/* Prepares ink for a format: full holds the solid-fill pixel the caller
 * read from the device (rule 2), r, g, b the mask colour. */
void mp_ink_prepare(mp_ink *ink, int kind, int r, int g, int b, const mp_u8 *full);

/* Composes n pixels of one mask row into dst (n pixels of the ink's format):
 * mask row "mrow" (the row's first byte), format MP_MASK1 or MP_MASK2,
 * starting at mask column mx. */
void mp_compose(const mp_ink *ink, mp_u8 *dst, const mp_u8 *mrow, int format, mp_u32 mx, int n);

/* The coverage value of pixel x of a mask row (9.9.1). */
int mp_value(const mp_u8 *mrow, int format, mp_u32 x);

/* Checks one composed pixel: before and after are the destination pixel
 * before and after the mask, v its coverage value. Rule 1 (v = 0: unchanged,
 * bit for bit), rule 2 (full: the ink's fill pixel) and rule 3 (each channel
 * within one level of q_ref, computed here from the definition). Returns the
 * largest level error found, 0 for exact, or 99 if a rule 1 or 2 pixel
 * differs. */
int mp_check(const mp_ink *ink, int format, int v, const mp_u8 *before, const mp_u8 *after);

#endif
