/* Splitweb Win32 client: image storage in bottom-up DIB layout (C2f, D-135 F1).
 *
 * Portable (no windows.h): the host tests build it as it is. Every block comes
 * from the session's accounting allocator, so the library charges it (D-131,
 * D-134); nothing here is a GDI object.
 * - RAW images (pixels and masks): one block of decoded_size bytes, row y of
 *   the image at (height - 1 - y) x stride, drawn as a DIB with a positive
 *   height (D-035, D-067).
 * - DEFLATE and JPEG images: one block of encoded_size bytes, in order.
 * - Decoded copies (L1, sw_copy_ops): one block of decoded_size bytes in the
 *   RAW layout; the decoders write each row in place through row(). */
#ifndef IMGMEM_H
#define IMGMEM_H

#include "splitweb.h"

typedef struct im_env {
    /* swap guard (IMAGES.md 4.8): called before a copy of guard_min bytes or
       more is allocated; 0 refuses it (a memory failure). NULL: none. */
    int (*guard)(void *user, sw_u32 size);
    void *guard_user;
    sw_u32 guard_min;
    /* optional: before each decode (wait cursor, status strip) */
    void (*decoding)(void *user, const sw_image_info *info);
    void *decoding_user;
    /* forced failures (the imgfail script command): the next fail_next copy
       creations fail as a heap refusal would */
    unsigned long fail_next;
    /* the library's charge model (granule, overhead per block), for the
       charged totals; 0: not counted */
    sw_u32 granule, overhead;
    /* counters (diagnostics) */
    unsigned long blocks, copies, copies_made, guard_refusals, copy_refusals, forced, bad_spans;
    sw_u32 block_bytes, copy_bytes;     /* requested, live */
    sw_u32 charged;                     /* charged as the library charges them, live */
    void *last;                         /* the copy of the decode in progress or just done (perf.c) */
} im_env;

/* The sink and the copy operations with user = env. */
void im_sink(im_env *env, sw_image_sink *sink);
void im_copy_ops(im_env *env, sw_copy_ops *ops);

/* Row y (0 = top) of a block in the bottom-up layout; NULL if out of range. */
sw_u8 *im_row(void *block, const sw_image_info *info, sw_u32 y);

#endif
