/* Image decoding (PROTOCOL.md 9.4.2 step 4, 4.5-4.7; D-133): request checks,
 * the workspace account and the dispatch to the codec adapters. */
#include <string.h>
#include "sw_codec.h"

/* ------------------------------------------------------------ workspace */

void sw_ws_init(sw_ws *w, sw_mem *mem)
{
    w->mem = mem;
    sw_mem_allocator(mem, &w->a);
    w->nomem = 0;
}

void *sw_ws_alloc(sw_ws *w, sw_u32 n)
{
    void *p;
    if (n == 0 || (sw_u32)(sw_size)n != n) {
        w->nomem = 1;
        return 0;
    }
    p = w->a.alloc(w->a.user, (sw_size)n);
    if (!p)
        w->nomem = 1;
    return p;
}

void sw_ws_free(sw_ws *w, void *p, sw_u32 n)
{
    if (p)
        w->a.free(w->a.user, p, (sw_size)n);
}

sw_u32 sw_ws_left(const sw_ws *w)
{
    const sw_mem *m = w->mem;
    if (!m->limit)
        return 0xFFFFFFFFUL;
    return m->live >= m->limit ? 0 : m->limit - m->live;
}

/* -------------------------------------------------------------- request */

/* The decoded form has the layout of its registration (4.2, 9.9.1). */
static int layout_ok(const sw_image_info *in)
{
    sw_wide st = sw_image_data_size(in->width, 1, in->format);
    sw_wide ds = sw_image_data_size(in->width, in->height, in->format);
    return in->width && in->height && sw_resource_bpp(in->format) && !st.hi
           && st.lo == in->stride && !ds.hi && ds.lo == in->decoded_size;
}

static int req_valid(const sw_decode_req *q)
{
    const sw_image_info *in = q->info;
    if (!in || !q->read || !q->row || !q->ws || in->encoded_size == 0)
        return 0;
    if (in->codec == SW_CODEC_DEFLATE) {
        /* decoded_size bytes in rows of stride bytes, the last one possibly
           shorter: rows 0 .. ceil(decoded_size / stride) - 1 (= height when
           the layout is that of the registration) */
        if (in->stride == 0 || in->decoded_size == 0
            || (in->decoded_size - 1) / in->stride > 0xFFFFUL)
            return 0;
    } else if (!layout_ok(in)) {
        return 0;
    }
    if (in->codec == SW_CODEC_JPEG) {
        if (in->format != SW_PF_PAL8 && in->format != SW_PF_RGB555
            && in->format != SW_PF_RGB565 && in->format != SW_PF_RGB888)
            return 0;
        if (in->width > 4096)
            return 0;
        if (in->format == SW_PF_PAL8
            && (!q->palette || q->palette_n == 0 || q->palette_n > 256))
            return 0;
    }
    if (q->check_pal8 && (!layout_ok(in) || in->format != SW_PF_PAL8 || q->palette_n == 0
                          || q->palette_n > 256))
        return 0;
    return 1;
}

#ifndef SW_NO_CODECS
/* DEFLATE PAL8 (D-133, I1): every index below the palette count. */
static void check_pal8(const sw_decode_req *q, sw_decode_result *r)
{
    sw_u16 y, x;
    for (y = 0; y < q->info->height; y++) {
        const sw_u8 *p = q->row(q->row_user, y);
        for (x = 0; x < q->info->width; x++) {
            if (p[x] >= q->palette_n) {
                r->status = SW_DEC_FAILED;
                r->reason = SW_DR_PAL8_INDEX;
                r->x = x;
                r->y = y;
                return;
            }
        }
    }
}
#endif

int sw_image_decode(const sw_decode_req *req, sw_decode_result *res)
{
    sw_ws ws;
    memset(res, 0, sizeof(*res));
    if (!req || !req_valid(req)) {
        res->status = SW_DEC_PARAM;
        return res->status;
    }
    sw_ws_init(&ws, req->ws);
#ifdef SW_NO_CODECS
    res->status = SW_DEC_UNSUPPORTED;
#else
    if (req->info->codec == SW_CODEC_DEFLATE) {
        sw_inflate_decode(req, &ws, res);
        if (res->status == SW_DEC_OK && req->check_pal8)
            check_pal8(req, res);
    } else if (req->info->codec == SW_CODEC_JPEG) {
        sw_jpeg_decode(req, &ws, res);
    } else {
        res->status = SW_DEC_UNSUPPORTED;
    }
#endif
    return res->status;
}
