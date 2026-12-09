/* TLV capability lists (PROTOCOL.md section 5). The order of reads follows
 * the reference codec, so a short value reports the same need/offset/have. */
#include "sw_internal.h"

static void sw_problem_clear(sw_problem *p)
{
    int i;
    p->code = 0;
    p->scope = SW_SCOPE_FRAME;
    p->severity = SW_SEV_VIOLATION;
    for (i = 0; i < 6; i++)
        p->v[i] = 0;
}

int sw_tlv_validate_list(const sw_u8 *p, sw_u32 len, sw_problem *err)
{
    sw_u32 pos = 0;
    sw_problem_clear(err);
    while (pos < len) {
        sw_u32 n, left;
        if (len - pos < 6) {
            err->code = SW_P_TLV_HEADER_TRUNC;
            err->v[0] = pos;
            return 0;
        }
        n = sw_get_u32(p + pos + 2);
        left = len - pos - 6;
        if (n > left) {
            err->code = SW_P_TLV_OVERRUN;
            err->v[0] = sw_get_u16(p + pos);
            err->v[1] = pos;
            err->v[2] = n;
            err->v[3] = left;
            return 0;
        }
        pos += 6 + n;
    }
    return 1;
}

void sw_tlv_begin(sw_tlv_iter *it, const sw_u8 *p, sw_u32 len)
{
    it->p = p;
    it->len = len;
    it->pos = 0;
}

int sw_tlv_next(sw_tlv_iter *it, sw_u16 *type, const sw_u8 **value, sw_u32 *len)
{
    sw_u32 n;
    if (it->len - it->pos < 6)
        return 0;
    n = sw_get_u32(it->p + it->pos + 2);
    if (n > it->len - it->pos - 6)
        return 0;
    *type = sw_get_u16(it->p + it->pos);
    *value = it->p + it->pos + 6;
    *len = n;
    it->pos += 6 + n;
    return 1;
}

static sw_str sw_rd_bstr8(sw_rd *r)
{
    sw_str s;
    s.n = sw_rd_u8(r);
    s.p = sw_rd_take(r, s.n);
    return s;
}

int sw_tlv_parse(sw_u16 type, const sw_u8 *v, sw_u32 n, sw_tlv_value *out, sw_problem *err)
{
    sw_rd r;
    sw_u32 i, count;
    sw_rd_init(&r, v, n);
    sw_problem_clear(err);
    out->type = type;
    out->extra = 0;
    switch (type) {
    case SW_TLV_VIEWPORT:
        out->u.viewport.width = sw_rd_u16(&r);
        out->u.viewport.height = sw_rd_u16(&r);
        break;
    case SW_TLV_PIXEL_FORMATS:
        out->u.pixel_formats.count = sw_rd_u8(&r);
        out->u.pixel_formats.formats = sw_rd_take(&r, out->u.pixel_formats.count);
        break;
    case SW_TLV_PALETTE:
        out->u.palette.count = sw_rd_u16(&r);
        out->u.palette.rgb = r.p + r.pos;
        for (i = 0; i < out->u.palette.count && !r.bad; i++)
            sw_rd_take(&r, 3);
        break;
    case SW_TLV_CHARSETS:
        out->u.charsets.count = sw_rd_u8(&r);
        out->u.charsets.raw = r.p + r.pos;
        for (i = 0; i < out->u.charsets.count && !r.bad; i++)
            sw_rd_u16(&r);
        break;
    case SW_TLV_LIMITS:
        out->u.limits.max_message = sw_rd_u32(&r);
        out->u.limits.document_budget = sw_rd_u32(&r);
        out->u.limits.max_images = sw_rd_u32(&r);
        out->u.limits.image_budget = sw_rd_u32(&r);
        out->u.limits.decode_reserve = sw_rd_u32(&r);
        out->u.limits.max_encoded = sw_rd_u32(&r);
        out->u.limits.max_decoded = sw_rd_u32(&r);
        break;
    case SW_TLV_FONT:
        out->u.font.face_id = sw_rd_u16(&r);
        out->u.font.style = sw_rd_u8(&r);
        out->u.font.flags = sw_rd_u8(&r);
        out->u.font.charset = sw_rd_u16(&r);
        out->u.font.family = sw_rd_bstr8(&r);
        out->u.font.strike_count = sw_rd_u16(&r);
        out->u.font.strikes = r.p + r.pos;
        for (i = 0; i < out->u.font.strike_count && !r.bad; i++) {
            sw_u16 size = sw_rd_u16(&r);
            sw_u8 table;
            sw_u32 k;
            sw_rd_i32(&r);
            sw_rd_i32(&r);
            table = sw_rd_u8(&r);
            if (r.bad)
                break;
            if (table == 1) {
                for (k = 0; k < 256 && !r.bad; k++)
                    sw_rd_u16(&r);
            } else if (table == 2) {
                count = sw_rd_u16(&r);
                for (k = 0; k < count && !r.bad; k++) {
                    sw_rd_u32(&r);
                    sw_rd_u16(&r);
                }
            } else if (table != 0) {
                err->code = SW_P_TLV_BAD_TABLE;
                err->v[0] = size;
                err->v[1] = table;
                return 0;
            }
        }
        break;
    case SW_TLV_PEER_INFO:
        out->u.peer_info.name = sw_rd_bstr8(&r);
        out->u.peer_info.platform = sw_rd_bstr8(&r);
        break;
    case SW_TLV_FEATURES:
        out->u.features.count = sw_rd_u16(&r);
        out->u.features.raw = r.p + r.pos;
        for (i = 0; i < out->u.features.count && !r.bad; i++)
            sw_rd_u16(&r);
        break;
    default:
        return 1;
    }
    if (r.bad) {
        err->code = SW_P_TLV_SHORT;
        err->v[0] = type;
        err->v[1] = r.need;
        err->v[2] = r.at;
        err->v[3] = r.have;
        return 0;
    }
    out->extra = sw_rd_left(&r);
    return 1;
}

const sw_u8 *sw_font_strike_next(const sw_u8 *p, sw_strike *s)
{
    s->size = sw_get_u16(p);
    s->ascent = sw_get_i32(p + 2);
    s->descent = sw_get_i32(p + 6);
    s->table = p[10];
    p += 11;
    s->entries = 0;
    s->data = p;
    if (s->table == 1) {
        p += 512;
    } else if (s->table == 2) {
        s->entries = sw_get_u16(p);
        s->data = p + 2;
        p += 2 + 6UL * s->entries;
    }
    return p;
}
