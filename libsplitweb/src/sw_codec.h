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
 * session format, with zero padding. PAL8 uses a 32 768-entry table of the
 * 15-bit colour, filled on demand (with a 4 KiB bitset of filled entries),
 * charged to the workspace. */
typedef struct sw_conv {
    sw_u8 format;
    sw_u16 width;
    sw_u32 stride;
    const sw_u8 *palette;     /* r, g, b x palette_n */
    sw_u16 palette_n;
    sw_u8 *table, *filled;
} sw_conv;

/* 0 when the workspace refuses the PAL8 table. */
int sw_conv_open(sw_conv *c, sw_ws *ws, const sw_image_info *in, const sw_u8 *palette,
                 sw_u16 palette_n);
void sw_conv_row(sw_conv *c, const sw_u8 *rgb, sw_u8 *dst);
/* Frees the table; a zeroed sw_conv is fine. */
void sw_conv_close(sw_conv *c, sw_ws *ws);
/* The PAL8 index of a 15-bit colour (r5 << 10 | g5 << 5 | b5) by the rule
 * of 4.7: nearest expanded entry, lowest index on a tie. */
sw_u8 sw_pal8_nearest(const sw_u8 *palette, sw_u16 palette_n, sw_u32 c15);

/* The adapters: called by sw_image_decode with a valid request. */
void sw_inflate_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);
void sw_jpeg_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);

#endif
