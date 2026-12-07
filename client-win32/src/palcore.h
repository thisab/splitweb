/* Splitweb Win32 client: 8-bit palette rules without Windows (ROADMAP 2.5e).
 *
 * The parts of palette management that need no GDI: the palettes the client
 * declares, nearest-colour lookup with a cache, the correspondence check of
 * a realized palette, and the choice between an index table and a colour
 * table for PAL8 images. pal.c applies them through GDI; tests/test_palcore.c
 * checks them on the build machine. C89, no allocation. */
#ifndef PALCORE_H
#define PALCORE_H

typedef struct pc_rgb {
    unsigned char r, g, b;
} pc_rgb;

#define PC_N 256          /* palette entries */
#define PC_STATIC 20      /* static colours: 0-9 and 246-255 */

/* The stand-in palette of the reference client (refclient/splitweb/
 * palette.py): 10 static colours, a 6x6x6 cube, 20 grays, 10 static colours.
 * With statics (20 entries: system 0-9, then 246-255) those replace the
 * reference values at the ends: the fallback identity layout. */
void pc_standin(pc_rgb out[PC_N], const pc_rgb *statics);

/* The identity palette to realize and declare: the halftone palette's
 * entries when there are 256 of them, with the system's statics at the ends;
 * otherwise the stand-in layout with the system's statics. Returns 1 if the
 * halftone entries were used, 0 for the fallback. */
int pc_identity(pc_rgb out[PC_N], const pc_rgb *halftone, int n_halftone, const pc_rgb statics[PC_STATIC]);

/* The first entry nearest to (r, g, b), by squared distance. */
int pc_nearest(const pc_rgb pal[PC_N], int r, int g, int b);

/* Colour lookups (solid fills and text at 8 bits), cached per colour for one
 * palette. The cache belongs to one palette generation: pc_cache_reset when
 * the palette changes. A full cache is cleared and refilled. */
#define PC_CACHE_SLOTS 512   /* power of two */
#define PC_CACHE_FILL  384   /* entries before a clear */
typedef struct pc_cache {
    unsigned long key[PC_CACHE_SLOTS];   /* 0x01RRGGBB; 0 = empty */
    unsigned char idx[PC_CACHE_SLOTS];
    unsigned n;
    unsigned long hits, misses, clears, resets;
} pc_cache;
void pc_cache_reset(pc_cache *c);
int pc_cache_get(pc_cache *c, const pc_rgb pal[PC_N], int r, int g, int b);

/* Correspondence of a realized palette, from a probe: the 256 indices drawn
 * through the index table and read back as raw device pixels (raw), and the
 * system palette (sys). Returns how many indices show their declared colour;
 * *strict counts those that landed on their own system entry. */
int pc_correspond(const pc_rgb decl[PC_N], const pc_rgb sys[PC_N], const unsigned char raw[PC_N], int *strict);

/* How many system entries equal the declared entry of the same index. */
int pc_same_entries(const pc_rgb decl[PC_N], const pc_rgb sys[PC_N]);

/* The table for PAL8 images. The index table only when the session declared
 * this generation's identity palette and its correspondence is verified;
 * otherwise the declared colours. */
#define PC_TABLE_COLOURS 0   /* DIB_RGB_COLORS with the declared colours */
#define PC_TABLE_INDEX   1   /* DIB_PAL_COLORS with indices 0-255 */
int pc_table(int session_identity, unsigned long session_gen, unsigned long palette_gen, int verified);

#endif
