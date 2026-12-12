/* Internal declarations of the codec adapters (D-133). */
#ifndef SW_CODEC_H
#define SW_CODEC_H

#include "sw_internal.h"

/* The workspace (W) of one decode: every codec allocation is charged to the
 * account before it is made. nomem records a refusal, so that a failure
 * caused by memory is never taken for a data failure. */
typedef struct sw_ws {
    sw_mem *mem;              /* the W account (limit = the cap) */
    sw_allocator a;           /* its counted allocator */
    sw_u8 nomem;              /* an allocation was refused */
} sw_ws;

void sw_ws_init(sw_ws *w, sw_mem *mem);
/* NULL, with nomem set, when the account or the allocator refuses. */
void *sw_ws_alloc(sw_ws *w, sw_u32 n);
void sw_ws_free(sw_ws *w, void *p, sw_u32 n);
/* Bytes that can still be charged (no limit: 0xFFFFFFFF). */
sw_u32 sw_ws_left(const sw_ws *w);


/* The conversion of JPEG output (PROTOCOL.md 4.7): 8-bit r, g, b to the
 * session format, with zero padding. For PAL8, uses a prepared persistent
 * sw_pal8_map (D2) or the build-time stand-in LUT when available (0 bytes in
 * the workspace), falling back to a temporary 36 KiB lazy table in the
 * workspace only for standalone callers without a persistent map. */
typedef struct sw_conv {
    sw_u8 format;
    sw_u16 width;
    sw_u32 stride;
    const sw_u8 *palette;     /* r, g, b x palette_n */
    sw_u16 palette_n;
    const sw_u8 *lut;         /* 32 768-byte table (static, persistent or workspace) */
    sw_u8 *table;             /* writable table when filled != NULL */
    sw_u8 *filled;            /* 4 096-byte bitset when lazy, else NULL */
    sw_u8 *ws_buf;            /* temporary workspace allocation, or NULL */
    sw_u32 pal8_new;          /* new lazy LUT entries filled during this decode */
} sw_conv;

#ifndef SW_NO_CODECS
extern const sw_u8 sw_pal8_standin_rgb[768];
extern const sw_u8 sw_pal8_standin_lut[32768];
#endif

/* 0 when the workspace refuses a temporary PAL8 table. */
int sw_conv_open(sw_conv *c, sw_ws *ws, const sw_image_info *in, const sw_u8 *palette,
                 sw_u16 palette_n, sw_pal8_map *map);
void sw_conv_row(sw_conv *c, const sw_u8 *rgb, sw_u8 *dst);
/* Frees any temporary workspace table; a zeroed sw_conv is fine. */
void sw_conv_close(sw_conv *c, sw_ws *ws);
/* The PAL8 index of a 15-bit colour (r5 << 10 | g5 << 5 | b5) by the rule
 * of 4.7: nearest expanded entry, lowest index on a tie. */
sw_u8 sw_pal8_nearest(const sw_u8 *palette, sw_u16 palette_n, sw_u32 c15);

/* JPEG SIMD dispatch (D4, sw_jsimd.c, sw_cpu.c). sw_jsimd_select sets the decompressor's
 * SIMD support (cinfo: a j_decompress_ptr, just created) from mode and the CPU; returns 1
 * when the MMX routines are enabled. sw_cpu_mmx: 1 when the CPU reports MMX (only in the
 * OpenWatcom 32-bit MMX build; elsewhere 0). */
int sw_jsimd_select(void *cinfo, sw_u8 mode);
int sw_cpu_mmx(void);
/* Counts one call into an MMX routine for the decode of cinfo (sw_jpeg.c; sw_decode_result
 * .simd_calls): evidence that the MMX code ran, not only that it was enabled. */
void sw_jsimd_count(void *cinfo, unsigned routine);
/* Diagnostic and performance builds (D4 closure): by default every MMX wrapper counts its
 * call (diagnostic build: the client's "mmx N" evidence). A performance build defines
 * SW_SIMD_NOCOUNT (make COUNT=0): the wrappers then call the routines with no counting and
 * simd_calls stays 0; sw_simd_caps() reports SW_SIMD_CAP_COUNT only when counting is built. */
#ifdef SW_SIMD_NOCOUNT
#define SW_JSIMD_COUNT(cinfo, routine) ((void)(cinfo))
#else
#define SW_JSIMD_COUNT(cinfo, routine) sw_jsimd_count(cinfo, routine)
#endif

/* The adapters: called by sw_image_decode with a valid request. */
void sw_inflate_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);
void sw_jpeg_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);

#endif
