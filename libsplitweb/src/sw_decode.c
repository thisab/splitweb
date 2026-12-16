/* The decoder: preamble, framing, message decoding and the checks of
 * PROTOCOL.md that need only constant session state. The rules and their
 * order follow the reference checker (StreamChecker in
 * refclient/splitweb/protocol.py); checks that need the font table, the image
 * table or the display tree are deferred to milestone 2.5b. */
#include <string.h>
#include "sw_internal.h"

enum {
    ST_PREAMBLE,   /* collecting the 8-byte server preamble          */
    ST_REASON_LEN, /* refusing preamble: collecting the reason length */
    ST_REASON,     /* refusing preamble: collecting the reason        */
    ST_REFUSED,    /* refused: counting what follows                  */
    ST_HEADER,     /* collecting a 6-byte frame header                */
    ST_BODY,       /* collecting a payload to decode                  */
    ST_IMGHDR,     /* IMAGE_DATA, DOWNLOAD_DATA: collecting the fields */
    ST_IMGDATA,    /* IMAGE_DATA, DOWNLOAD_DATA: passing data through  */
    ST_SKIP,       /* unknown platform-specific or experimental frame */
    ST_DISCARD,    /* undefined, unimplemented or wrong-direction frame */
    ST_STOPPED     /* terminal                                        */
};

/* ------------------------------------------------------------ parameters */

void sw_params_default(sw_params *p)
{
    p->max_message = 65536UL;
    p->preamble = 1;
    p->strict = 1;
    p->charset = SW_CS_WINDOWS_1252;
    p->pixel_format = SW_PF_PAL8;
    p->features = 0;
    p->offered = SW_OFFERED_ANY;
    p->offered_formats = SW_OFFERED_ANY;
    p->document_budget = 0;
    p->max_encoded = 0xFFFFFFFFUL;
    p->max_decoded = 0xFFFFFFFFUL;
    p->image_limits = 1;
    p->viewport_width = 0;
    p->reserve = 0;
    p->on_problem = 0;
    p->problem_user = 0;
}

/* -------------------------------------------------------------- problems */

static sw_u8 sw_severity(sw_u16 code, const sw_u32 *v)
{
    switch (code) {
    case SW_P_TRUNC_PREAMBLE:
    case SW_P_TRUNC_REASON:
    case SW_P_AFTER_REFUSAL:
    case SW_P_TRUNC_HEADER:
    case SW_P_TRUNC_FRAME:
    case SW_P_UNPROCESSED:
    case SW_P_ENDS_IN_DOCUMENT:
        return SW_SEV_END;
    case SW_P_BAD_MAGIC:
    case SW_P_VERSION_NOT_OFFERED:
    case SW_P_TOO_LARGE:
    case SW_P_NOMEM:
    case SW_P_UNKNOWN_CRITICAL:
    case SW_P_WRONG_DIRECTION:
    case SW_P_SHORT:
    case SW_P_TLV_HEADER_TRUNC:
    case SW_P_TLV_OVERRUN:
    case SW_P_UNIMPLEMENTED_MESSAGE:
        return SW_SEV_FATAL;
    case SW_P_UNKNOWN_STATUS:
    case SW_P_ERROR_UNKNOWN_CODE:
    case SW_P_MASK_MISSING:
        return SW_SEV_INFO;
    case SW_P_DOC_OVER_BUDGET:
        return SW_SEV_RESPONSE;
    case SW_P_END_COST:
        /* more than announced: DOCUMENT_OVERFLOW (9.8); less: a violation */
        return (v[0] != 0 || v[1] > v[2]) ? SW_SEV_RESPONSE : SW_SEV_VIOLATION;
    default:
        return SW_SEV_VIOLATION;
    }
}

static void sw_emit(sw_decoder *d, const sw_problem *p)
{
    d->frame_problems++;
    if (p->severity == SW_SEV_VIOLATION && !d->frame_violation) {
        d->frame_violation = 1;
        d->first_violation = p->code;
    }
    if (d->prm.on_problem)
        d->prm.on_problem(d->prm.problem_user, p);
}

static void sw_report(sw_decoder *d, sw_u8 scope, sw_u16 code,
                      sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 e)
{
    sw_problem p;
    p.code = code;
    p.scope = scope;
    p.v[0] = a;
    p.v[1] = b;
    p.v[2] = c;
    p.v[3] = e;
    p.v[4] = 0;
    p.v[5] = 0;
    p.severity = sw_severity(code, p.v);
    sw_emit(d, &p);
}

#define FRAME_P(d, code) sw_report((d), SW_SCOPE_FRAME, (code), 0, 0, 0, 0)
#define FRAME_P1(d, code, a) sw_report((d), SW_SCOPE_FRAME, (code), (a), 0, 0, 0)
#define FRAME_P2(d, code, a, b) sw_report((d), SW_SCOPE_FRAME, (code), (a), (b), 0, 0)

/* Problems found while decoding a payload are held until the payload has
 * decoded completely: if a later field fails, they are dropped, as the
 * reference checker does. At most 10 can occur in one payload (RECT). */
static void sw_queue(sw_decoder *d, sw_u16 code, sw_u32 a)
{
    sw_problem *p;
    if (d->nqueued >= sizeof(d->queued) / sizeof(d->queued[0]))
        return;
    p = &d->queued[d->nqueued++];
    p->code = code;
    p->scope = SW_SCOPE_FRAME;
    p->v[0] = a;
    p->v[1] = p->v[2] = p->v[3] = p->v[4] = p->v[5] = 0;
    p->severity = sw_severity(code, p->v);
}

/* ------------------------------------------------------------- lifecycle */

int sw_init(sw_decoder *d, const sw_allocator *mem, const sw_params *prm)
{
    memset(d, 0, sizeof(*d));
    if (!mem || !mem->alloc || !mem->free || !prm)
        return SW_E_PARAM;
    if (prm->max_message < SW_HEADER_SIZE)
        return SW_E_PARAM;
    if (prm->reserve > prm->max_message - SW_HEADER_SIZE)
        return SW_E_PARAM;
    d->prm = *prm;
    d->mem = *mem;
    d->state = prm->preamble ? ST_PREAMBLE : ST_HEADER;
    d->charset = prm->charset;
    d->pixel_format = prm->pixel_format;
    d->features = prm->features;
    d->dl.max_size = sw_wide_max();
    d->expect_ack = prm->preamble ? 1 : 0;
    if (prm->reserve) {
        sw_size n = (sw_size)prm->reserve;
        if ((sw_u32)n != prm->reserve)
            return SW_E_NOMEM;
        d->buf = (sw_u8 *)mem->alloc(mem->user, n);
        if (!d->buf)
            return SW_E_NOMEM;
        d->buf_cap = n;
        d->buf_peak = n;
        d->allocations = 1;
    }
    return SW_OK;
}

void sw_release(sw_decoder *d)
{
    if (d->buf)
        d->mem.free(d->mem.user, d->buf, d->buf_cap);
    d->buf = 0;
    d->buf_cap = 0;
    d->state = ST_STOPPED;
}

/* Makes room for n bytes in the frame buffer. The buffer only grows; its old
 * content is never needed when it grows, so nothing is copied. */
static int sw_ensure(sw_decoder *d, sw_u32 n)
{
    sw_size sz = (sw_size)n;
    if (n == 0 || sz <= d->buf_cap)
        return 1;
    if ((sw_u32)sz != n)        /* does not fit size_t (16-bit targets) */
        return 0;
    if (d->buf) {
        d->mem.free(d->mem.user, d->buf, d->buf_cap);
        d->buf = 0;
        d->buf_cap = 0;
    }
    d->buf = (sw_u8 *)d->mem.alloc(d->mem.user, sz);
    if (!d->buf)
        return 0;
    d->buf_cap = sz;
    if (sz > d->buf_peak)
        d->buf_peak = sz;
    d->allocations++;
    return 1;
}

/* --------------------------------------------------------- stop handling */

static int sw_stop(sw_decoder *d, sw_u8 reason, sw_u16 problem, sw_u16 client_error,
                   sw_u32 subject, sw_u8 frame_complete)
{
    d->state = ST_STOPPED;
    d->fatal.reason = reason;
    d->fatal.problem = problem;
    d->fatal.client_error = client_error;
    d->fatal.subject = subject;
    d->fatal.frame_complete = frame_complete;
    d->fatal.op = d->op;
    d->fatal.length = d->length;
    d->fatal.offset = d->frame_offset;
    d->failed_frame = frame_complete;
    return SW_EV_FATAL;
}

static void sw_count_frame(sw_decoder *d)
{
    if (d->frames != 0xFFFFFFFFUL)
        d->frames++;
}

/* --------------------------------------------------------- opcode tables */

static int sw_is_s2c(sw_u16 op)
{
    switch (op) {
    case SW_OP_PING: case SW_OP_PONG:
    case SW_OP_HELLO_ACK: case SW_OP_BEGIN_DOCUMENT: case SW_OP_END_DOCUMENT: case SW_OP_ERROR:
    case SW_OP_RECT: case SW_OP_TEXT: case SW_OP_DRAW_IMAGE: case SW_OP_INTERACTIVE_REGION:
    case SW_OP_LAYER:
    case SW_OP_DEFINE_FONT: case SW_OP_REGISTER_IMAGE: case SW_OP_IMAGE_DATA: case SW_OP_FREE_IMAGE:
    case SW_OP_SEMANTIC_TEXT:
    case SW_OP_DOWNLOAD_OFFER: case SW_OP_DOWNLOAD_DATA: case SW_OP_DOWNLOAD_END:
    case SW_OP_SCROLL_TO: case SW_OP_DRAW_MASK: case SW_OP_IMAGE_PLACEHOLDER:
    case SW_OP_INTERACTION_RESULT:
        return 1;
    default:
        return 0;
    }
}

static int sw_is_c2s(sw_u16 op)
{
    return op >= SW_OP_HELLO && op <= SW_OP_INPUT_TEXT;
}

/* The feature a message belongs to (7.1), or 0. */
static sw_u16 sw_feature_of(sw_u16 op)
{
    if (op == SW_OP_SCROLL_TO)
        return SW_FEAT_SCROLL_POSITION;
    if (op == SW_OP_DRAW_MASK)
        return SW_FEAT_MASKS;
    if (op == SW_OP_INTERACTION_RESULT || op == SW_OP_INPUT_TEXT)
        return SW_FEAT_INTERACTION;
    if ((op >= SW_OP_DOWNLOAD_ACCEPT && op <= SW_OP_DOWNLOAD_CANCEL)
        || (op >= SW_OP_DOWNLOAD_OFFER && op <= SW_OP_DOWNLOAD_END))
        return SW_FEAT_DOWNLOADS;
    return 0;
}

static int sw_is_object(sw_u16 op)
{
    return (op >= SW_OP_RECT && op <= SW_OP_IMAGE_PLACEHOLDER) || op == SW_OP_SEMANTIC_TEXT;
}

/* -------------------------------------------------------------- decoding */

static void sw_rd_color(sw_decoder *d, sw_rd *r, sw_color *c)
{
    const sw_u8 *b = sw_rd_take(r, 4);
    c->r = b[0];
    c->g = b[1];
    c->b = b[2];
    if (b[3] && !r->bad)
        sw_queue(d, SW_P_COLOR_RESERVED, 0);
}

static void sw_rd_res8(sw_decoder *d, sw_rd *r)
{
    if (sw_rd_u8(r) && !r->bad)
        sw_queue(d, SW_P_RESERVED_BYTE, 0);
}

static void sw_rd_res16(sw_decoder *d, sw_rd *r)
{
    if (sw_rd_u16(r) && !r->bad)
        sw_queue(d, SW_P_RESERVED_FIELD, 0);
}

static void sw_rd_rect(sw_rd *r, sw_rect *x)
{
    const sw_u8 *b = sw_rd_take(r, 16);
    x->x = sw_get_i32(b);
    x->y = sw_get_i32(b + 4);
    x->w = sw_get_i32(b + 8);
    x->h = sw_get_i32(b + 12);
}

static void sw_rd_bstr16(sw_rd *r, sw_str *s)
{
    s->n = sw_rd_u16(r);
    s->p = sw_rd_take(r, s->n);
}

static void sw_rd_header(sw_rd *r, sw_obj_header *h)
{
    h->object_id = sw_rd_u32(r);
    h->parent_id = sw_rd_u32(r);
    h->paint_order = sw_rd_u32(r);
    h->header_flags = sw_rd_u8(r);
    h->has_clip = (sw_u8)(h->header_flags & 1);
    if (h->has_clip)
        sw_rd_rect(r, &h->clip);
    else
        h->clip.x = h->clip.y = h->clip.w = h->clip.h = 0;
}

/* Decodes the payload of a known server-to-client message other than
 * IMAGE_DATA into d->msg. Returns 1, or 0 with *err set. */
static int sw_decode_payload(sw_decoder *d, const sw_u8 *p, sw_u32 len, sw_problem *err)
{
    sw_message *m = &d->msg;
    sw_rd r;
    int i;
    sw_rd_init(&r, p, len);
    d->nqueued = 0;
    switch (m->op) {
    case SW_OP_PING:
    case SW_OP_PONG:
        m->u.token = sw_rd_u32(&r);
        break;
    case SW_OP_HELLO_ACK: {
        sw_msg_hello_ack *a = &m->u.hello_ack;
        a->session_id = sw_rd_u32(&r);
        a->max_message = sw_rd_u32(&r);
        a->ping_interval = sw_rd_u16(&r);
        a->charset = sw_rd_u16(&r);
        a->pixel_format = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        if (r.bad)
            break;
        a->tlvs = r.p + r.pos;
        a->tlvs_len = sw_rd_left(&r);
        if (!sw_tlv_validate_list(a->tlvs, a->tlvs_len, err))
            return 0;
        r.pos = r.len;
        break;
    }
    case SW_OP_BEGIN_DOCUMENT: {
        sw_msg_begin *b = &m->u.begin;
        b->revision = sw_rd_u32(&r);
        b->width = sw_rd_i32(&r);
        b->height = sw_rd_i32(&r);
        sw_rd_color(d, &r, &b->background);
        b->flags = sw_rd_u16(&r);
        b->cost = sw_rd_u32(&r);
        sw_rd_bstr16(&r, &b->url);
        sw_rd_bstr16(&r, &b->title);
        break;
    }
    case SW_OP_END_DOCUMENT:
        m->u.end.revision = sw_rd_u32(&r);
        m->u.end.object_count = sw_rd_u32(&r);
        m->u.end.build_ms = sw_rd_u32(&r);
        break;
    case SW_OP_ERROR:
        m->u.error.code = sw_rd_u16(&r);
        m->u.error.fatal = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        m->u.error.subject = sw_rd_u32(&r);
        sw_rd_bstr16(&r, &m->u.error.message);
        break;
    case SW_OP_RECT: {
        sw_msg_rect *x = &m->u.rect;
        sw_rd_header(&r, &x->h);
        sw_rd_rect(&r, &x->bounds);
        x->flags = sw_rd_u8(&r);
        sw_rd_color(d, &r, &x->fill);
        for (i = 0; i < 4; i++) {
            x->borders[i].width = sw_rd_u16(&r);
            x->borders[i].style = sw_rd_u8(&r);
            if (sw_rd_u8(&r) && !r.bad)
                sw_queue(d, SW_P_BORDER_RESERVED, 0);
            sw_rd_color(d, &r, &x->borders[i].color);
        }
        break;
    }
    case SW_OP_TEXT: {
        sw_msg_text *t = &m->u.text;
        sw_u32 size, total, left;
        sw_rd_header(&r, &t->h);
        t->font_id = sw_rd_u16(&r);
        sw_rd_color(d, &r, &t->color);
        t->x = sw_rd_i32(&r);
        t->baseline = sw_rd_i32(&r);
        t->flags = sw_rd_u8(&r);
        t->char_count = sw_rd_u16(&r);
        sw_rd_bstr16(&r, &t->text);
        t->advances = 0;
        if (r.bad || (t->flags & 1))
            break;
        /* char_count advances of 2 or 4 bytes; the reference reads them one
         * by one, so a short payload fails at the first missing advance */
        size = (t->flags & 2) ? 4 : 2;
        total = size * (sw_u32)t->char_count;   /* at most 262140 */
        left = sw_rd_left(&r);
        if (total > left) {
            sw_u32 k = left / size;
            r.bad = 1;
            r.need = size;
            r.at = r.pos + k * size;
            r.have = left - k * size;
            break;
        }
        t->advances = sw_rd_take(&r, total);
        break;
    }
    case SW_OP_DRAW_IMAGE:
        sw_rd_header(&r, &m->u.draw_image.h);
        m->u.draw_image.image_id = sw_rd_u32(&r);
        sw_rd_rect(&r, &m->u.draw_image.dest);
        break;
    case SW_OP_DRAW_MASK:
        sw_rd_header(&r, &m->u.draw_mask.h);
        m->u.draw_mask.image_id = sw_rd_u32(&r);
        sw_rd_color(d, &r, &m->u.draw_mask.color);
        sw_rd_rect(&r, &m->u.draw_mask.dest);
        break;
    case SW_OP_IMAGE_PLACEHOLDER:
        sw_rd_header(&r, &m->u.placeholder.h);
        sw_rd_rect(&r, &m->u.placeholder.dest);
        m->u.placeholder.reason = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        break;
    case SW_OP_INTERACTIVE_REGION: {
        sw_msg_region *g = &m->u.region;
        sw_rd_header(&r, &g->h);
        sw_rd_rect(&r, &g->bounds);
        g->kind = sw_rd_u8(&r);
        g->action = sw_rd_u8(&r);
        g->flags = sw_rd_u16(&r);
        g->target_node = sw_rd_u32(&r);
        sw_rd_bstr16(&r, &g->text);
        break;
    }
    case SW_OP_INTERACTION_RESULT: {
        sw_msg_result *g = &m->u.result;
        g->seq = sw_rd_u32(&r);
        g->outcome = sw_rd_u8(&r);
        g->flags = sw_rd_u8(&r);
        g->revision = sw_rd_u32(&r);
        break;
    }
    case SW_OP_LAYER: {
        sw_msg_layer *l = &m->u.layer;
        sw_rd_header(&r, &l->h);
        sw_rd_rect(&r, &l->bounds);
        l->mode = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        l->sticky_top = sw_rd_i32(&r);
        l->limit_bottom = sw_rd_i32(&r);
        break;
    }
    case SW_OP_DEFINE_FONT: {
        sw_msg_define_font *f = &m->u.define_font;
        f->font_id = sw_rd_u16(&r);
        f->face_id = sw_rd_u16(&r);
        f->size = sw_rd_i32(&r);
        f->strike = sw_rd_u16(&r);
        f->decoration = sw_rd_u8(&r);
        break;
    }
    case SW_OP_REGISTER_IMAGE: {
        sw_msg_register_image *g = &m->u.register_image;
        g->image_id = sw_rd_u32(&r);
        g->width = sw_rd_u16(&r);
        g->height = sw_rd_u16(&r);
        g->format = sw_rd_u8(&r);
        g->codec = sw_rd_u8(&r);
        sw_rd_res16(d, &r);
        g->decoded_size = sw_rd_u32(&r);
        g->encoded_size = sw_rd_u32(&r);
        g->invalid = 0;
        break;
    }
    case SW_OP_FREE_IMAGE:
        m->u.free_image_id = sw_rd_u32(&r);
        break;
    case SW_OP_SEMANTIC_TEXT: {
        sw_msg_semantic *s = &m->u.semantic;
        sw_rd_header(&r, &s->h);
        sw_rd_rect(&r, &s->bounds);
        s->flags = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        s->visual_id = sw_rd_u32(&r);
        sw_rd_bstr16(&r, &s->text);
        break;
    }
    case SW_OP_DOWNLOAD_OFFER: {
        sw_msg_download_offer *o = &m->u.download_offer;
        o->download_id = sw_rd_u32(&r);
        o->flags = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        o->size = sw_rd_u64(&r);
        sw_rd_bstr16(&r, &o->filename);
        sw_rd_bstr16(&r, &o->url);
        break;
    }
    case SW_OP_SCROLL_TO: {
        sw_msg_scroll_to *t = &m->u.scroll_to;
        t->revision = sw_rd_u32(&r);
        t->x = sw_rd_i32(&r);
        t->y = sw_rd_i32(&r);
        t->reason = sw_rd_u8(&r);
        t->flags = sw_rd_u8(&r);
        sw_rd_bstr16(&r, &t->url);
        t->disposition = SW_SCROLL_INVALID;
        break;
    }
    case SW_OP_DOWNLOAD_END: {
        sw_msg_download_end *e = &m->u.download_end;
        e->download_id = sw_rd_u32(&r);
        e->status = sw_rd_u8(&r);
        sw_rd_res8(d, &r);
        e->total = sw_rd_u64(&r);
        sw_rd_bstr16(&r, &e->message);
        e->state = SW_DLS_IDLE;
        break;
    }
    default:
        break;
    }
    if (r.bad) {
        err->code = SW_P_SHORT;
        err->v[0] = r.need;
        err->v[1] = r.at;
        err->v[2] = r.have;
        return 0;
    }
    if (sw_rd_left(&r))
        sw_queue(d, SW_P_TRAILING, sw_rd_left(&r));
    return 1;
}

/* ---------------------------------------------------------------- checks */

/* 3.1 for the session charset. With crlf, a CR LF pair is allowed (9.5,
 * 10.10): the caller has checked that every CR and LF is in such a pair. */
static void sw_check_string_crlf(sw_decoder *d, sw_u32 field, const sw_str *s, int crlf)
{
    sw_u32 i, count, bad, cp;
    if (!sw_charset_defined(d->charset))
        return;
    if (d->charset == SW_CS_UTF8) {
        if (!sw_utf8_count(s->p, s->n, &count, &bad)) {
            FRAME_P2(d, SW_P_STR_INVALID_UTF8, field, bad);
            return;
        }
        for (i = 0; i < s->n;) {
            int l = sw_utf8_decode(s->p + i, s->n - i, &cp);
            if (crlf && cp == 0x0D && i + 1 < s->n && s->p[i + 1] == 0x0A) {
                i += 2;
                continue;
            }
            if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) {
                FRAME_P2(d, SW_P_STR_FORBIDDEN_CHAR, field, cp);
                return;
            }
            i += (sw_u32)l;
        }
        return;
    }
    for (i = 0; i < s->n; i++) {
        int k;
        if (crlf && s->p[i] == 0x0D && i + 1 < s->n && s->p[i + 1] == 0x0A) {
            i++;
            continue;
        }
        k = sw_sb_byte_class(d->charset, s->p[i]);
        if (k == 1) {
            sw_report(d, SW_SCOPE_FRAME, SW_P_STR_UNDEFINED_BYTE, field, s->p[i], d->charset, 0);
            return;
        }
        if (k == 2) {
            FRAME_P2(d, SW_P_STR_FORBIDDEN_BYTE, field, s->p[i]);
            return;
        }
    }
}

static void sw_check_string(sw_decoder *d, sw_u32 field, const sw_str *s)
{
    sw_check_string_crlf(d, field, s, 0);
}

/* 9.5 TEXT_INPUT values: line breaks only as CR LF, and only where allowed;
 * then 3.1 with the pairs excepted. */
static void sw_check_entered(sw_decoder *d, sw_u32 field, const sw_str *s, int line_breaks)
{
    sw_u32 i;
    for (i = 0; i < s->n; i++) {
        if (s->p[i] != 0x0D && s->p[i] != 0x0A)
            continue;
        if (!line_breaks) {
            FRAME_P2(d, SW_P_LINE_BREAK, field, SW_LB_NOT_MULTILINE);
            return;
        }
        if (s->p[i] == 0x0A && (i == 0 || s->p[i - 1] != 0x0D)) {
            FRAME_P2(d, SW_P_LINE_BREAK, field, SW_LB_LF_WITHOUT_CR);
            return;
        }
        if (s->p[i] == 0x0D && (i + 1 == s->n || s->p[i + 1] != 0x0A)) {
            FRAME_P2(d, SW_P_LINE_BREAK, field, SW_LB_CR_WITHOUT_LF);
            return;
        }
    }
    sw_check_string_crlf(d, field, s, 1);
}

static void sw_check_hello_ack(sw_decoder *d)
{
    const sw_msg_hello_ack *a = &d->msg.u.hello_ack;
    sw_tlv_iter it;
    sw_u16 type, seen = 0, features = 0;
    const sw_u8 *v;
    sw_u32 n, i;
    sw_tlv_value val, feat;
    sw_problem err;
    int have_features = 0, unoffered = 0;

    memset(&feat, 0, sizeof(feat));

    sw_tlv_begin(&it, a->tlvs, a->tlvs_len);
    while (sw_tlv_next(&it, &type, &v, &n)) {
        if (type == 0 || type == 0xFFFF) {
            FRAME_P1(d, SW_P_TLV_INVALID_TYPE, type);
            continue;
        }
        if (type > SW_TLV_FEATURES) {
            if (type < 0x7000)
                FRAME_P1(d, SW_P_TLV_UNDEFINED, type);   /* 5.1 */
            continue;                                  /* platform, experimental */
        }
        if ((seen & (1U << type)) && type != SW_TLV_FONT)
            FRAME_P1(d, SW_P_TLV_REPEATED, type);
        seen = (sw_u16)(seen | (1U << type));
        if (type != SW_TLV_PEER_INFO && type != SW_TLV_FEATURES)
            FRAME_P1(d, SW_P_TLV_NOT_ALLOWED, type);
        if (!sw_tlv_parse(type, v, n, &val, &err)) {
            err.severity = sw_severity(err.code, err.v);
            sw_emit(d, &err);
            continue;
        }
        if (val.extra)
            FRAME_P2(d, SW_P_TLV_EXTRA, type, val.extra);
        if (type == SW_TLV_FEATURES) {
            feat = val;
            have_features = 1;
        }
    }
    if (a->max_message < SW_MIN_MAX_MESSAGE)
        FRAME_P(d, SW_P_ACK_MAX_MESSAGE);
    if (a->ping_interval == 0)
        FRAME_P(d, SW_P_ACK_PING_INTERVAL);
    if (!sw_charset_defined(a->charset))
        FRAME_P1(d, SW_P_ACK_CHARSET, a->charset);
    if (!sw_format_bpp(a->pixel_format))
        FRAME_P1(d, SW_P_ACK_PIXEL_FORMAT, a->pixel_format);
    else if (d->prm.offered_formats != SW_OFFERED_ANY
             && !(d->prm.offered_formats & SW_FORMAT_BIT(a->pixel_format))) {
        /* 6.4: the first entry of PIXEL_FORMATS that the server supports */
        FRAME_P1(d, SW_P_ACK_FORMAT_NOT_OFFERED, a->pixel_format);
        unoffered = 1;
    }
    if (have_features) {
        sw_u16 listed = 0;
        for (i = 0; i < feat.u.features.count; i++) {
            sw_u16 x = sw_get_u16(feat.u.features.raw + 2 * i);
            /* Repeats are detected for ids 1-16, the ones a bit set can hold: other
               ids are reserved, platform-specific or experimental and never enabled. */
            if (x >= 1 && x <= 16) {
                if (listed & SW_FEATURE_BIT(x)) {
                    FRAME_P1(d, SW_P_FEATURE_REPEATED, x);
                    continue;
                }
                listed = (sw_u16)(listed | SW_FEATURE_BIT(x));
            }
            if (x >= 1 && x <= SW_FEAT_LAST && x != 6) {
                if (!(d->prm.offered & SW_FEATURE_BIT(x)))
                    FRAME_P1(d, SW_P_FEATURE_NOT_OFFERED, x);
                else
                    features = (sw_u16)(features | SW_FEATURE_BIT(x));
            } else if (x < 0x7000 || x == 0xFFFF)
                FRAME_P1(d, SW_P_FEATURE_RANGE, x);   /* reserved or invalid */
        }
        if ((listed & SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)) && !(listed & SW_FEATURE_BIT(SW_FEAT_MASKS))) {
            FRAME_P2(d, SW_P_FEATURE_REQUIRES, SW_FEAT_MASKS_2BPP, SW_FEAT_MASKS);
            features = (sw_u16)(features & ~SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP));
        }
        if ((listed & SW_FEATURE_BIT(SW_FEAT_INTERACTION))
            && !(listed & SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION))) {
            FRAME_P2(d, SW_P_FEATURE_REQUIRES, SW_FEAT_INTERACTION, SW_FEAT_SCROLL_POSITION);
            features = (sw_u16)(features & ~SW_FEATURE_BIT(SW_FEAT_INTERACTION));
        }
    }
    d->charset = a->charset;
    if (!unoffered)           /* never activate a format the client did not offer */
        d->pixel_format = a->pixel_format;
    d->features = features;
}

static void sw_check_error(sw_decoder *d)
{
    const sw_msg_error *e = &d->msg.u.error;
    if (e->code >= 1 && e->code <= 13) {
        sw_u8 expect = (sw_u8)(e->code == 1 || e->code == 2 || e->code == 3
                               || e->code == 6 || e->code == 9);
        if (e->code == SW_ERR_CACHE_OVERFLOW || e->code == SW_ERR_DOCUMENT_OVERFLOW
            || e->code == SW_ERR_OUT_OF_MEMORY || e->code == SW_ERR_DECODE_FAILED
            || e->code == SW_ERR_DECODE_NO_MEMORY)
            FRAME_P1(d, SW_P_ERROR_SENDER, e->code);
        if (e->fatal <= 1 && e->fatal != expect)
            FRAME_P2(d, SW_P_ERROR_FATAL_MISMATCH, e->code, expect);
    } else {
        FRAME_P2(d, SW_P_ERROR_UNKNOWN_CODE, e->code, e->fatal);
    }
    if (e->fatal > 1)
        FRAME_P(d, SW_P_ERROR_FATAL_VALUE);
    if (e->fatal)
        d->closed = 1;
    if (d->in_doc && !e->fatal)
        FRAME_P(d, SW_P_ERROR_INSIDE_DOCUMENT);
}

static void sw_check_begin(sw_decoder *d)
{
    const sw_msg_begin *b = &d->msg.u.begin;
    sw_u16 i;
    if (d->in_doc)
        FRAME_P(d, SW_P_BEGIN_INSIDE_DOCUMENT);
    if (d->have_revision && b->revision <= d->last_revision)
        FRAME_P2(d, SW_P_REVISION_NOT_INCREASING, b->revision, d->last_revision);
    if (b->flags & ~7U)
        FRAME_P(d, SW_P_DOC_FLAGS);
    if ((b->flags & SW_DOC_SAME_PAGE) && !(d->features & SW_FEATURE_BIT(SW_FEAT_INTERACTION)))
        FRAME_P(d, SW_P_SAME_PAGE_FEATURE);
    else if ((b->flags & SW_DOC_SAME_PAGE) && !d->docs_begun)
        FRAME_P(d, SW_P_SAME_PAGE_FIRST);
    d->docs_begun = 1;
    if (b->width < 0 || b->height < 0)
        FRAME_P(d, SW_P_DOC_NEGATIVE_SIZE);
    if (d->prm.viewport_width && b->width > (sw_i32)d->prm.viewport_width * 64)
        FRAME_P(d, SW_P_DOC_WIDER_THAN_VIEWPORT);
    d->doc_overflow_sent = 0;
    if (d->prm.document_budget && b->cost > d->prm.document_budget) {
        FRAME_P2(d, SW_P_DOC_OVER_BUDGET, b->cost, d->prm.document_budget);
        d->msg.response_code = SW_ERR_DOCUMENT_OVERFLOW;
        d->msg.response_subject = b->revision;
        d->doc_overflow_sent = 1;
    }
    sw_check_string(d, SW_FIELD_TITLE, &b->title);
    for (i = 0; i < b->url.n; i++) {
        if (b->url.p[i] > 0x7F || b->url.p[i] < 0x20) {
            FRAME_P(d, SW_P_URL_NOT_ASCII);
            break;
        }
    }
    d->last_revision = b->revision;
    d->have_revision = 1;
    d->in_doc = 1;
    d->doc_revision = b->revision;
    d->doc_objects = 0;
    d->doc_cost = sw_wide_from(0);
    d->doc_announced = b->cost;
    d->doc_have_order = 0;
    d->doc_order = 0;
    d->doc_initials = 0;
    d->doc_same_page = (sw_u8)((b->flags & SW_DOC_SAME_PAGE) != 0);
    d->doc_values = 0;
}

static void sw_check_end(sw_decoder *d)
{
    const sw_msg_end *e = &d->msg.u.end;
    if (!d->in_doc) {
        FRAME_P(d, SW_P_END_WITHOUT_BEGIN);
        return;
    }
    if (e->revision != d->doc_revision)
        FRAME_P2(d, SW_P_END_REVISION, e->revision, d->doc_revision);
    if (e->object_count != d->doc_objects)
        FRAME_P2(d, SW_P_END_OBJECT_COUNT, e->object_count, d->doc_objects);
    if (sw_wide_cmp(d->doc_cost, sw_wide_from(d->doc_announced)) != 0) {
        sw_report(d, SW_SCOPE_FRAME, SW_P_END_COST, d->doc_cost.hi, d->doc_cost.lo,
                  d->doc_announced, 0);
        if (sw_wide_cmp(d->doc_cost, sw_wide_from(d->doc_announced)) > 0
            && !d->doc_overflow_sent) {
            d->msg.response_code = SW_ERR_DOCUMENT_OVERFLOW;
            d->msg.response_subject = d->doc_revision;
            d->doc_overflow_sent = 1;
        }
    }
    d->in_doc = 0;
    d->have_completed = 1;
    d->completed_revision = d->doc_revision;
    d->completed_same_page = d->doc_same_page;
    if (d->docs_since_result < 255)
        d->docs_since_result++;
}

/* 9.4.2 step 1, in the reference's order. Every failure is a violation and
 * marks the registration invalid, so the session never refuses it (9.4.2). */
static void sw_check_register_image(sw_decoder *d)
{
    sw_msg_register_image *g = &d->msg.u.register_image;
    sw_u32 n0 = d->frame_problems;
    sw_wide want, dcost;
    if (g->image_id == 0)
        FRAME_P(d, SW_P_IMAGE_ID_ZERO);
    else if (g->image_id <= d->image_highest)
        FRAME_P2(d, SW_P_IMAGE_ID_NOT_ABOVE, g->image_id, d->image_highest);
    if (g->image_id > d->image_highest)
        d->image_highest = g->image_id;
    if (g->width == 0 || g->height == 0)
        FRAME_P(d, SW_P_IMAGE_ZERO_SIZE);
    if (sw_format_is_mask(g->format)) {
        /* 9.9.2: MASK1 with MASKS, MASK2 with MASKS_2BPP */
        sw_u16 need = g->format == SW_PF_MASK1 ? SW_FEAT_MASKS : SW_FEAT_MASKS_2BPP;
        if (!(d->features & SW_FEATURE_BIT(need)))
            FRAME_P2(d, SW_P_IMAGE_MASK_FEATURE, g->format, need);
    } else if (g->format != d->pixel_format) {
        FRAME_P2(d, SW_P_IMAGE_NOT_SESSION_FORMAT, g->format, d->pixel_format);
    }
    if (!sw_resource_bpp(g->format)) {
        FRAME_P1(d, SW_P_IMAGE_FORMAT_UNDEFINED, g->format);
        g->invalid = 1;
        return;
    }
    if (g->codec > SW_CODEC_JPEG) {
        FRAME_P1(d, SW_P_IMAGE_CODEC_UNDEFINED, g->codec);       /* 4.4 */
    } else {
        sw_u16 feat = g->codec == SW_CODEC_DEFLATE ? SW_FEAT_IMAGE_DEFLATE
                    : g->codec == SW_CODEC_JPEG ? SW_FEAT_IMAGE_JPEG : 0;
        if (feat && !(d->features & SW_FEATURE_BIT(feat)))
            FRAME_P2(d, SW_P_IMAGE_CODEC_FEATURE, g->codec, feat);
        if (g->codec == SW_CODEC_JPEG && sw_format_is_mask(g->format))
            FRAME_P1(d, SW_P_IMAGE_JPEG_MASK, g->format);
        if (g->codec == SW_CODEC_JPEG && g->width > SW_JPEG_MAX_WIDTH)
            FRAME_P1(d, SW_P_IMAGE_JPEG_WIDTH, g->width);
    }
    want = sw_image_data_size(g->width, g->height, g->format);
    if (sw_wide_cmp(want, sw_wide_from(g->decoded_size)) != 0)
        sw_report(d, SW_SCOPE_FRAME, SW_P_IMAGE_DATA_SIZE, g->decoded_size, want.hi, want.lo, 0);
    if (g->codec == SW_CODEC_RAW && g->encoded_size != g->decoded_size)
        FRAME_P2(d, SW_P_IMAGE_RAW_SIZE, g->encoded_size, g->decoded_size);
    if (g->codec == SW_CODEC_DEFLATE && g->encoded_size < SW_DEFLATE_MIN_SIZE)
        FRAME_P1(d, SW_P_IMAGE_DEFLATE_SMALL, g->encoded_size);
    if (g->codec == SW_CODEC_JPEG && g->encoded_size < SW_JPEG_MIN_SIZE)
        FRAME_P1(d, SW_P_IMAGE_JPEG_SMALL, g->encoded_size);
    if (d->prm.image_limits && g->encoded_size > d->prm.max_encoded)
        FRAME_P2(d, SW_P_IMAGE_MAX_ENCODED, g->encoded_size, d->prm.max_encoded);
    dcost = sw_wide_add(sw_wide_from(g->decoded_size), 64);
    if (g->codec != SW_CODEC_RAW && d->prm.image_limits
        && sw_wide_cmp(dcost, sw_wide_from(d->prm.max_decoded)) > 0)
        sw_report(d, SW_SCOPE_FRAME, SW_P_IMAGE_MAX_DECODED, dcost.hi, dcost.lo,
                  d->prm.max_decoded, 0);
    if (d->frame_problems != n0)
        g->invalid = 1;
}

static void sw_check_negative(sw_decoder *d, const sw_rect *r, sw_u32 field)
{
    if (r->w < 0 || r->h < 0)
        FRAME_P1(d, SW_P_NEGATIVE_RECT, field);
}

static void sw_check_region(sw_decoder *d);

static void sw_check_object(sw_decoder *d)
{
    sw_message *m = &d->msg;
    const sw_obj_header *h;
    int i;
    switch (m->op) {
    case SW_OP_RECT: h = &m->u.rect.h; break;
    case SW_OP_TEXT: h = &m->u.text.h; break;
    case SW_OP_DRAW_IMAGE: h = &m->u.draw_image.h; break;
    case SW_OP_DRAW_MASK: h = &m->u.draw_mask.h; break;
    case SW_OP_IMAGE_PLACEHOLDER: h = &m->u.placeholder.h; break;
    case SW_OP_INTERACTIVE_REGION: h = &m->u.region.h; break;
    case SW_OP_LAYER: h = &m->u.layer.h; break;
    default: h = &m->u.semantic.h; break;
    }
    if (!d->in_doc)
        return;
    m->checked = 1;
    if (d->doc_objects != 0xFFFFFFFFUL)
        d->doc_objects++;
    d->doc_cost = sw_wide_add(d->doc_cost, m->cost);
    if (h->object_id == 0)
        FRAME_P(d, SW_P_OBJECT_ID_ZERO);
    if (h->header_flags & ~1U)
        FRAME_P(d, SW_P_HEADER_FLAGS);
    if (d->doc_have_order && h->paint_order < d->doc_order)
        FRAME_P2(d, SW_P_PAINT_ORDER, h->paint_order, d->doc_order);
    d->doc_order = h->paint_order;
    d->doc_have_order = 1;
    if (h->has_clip)
        sw_check_negative(d, &h->clip, SW_FIELD_CLIP);
    switch (m->op) {
    case SW_OP_RECT:
        sw_check_negative(d, &m->u.rect.bounds, SW_FIELD_BOUNDS);
        if (m->u.rect.flags & ~1U)
            FRAME_P(d, SW_P_RECT_FLAGS);
        for (i = 0; i < 4; i++) {
            if (m->u.rect.borders[i].style > 3) {
                FRAME_P(d, SW_P_BORDER_STYLE);
                break;
            }
        }
        break;
    case SW_OP_TEXT: {
        const sw_msg_text *t = &m->u.text;
        sw_u32 count, bad;
        if (t->flags & ~3U)
            FRAME_P(d, SW_P_TEXT_FLAGS);
        if (t->char_count == 0)
            FRAME_P(d, SW_P_TEXT_EMPTY);
        if (d->charset != SW_CS_UTF8 && t->char_count != t->text.n)
            FRAME_P2(d, SW_P_TEXT_COUNT_BYTES, t->char_count, t->text.n);
        if (d->charset == SW_CS_UTF8 && sw_utf8_count(t->text.p, t->text.n, &count, &bad)
            && count != t->char_count)
            FRAME_P2(d, SW_P_TEXT_COUNT_CHARS, t->char_count, count);
        sw_check_string(d, SW_FIELD_TEXT, &t->text);
        if ((t->flags & 1) && !(d->features & SW_FEATURE_BIT(SW_FEAT_IMPLICIT_ADVANCES)))
            FRAME_P(d, SW_P_TEXT_IMPLICIT_FEATURE);
        break;
    }
    case SW_OP_DRAW_IMAGE:
        sw_check_negative(d, &m->u.draw_image.dest, SW_FIELD_DEST);
        break;
    case SW_OP_DRAW_MASK: {
        /* 9.9.3, 11.1: dest.x + dest.w and dest.y + dest.h within the fx range */
        const sw_rect *r = &m->u.draw_mask.dest;
        sw_i32 sum;
        sw_check_negative(d, r, SW_FIELD_DEST);
        if (!sw_add_i32(r->x, r->w, &sum) || !sw_add_i32(r->y, r->h, &sum))
            FRAME_P(d, SW_P_MASK_DEST_RANGE);
        break;
    }
    case SW_OP_IMAGE_PLACEHOLDER: {
        /* 9.10.1 */
        const sw_msg_placeholder *g = &m->u.placeholder;
        sw_check_negative(d, &g->dest, SW_FIELD_DEST);
        if (g->reason < SW_PH_TOO_LARGE || g->reason > SW_PH_DECODING_FAILED)
            FRAME_P1(d, SW_P_PLACEHOLDER_REASON, g->reason);
        if (g->dest.w <= 0 || g->dest.h <= 0)
            FRAME_P(d, SW_P_PLACEHOLDER_EMPTY);
        break;
    }
    case SW_OP_INTERACTIVE_REGION:
        sw_check_region(d);
        break;
    case SW_OP_LAYER: {
        const sw_msg_layer *l = &m->u.layer;
        sw_check_negative(d, &l->bounds, SW_FIELD_BOUNDS);
        if (l->h.parent_id != 0)
            FRAME_P(d, SW_P_LAYER_PARENT);
        if (l->mode != 1 && l->mode != 2)
            FRAME_P1(d, SW_P_LAYER_MODE, l->mode);
        else if (l->mode == 1 && (l->sticky_top || l->limit_bottom))
            FRAME_P(d, SW_P_LAYER_FIXED_VALUES);
        else if (l->mode == 2 && !(d->features & SW_FEATURE_BIT(SW_FEAT_STICKY_LAYERS)))
            FRAME_P(d, SW_P_LAYER_STICKY_FEATURE);
        break;
    }
    default: {
        const sw_msg_semantic *s = &m->u.semantic;
        sw_check_negative(d, &s->bounds, SW_FIELD_BOUNDS);
        if (!(d->features & SW_FEATURE_BIT(SW_FEAT_SEMANTIC_TEXT)))
            FRAME_P(d, SW_P_SEMANTIC_FEATURE);
        if (s->flags & ~1U)
            FRAME_P(d, SW_P_SEMANTIC_FLAGS);
        sw_check_string(d, SW_FIELD_TEXT, &s->text);
        break;
    }
    }
}

/* 9.5, in the reference checker's order. */
static void sw_check_region(sw_decoder *d)
{
    const sw_msg_region *g = &d->msg.u.region;
    sw_u32 i;
    int defined = g->kind >= SW_RK_LINK && g->kind <= SW_RK_SELECT;
    int experimental = g->kind >= 0x80;
    sw_check_negative(d, &g->bounds, SW_FIELD_BOUNDS);
    if (!defined && !experimental)
        FRAME_P1(d, SW_P_REGION_KIND, g->kind);
    if (g->action != SW_RA_REMOTE_CLICK && g->action != SW_RA_TEXT_ENTRY)
        FRAME_P1(d, SW_P_REGION_ACTION, g->action);
    else if (defined && g->action != (g->kind == SW_RK_TEXT_INPUT ? SW_RA_TEXT_ENTRY : SW_RA_REMOTE_CLICK))
        FRAME_P2(d, SW_P_REGION_ACTION_KIND, g->action, g->kind);
    if (defined) {
        sw_u16 allowed = g->kind == SW_RK_TEXT_INPUT ? 0x0F : g->kind == SW_RK_CHECKBOX ? 0x03
                       : g->kind == SW_RK_BUTTON ? 0x01 : 0x00;
        if (g->flags & ~allowed)
            FRAME_P1(d, SW_P_REGION_FLAGS, g->kind);
    }
    if (g->text.n > SW_REGION_TEXT_MAX) {
        FRAME_P(d, SW_P_REGION_TEXT_LONG);
    } else if (g->kind == SW_RK_TEXT_INPUT) {
        if ((g->flags & SW_RF_PASSWORD) && g->text.n)
            FRAME_P(d, SW_P_REGION_PASSWORD_VALUE);
        else
            sw_check_entered(d, SW_FIELD_VALUE, &g->text, (g->flags & SW_RF_MULTILINE) != 0);
    } else if ((g->kind == SW_RK_BUTTON || g->kind == SW_RK_CHECKBOX || g->kind == SW_RK_SELECT)
               && g->text.n) {
        FRAME_P1(d, SW_P_REGION_TEXT_KIND, g->kind);
    } else {
        for (i = 0; i < g->text.n; i++)
            if (g->text.p[i] < 0x20 || g->text.p[i] > 0x7F) {
                FRAME_P(d, SW_P_REGION_TEXT_ASCII);
                break;
            }
    }
    if (d->features & SW_FEATURE_BIT(SW_FEAT_INTERACTION)) {
        if (g->target_node == 0)
            FRAME_P(d, SW_P_REGION_TARGET_ZERO);
    } else if (g->kind != SW_RK_LINK && (defined || experimental)) {
        FRAME_P1(d, SW_P_REGION_FEATURE, g->kind);
    }
    if (g->kind == SW_RK_TEXT_INPUT && !d->frame_violation) {
        if (d->doc_values + g->text.n > SW_REGION_VALUES_MAX)
            FRAME_P(d, SW_P_REGION_VALUES_TOTAL);
        else
            d->doc_values += g->text.n;
    }
}

/* INTERACTION_RESULT (10.11): what one direction shows. */
static void sw_check_seq(sw_decoder *d, sw_u32 seq)
{
    if (seq == 0)
        FRAME_P(d, SW_P_SEQ_ZERO);
    else if (d->have_seq && seq <= d->last_seq)
        FRAME_P2(d, SW_P_SEQ_NOT_INCREASING, seq, d->last_seq);
}

static void sw_check_result(sw_decoder *d)
{
    const sw_msg_result *g = &d->msg.u.result;
    sw_u32 latest = d->have_completed ? d->completed_revision : 0;
    if (!(d->features & SW_FEATURE_BIT(SW_FEAT_INTERACTION)))
        return;                  /* the message itself is the violation (7.1) */
    if (d->in_doc)
        FRAME_P(d, SW_P_RESULT_INSIDE_DOCUMENT);
    if (g->outcome > SW_OUT_FAILED)
        FRAME_P1(d, SW_P_RESULT_OUTCOME, g->outcome);
    if (g->flags & ~SW_RESULT_NOT_SUBMITTED)
        FRAME_P(d, SW_P_RESULT_FLAGS);
    else if (g->flags && (g->outcome == SW_OUT_STALE || g->outcome == SW_OUT_REFUSED
                          || g->outcome == SW_OUT_SUPERSEDED))
        FRAME_P1(d, SW_P_RESULT_NOT_SUBMITTED, g->outcome);
    sw_check_seq(d, g->seq);
    if (g->revision != latest)
        FRAME_P2(d, SW_P_RESULT_REVISION, g->revision, latest);
    if (g->outcome == SW_OUT_REFRESHED) {
        if (!d->docs_since_result)
            FRAME_P(d, SW_P_RESULT_REFRESH_NO_DOC);
        else if (!d->completed_same_page)
            FRAME_P(d, SW_P_RESULT_REFRESH_NOT_SAME);
    }
    if (g->outcome == SW_OUT_NAVIGATED && !d->docs_since_result && !d->fragment_since_result)
        FRAME_P(d, SW_P_RESULT_NAVIGATED);
    if (!d->frame_violation) {
        d->have_seq = 1;
        d->last_seq = g->seq;
        d->docs_since_result = 0;
        d->fragment_since_result = 0;
    }
}

/* The session rules for a decoded message, in the reference checker's order. */
static void sw_check_offer(sw_decoder *d);
static void sw_check_data(sw_decoder *d);
static void sw_check_dl_end(sw_decoder *d);
static void sw_check_url(sw_decoder *d, const sw_str *u);

/* SCROLL_TO (10.9), in the reference checker's order; then whether it applies. */
static void sw_check_scroll(sw_decoder *d)
{
    sw_msg_scroll_to *t = &d->msg.u.scroll_to;
    if (t->x < 0 || t->y < 0)
        FRAME_P(d, SW_P_SCROLL_NEGATIVE);
    if (t->reason > SW_SCROLL_RESTORE)
        FRAME_P1(d, SW_P_SCROLL_REASON, t->reason);
    if (t->flags & ~SW_SCROLL_URL_ONLY)
        FRAME_P(d, SW_P_SCROLL_FLAGS);
    if (t->url.n > SW_SCROLL_URL_MAX)
        FRAME_P(d, SW_P_SCROLL_URL_LONG);
    sw_check_url(d, &t->url);
    if (t->reason == SW_SCROLL_INITIAL) {
        if (!d->in_doc) {
            FRAME_P(d, SW_P_SCROLL_INITIAL_OUTSIDE);
        } else {
            if (t->revision != d->doc_revision)
                FRAME_P2(d, SW_P_SCROLL_INITIAL_REVISION, t->revision, d->doc_revision);
            if (d->doc_initials < 255)
                d->doc_initials++;
            if (d->doc_initials > 1)
                FRAME_P(d, SW_P_SCROLL_INITIAL_TWICE);
        }
        if ((t->flags & SW_SCROLL_URL_ONLY) || t->url.n)
            FRAME_P(d, SW_P_SCROLL_INITIAL_URL);
    } else if (t->reason == SW_SCROLL_FRAGMENT && d->in_doc) {
        FRAME_P(d, SW_P_SCROLL_FRAGMENT_INSIDE);
    } else if (t->reason == SW_SCROLL_RESTORE) {
        if (!(d->features & SW_FEATURE_BIT(SW_FEAT_INTERACTION))) {
            FRAME_P(d, SW_P_RESTORE_FEATURE);
        } else {
            if (!d->in_doc) {
                FRAME_P(d, SW_P_RESTORE_OUTSIDE);
            } else {
                if (t->revision != d->doc_revision)
                    FRAME_P2(d, SW_P_RESTORE_REVISION, t->revision, d->doc_revision);
                if (!d->doc_same_page)
                    FRAME_P(d, SW_P_RESTORE_NOT_SAME_PAGE);
                if (d->doc_initials < 255)
                    d->doc_initials++;
                if (d->doc_initials > 1)
                    FRAME_P(d, SW_P_SCROLL_INITIAL_TWICE);
            }
            if (t->x || t->y)
                FRAME_P(d, SW_P_RESTORE_POSITION);
            if (t->flags || t->url.n)
                FRAME_P(d, SW_P_RESTORE_URL);
        }
    }
    if (d->frame_violation)
        t->disposition = SW_SCROLL_INVALID;
    else if (t->reason == SW_SCROLL_INITIAL)
        t->disposition = SW_SCROLL_AT_END;
    else if (t->reason == SW_SCROLL_RESTORE)
        t->disposition = SW_SCROLL_KEEP;
    else if (!d->have_completed || t->revision != d->completed_revision)
        t->disposition = SW_SCROLL_IGNORED;
    else
        t->disposition = SW_SCROLL_NOW;
    if (t->disposition == SW_SCROLL_NOW)
        d->fragment_since_result = 1;
}

static void sw_check(sw_decoder *d)
{
    sw_message *m = &d->msg;
    sw_u16 op = m->op;
    if (d->closed)
        FRAME_P(d, SW_P_AFTER_FATAL);
    if (d->expect_ack) {
        /* HELLO_ACK, or a fatal ERROR ending the session before it: section 6.4
           (UNSUPPORTED_CAPABILITY) and 7.1 (a violation in the client's first frame) */
        if (op != SW_OP_HELLO_ACK && !(op == SW_OP_ERROR && m->u.error.fatal == 1))
            FRAME_P(d, SW_P_FIRST_NOT_ACK);
        d->expect_ack = 0;
    } else if (op == SW_OP_HELLO_ACK && d->prm.preamble) {
        FRAME_P(d, SW_P_ACK_AFTER_HANDSHAKE);
    }
    if ((sw_is_object(op) || (op >= SW_OP_DEFINE_FONT && op <= SW_OP_IMAGE_DATA)) && !d->in_doc)
        FRAME_P(d, SW_P_OUTSIDE_DOCUMENT);
    if (sw_feature_of(op) && !(d->features & SW_FEATURE_BIT(sw_feature_of(op))))
        FRAME_P2(d, SW_P_FEATURE_MISSING, op, sw_feature_of(op));
    if (op >= SW_OP_DOWNLOAD_OFFER && op <= SW_OP_DOWNLOAD_END && d->in_doc)
        FRAME_P(d, SW_P_DL_IN_DOCUMENT);
    switch (op) {
    case SW_OP_DOWNLOAD_OFFER: sw_check_offer(d); break;
    case SW_OP_DOWNLOAD_DATA: sw_check_data(d); break;
    case SW_OP_DOWNLOAD_END: sw_check_dl_end(d); break;
    case SW_OP_SCROLL_TO: sw_check_scroll(d); break;
    case SW_OP_INTERACTION_RESULT: sw_check_result(d); break;
    case SW_OP_HELLO_ACK: sw_check_hello_ack(d); break;
    case SW_OP_ERROR: sw_check_error(d); break;
    case SW_OP_BEGIN_DOCUMENT: sw_check_begin(d); break;
    case SW_OP_END_DOCUMENT: sw_check_end(d); break;
    case SW_OP_DEFINE_FONT: {
        const sw_msg_define_font *f = &m->u.define_font;
        if (f->font_id < 1 || f->font_id > SW_MAX_FONT_IDS)
            FRAME_P1(d, SW_P_FONT_ID_RANGE, f->font_id);
        if (f->size <= 0)
            FRAME_P(d, SW_P_FONT_SIZE);
        if (f->decoration & ~3U)
            FRAME_P(d, SW_P_FONT_DECORATION);
        break;
    }
    case SW_OP_REGISTER_IMAGE: sw_check_register_image(d); break;
    case SW_OP_IMAGE_DATA:
        if (m->u.image_data.data_len == 0)
            FRAME_P(d, SW_P_IMAGE_EMPTY_CHUNK);
        break;
    default: break;
    }
    if (sw_is_object(op))
        sw_check_object(d);
}

/* ------------------------------------------------------------ downloads */

static void sw_check_url(sw_decoder *d, const sw_str *u)
{
    sw_u32 i;
    for (i = 0; i < u->n; i++)
        if (u->p[i] < 0x20 || u->p[i] > 0x7F) {
            FRAME_P(d, SW_P_URL_NOT_ASCII);
            return;
        }
}

static void sw_check_offer(sw_decoder *d)
{
    const sw_msg_download_offer *o = &d->msg.u.download_offer;
    sw_download *dl = &d->dl;
    if (o->download_id == 0)
        FRAME_P(d, SW_P_DL_ID_ZERO);
    else if (o->download_id <= dl->last_id)
        FRAME_P2(d, SW_P_DL_ID_NOT_INCREASING, o->download_id, dl->last_id);
    if (o->flags & ~SW_DL_SIZE_KNOWN)
        FRAME_P(d, SW_P_DL_OFFER_FLAGS);
    if (!(o->flags & SW_DL_SIZE_KNOWN) && (o->size.hi || o->size.lo))
        FRAME_P(d, SW_P_DL_SIZE_UNKNOWN);
    if (o->filename.n > SW_DL_FILENAME_MAX)
        FRAME_P(d, SW_P_DL_FILENAME_LONG);
    sw_check_string(d, SW_FIELD_FILENAME, &o->filename);
    if (o->url.n > SW_DL_URL_MAX)
        FRAME_P(d, SW_P_DL_URL_LONG);
    sw_check_url(d, &o->url);
    if (o->download_id > dl->last_id)
        dl->last_id = o->download_id;
    if (dl->state != SW_DLS_IDLE) {
        FRAME_P1(d, SW_P_DL_OFFER_OPEN, dl->id);
        return;
    }
    dl->state = SW_DLS_OFFERED;
    dl->id = o->download_id;
    dl->size_known = (sw_u8)(o->flags & SW_DL_SIZE_KNOWN);
    dl->size = dl->size_known ? o->size : sw_wide_from(0);
    dl->max_size = sw_wide_max();
    dl->granted = sw_wide_from(0);
    dl->received = sw_wide_from(0);
}

/* The open download a DOWNLOAD_DATA or DOWNLOAD_END refers to: 1, or 0 after
 * reporting why there is none. */
static int sw_dl_open(sw_decoder *d, sw_u32 id)
{
    if (d->dl.state == SW_DLS_IDLE) {
        FRAME_P1(d, SW_P_DL_NONE, d->msg.op);
        return 0;
    }
    if (id != d->dl.id) {
        FRAME_P2(d, SW_P_DL_WRONG_ID, id, d->dl.id);
        return 0;
    }
    return 1;
}

static void sw_report_wide2(sw_decoder *d, sw_u16 code, sw_wide a, sw_wide b)
{
    sw_report(d, SW_SCOPE_FRAME, code, a.hi, a.lo, b.hi, b.lo);
}

static void sw_check_data(sw_decoder *d)
{
    const sw_msg_download_data *g = &d->msg.u.download_data;
    sw_download *dl = &d->dl;
    sw_wide end;
    int open = sw_dl_open(d, g->download_id);
    if (g->data_len == 0)
        FRAME_P(d, SW_P_DL_EMPTY);
    if (!open)
        return;
    if (sw_wide_cmp(g->offset, dl->received) != 0)
        sw_report_wide2(d, SW_P_DL_OFFSET, g->offset, dl->received);
    if (!sw_wide_add_ok(dl->received, sw_wide_from(g->data_len), &end))
        end = sw_wide_max();     /* beyond every limit */
    if (g->data_len) {
        if (sw_wide_cmp(end, dl->granted) > 0)
            sw_report_wide2(d, SW_P_DL_CREDIT, end, dl->granted);
        if (dl->size_known && sw_wide_cmp(end, dl->size) > 0)
            sw_report_wide2(d, SW_P_DL_SIZE, end, dl->size);
        if (sw_wide_cmp(end, dl->max_size) > 0)
            sw_report_wide2(d, SW_P_DL_MAX_SIZE, end, dl->max_size);
    }
    dl->received = end;
}

static void sw_check_dl_end(sw_decoder *d)
{
    sw_msg_download_end *e = &d->msg.u.download_end;
    sw_download *dl = &d->dl;
    int open = sw_dl_open(d, e->download_id);
    if (e->message.n > SW_DL_MESSAGE_MAX)
        FRAME_P(d, SW_P_DL_MESSAGE_LONG);
    if (!open)
        return;
    if (sw_wide_cmp(e->total, dl->received) != 0)
        sw_report_wide2(d, SW_P_DL_TOTAL, e->total, dl->received);
    if (e->status == SW_DL_COMPLETE && dl->size_known && sw_wide_cmp(e->total, dl->size) != 0)
        sw_report_wide2(d, SW_P_DL_COMPLETE_SIZE, e->total, dl->size);
    e->state = dl->state;
    dl->state = SW_DLS_IDLE;
}

int sw_dl_accept(sw_decoder *d, sw_writer *w, sw_u32 credit, sw_wide max_size)
{
    sw_download *dl = &d->dl;
    if (dl->state != SW_DLS_OFFERED || credit == 0
        || (dl->size_known && sw_wide_cmp(dl->size, max_size) > 0))
        return SW_E_PARAM;
    if (w) {
        sw_enc_download_accept(w, dl->id, credit, max_size);
        if (sw_w_status(w) != SW_OK)
            return sw_w_status(w);
    }
    dl->state = SW_DLS_ACTIVE;
    dl->granted = sw_wide_from(credit);
    dl->max_size = max_size;
    return SW_OK;
}

int sw_dl_credit(sw_decoder *d, sw_writer *w, sw_u32 credit)
{
    sw_download *dl = &d->dl;
    sw_wide g, out;
    if (dl->state != SW_DLS_ACTIVE || credit == 0
        || !sw_wide_add_ok(dl->granted, sw_wide_from(credit), &g)
        || !sw_wide_sub_ok(g, dl->received, &out) || out.hi != 0)
        return SW_E_PARAM;
    if (w) {
        sw_enc_download_credit(w, dl->id, credit);
        if (sw_w_status(w) != SW_OK)
            return sw_w_status(w);
    }
    dl->granted = g;
    return SW_OK;
}

int sw_dl_cancel(sw_decoder *d, sw_writer *w, sw_u8 reason)
{
    sw_download *dl = &d->dl;
    if (dl->state != SW_DLS_OFFERED && dl->state != SW_DLS_ACTIVE)
        return SW_E_PARAM;
    if (reason < SW_DL_REJECTED || reason > SW_DL_OTHER)
        return SW_E_PARAM;
    if (w) {
        sw_enc_download_cancel(w, dl->id, reason);
        if (sw_w_status(w) != SW_OK)
            return sw_w_status(w);
    }
    dl->state = SW_DLS_CANCELLING;
    return SW_OK;
}

sw_wide sw_dl_outstanding(const sw_decoder *d)
{
    sw_wide out;
    if (d->dl.state == SW_DLS_IDLE || !sw_wide_sub_ok(d->dl.granted, d->dl.received, &out))
        return sw_wide_from(0);
    return out;
}

/* ----------------------------------------------------- frame completion */

static void sw_begin_message(sw_decoder *d)
{
    d->msg.op = d->op;
    d->msg.length = d->length;
    d->msg.offset = d->frame_offset;
    d->msg.cost = 0;
    d->msg.checked = 0;
    d->msg.response_code = 0;
    d->msg.response_subject = 0;
    d->frame_violation = 0;
    d->first_violation = 0;
}

/* After the checks: strict mode stops on a violation. */
static int sw_deliver(sw_decoder *d)
{
    if (d->prm.strict && d->frame_violation)
        return sw_stop(d, SW_STOP_PROTOCOL, d->first_violation, SW_ERR_PROTOCOL_VIOLATION,
                       d->op, (d->msg.op != SW_OP_IMAGE_DATA && d->msg.op != SW_OP_DOWNLOAD_DATA)
                       || d->got == d->length);
    if (d->prm.strict && d->msg.op == SW_OP_ERROR && d->msg.u.error.fatal) {
        /* the server closes after a fatal ERROR (10.6) */
        d->state = ST_STOPPED;
        d->fatal.reason = SW_STOP_CLOSED;
        d->fatal.problem = 0;
        d->fatal.client_error = 0;
    }
    return SW_EV_MESSAGE;
}

/* A complete payload of a known message (not IMAGE_DATA). */
static int sw_frame_complete(sw_decoder *d, const sw_u8 *payload)
{
    sw_problem err;
    sw_u8 i;
    d->state = ST_HEADER;
    sw_count_frame(d);
    sw_begin_message(d);
    memset(&err, 0, sizeof(err));
    if (!sw_decode_payload(d, payload, d->length, &err)) {
        err.scope = SW_SCOPE_FRAME;
        err.severity = SW_SEV_FATAL;
        sw_emit(d, &err);
        return sw_stop(d, SW_STOP_PROTOCOL, err.code, SW_ERR_PROTOCOL_VIOLATION, d->op, 1);
    }
    for (i = 0; i < d->nqueued; i++)
        sw_emit(d, &d->queued[i]);
    if (sw_is_object(d->op))
        d->msg.cost = sw_object_cost(&d->msg);
    sw_check(d);
    return sw_deliver(d);
}

/* ------------------------------------------------------------------ feed */

static sw_u32 sw_min_avail(sw_u32 want, sw_size avail)
{
    if ((sw_size)want <= avail && (sw_u32)(sw_size)want == want)
        return want;
    return (sw_u32)avail;
}

static void sw_header_done(sw_decoder *d)
{
    d->length = sw_get_u32(d->hdr);
    d->op = sw_get_u16(d->hdr + 4);
    d->got = 0;
    d->hdr_have = 0;
}

int sw_feed(sw_decoder *d, const sw_u8 *in, sw_size len, sw_size *used)
{
    sw_size i = 0;
    int ev = SW_EV_NEED_INPUT;
    sw_u32 n;

    while (ev == SW_EV_NEED_INPUT) {
        sw_size avail = len - i;
        switch (d->state) {
        case ST_PREAMBLE:
            if (!avail)
                goto out;
            n = sw_min_avail(8U - d->pre.have, avail);
            memcpy(d->hdr + d->pre.have, in + i, (sw_size)n);
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->pre.have = (sw_u8)(d->pre.have + n);
            if (d->pre.have < 8)
                break;
            memcpy(d->pre.magic, d->hdr, 4);
            d->pre.major = d->hdr[4];
            d->pre.minor = d->hdr[5];
            d->pre.status = sw_get_u16(d->hdr + 6);
            if (memcmp(d->hdr, "SPWB", 4) != 0) {
                sw_report(d, SW_SCOPE_STREAM, SW_P_BAD_MAGIC, 0, 0, 0, 0);
                ev = sw_stop(d, SW_STOP_PREAMBLE, SW_P_BAD_MAGIC, 0, 0, 0);
                break;
            }
            if (d->pre.status != 0) {
                d->state = ST_REASON_LEN;
                d->hdr_have = 0;
                break;
            }
            if (d->pre.major != SW_VERSION_MAJOR || d->pre.minor != SW_VERSION_MINOR) {
                sw_report(d, SW_SCOPE_STREAM, SW_P_VERSION_NOT_OFFERED,
                          d->pre.major, d->pre.minor, 0, 0);
                ev = sw_stop(d, SW_STOP_PREAMBLE, SW_P_VERSION_NOT_OFFERED, 0, 0, 0);
                break;
            }
            d->state = ST_HEADER;
            ev = SW_EV_PREAMBLE;
            break;

        case ST_REASON_LEN:
            if (!avail)
                goto out;
            n = sw_min_avail(2U - d->hdr_have, avail);
            memcpy(d->hdr + d->hdr_have, in + i, (sw_size)n);
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->hdr_have = (sw_u8)(d->hdr_have + n);
            if (d->hdr_have < 2)
                break;
            d->hdr_have = 0;
            d->pre.reason_len = sw_get_u16(d->hdr);
            d->pre.have_reason_len = 1;
            d->pre.reason.p = 0;
            d->pre.reason.n = 0;
            if (d->pre.status != 1 && d->pre.status != 2)
                sw_report(d, SW_SCOPE_STREAM, SW_P_UNKNOWN_STATUS, d->pre.status, 0, 0, 0);
            d->got = 0;
            d->state = ST_REASON;
            break;

        case ST_REASON:
            if (d->got == 0 && avail >= (sw_size)d->pre.reason_len) {
                /* complete in this input: no copy */
                d->pre.reason.p = d->pre.reason_len ? in + i : 0;
                d->pre.reason.n = d->pre.reason_len;
                i += d->pre.reason_len;
                d->pos = sw_wide_add(d->pos, d->pre.reason_len);
                d->state = ST_REFUSED;
                ev = SW_EV_PREAMBLE;
                break;
            }
            if (!avail)
                goto out;
            if (!sw_ensure(d, d->pre.reason_len)) {
                sw_report(d, SW_SCOPE_STREAM, SW_P_NOMEM, d->pre.reason_len, 0, 0, 0);
                ev = sw_stop(d, SW_STOP_NOMEM, SW_P_NOMEM, 0, 0, 0);
                break;
            }
            n = sw_min_avail(d->pre.reason_len - d->got, avail);
            memcpy(d->buf + d->got, in + i, (sw_size)n);
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->got += n;
            d->pre.reason.p = d->buf;
            d->pre.reason.n = (sw_u16)d->got;
            if (d->got == d->pre.reason_len) {
                d->state = ST_REFUSED;
                ev = SW_EV_PREAMBLE;
            }
            break;

        case ST_REFUSED:
        case ST_STOPPED:
            if (!avail)
                goto out;
            while (avail) {
                /* size_t may be wider than 32 bits */
                n = sw_min_avail(0x7FFFFFFFUL, avail);
                d->after_stop = sw_wide_add(d->after_stop, n);
                d->pos = sw_wide_add(d->pos, n);
                avail -= (sw_size)n;
            }
            i = len;
            goto out;

        case ST_HEADER:
            if (!avail)
                goto out;
            if (d->hdr_have == 0)
                d->frame_offset = d->pos;
            n = sw_min_avail(6U - d->hdr_have, avail);
            memcpy(d->hdr + d->hdr_have, in + i, (sw_size)n);
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->hdr_have = (sw_u8)(d->hdr_have + n);
            if (d->hdr_have < 6)
                break;
            sw_header_done(d);
            if (d->length > d->prm.max_message - SW_HEADER_SIZE) {
                sw_wide size = sw_wide_add(sw_wide_from(d->length), SW_HEADER_SIZE);
                sw_problem p;
                p.code = SW_P_TOO_LARGE;
                p.scope = SW_SCOPE_STREAM;
                p.severity = SW_SEV_FATAL;
                p.v[0] = d->frame_offset.hi;
                p.v[1] = d->frame_offset.lo;
                p.v[2] = size.hi;
                p.v[3] = size.lo;
                p.v[4] = d->prm.max_message;
                p.v[5] = 0;
                sw_emit(d, &p);
                ev = sw_stop(d, SW_STOP_TOO_LARGE, SW_P_TOO_LARGE, SW_ERR_MESSAGE_TOO_LARGE, 0, 0);
                break;
            }
            if (d->op == SW_OP_IMAGE_DATA || d->op == SW_OP_DOWNLOAD_DATA)
                d->state = ST_IMGHDR;
            else if (sw_is_s2c(d->op))
                d->state = ST_BODY;
            else if (d->op < SW_PLATFORM_OPS)   /* 7.1: only 0xF000-0xFFFF are skipped */
                d->state = ST_DISCARD;
            else
                d->state = ST_SKIP;
            break;

        case ST_BODY:
            if (d->got == 0 && avail >= (sw_size)d->length
                && (sw_u32)(sw_size)d->length == d->length) {
                /* the whole payload is in this input: decode it in place */
                const sw_u8 *p = d->length ? in + i : 0;
                i += (sw_size)d->length;
                d->pos = sw_wide_add(d->pos, d->length);
                ev = sw_frame_complete(d, p);
                break;
            }
            if (!avail)
                goto out;
            if (!sw_ensure(d, d->length)) {
                sw_report(d, SW_SCOPE_STREAM, SW_P_NOMEM, d->length, 0, 0, 0);
                ev = sw_stop(d, SW_STOP_NOMEM, SW_P_NOMEM, 0, 0, 0);
                break;
            }
            n = sw_min_avail(d->length - d->got, avail);
            memcpy(d->buf + d->got, in + i, (sw_size)n);
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->got += n;
            if (d->got == d->length)
                ev = sw_frame_complete(d, d->buf);
            break;

        case ST_IMGHDR: {
            /* IMAGE_DATA: u32 image_id, u32 offset; DOWNLOAD_DATA: u32
             * download_id, u64 offset. The data is never buffered. */
            sw_u32 hlen = d->op == SW_OP_DOWNLOAD_DATA ? 12U : 8U;
            sw_u32 want = d->length < hlen ? d->length : hlen;
            if (d->got < want) {
                if (!avail)
                    goto out;
                n = sw_min_avail(want - d->got, avail);
                memcpy(d->hdr + d->got, in + i, (sw_size)n);
                i += n;
                d->pos = sw_wide_add(d->pos, n);
                d->got += n;
                if (d->got < want)
                    break;
            }
            if (d->length < hlen) {
                /* the reference reads the id, then the offset */
                sw_problem p;
                sw_count_frame(d);
                p.code = SW_P_SHORT;
                p.scope = SW_SCOPE_FRAME;
                p.severity = SW_SEV_FATAL;
                p.v[0] = d->length < 4 ? 4 : hlen - 4;
                p.v[1] = d->length < 4 ? 0 : 4;
                p.v[2] = d->length < 4 ? d->length : d->length - 4;
                p.v[3] = p.v[4] = p.v[5] = 0;
                sw_emit(d, &p);
                ev = sw_stop(d, SW_STOP_PROTOCOL, SW_P_SHORT, SW_ERR_PROTOCOL_VIOLATION, d->op, 1);
                break;
            }
            sw_begin_message(d);
            if (d->op == SW_OP_DOWNLOAD_DATA) {
                d->msg.u.download_data.download_id = sw_get_u32(d->hdr);
                d->msg.u.download_data.offset = sw_get_u64(d->hdr + 4);
                d->msg.u.download_data.data_len = d->length - 12;
            } else {
                d->msg.u.image_data.image_id = sw_get_u32(d->hdr);
                d->msg.u.image_data.offset = sw_get_u32(d->hdr + 4);
                d->msg.u.image_data.data_len = d->length - 8;
            }
            d->state = ST_IMGDATA;
            sw_check(d);
            ev = sw_deliver(d);
            break;
        }

        case ST_IMGDATA:
            if (d->got == d->length) {
                sw_count_frame(d);
                d->state = ST_HEADER;
                ev = d->op == SW_OP_DOWNLOAD_DATA ? SW_EV_DOWNLOAD_END : SW_EV_IMAGE_END;
                break;
            }
            if (!avail)
                goto out;
            n = sw_min_avail(d->length - d->got, avail);
            d->chunk = in + i;
            d->chunk_len = n;
            i += n;
            d->pos = sw_wide_add(d->pos, n);
            d->got += n;
            ev = d->op == SW_OP_DOWNLOAD_DATA ? SW_EV_DOWNLOAD_CHUNK : SW_EV_IMAGE_CHUNK;
            break;

        case ST_SKIP:
        case ST_DISCARD:
            if (d->got < d->length) {
                if (!avail)
                    goto out;
                n = sw_min_avail(d->length - d->got, avail);
                i += n;
                d->pos = sw_wide_add(d->pos, n);
                d->got += n;
                if (d->got < d->length)
                    break;
            }
            sw_count_frame(d);
            sw_begin_message(d);
            if (d->state == ST_SKIP) {
                d->state = ST_HEADER;
                if (d->closed)
                    FRAME_P(d, SW_P_AFTER_FATAL);
                if (d->prm.strict && d->frame_violation)
                    ev = sw_stop(d, SW_STOP_PROTOCOL, d->first_violation,
                                 SW_ERR_PROTOCOL_VIOLATION, d->op, 1);
                else
                    ev = SW_EV_SKIPPED;
                break;
            }
            /* (SW_P_UNIMPLEMENTED_MESSAGE: no message of 0.3 is unimplemented) */
            if (sw_is_c2s(d->op)) {
                FRAME_P1(d, SW_P_WRONG_DIRECTION, d->op);
                ev = sw_stop(d, SW_STOP_PROTOCOL, SW_P_WRONG_DIRECTION,
                             SW_ERR_PROTOCOL_VIOLATION, d->op, 1);
            } else {
                FRAME_P1(d, SW_P_UNKNOWN_CRITICAL, d->op);
                ev = sw_stop(d, SW_STOP_UNSUPPORTED, SW_P_UNKNOWN_CRITICAL,
                             SW_ERR_UNSUPPORTED_MESSAGE, d->op, 1);
            }
            break;

        default:
            goto out;
        }
    }
out:
    *used = i;
    return ev;
}

int sw_finish(sw_decoder *d)
{
    int clean = 1;
    sw_wide w;
    switch (d->state) {
    case ST_PREAMBLE:
        sw_report(d, SW_SCOPE_STREAM, SW_P_TRUNC_PREAMBLE, 0, 0, 0, 0);
        return 0;
    case ST_REASON_LEN:
    case ST_REASON:
        sw_report(d, SW_SCOPE_STREAM, SW_P_TRUNC_REASON, 0, 0, 0, 0);
        return 0;
    case ST_REFUSED:
        if (d->after_stop.hi || d->after_stop.lo) {
            sw_report(d, SW_SCOPE_STREAM, SW_P_AFTER_REFUSAL,
                      d->after_stop.hi, d->after_stop.lo, 0, 0);
            return 0;
        }
        return 1;
    case ST_HEADER:
        if (d->hdr_have) {
            w = d->frame_offset;
            sw_report(d, SW_SCOPE_STREAM, SW_P_TRUNC_HEADER, w.hi, w.lo, 0, 0);
            clean = 0;
        }
        break;
    case ST_IMGDATA:
        if (d->got == d->length) {
            sw_count_frame(d);
            d->state = ST_HEADER;
            break;
        }
        /* fall through */
    case ST_BODY:
    case ST_IMGHDR:
    case ST_SKIP:
    case ST_DISCARD: {
        sw_problem p;
        p.code = SW_P_TRUNC_FRAME;
        p.scope = SW_SCOPE_STREAM;
        p.severity = SW_SEV_END;
        p.v[0] = d->frame_offset.hi;
        p.v[1] = d->frame_offset.lo;
        p.v[2] = d->length;
        p.v[3] = d->got;
        p.v[4] = p.v[5] = 0;
        sw_emit(d, &p);
        clean = 0;
        break;
    }
    case ST_STOPPED:
        clean = 0;
        if (d->fatal.reason == SW_STOP_PREAMBLE)
            return 0;
        if (d->fatal.reason == SW_STOP_CLOSED)
            clean = 1;
        if (d->failed_frame && (d->after_stop.hi || d->after_stop.lo))
            sw_report(d, SW_SCOPE_STREAM, SW_P_UNPROCESSED,
                      d->after_stop.hi, d->after_stop.lo, 0, 0);
        break;
    default:
        break;
    }
    if (d->in_doc) {
        sw_report(d, SW_SCOPE_STREAM, SW_P_ENDS_IN_DOCUMENT, 0, 0, 0, 0);
        clean = 0;
    }
    return clean;
}
