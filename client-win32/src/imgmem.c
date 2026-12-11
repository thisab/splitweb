/* Splitweb Win32 client: image storage in bottom-up DIB layout (C2f). */
#include <string.h>
#include "imgmem.h"

/* The layout is usable when decoded_size is exactly stride x height (the
   library refuses the image otherwise, 4.2, 9.4.2). */
static int layout_ok(const sw_image_info *info)
{
    return info->stride != 0 && info->height != 0
           && info->decoded_size / info->stride == info->height
           && info->decoded_size % info->stride == 0;
}

sw_u8 *im_row(void *block, const sw_image_info *info, sw_u32 y)
{
    if (!block || !layout_ok(info) || y >= info->height)
        return 0;
    return (sw_u8 *)block + (info->height - 1 - y) * info->stride;
}

static sw_u32 block_size(const sw_image_info *info)
{
    return info->codec == SW_CODEC_RAW ? info->decoded_size : info->encoded_size;
}

static sw_u32 charge(const im_env *e, sw_u32 n)
{
    if (!e->granule)
        return 0;
    return (n + e->granule - 1) / e->granule * e->granule + e->overhead;
}

static void *sink_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    im_env *e = (im_env *)user;
    void *b;
    if (info->codec == SW_CODEC_RAW && !layout_ok(info))
        return 0;
    b = mem->alloc(mem->user, (sw_size)block_size(info));
    if (b) {
        e->blocks++;
        e->block_bytes += block_size(info);
        e->charged += charge(e, block_size(info));
    }
    return b;
}

static void sink_write(void *user, void *image, const sw_image_info *info, sw_u32 offset,
                       const sw_u8 *p, sw_u32 n)
{
    im_env *e = (im_env *)user;
    sw_u32 size = block_size(info);
    if (offset > size || n > size - offset) {
        e->bad_spans++;              /* never from the library: it stops at encoded_size */
        return;
    }
    if (info->codec != SW_CODEC_RAW) {
        memcpy((sw_u8 *)image + offset, p, (size_t)n);
        return;
    }
    /* RAW: split at row ends, each row to its bottom-up place */
    while (n) {
        sw_u32 y = offset / info->stride, x = offset % info->stride, m = info->stride - x;
        if (m > n)
            m = n;
        memcpy(im_row(image, info, y) + x, p, (size_t)m);
        offset += m;
        p += m;
        n -= m;
    }
}

static const sw_u8 *sink_read(void *user, void *image, const sw_image_info *info, sw_u32 offset,
                              sw_u32 *n)
{
    sw_u32 size = block_size(info);
    (void)user;
    if (offset >= size) {
        *n = 0;
        return 0;
    }
    if (info->codec != SW_CODEC_RAW) {
        *n = size - offset;
        return (const sw_u8 *)image + offset;
    }
    /* RAW: contiguous only to the end of the row */
    *n = info->stride - offset % info->stride;
    return im_row(image, info, offset / info->stride) + offset % info->stride;
}

static void sink_destroy(void *user, const sw_allocator *mem, void *image, const sw_image_info *info)
{
    im_env *e = (im_env *)user;
    if (!image)
        return;
    mem->free(mem->user, image, (sw_size)block_size(info));
    e->blocks--;
    e->block_bytes -= block_size(info);
    e->charged -= charge(e, block_size(info));
}

void im_sink(im_env *env, sw_image_sink *sink)
{
    sink->create = sink_create;
    sink->write = sink_write;
    sink->read = sink_read;
    sink->destroy = sink_destroy;
    sink->user = env;
}

/* ------------------------------------------------------- decoded copies */

static void *copy_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    im_env *e = (im_env *)user;
    void *b;
    if (!layout_ok(info))
        return 0;
    if (e->guard && info->decoded_size >= e->guard_min
        && !e->guard(e->guard_user, info->decoded_size)) {
        e->guard_refusals++;
        return 0;
    }
    if (e->fail_next) {
        e->fail_next--;
        e->forced++;
        return 0;
    }
    b = mem->alloc(mem->user, (sw_size)info->decoded_size);
    if (!b) {
        e->copy_refusals++;
        return 0;
    }
    e->copy_bytes += info->decoded_size;
    e->charged += charge(e, info->decoded_size);
    e->copies++;
    e->copies_made++;
    e->last = b;
    return b;
}

static sw_u8 *copy_row(void *user, void *copy, const sw_image_info *info, sw_u16 y)
{
    (void)user;
    return im_row(copy, info, y);
}

static void copy_destroy(void *user, const sw_allocator *mem, void *copy, const sw_image_info *info)
{
    im_env *e = (im_env *)user;
    if (!copy)
        return;
    mem->free(mem->user, copy, (sw_size)info->decoded_size);
    e->copy_bytes -= info->decoded_size;
    e->charged -= charge(e, info->decoded_size);
    e->copies--;
    if (e->last == copy)
        e->last = 0;
}

static void copy_decoding(void *user, const sw_image_info *info)
{
    im_env *e = (im_env *)user;
    if (e->decoding)
        e->decoding(e->decoding_user, info);    /* it may still read the previous copy */
    e->last = 0;
}

void im_copy_ops(im_env *env, sw_copy_ops *ops)
{
    ops->create = copy_create;
    ops->row = copy_row;
    ops->destroy = copy_destroy;
    ops->decoding = copy_decoding;
    ops->user = env;
}
