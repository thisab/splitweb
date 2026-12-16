/* Display tree of one document: records in blocks, id maps for the checks
 * that need them, iteration. docs/DECISIONS.md D-066 and D-069. */
#include <string.h>
#include "sw_internal.h"

/* ---------------------------------------------------- charged memory */

void *sw_doc_mem(sw_session *s, sw_doc *d, sw_u32 n)
{
    sw_u32 c, have = d ? d->charged : 0;
    void *p;
    if ((sw_u32)(sw_size)n != n || n == 0)
        return 0;                       /* does not fit size_t (16-bit) */
    c = sw_mem_charge(&s->mem, (sw_size)n);
    if (c == 0)
        return 0;
    if (s->prm.doc_bytes_max
        && (have > s->prm.doc_bytes_max || c > s->prm.doc_bytes_max - have)) {
        s->mem.failures++;
        return 0;
    }
    p = s->alloc.alloc(s->alloc.user, (sw_size)n);
    if (p && d)
        d->charged += c;
    return p;
}

void sw_doc_mem_free(sw_session *s, sw_doc *d, void *p, sw_u32 n)
{
    if (!p)
        return;
    s->alloc.free(s->alloc.user, p, (sw_size)n);
    if (d)
        d->charged -= sw_mem_charge(&s->mem, (sw_size)n);
}

/* ------------------------------------------------------------ id maps */

static sw_u32 idm_hash(sw_u32 k, sw_u32 cap)
{
    sw_u32 h = (k * 0x9E3779B1UL) & 0xFFFFFFFFUL;
    h ^= h >> 15;
    return h & (cap - 1);
}

int sw_idmap_find(const sw_idmap *m, sw_u32 key, sw_u16 *val)
{
    sw_u32 i;
    if (key == 0) {
        if (m->has_zero && val)
            *val = m->zero_val;
        return m->has_zero;
    }
    if (!m->cap)
        return 0;
    i = idm_hash(key, m->cap);
    while (m->keys[i]) {
        if (m->keys[i] == key) {
            if (val && m->with_vals)
                *val = m->vals[i];
            return 1;
        }
        i = (i + 1) & (m->cap - 1);
    }
    return 0;
}

static void idm_insert(sw_u32 *keys, sw_u16 *vals, sw_u32 cap, sw_u32 key, sw_u16 val)
{
    sw_u32 i = idm_hash(key, cap);
    while (keys[i] && keys[i] != key)
        i = (i + 1) & (cap - 1);
    keys[i] = key;
    if (vals)
        vals[i] = val;
}

static sw_u32 idm_bytes(sw_u32 cap, int with_vals)
{
    /* keys, then values; cap is at most 2^30 here */
    return cap * 4U + (with_vals ? SW_ALIGN4(cap * 2U) : 0U);
}

int sw_idmap_put(sw_session *s, sw_doc *d, sw_idmap *m, sw_u32 key, sw_u16 val)
{
    if (key == 0) {
        m->has_zero = 1;
        m->zero_val = val;
        return 1;
    }
    if ((m->n + 1) * 2 > m->cap) {
        /* grow: the old and new tables are both live, and both charged */
        sw_u32 cap = m->cap ? m->cap * 2 : 64, i, bytes;
        sw_u32 *keys;
        sw_u16 *vals = 0;
        if (cap > 0x10000000UL)
            return 0;
        bytes = idm_bytes(cap, m->with_vals);
        keys = (sw_u32 *)sw_doc_mem(s, d, bytes);
        if (!keys)
            return 0;
        memset(keys, 0, (sw_size)bytes);
        if (m->with_vals)
            vals = (sw_u16 *)(keys + cap);
        for (i = 0; i < m->cap; i++)
            if (m->keys[i])
                idm_insert(keys, vals, cap, m->keys[i], m->with_vals ? m->vals[i] : 0);
        if (m->keys)
            sw_doc_mem_free(s, d, m->keys, idm_bytes(m->cap, m->with_vals));
        m->keys = keys;
        m->vals = vals;
        m->cap = cap;
    }
    if (!sw_idmap_find(m, key, 0))
        m->n++;
    idm_insert(m->keys, m->vals, m->cap, key, val);
    return 1;
}

void sw_idmap_free(sw_session *s, sw_doc *d, sw_idmap *m)
{
    if (m->keys)
        sw_doc_mem_free(s, d, m->keys, idm_bytes(m->cap, m->with_vals));
    m->keys = 0;
    m->vals = 0;
    m->cap = m->n = 0;
}

/* ---------------------------------------------------------- documents */

sw_doc *sw_doc_new(sw_session *s, const sw_msg_begin *b)
{
    sw_u32 n = (sw_u32)sizeof(sw_doc), c;
    sw_doc *d;
    sw_u8 *tail;
    if (!sw_add_u32(n, b->url.n, &n) || !sw_add_u32(n, b->title.n, &n))
        return 0;
    d = (sw_doc *)sw_doc_mem(s, 0, n);
    if (!d)
        return 0;
    c = sw_mem_charge(&s->mem, (sw_size)n);
    memset(d, 0, sizeof(*d));
    d->charged = c;
    d->revision = b->revision;
    d->width = b->width;
    d->height = b->height;
    d->background = b->background;
    d->flags = b->flags;
    d->cost = b->cost;
    tail = (sw_u8 *)(d + 1);
    if (b->url.n)
        memcpy(tail, b->url.p, b->url.n);
    d->url = tail;
    d->url_len = b->url.n;
    if (b->title.n)
        memcpy(tail + b->url.n, b->title.p, b->title.n);
    d->title = tail + b->url.n;
    d->title_len = b->title.n;
    d->layer_map.with_vals = 1;
    return d;
}

/* The id structures are needed only while the document is received. */
void sw_doc_build_done(sw_session *s, sw_doc *d)
{
    sw_idmap_free(s, d, &d->ids);
    sw_idmap_free(s, d, &d->layer_map);
}

void sw_doc_free(sw_session *s, sw_doc *d)
{
    sw_block *b, *next;
    if (!d)
        return;
    sw_doc_build_done(s, d);
    for (b = d->first; b; b = next) {
        next = b->next;
        sw_doc_mem_free(s, d, b, SW_BLOCK_HDR + b->cap);
    }
    if (d->layers)
        sw_doc_mem_free(s, d, (void *)d->layers, (sw_u32)d->layers_cap * (sw_u32)sizeof(*d->layers));
    s->alloc.free(s->alloc.user, d, (sw_size)((sw_u32)sizeof(sw_doc) + d->url_len + d->title_len));
}

/* n bytes (a multiple of 4) for a record, in the last block or a new one. */
static sw_u8 *doc_space(sw_session *s, sw_doc *d, sw_u32 n)
{
    sw_block *b = d->last;
    sw_u32 cap, total;
    if (b && b->cap - b->used >= n) {
        sw_u8 *p = (sw_u8 *)b + SW_BLOCK_HDR + b->used;
        b->used += n;
        return p;
    }
    cap = s->prm.block_size - SW_BLOCK_HDR;
    if (n > cap)
        cap = n;                        /* a record larger than a block */
    if (!sw_add_u32(cap, SW_BLOCK_HDR, &total))
        return 0;
    b = (sw_block *)sw_doc_mem(s, d, total);
    if (!b)
        return 0;
    b->next = 0;
    b->used = n;
    b->cap = cap;
    if (d->last)
        d->last->next = b;
    else
        d->first = b;
    d->last = b;
    return (sw_u8 *)b + SW_BLOCK_HDR;
}

static int add_layer(sw_session *s, sw_doc *d, const sw_rec *r)
{
    if (d->nlayers == d->layers_cap) {
        sw_u32 cap = d->layers_cap ? (sw_u32)d->layers_cap * 2U : 8U;
        const sw_rec **v;
        if (cap > 0xFFFEU)
            cap = 0xFFFEU;
        if (cap <= d->layers_cap)
            return 0;
        v = (const sw_rec **)sw_doc_mem(s, d, cap * (sw_u32)sizeof(*v));
        if (!v)
            return 0;
        if (d->nlayers)
            memcpy((void *)v, (const void *)d->layers, d->nlayers * sizeof(*v));
        if (d->layers)
            sw_doc_mem_free(s, d, (void *)d->layers, (sw_u32)d->layers_cap * (sw_u32)sizeof(*v));
        d->layers = v;
        d->layers_cap = (sw_u16)cap;
    }
    d->layers[d->nlayers++] = r;
    return 1;
}

#define PUT_RGB(dst, c) ((dst)->r = (c).r, (dst)->g = (c).g, (dst)->b = (c).b)

int sw_doc_store(sw_session *s, sw_doc *d, const sw_message *m, sw_u16 layer)
{
    const sw_obj_header *h;
    sw_u32 body, var = 0, size;
    sw_u8 type, flags = 0;
    sw_u8 *p, *q;
    sw_rec *r;
    switch (m->op) {
    case SW_OP_RECT:
        h = &m->u.rect.h;
        type = SW_REC_RECT;
        body = (sw_u32)sizeof(sw_rec_rect);
        if (m->u.rect.flags & 1)
            flags |= SW_RF_FILL;
        {
            int i;
            for (i = 0; i < 4; i++)
                if (m->u.rect.borders[i].style != 0 && m->u.rect.borders[i].width != 0)
                    flags |= SW_RF_BORDERS;
        }
        if (flags & SW_RF_BORDERS)
            var = 4U * (sw_u32)sizeof(sw_rec_border);
        break;
    case SW_OP_TEXT:
        h = &m->u.text.h;
        type = SW_REC_TEXT;
        body = (sw_u32)sizeof(sw_rec_text);
        var = SW_ALIGN4((sw_u32)m->u.text.text.n);
        if (!(m->u.text.flags & 1))
            var += (sw_u32)m->u.text.char_count * ((m->u.text.flags & 2) ? 4U : 2U);
        break;
    case SW_OP_DRAW_IMAGE:
        h = &m->u.draw_image.h;
        type = SW_REC_IMAGE;
        body = (sw_u32)sizeof(sw_rec_image);
        break;
    case SW_OP_DRAW_MASK:
        h = &m->u.draw_mask.h;
        type = SW_REC_MASK;
        body = (sw_u32)sizeof(sw_rec_mask);
        break;
    case SW_OP_IMAGE_PLACEHOLDER:
        h = &m->u.placeholder.h;
        type = SW_REC_PLACEHOLDER;
        body = (sw_u32)sizeof(sw_rec_placeholder);
        break;
    case SW_OP_INTERACTIVE_REGION:
        h = &m->u.region.h;
        type = SW_REC_REGION;
        body = (sw_u32)sizeof(sw_rec_region);
        var = m->u.region.text.n;
        break;
    case SW_OP_LAYER:
        h = &m->u.layer.h;
        type = SW_REC_LAYER;
        body = (sw_u32)sizeof(sw_rec_layer);
        if (d->nlayers >= 0xFFFEU)
            return 0;
        break;
    case SW_OP_SEMANTIC_TEXT:
        h = &m->u.semantic.h;
        type = SW_REC_SEMANTIC;
        body = (sw_u32)sizeof(sw_rec_semantic);
        var = m->u.semantic.text.n;
        break;
    default:
        return 1;
    }
    if (h->has_clip)
        flags |= SW_RF_CLIP;
    /* every term is below 2^19, so the sum cannot wrap */
    size = (sw_u32)sizeof(sw_rec) + (h->has_clip ? (sw_u32)sizeof(sw_rect) : 0U) + body;
    size = SW_ALIGN4(size + var);
    p = doc_space(s, d, size);
    if (!p)
        return 0;
    memset(p, 0, (sw_size)size);
    r = (sw_rec *)p;
    r->type = type;
    r->flags = flags;
    r->layer = layer;
    r->size = size;
    q = p + sizeof(sw_rec);
    if (h->has_clip) {
        memcpy(q, &h->clip, sizeof(sw_rect));
        q += sizeof(sw_rect);
    }
    switch (type) {
    case SW_REC_RECT: {
        sw_rec_rect *b = (sw_rec_rect *)q;
        b->bounds = m->u.rect.bounds;
        PUT_RGB(b, m->u.rect.fill);
        if (flags & SW_RF_BORDERS) {
            sw_rec_border *e = (sw_rec_border *)(q + sizeof(sw_rec_rect));
            int i;
            for (i = 0; i < 4; i++) {
                e[i].width = m->u.rect.borders[i].width;
                e[i].style = m->u.rect.borders[i].style;
                PUT_RGB(&e[i], m->u.rect.borders[i].color);
            }
        }
        break;
    }
    case SW_REC_TEXT: {
        const sw_msg_text *t = &m->u.text;
        sw_rec_text *b = (sw_rec_text *)q;
        sw_u8 *tx = q + sizeof(sw_rec_text);
        b->x = t->x;
        b->baseline = t->baseline;
        b->font_id = t->font_id;
        b->char_count = t->char_count;
        b->byte_count = t->text.n;
        PUT_RGB(b, t->color);
        b->flags = t->flags;
        if (t->text.n)
            memcpy(tx, t->text.p, t->text.n);
        if (!(t->flags & 1) && t->char_count)
            memcpy(tx + SW_ALIGN4((sw_u32)t->text.n), t->advances,
                   (sw_size)t->char_count * ((t->flags & 2) ? 4U : 2U));
        break;
    }
    case SW_REC_IMAGE: {
        sw_rec_image *b = (sw_rec_image *)q;
        b->image_id = m->u.draw_image.image_id;
        b->dest = m->u.draw_image.dest;
        break;
    }
    case SW_REC_MASK: {
        sw_rec_mask *b = (sw_rec_mask *)q;
        b->image_id = m->u.draw_mask.image_id;
        b->dest = m->u.draw_mask.dest;
        PUT_RGB(b, m->u.draw_mask.color);
        b->pad = 0;
        break;
    }
    case SW_REC_PLACEHOLDER: {
        sw_rec_placeholder *b = (sw_rec_placeholder *)q;
        b->dest = m->u.placeholder.dest;
        b->reason = m->u.placeholder.reason;
        b->pad[0] = b->pad[1] = b->pad[2] = 0;
        break;
    }
    case SW_REC_REGION: {
        sw_rec_region *b = (sw_rec_region *)q;
        b->bounds = m->u.region.bounds;
        b->target_node = m->u.region.target_node;
        b->kind = m->u.region.kind;
        b->action = m->u.region.action;
        b->flags = m->u.region.flags;
        b->text_len = m->u.region.text.n;
        if (b->text_len)
            memcpy(q + sizeof(sw_rec_region), m->u.region.text.p, b->text_len);
        break;
    }
    case SW_REC_LAYER: {
        sw_rec_layer *b = (sw_rec_layer *)q;
        b->bounds = m->u.layer.bounds;
        b->object_id = h->object_id;
        b->sticky_top = m->u.layer.sticky_top;
        b->limit_bottom = m->u.layer.limit_bottom;
        b->mode = m->u.layer.mode;
        if (!add_layer(s, d, r)) {
            /* the record stays, unreachable as a layer: undo it */
            d->last->used -= size;
            return 0;
        }
        break;
    }
    default: {
        sw_rec_semantic *b = (sw_rec_semantic *)q;
        b->bounds = m->u.semantic.bounds;
        b->visual_id = m->u.semantic.visual_id;
        b->flags = m->u.semantic.flags;
        b->text_len = m->u.semantic.text.n;
        if (b->text_len)
            memcpy(q + sizeof(sw_rec_semantic), m->u.semantic.text.p, b->text_len);
        break;
    }
    }
    d->records++;
    return 1;
}

/* ----------------------------------------------------- reading records */

const sw_rect *sw_rec_clip(const sw_rec *r)
{
    return (r->flags & SW_RF_CLIP) ? (const sw_rect *)(const void *)(r + 1) : 0;
}

const void *sw_rec_body(const sw_rec *r)
{
    const sw_u8 *p = (const sw_u8 *)(r + 1);
    if (r->flags & SW_RF_CLIP)
        p += sizeof(sw_rect);
    return p;
}

const sw_rec_border *sw_rec_borders(const sw_rec *r)
{
    if (r->type != SW_REC_RECT || !(r->flags & SW_RF_BORDERS))
        return 0;
    return (const sw_rec_border *)(const void *)((const sw_u8 *)sw_rec_body(r) + sizeof(sw_rec_rect));
}

const sw_u8 *sw_rec_bytes(const sw_rec *r)
{
    const sw_u8 *b = (const sw_u8 *)sw_rec_body(r);
    switch (r->type) {
    case SW_REC_TEXT: return b + sizeof(sw_rec_text);
    case SW_REC_REGION: return b + sizeof(sw_rec_region);
    case SW_REC_SEMANTIC: return b + sizeof(sw_rec_semantic);
    default: return 0;
    }
}

static const sw_rec *iter_settle(sw_iter *it)
{
    while (it->b && it->off >= it->b->used) {
        it->b = it->b->next;
        it->off = 0;
    }
    if (!it->b)
        return 0;
    return (const sw_rec *)(const void *)((const sw_u8 *)it->b + SW_BLOCK_HDR + it->off);
}

const sw_rec *sw_doc_first(const sw_doc *d, sw_iter *it)
{
    it->b = d ? d->first : 0;
    it->off = 0;
    return iter_settle(it);
}

const sw_rec *sw_doc_next(sw_iter *it)
{
    const sw_rec *r = iter_settle(it);
    if (!r)
        return 0;
    it->off += r->size;
    return iter_settle(it);
}
