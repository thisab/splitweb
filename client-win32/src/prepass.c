/* Splitweb Win32 client: the paint's image pre-pass and the report queue
 * (C2f). See prepass.h. */
#include "prepass.h"

void pp_queue_init(pp_queue *q, pp_report *mem, unsigned cap)
{
    q->q = mem;
    q->cap = mem ? cap : 0;
    q->head = q->n = 0;
    q->queued = q->sent = q->full = 0;
}

unsigned pp_drain(pp_queue *q, sw_session *s, void (*lost)(void *u, const sw_response *r), void *u)
{
    sw_response r;
    unsigned k = 0;
    while (sw_paint_report(s, &r)) {
        if (q->n >= q->cap) {
            q->full++;
            if (lost)
                lost(u, &r);
            continue;
        }
        q->q[(q->head + q->n) % q->cap].code = r.code;
        q->q[(q->head + q->n) % q->cap].subject = r.subject;
        q->n++;
        q->queued++;
        k++;
    }
    return k;
}

int pp_flush(pp_queue *q, int (*room)(void *u), void (*send)(void *u, sw_u16 code, sw_u32 subject),
             void *u)
{
    while (q->n) {
        if (room && !room(u))
            return 0;
        send(u, q->q[q->head].code, q->q[q->head].subject);
        q->head = (q->head + 1) % q->cap;
        q->n--;
        q->sent++;
    }
    return 1;
}

int pp_report_room(int net, int open, unsigned long out_free, unsigned long need)
{
    if (!net)
        return 1;
    return open && out_free >= need;
}

static void shift(sw_drect *d, sw_i32 ox, sw_i32 oy)
{
    d->x0 = sw_sat_add(d->x0, ox);
    d->x1 = sw_sat_add(d->x1, ox);
    sw_drect_offset(d, oy);
}

int pp_record_shows(const sw_rec *rec, const sw_drect *area, sw_i32 ox, sw_i32 oy, sw_u32 *id)
{
    const sw_rect *c;
    sw_drect r, cl, v;
    if (rec->type == SW_REC_IMAGE) {
        const sw_rec_image *b = (const sw_rec_image *)sw_rec_body(rec);
        sw_rect_device(&b->dest, &r);
        *id = b->image_id;
    } else if (rec->type == SW_REC_MASK) {
        const sw_rec_mask *b = (const sw_rec_mask *)sw_rec_body(rec);
        sw_rect_device(&b->dest, &r);
        *id = b->image_id;
    } else {
        return 0;
    }
    shift(&r, ox, oy);
    if (sw_drect_empty(&r))
        return 0;
    /* the record's clip within the area, as the band loop clips it */
    c = sw_rec_clip(rec);
    if (!c) {
        cl = *area;
    } else {
        sw_drect d;
        sw_rect_device(c, &d);
        shift(&d, ox, oy);
        if (!sw_drect_intersect(&d, area, &cl))
            return 0;
    }
    return sw_drect_intersect(&r, &cl, &v);
}

int pp_begin(pp_paint *p, sw_session *s, const sw_drect *area, sw_i32 ox, sw_i32 sy,
             const sw_rec *const *list, int n, void (*want)(void *u, sw_u32 id), void *u)
{
    const sw_doc *d;
    const sw_rec *rec;
    sw_iter it;
    int i;
    if (!s || p->open || sw_paint_begin(s) != SW_OK)
        return 0;
    p->open = 1;
    p->wanted = 0;
    d = sw_session_document(s);
    for (i = 0, rec = !d ? 0 : n >= 0 ? (n ? list[0] : 0) : sw_doc_first(d, &it); rec;
         rec = n >= 0 ? (++i < n ? list[i] : 0) : sw_doc_next(&it)) {
        sw_u32 id;
        if (pp_record_shows(rec, area, ox, sw_layer_offset(d, rec->layer, sy), &id)) {
            sw_paint_want(s, id);
            if (want)
                want(u, id);
            p->wanted++;
        }
    }
    sw_paint_prepare(s);
    return 1;
}

void pp_end(pp_paint *p, sw_session *s, pp_queue *q, void (*lost)(void *u, const sw_response *r),
            void *u)
{
    if (!p->open)
        return;
    p->open = 0;
    if (!s)
        return;
    sw_paint_end(s);
    pp_drain(q, s, lost, u);
}
