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

static int req_valid(const sw_decode_req *q)
{
    const sw_image_info *in = q->info;
    sw_wide st, ds;
    if (!in || !q->read || !q->row || !q->ws || in->width == 0 || in->height == 0)
        return 0;
    if (!sw_resource_bpp(in->format))
        return 0;
    st = sw_image_data_size(in->width, 1, in->format);
    ds = sw_image_data_size(in->width, in->height, in->format);
    if (st.hi || st.lo != in->stride || ds.hi || ds.lo != in->decoded_size)
        return 0;
    if (in->encoded_size == 0)
        return 0;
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
    if (q->check_pal8 && (in->format != SW_PF_PAL8 || q->palette_n == 0 || q->palette_n > 256))
        return 0;
    return 1;
}

int sw_image_decode(const sw_decode_req *req, sw_decode_result *res)
{
    sw_u32 entry;
    memset(res, 0, sizeof(*res));
    if (!req || !req_valid(req)) {
        res->status = SW_DEC_PARAM;
        return res->status;
    }
    entry = req->ws->live;
    (void)entry;
    switch (req->info->codec) {
    default:
        res->status = SW_DEC_UNSUPPORTED;
        break;
    }
    return res->status;
}
