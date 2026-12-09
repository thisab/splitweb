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


/* The adapters: called by sw_image_decode with a valid request. */
void sw_inflate_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);
void sw_jpeg_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r);

#endif
