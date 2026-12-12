/* Session: the decoder plus the tables a client keeps (fonts, images, the
 * display tree), the checks that need them, and memory accounting.
 * docs/DECISIONS.md D-065 to D-073. */
#include <string.h>
#include "sw_internal.h"

/* --------------------------------------------------- memory accounting */

/* -------------------------------------------------------------- sinks */

/* Storage for images of 0 bytes, never written. */
static const sw_u8 sw_no_pixels[1] = { 0 };

static void *sink_default_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    (void)user;
    if (info->encoded_size == 0)
        return (void *)sw_no_pixels;
    if ((sw_u32)(sw_size)info->encoded_size != info->encoded_size)
        return 0;
    return mem->alloc(mem->user, (sw_size)info->encoded_size);
}

static void sink_default_write(void *user, void *image, const sw_image_info *info,
                               sw_u32 offset, const sw_u8 *p, sw_u32 n)
{
    (void)user;
    (void)info;
    memcpy((sw_u8 *)image + (sw_size)offset, p, (sw_size)n);
}

static const sw_u8 *sink_default_read(void *user, void *image, const sw_image_info *info,
                                      sw_u32 offset, sw_u32 *n)
{
    (void)user;
    *n = info->encoded_size - offset;
    return (const sw_u8 *)image + (sw_size)offset;
}

static void sink_default_destroy(void *user, const sw_allocator *mem, void *image,
                                 const sw_image_info *info)
{
    (void)user;
    if (info->encoded_size)
        mem->free(mem->user, image, (sw_size)info->encoded_size);
}

void sw_sink_default(sw_image_sink *s)
{
    s->create = sink_default_create;
    s->write = sink_default_write;
    s->read = sink_default_read;
    s->destroy = sink_default_destroy;
    s->user = 0;
}

static void *sink_null_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    (void)user;
    (void)mem;
    (void)info;
    return (void *)sw_no_pixels;
}

static void sink_null_write(void *user, void *image, const sw_image_info *info,
                            sw_u32 offset, const sw_u8 *p, sw_u32 n)
{
    (void)user;
    (void)image;
    (void)info;
    (void)offset;
    (void)p;
    (void)n;
}

static const sw_u8 *sink_null_read(void *user, void *image, const sw_image_info *info,
                                   sw_u32 offset, sw_u32 *n)
{
    (void)user;
    (void)image;
    (void)info;
    (void)offset;
    *n = 0;
    return 0;
}

static void sink_null_destroy(void *user, const sw_allocator *mem, void *image,
                              const sw_image_info *info)
{
    (void)user;
    (void)mem;
    (void)image;
    (void)info;
}

void sw_sink_null(sw_image_sink *s)
{
    s->create = sink_null_create;
    s->write = sink_null_write;
    s->read = sink_null_read;
    s->destroy = sink_null_destroy;
    s->user = 0;
}

/* ----------------------------------------------------------- problems */

/* Internal image flags. */
#define IF_LAYOUT_OK 0x01
#define IF_PAD_FOUND 0x02
#define IF_BAD_FOUND 0x04
#define IF_IN_DOC    0x08     /* registered in the open document */
#define IF_REF_CUR   0x10     /* named by the document being received (10.5) */
#define IF_REF_LAST  0x20     /* named by the last completed document (10.5) */

/* What the IMAGE_DATA frame in progress does. */
#define CUR_IGNORE 0  /* consumed and ignored */
#define CUR_UNREG  1  /* checker: report an unregistered image at the end */
#define CUR_LIVE   2  /* written to the image s->cur - 1 */

static int strict(const sw_session *s)
{
    return s->prm.dec.strict != 0;
}

static void s_stop(sw_session *s, sw_u16 code)
{
    const sw_decoder *d = &s->dec;
    s->stopped = 1;
    s->fatal.reason = SW_STOP_PROTOCOL;
    s->fatal.problem = code;
    s->fatal.client_error = SW_ERR_PROTOCOL_VIOLATION;
    s->fatal.subject = d->msg.op;
    s->fatal.frame_complete = (sw_u8)(d->msg.op != SW_OP_IMAGE_DATA || d->got == d->length);
    s->fatal.op = d->msg.op;
    s->fatal.length = d->msg.length;
    s->fatal.offset = d->msg.offset;
}

static void s_report6(sw_session *s, sw_u16 code, sw_u8 sev,
                      sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 e, sw_u32 f, sw_u32 g);

static void s_report(sw_session *s, sw_u16 code, sw_u8 sev,
                     sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 e, sw_u32 f)
{
    s_report6(s, code, sev, a, b, c, e, f, 0);
}

static void s_report6(sw_session *s, sw_u16 code, sw_u8 sev,
                      sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 e, sw_u32 f, sw_u32 g)
{
    sw_problem p;
    if (s->stopped)
        return;
    p.code = code;
    p.scope = SW_SCOPE_FRAME;
    p.severity = sev;
    p.v[0] = a;
    p.v[1] = b;
    p.v[2] = c;
    p.v[3] = e;
    p.v[4] = f;
    p.v[5] = g;
    if (s->prm.dec.on_problem)
        s->prm.dec.on_problem(s->prm.dec.problem_user, &p);
    if (sev == SW_SEV_VIOLATION && strict(s))
        s_stop(s, code);
}

#define VIOL(s, code, a, b) s_report((s), (code), SW_SEV_VIOLATION, (a), (b), 0, 0, 0)

static void s_respond(sw_session *s, sw_u16 code, sw_u32 subject)
{
    if (s->nresp < sizeof(s->resp) / sizeof(s->resp[0])) {
        s->resp[s->nresp].code = code;
        s->resp[s->nresp].subject = subject;
        s->nresp++;
    }
}

/* -------------------------------------------------------------- setup */

void sw_session_params_default(sw_session_params *p)
{
    memset(p, 0, sizeof(*p));
    sw_params_default(&p->dec);
    p->image_budget = 0xFFFFFFFFUL;
    p->decode_reserve = 0;
    p->max_images = 1024;
    p->budget_check = 1;
    p->count_check = 1;
    p->palette = 256;
    p->doc_bytes_max = 0;
    p->block_size = 16384;
    p->mem_limit = 0;
    p->mem_granule = 1;
    p->mem_overhead = 0;
    p->keep_previous = 1;
    p->fonts = 0;
    p->fonts_len = 0;
    p->report_nomem = 1;
}

/* Whether one of the features in bits is enabled now or can be enabled by
 * HELLO_ACK: the server enables only what the client offered, and
 * SW_OFFERED_ANY checks nothing. */
static int store_features(const sw_session_params *p, sw_u16 bits)
{
    sw_u16 may = p->dec.offered == SW_OFFERED_ANY ? (sw_u16)0xFFFFU : p->dec.offered;
    return ((p->dec.features | may) & bits) != 0;
}

static int store_codecs(const sw_session_params *p)
{
    return store_features(p, (sw_u16)(SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
                                      | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)));
}

/* Whether the session format is PAL8 now or can become PAL8 at HELLO_ACK,
 * which chooses among the offered formats (SW_OFFERED_ANY: any). */
static int store_pal8(const sw_session_params *p)
{
    return p->dec.pixel_format == SW_PF_PAL8 || p->dec.offered_formats == SW_OFFERED_ANY
           || (p->dec.offered_formats & SW_FORMAT_BIT(SW_PF_PAL8)) != 0;
}

static void palette_free(sw_session *s)
{
    if (s->palette_rgb)
        s->alloc.free(s->alloc.user, s->palette_rgb, (sw_size)s->prm.palette * 3);
    s->palette_rgb = 0;
}

int sw_session_init(sw_session *s, const sw_allocator *mem, const sw_session_params *p)
{
    sw_u32 n, bytes;
    int st;
    memset(s, 0, sizeof(*s));
    if (!mem || !mem->alloc || !mem->free || !p || p->max_images == 0
        || p->palette == 0 || p->palette > 256 || p->block_size < 256
        || p->decode_reserve > p->image_budget
        || p->block_size > 0x40000000UL || p->mem_granule == 0
        || p->pal8_mode > SW_PAL8_MAP_COMPLETE_FORCE || p->simd > SW_SIMD_OFF
        || (p->jpeg_opts & ~SW_JPEG_OPTS_ALL) != 0)
        return SW_E_PARAM;
    s->prm = *p;
    if (!s->prm.sink.create || !s->prm.sink.write || !s->prm.sink.read || !s->prm.sink.destroy)
        sw_sink_default(&s->prm.sink);
    if (p->decode_at_completion && (!p->decoded_open || !p->decoded_close))
        return SW_E_PARAM;
    /* the client image store (C2e, D-134): the copy operations come as a set
       (create, row, destroy; decoding stays optional), and are required when
       a compressed codec is enabled or can be negotiated */
    if (p->store) {
        int ops = (p->copy.create != 0) + (p->copy.row != 0) + (p->copy.destroy != 0);
        if (p->decode_at_completion || p->ws_max == 0 || (ops != 0 && ops != 3)
            || (ops == 0 && store_codecs(p)))
            return SW_E_PARAM;
    }
    /* the negotiated palette (E7): a valid count; required for PAL8 with JPEG */
    if (p->store && p->palette_rgb && (p->palette == 0 || p->palette > 256))
        return SW_E_PARAM;
    if (p->store && !p->palette_rgb && store_pal8(p)
        && store_features(p, SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)))
        return SW_E_PARAM;
    s->lru_head = s->lru_tail = SW_NIL;
    s->paint_head = s->paint_tail = s->report_at = SW_NIL;
    s->l1_soft_cap = 0xFFFFFFFFUL;
    s->l1_soft_gen = 0;
    s->l1_trim_pending = 0;
    s->l1_trim_target = 0xFFFFFFFFUL;
    sw_mem_init(&s->mem, mem, p->mem_limit, p->mem_granule, p->mem_overhead);
    sw_mem_allocator(&s->mem, &s->alloc);
    if (p->store && p->palette_rgb) {
        /* the negotiated palette (E7): the session's own copy, fixed for the
           session, charged to its account */
        s->palette_rgb = (sw_u8 *)s->alloc.alloc(s->alloc.user, (sw_size)p->palette * 3);
        if (!s->palette_rgb)
            return SW_E_NOMEM;
        memcpy(s->palette_rgb, p->palette_rgb, (sw_size)p->palette * 3);
    }
    n = (sw_u32)p->max_images + SW_REFUSED_SLOTS;
    if (n > 0xFFFFUL || !sw_mul_u32(n, (sw_u32)sizeof(sw_image), &bytes)
        || (sw_u32)(sw_size)bytes != bytes)
        return SW_E_PARAM;
    s->images = (sw_image *)s->alloc.alloc(s->alloc.user, (sw_size)bytes);
    if (!s->images) {
        palette_free(s);
        return SW_E_NOMEM;
    }
    memset(s->images, 0, (sw_size)bytes);
    s->nslots = (sw_u16)n;
    st = sw_init(&s->dec, &s->alloc, &p->dec);
    if (st != SW_OK) {
        s->alloc.free(s->alloc.user, s->images, (sw_size)bytes);
        s->images = 0;
        palette_free(s);
        return st;
    }
    return SW_OK;
}

/* ------------------------------------------------------------- images */

static sw_u32 img_bytes(const sw_session *s)
{
    return (sw_u32)s->nslots * (sw_u32)sizeof(sw_image);
}

void sw_img_info(const sw_image *im, sw_image_info *info)
{
    sw_wide st = sw_image_data_size(im->width, 1, im->format);
    info->image_id = im->id;
    info->width = im->width;
    info->height = im->height;
    info->format = im->format;
    info->codec = im->codec;
    info->stride = st.hi ? 0 : st.lo;
    info->decoded_size = im->decoded_size;
    info->encoded_size = im->encoded_size;
}

sw_image *sw_img_find(sw_session *s, sw_u32 id)
{
    sw_u16 i;
    if (s->last < s->nslots && s->images[s->last].state != SW_IMG_FREE
        && s->images[s->last].id == id)
        return &s->images[s->last];
    for (i = 0; i < s->nslots; i++) {
        if (s->images[i].state != SW_IMG_FREE && s->images[i].id == id) {
            s->last = i;
            return &s->images[i];
        }
    }
    return 0;
}

static sw_image *img_free_slot(sw_session *s)
{
    sw_u16 i;
    for (i = 0; i < s->nslots; i++)
        if (s->images[i].state == SW_IMG_FREE)
            return &s->images[i];
    return 0;
}

static sw_wide wide_sub(sw_wide a, sw_wide b)
{
    sw_wide r;
    r.lo = (a.lo - b.lo) & 0xFFFFFFFFUL;
    r.hi = (a.hi - b.hi - (a.lo < b.lo ? 1 : 0)) & 0xFFFFFFFFUL;
    return r;
}

static sw_wide wide_plus(sw_wide a, sw_wide b)
{
    sw_wide r = sw_wide_add(a, b.lo);
    r.hi = (r.hi + b.hi) & 0xFFFFFFFFUL;
    return r;
}

/* Releases a slot, live or refused. */
static void img_release(sw_session *s, sw_image *im)
{
    if (im->state == SW_IMG_LIVE) {
        sw_image_info info;
        sw_store_drop(s, im);          /* L1 before L2 */
        sw_img_info(im, &info);
        s->prm.sink.destroy(s->prm.sink.user, &s->alloc, im->handle, &info);
        s->image_used = wide_sub(s->image_used, im->encoded_cost);
        if (s->prm.store)
            s->released = wide_plus(s->released, im->encoded_cost);
        s->live--;
    } else if (im->state == SW_IMG_REFUSED) {
        s->refused--;
    }
    if (s->cur && &s->images[s->cur - 1] == im)
        s->cur = 0;
    memset(im, 0, sizeof(*im));
}

/* Records a refusal (10.5), so the image's messages in flight are ignored and
 * its uses draw "Image cache full". The record is bounded: past
 * SW_REFUSED_SLOTS the oldest is forgotten (D-067); a forgotten id then reads
 * as a stale one (9.4.5), which a client also ignores. */
static void img_refuse(sw_session *s, sw_u32 id)
{
    sw_image *im;
    if (s->refused >= SW_REFUSED_SLOTS) {
        sw_u16 i, old = 0;
        sw_u32 best = 0;
        int found = 0;
        for (i = 0; i < s->nslots; i++) {
            if (s->images[i].state == SW_IMG_REFUSED
                && (!found || s->refusal_seq - s->images[i].seq > best)) {
                best = s->refusal_seq - s->images[i].seq;
                old = i;
                found = 1;
            }
        }
        img_release(s, &s->images[old]);
    }
    im = img_free_slot(s);
    if (!im)
        return;   /* only when invalid registrations filled the spare slots */
    im->id = id;
    im->state = SW_IMG_REFUSED;
    im->seq = s->refusal_seq++;
    s->refused++;
}

/* 9.4.2 step 1 ran in the decoder (g->invalid). Then 10.5: the budget and
 * count refusals, before anything is allocated, then the sink's reservation.
 * Nothing of the image is kept unless all of them pass (atomic). */
static void on_register(sw_session *s, const sw_msg_register_image *g)
{
    sw_image *im;
    sw_image_info info;
    sw_wide ecost, want;
    void *h;
    sw_u8 refs = 0;
    if (s->stopped || g->image_id == 0 || !sw_resource_bpp(g->format))
        return;               /* id 0 and undefined formats are never tracked */
    im = sw_img_find(s, g->image_id);
    if (im) {                 /* only after a violation (9.4.5): checker mode */
        refs = (sw_u8)(im->flags & (IF_REF_CUR | IF_REF_LAST));
        img_release(s, im);   /* references name the id (10.5): they carry over */
    }
    ecost = sw_wide_add(sw_wide_from(g->encoded_size), 64);
    if (!g->invalid && s->prm.budget_check) {
        sw_u32 room = s->prm.image_budget - s->prm.decode_reserve;
        if (sw_wide_cmp(wide_plus(s->image_used, ecost), sw_wide_from(room)) > 0) {
            s_report(s, SW_P_CACHE_OVER, SW_SEV_RESPONSE, s->image_used.hi, s->image_used.lo,
                     ecost.hi, ecost.lo, room);
            s_respond(s, SW_ERR_CACHE_OVERFLOW, g->image_id);
            img_refuse(s, g->image_id);
            return;
        }
    }
    /* An invalid registration is never refused (9.4.2): a strict client has
     * stopped; a checker keeps it for diagnosis, in a spare refusal slot when
     * max_images are live (the table stays bounded; without a spare slot, a
     * later refusal goes unrecorded and its id reads as stale). */
    if (s->live >= s->prm.max_images && !(g->invalid && img_free_slot(s))) {
        if (!g->invalid && s->prm.count_check) {
            s_report(s, SW_P_IMAGE_COUNT, SW_SEV_RESPONSE, s->live, s->prm.max_images, 0, 0, 0);
            s_respond(s, SW_ERR_CACHE_OVERFLOW, g->image_id);
        } else {
            s_report(s, SW_P_IMAGE_NOMEM, SW_SEV_RESPONSE, g->image_id, 0, 0, 0, 0);
            s_respond(s, SW_ERR_OUT_OF_MEMORY, g->image_id);
        }
        img_refuse(s, g->image_id);
        return;
    }
    info.image_id = g->image_id;
    info.width = g->width;
    info.height = g->height;
    info.format = g->format;
    info.codec = g->codec;
    want = sw_image_data_size(g->width, 1, g->format);
    info.stride = want.hi ? 0 : want.lo;
    info.decoded_size = g->decoded_size;
    info.encoded_size = g->encoded_size;
    /* L <= A - (U + cost) before the encoded form is stored (10.5; T1) */
    sw_store_room(s, ecost);
    h = s->prm.sink.create(s->prm.sink.user, &s->alloc, &info);
    if (!h) {
        s_report(s, SW_P_IMAGE_NOMEM, SW_SEV_RESPONSE, g->image_id, 0, 0, 0, 0);
        s_respond(s, SW_ERR_OUT_OF_MEMORY, g->image_id);
        img_refuse(s, g->image_id);
        return;
    }
    want = sw_image_data_size(g->width, g->height, g->format);
    im = img_free_slot(s);   /* one exists: live < max_images, or checked above */
    im->id = g->image_id;
    im->width = g->width;
    im->height = g->height;
    im->decoded_size = g->decoded_size;
    im->encoded_size = g->encoded_size;
    im->encoded_cost = ecost;
    im->format = g->format;
    im->codec = g->codec;
    im->handle = h;
    im->state = SW_IMG_LIVE;
    im->status = SW_IS_RECEIVING;
    im->lru_prev = im->lru_next = im->paint_next = SW_NIL;
    /* the pixel checks of 4.2 run on RAW data laid out as stride x height */
    im->flags = (sw_u8)((g->codec == SW_CODEC_RAW && g->encoded_size == g->decoded_size
                         && sw_wide_cmp(want, sw_wide_from(g->decoded_size)) == 0)
                        ? IF_LAYOUT_OK : 0);
    if (s->in_doc)
        im->flags |= IF_IN_DOC;
    im->flags |= refs;
    s->live++;
    s->image_used = wide_plus(s->image_used, ecost);
}

/* An id that is not registered (9.4.5): a refused one (its record is kept), a
 * stale one (at most the highest id: freed, or refused and forgotten), both
 * ignored; or one never registered, a violation. */
static void not_registered(sw_session *s, const sw_image *im, sw_u32 id,
                           sw_u16 refused, sw_u16 stale, sw_u16 never)
{
    if (im && im->state == SW_IMG_REFUSED)
        s_report(s, refused, SW_SEV_INFO, id, 0, 0, 0, 0);
    else if (id != 0 && id <= s->dec.image_highest)
        s_report(s, stale, SW_SEV_INFO, id, 0, 0, 0, 0);
    else
        VIOL(s, never, id, 0);
}

static void on_free_image(sw_session *s, sw_u32 id)
{
    sw_image *im = sw_img_find(s, id);
    if (im && im->state == SW_IMG_LIVE) {
        /* 10.5, "Frees of referenced images": a server error the client
           only reports; the image is released as for any free */
        if (s->in_doc ? (im->flags & IF_REF_CUR) : (im->flags & IF_REF_LAST))
            s_report(s, SW_P_FREE_REFERENCED, SW_SEV_SERVER_ERROR, id, s->in_doc ? 0 : 1, 0, 0, 0);
        if (!s->stopped)
            img_release(s, im);
        return;
    }
    not_registered(s, im, id, SW_P_FREE_REFUSED, SW_P_FREE_STALE, SW_P_FREE_UNKNOWN);
}

static void on_image_data(sw_session *s, const sw_msg_image_data *g)
{
    sw_image *im = sw_img_find(s, g->image_id);
    s->cur = 0;
    s->cur_mode = CUR_IGNORE;
    s->cur_offset = g->offset;
    s->cur_len = g->data_len;
    if (!im || im->state != SW_IMG_LIVE || im->status != SW_IS_RECEIVING) {
        /* ignored (10.5, 9.4.5), or a violation; the checker reports at the
           end of the frame, a client before the data */
        if (!strict(s)) {
            s->cur_mode = CUR_UNREG;
        } else if (im && im->state == SW_IMG_LIVE) {
            VIOL(s, SW_P_DATA_COMPLETE, g->image_id, 0);
        } else {
            not_registered(s, im, g->image_id, SW_P_DATA_REFUSED, SW_P_DATA_STALE,
                           SW_P_DATA_UNREGISTERED);
        }
        return;
    }
    s->cur = (sw_u16)(im - s->images + 1);
    s->cur_mode = CUR_LIVE;
    s->cur_expected = im->filled;
    s->cur_pos = im->filled;
    if (strict(s)) {
        sw_wide end = sw_wide_add(sw_wide_from(im->filled), g->data_len);
        if (g->offset != im->filled)
            VIOL(s, SW_P_CHUNK_OFFSET, g->offset, im->filled);
        else if (sw_wide_cmp(end, sw_wide_from(im->encoded_size)) > 0)
            s_report(s, SW_P_DATA_EXCEEDS, SW_SEV_VIOLATION, end.hi, end.lo,
                     im->encoded_size, 0, 0);
    }
}

/* Checks one span of RAW pixel data, row y, bytes [x, x + n) of the row. The
 * first problem of each kind is recorded and reported when the image is
 * complete, in both modes, so that a strict stop falls at the end of a frame
 * whatever the chunking. Strict mode checks only PAL8 indices: padding and
 * RGB555 bit 15 do not affect drawing (4.2). */
static void img_span(sw_session *s, sw_image *im, sw_u16 y, sw_u32 x, const sw_u8 *p, sw_u32 n)
{
    sw_u8 fmt = im->format;
    /* pixel bytes of a row; the rest of the stride is padding */
    sw_u32 rowbytes = (sw_u32)im->width * (fmt == SW_PF_PAL8 ? 1U : fmt == SW_PF_RGB888 ? 3U : 2U);
    sw_u32 i;
    if (sw_format_is_mask(fmt))
        return;               /* 9.9.1: every value is valid, padding not checked */
    if (!strict(s) && !(im->flags & IF_PAD_FOUND) && x + n > rowbytes) {
        for (i = (x > rowbytes ? x : rowbytes); i < x + n; i++) {
            if (p[i - x]) {
                im->flags |= IF_PAD_FOUND;
                im->pad_row = y;
                break;
            }
        }
    }
    if (!(im->flags & IF_BAD_FOUND) && x < rowbytes) {
        sw_u32 end = x + n < rowbytes ? x + n : rowbytes;
        if (fmt == SW_PF_PAL8 && s->prm.palette < 256) {
            for (i = x; i < end; i++) {
                if (p[i - x] >= s->prm.palette) {
                    im->flags |= IF_BAD_FOUND;
                    im->bad_x = (sw_u16)i;
                    im->bad_y = y;
                    im->bad_value = p[i - x];
                    break;
                }
            }
        } else if (fmt == SW_PF_RGB555 && !strict(s)) {
            for (i = x | 1U; i < end; i += 2) {
                if (p[i - x] & 0x80) {
                    im->flags |= IF_BAD_FOUND;
                    im->bad_x = (sw_u16)(i / 2);
                    im->bad_y = y;
                    break;
                }
            }
        }
    }
}

static void on_chunk(sw_session *s, const sw_u8 *p, sw_u32 n)
{
    sw_image *im;
    sw_image_info info;
    sw_u32 limit;
    if (s->cur_mode != CUR_LIVE || !s->cur)
        return;
    im = &s->images[s->cur - 1];
    limit = im->encoded_size;
    sw_img_info(im, &info);
    while (n && !s->stopped) {
        sw_u32 k;
        if (s->cur_pos >= limit) {
            /* beyond encoded_size: not stored */
            sw_u32 left = 0xFFFFFFFFUL - s->cur_pos;
            s->cur_pos += n < left ? n : left;
            return;
        }
        k = limit - s->cur_pos;
        if (k > n)
            k = n;
        if ((im->flags & IF_LAYOUT_OK) && info.stride) {
            sw_u32 pos = s->cur_pos, left = k;
            const sw_u8 *q = p;
            while (left) {
                sw_u32 x = pos % info.stride, m = info.stride - x;
                if (m > left)
                    m = left;
                img_span(s, im, (sw_u16)(pos / info.stride), x, q, m);
                pos += m;
                q += m;
                left -= m;
            }
        }
        s->prm.sink.write(s->prm.sink.user, im->handle, &info, s->cur_pos, p, k);
        s->cur_pos += k;
        p += k;
        n -= k;
    }
}

/* Reading a complete image's stored bytes for the structural checks. */
typedef struct img_reader {
    sw_session *s;
    sw_image *im;
    sw_image_info info;
} img_reader;

static const sw_u8 *img_read(void *user, sw_u32 offset, sw_u32 *n)
{
    img_reader *r = (img_reader *)user;
    return r->s->prm.sink.read(r->s->prm.sink.user, r->im->handle, &r->info, offset, n);
}

typedef struct img_check {
    sw_session *s;
    sw_u32 id;
    sw_u16 code;
} img_check;

static void img_problem(void *user, sw_u16 what, sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 d)
{
    img_check *k = (img_check *)user;
    s_report6(k->s, k->code, SW_SEV_VIOLATION, k->id, what, a, b, c, d);
}

/* The pixel checks of 4.2 found while the data arrived (RAW) or on the
 * decoded rows (DEFLATE in checker mode). */
static void img_pixel_report(sw_session *s, sw_image *im)
{
    if (im->flags & IF_PAD_FOUND)
        VIOL(s, SW_P_PIXEL_PADDING, im->id, im->pad_row);
    if (im->flags & IF_BAD_FOUND) {
        if (im->format == SW_PF_PAL8)
            s_report(s, SW_P_PIXEL_PAL8, SW_SEV_VIOLATION, im->id, im->bad_value,
                     im->bad_x, im->bad_y, s->prm.palette);
        else
            s_report(s, SW_P_PIXEL_RGB555, SW_SEV_VIOLATION, im->id, im->bad_x,
                     im->bad_y, 0, 0);
    }
}

typedef struct img_flat {
    sw_u8 *buf;
    sw_u32 stride;
} img_flat;

static sw_u8 *img_flat_row(void *user, sw_u16 y)
{
    img_flat *f = (img_flat *)user;
    return f->buf + (sw_size)y * f->stride;
}

/* Checker mode (D-133): decoding at completion, as the reference checker
 * does. Returns 0 if the image became FAILED. */
static int img_check_decode(sw_session *s, sw_image *im, img_reader *r)
{
    sw_mem w;
    sw_decode_req q;
    sw_decode_result res;
    img_flat f;
    sw_u16 y;
    sw_image_info info = r->info;
    sw_wide want = sw_image_data_size(im->width, im->height, im->format);
    int layout = info.stride != 0 && sw_wide_cmp(want, sw_wide_from(im->decoded_size)) == 0;
    /* a registration that broke 9.4.2 step 1 is kept by a checker and
       decoded as the reference does: decoded_size bytes, rows of the
       stride when it has one (no pixel checks without a layout) */
    info.decoded_size = im->decoded_size;
    if (info.stride == 0 || (info.decoded_size && (info.decoded_size - 1) / info.stride > 0xFFFFUL))
        info.stride = info.decoded_size / 0xFFFFUL + 1;
    f.buf = info.decoded_size ? s->prm.decoded_open(s->prm.decoded_user, &s->alloc, &info) : 0;
    if (!f.buf) {
        s_report(s, SW_P_DECODE_NOMEM, SW_SEV_RESPONSE, im->id, 0, 0, 0, 0);
        return 1;
    }
    f.stride = info.stride;
    sw_mem_init(&w, &s->alloc, s->prm.decode_ws_cap, 1, 0);
    memset(&q, 0, sizeof(q));
    q.info = &info;
    q.read = img_read;
    q.read_user = r;
    q.row = img_flat_row;
    q.row_user = &f;
    q.ws = &w;
    q.simd = s->prm.simd;
    q.jpeg_opts = s->prm.jpeg_opts;
    sw_image_decode(&q, &res);
    if (res.status == SW_DEC_OK) {
        s_report(s, SW_P_IMAGE_DECODED, SW_SEV_INFO, im->id, im->decoded_size, 0, 0, 0);
        if (layout) {
            for (y = 0; y < im->height; y++)
                img_span(s, im, y, 0, img_flat_row(&f, y), f.stride);
            img_pixel_report(s, im);
        }
    } else if (res.status == SW_DEC_FAILED) {
        im->status = SW_IS_FAILED;
        s_report(s, SW_P_DEFLATE_DECODE, SW_SEV_RESPONSE, im->id, res.reason, res.produced,
                 im->decoded_size, 0);
    } else {
        s_report(s, SW_P_DECODE_NOMEM, SW_SEV_RESPONSE, im->id, 0, 0, 0, 0);
    }
    s->prm.decoded_close(s->prm.decoded_user, &s->alloc, f.buf, &info, res.status);
    return res.status != SW_DEC_FAILED;
}

/* Completion (9.4.2 step 3): RAW, the pixel checks; DEFLATE, the zlib header;
 * JPEG, the marker structure. The image becomes AVAILABLE; decoding (step 4)
 * is the client's, later (or here, in checker mode, for DEFLATE). */
static void img_complete(sw_session *s, sw_image *im)
{
    img_reader r;
    img_check k;
    im->status = SW_IS_AVAILABLE;
    r.s = s;
    r.im = im;
    sw_img_info(im, &r.info);
    k.s = s;
    k.id = im->id;
    if (im->codec == SW_CODEC_RAW) {
        img_pixel_report(s, im);
    } else if (im->codec == SW_CODEC_DEFLATE || im->codec == SW_CODEC_JPEG) {
        sw_u32 n0 = 0, n1 = 0;
        const sw_u8 *p0 = im->encoded_size ? img_read(&r, 0, &n0) : 0;
        if (im->encoded_size && !p0) {
            im->status = SW_IS_FAILED;   /* the sink keeps no data (null sink) */
            return;
        }
        if (im->codec == SW_CODEC_DEFLATE) {
            sw_u8 hdr[2];
            sw_u32 have = im->encoded_size < 2 ? im->encoded_size : 2;
            if (have >= 1)
                hdr[0] = p0[0];
            if (have == 2) {
                const sw_u8 *p1 = n0 >= 2 ? p0 + 1 : img_read(&r, 1, &n1);
                if (!p1) {
                    im->status = SW_IS_FAILED;
                    return;
                }
                hdr[1] = *p1;
            }
            k.code = SW_P_ZLIB_HEADER;
            if (!sw_zlib_header(hdr, have, img_problem, &k))
                return;               /* no AVAILABLE note, as the reference */
            if (s->prm.decode_at_completion && !img_check_decode(s, im, &r))
                return;               /* FAILED: no AVAILABLE note */
        } else {
            sw_jpeg_info ji;
            k.code = SW_P_JPEG_STRUCTURE;
            if (sw_jpeg_structure(img_read, &r, im->encoded_size, im->width, im->height,
                                  img_problem, &k, &ji))
                s_report(s, SW_P_JPEG_VALID, SW_SEV_INFO, im->id, ji.nf, ji.h, ji.v, 0);
        }
    }
    if (!s->stopped)
        s_report(s, SW_P_IMAGE_AVAILABLE, SW_SEV_INFO, im->id, 0, 0, 0, 0);
}

static void on_image_end(sw_session *s, sw_u32 image_id)
{
    sw_image *im;
    sw_u32 newf;
    int over;
    if (s->cur_mode == CUR_UNREG) {
        im = sw_img_find(s, image_id);
        if (im && im->state == SW_IMG_LIVE)
            VIOL(s, SW_P_DATA_COMPLETE, image_id, 0);
        else
            not_registered(s, im, image_id, SW_P_DATA_REFUSED, SW_P_DATA_STALE,
                           SW_P_DATA_UNREGISTERED);
        return;
    }
    if (s->cur_mode != CUR_LIVE || !s->cur)
        return;
    im = &s->images[s->cur - 1];
    s->cur = 0;
    over = !sw_add_u32(im->filled, s->cur_len, &newf);
    if (!strict(s)) {
        if (s->cur_offset != s->cur_expected)
            VIOL(s, SW_P_CHUNK_OFFSET, s->cur_offset, s->cur_expected);
    }
    if (over || newf > im->encoded_size) {
        if (!strict(s)) {
            sw_wide w = sw_wide_add(sw_wide_from(im->filled), s->cur_len);
            s_report(s, SW_P_DATA_EXCEEDS, SW_SEV_VIOLATION, w.hi, w.lo, im->encoded_size, 0, 0);
        }
        im->filled = over ? 0xFFFFFFFFUL : newf;
        im->status = SW_IS_AVAILABLE;      /* no longer RECEIVING; not checked */
        return;
    }
    im->filled = newf;
    if (newf == im->encoded_size && !s->stopped)
        img_complete(s, im);
}

/* 9.1: an image registered in the document and still RECEIVING at its
 * END_DOCUMENT, in increasing id order. */
static void img_end_document(sw_session *s)
{
    sw_u32 last = 0;
    for (;;) {
        sw_u16 i;
        sw_image *next = 0;
        for (i = 0; i < s->nslots; i++) {
            sw_image *im = &s->images[i];
            if (im->state == SW_IMG_LIVE && (im->flags & IF_IN_DOC)
                && im->status == SW_IS_RECEIVING && im->id > last
                && (!next || im->id < next->id))
                next = im;
        }
        if (!next)
            break;
        last = next->id;
        VIOL(s, SW_P_IMAGE_INCOMPLETE_END, next->id, 0);
    }
}

/* Document boundaries (10.5, D-131): BEGIN_DOCUMENT forgets the references of
 * a document left open; END_DOCUMENT makes the document's references those of
 * the last document. */
static void img_doc_boundary(sw_session *s, int end)
{
    sw_u16 i;
    for (i = 0; i < s->nslots; i++) {
        sw_image *im = &s->images[i];
        sw_u8 f = (sw_u8)(im->flags & ~(IF_IN_DOC | IF_REF_CUR));
        if (end)
            f = (sw_u8)((f & ~IF_REF_LAST) | ((im->flags & IF_REF_CUR) ? IF_REF_LAST : 0));
        im->flags = f;
    }
}

const sw_image *sw_session_image(const sw_session *s, sw_u32 image_id)
{
    sw_u16 i;
    for (i = 0; i < s->nslots; i++)
        if (s->images[i].state == SW_IMG_LIVE && s->images[i].id == image_id)
            return &s->images[i];
    return 0;
}

/* -------------------------------------------------------------- fonts */

/* Finds the client's FONT entry for a face (5.7). */
static int find_face(const sw_session *s, sw_u16 face_id, sw_tlv_value *out)
{
    sw_tlv_iter it;
    sw_u16 t;
    const sw_u8 *v;
    sw_u32 n;
    sw_problem err;
    sw_tlv_begin(&it, s->prm.fonts, s->prm.fonts_len);
    while (sw_tlv_next(&it, &t, &v, &n)) {
        if (t == SW_TLV_FONT && sw_tlv_parse(t, v, n, out, &err)
            && out->u.font.face_id == face_id)
            return 1;
    }
    return 0;
}

static void on_define_font(sw_session *s, const sw_msg_define_font *f)
{
    sw_font *ft = 0;
    sw_tlv_value face;
    int have_face = 0;
    if (f->font_id >= 1 && f->font_id <= SW_MAX_FONT_IDS) {
        ft = &s->fonts[f->font_id - 1];
        if (ft->defined)
            VIOL(s, SW_P_FONT_REDEFINED, f->font_id, 0);
    }
    if (s->prm.fonts) {
        have_face = find_face(s, f->face_id, &face);
        if (!have_face)
            VIOL(s, SW_P_FACE_UNDECLARED, f->face_id, 0);
        else if (f->strike == 0 && !(face.u.font.flags & 1))
            VIOL(s, SW_P_STRIKE0_NOT_SCALABLE, 0, 0);
        else if (f->strike) {
            const sw_u8 *p = face.u.font.strikes;
            sw_strike k;
            sw_u16 i;
            int found = 0;
            for (i = 0; i < face.u.font.strike_count; i++) {
                p = sw_font_strike_next(p, &k);
                if (k.size == f->strike) {
                    found = 1;
                    if (ft && !s->stopped) {
                        ft->ascent = k.ascent;
                        ft->descent = k.descent;
                        ft->table_type = k.table;
                        ft->entries = k.entries;
                        ft->table = k.table ? k.data : 0;
                    }
                    break;
                }
            }
            if (!found)
                VIOL(s, SW_P_STRIKE_UNDECLARED, f->strike, f->face_id);
        }
    }
    if (ft && !s->stopped) {
        if (!have_face || f->strike == 0) {
            ft->ascent = ft->descent = 0;
            ft->table = 0;
            ft->table_type = 0;
            ft->entries = 0;
        }
        ft->size = f->size;
        ft->face_id = f->face_id;
        ft->strike = f->strike;
        ft->decoration = f->decoration;
        ft->defined = 1;
    }
}

/* ---------------------------------------------------------- documents */

static void doc_nomem(sw_session *s)
{
    if (!s->doc_nomem_sent) {
        s->doc_nomem_sent = 1;
        s_report(s, SW_P_DOC_NOMEM, SW_SEV_RESPONSE, s->doc_revision, 0, 0, 0, 0);
        s_respond(s, SW_ERR_OUT_OF_MEMORY, s->doc_revision);
    }
    if (s->building) {
        s->building->dropping = 1;
        s->building->incomplete = 1;
    }
}

static void on_begin(sw_session *s, const sw_msg_begin *b)
{
    if (s->building) {
        /* BEGIN inside a document (a violation, checker mode): start over */
        sw_doc_free(s, s->building);
        s->building = 0;
    }
    if (!s->prm.keep_previous && s->shown) {
        sw_doc_free(s, s->shown);
        s->shown = 0;
    }
    s->in_doc = 1;
    img_doc_boundary(s, 0);
    s->doc_revision = b->revision;
    s->doc_nomem_sent = 0;
    s->changed = 1;
    s->building = sw_doc_new(s, b);
    if (!s->building)
        doc_nomem(s);
}

static void on_end(sw_session *s)
{
    if (!s->in_doc)
        return;
    img_end_document(s);
    img_doc_boundary(s, 1);
    s->in_doc = 0;
    s->docs_ended++;                  /* the retry rule (IMAGES.md 4.8) */
    s->changed = 1;
    if (s->shown && (s->prm.keep_previous || !s->building)) {
        sw_doc_free(s, s->shown);
        s->shown = 0;
    }
    if (s->building) {
        sw_doc_build_done(s, s->building);
        s->building->complete = 1;
        s->shown = s->building;
        s->building = 0;
    }
}

static const sw_obj_header *obj_header(const sw_message *m)
{
    switch (m->op) {
    case SW_OP_RECT: return &m->u.rect.h;
    case SW_OP_TEXT: return &m->u.text.h;
    case SW_OP_DRAW_IMAGE: return &m->u.draw_image.h;
    case SW_OP_DRAW_MASK: return &m->u.draw_mask.h;
    case SW_OP_IMAGE_PLACEHOLDER: return &m->u.placeholder.h;
    case SW_OP_INTERACTIVE_REGION: return &m->u.region.h;
    case SW_OP_LAYER: return &m->u.layer.h;
    default: return &m->u.semantic.h;
    }
}

static void on_object(sw_session *s, const sw_message *m)
{
    const sw_obj_header *h = obj_header(m);
    sw_doc *d = s->building;
    int ids = d && !d->ids_lost;
    sw_u16 layer = 0, v;
    if (!m->checked)
        return;               /* outside a document: no object rules (9.1) */
    if (ids) {
        if (sw_idmap_find(&d->ids, h->object_id, 0))
            VIOL(s, SW_P_OBJECT_ID_TWICE, h->object_id, 0);
        if (!sw_idmap_put(s, d, &d->ids, h->object_id, 0)) {
            d->ids_lost = 1;
            ids = 0;
            doc_nomem(s);
        }
    }
    if (h->parent_id != 0 && d && !d->ids_lost) {
        if (!sw_idmap_find(&d->layer_map, h->parent_id, &v))
            VIOL(s, SW_P_PARENT_NOT_LAYER, h->parent_id, 0);
        else
            layer = v;
    }
    switch (m->op) {
    case SW_OP_TEXT: {
        const sw_msg_text *t = &m->u.text;
        const sw_font *f = (t->font_id >= 1 && t->font_id <= SW_MAX_FONT_IDS)
            ? &s->fonts[t->font_id - 1] : 0;
        if (!f || !f->defined)
            VIOL(s, SW_P_FONT_UNDEFINED, t->font_id, 0);
        else if ((t->flags & 1) && f->strike == 0)
            VIOL(s, SW_P_IMPLICIT_NO_TABLE, 0, 0);
        break;
    }
    case SW_OP_DRAW_IMAGE: {
        const sw_msg_draw_image *g = &m->u.draw_image;
        sw_image *im = sw_img_find(s, g->image_id);
        if (im && im->state == SW_IMG_LIVE)
            im->flags |= IF_REF_CUR;          /* 10.5: whatever the checks below */
        if (!im || im->state != SW_IMG_LIVE) {
            /* not held (9.4.5): never a client-side violation; "Image cache
               full" for a recorded refusal, else "Image unavailable" */
            s_report(s, im ? SW_P_DRAW_REFUSED : SW_P_DRAW_UNREGISTERED, SW_SEV_INFO,
                     g->image_id, 0, 0, 0, 0);
            break;
        }
        if (im->status == SW_IS_FAILED)
            s_report(s, SW_P_DRAW_FAILED, SW_SEV_INFO, g->image_id, 0, 0, 0, 0);
        if (sw_format_is_mask(im->format)) {
            VIOL(s, SW_P_DRAW_IMAGE_MASK, g->image_id, 0);    /* 9.9.2: kinds */
            break;
        }
        if (im->status == SW_IS_RECEIVING)
            VIOL(s, SW_P_DRAW_INCOMPLETE, g->image_id, 0);
        if (!(s->dec.features & SW_FEATURE_BIT(SW_FEAT_IMAGE_STRETCH))
            && (g->dest.w != (sw_i32)im->width * 64 || g->dest.h != (sw_i32)im->height * 64))
            VIOL(s, SW_P_DRAW_STRETCH, 0, 0);
        break;
    }
    case SW_OP_DRAW_MASK: {
        const sw_msg_draw_mask *g = &m->u.draw_mask;
        sw_image *im = sw_img_find(s, g->image_id);
        if (im && im->state == SW_IMG_LIVE)
            im->flags |= IF_REF_CUR;          /* 10.5: whatever the checks below */
        if (!im || im->state != SW_IMG_LIVE) {
            /* 9.9.2: not held (never registered, freed or refused): not an
               error; nothing is drawn, and the client logs it */
            s_report(s, SW_P_MASK_MISSING, SW_SEV_INFO, g->image_id, 0, 0, 0, 0);
            break;
        }
        if (!sw_format_is_mask(im->format)) {
            VIOL(s, SW_P_DRAW_MASK_PIXEL, g->image_id, 0);
            break;
        }
        if (im->status == SW_IS_FAILED)    /* nothing drawn; the size is still checked */
            s_report(s, SW_P_MASK_FAILED, SW_SEV_INFO, g->image_id, 0, 0, 0, 0);
        else if (im->status == SW_IS_RECEIVING)
            VIOL(s, SW_P_MASK_INCOMPLETE, g->image_id, 0);
        if (g->dest.w != (sw_i32)im->width * 64 || g->dest.h != (sw_i32)im->height * 64)
            VIOL(s, SW_P_MASK_SIZE, 0, 0);             /* masks are never stretched */
        break;
    }
    case SW_OP_SEMANTIC_TEXT:
        if (m->u.semantic.visual_id && ids && !sw_idmap_find(&d->ids, m->u.semantic.visual_id, 0))
            VIOL(s, SW_P_VISUAL_UNKNOWN, m->u.semantic.visual_id, 0);
        break;
    default:
        break;
    }
    if (s->stopped || !d)
        return;
    /* objects beyond the announced cost: DOCUMENT_OVERFLOW once (9.8) */
    d->cost_seen = sw_wide_add(d->cost_seen, m->cost);
    if (!d->dropping && sw_wide_cmp(d->cost_seen, sw_wide_from(d->cost)) > 0) {
        if (!s->dec.doc_overflow_sent) {
            s->dec.doc_overflow_sent = 1;
            s_respond(s, SW_ERR_DOCUMENT_OVERFLOW, s->doc_revision);
        }
        d->dropping = 1;
        d->incomplete = 1;
    }
    if (m->op == SW_OP_LAYER) {
        sw_u16 idx = 0xFFFFU;
        if (!d->dropping && sw_doc_store(s, d, m, 0))
            idx = d->nlayers;
        else if (!d->dropping)
            doc_nomem(s);
        if (!d->ids_lost && !sw_idmap_put(s, d, &d->layer_map, h->object_id, idx)) {
            d->ids_lost = 1;
            doc_nomem(s);
        }
        s->changed = 1;
        return;
    }
    if (layer == 0xFFFFU)
        return;               /* its layer was not stored */
    if (!d->dropping) {
        if (sw_doc_store(s, d, m, layer))
            s->changed = 1;
        else
            doc_nomem(s);
    }
}

/* -------------------------------------------------------------- feed */

static void on_message(sw_session *s)
{
    const sw_message *m = &s->dec.msg;
    if (m->response_code)
        s_respond(s, m->response_code, m->response_subject);
    switch (m->op) {
    case SW_OP_BEGIN_DOCUMENT: on_begin(s, &m->u.begin); break;
    case SW_OP_END_DOCUMENT: on_end(s); break;
    case SW_OP_DEFINE_FONT: on_define_font(s, &m->u.define_font); break;
    case SW_OP_REGISTER_IMAGE: on_register(s, &m->u.register_image); break;
    case SW_OP_IMAGE_DATA: on_image_data(s, &m->u.image_data); break;
    case SW_OP_FREE_IMAGE: on_free_image(s, m->u.free_image_id); break;
    case SW_OP_RECT:
    case SW_OP_TEXT:
    case SW_OP_DRAW_IMAGE:
    case SW_OP_DRAW_MASK:
    case SW_OP_IMAGE_PLACEHOLDER:
    case SW_OP_INTERACTIVE_REGION:
    case SW_OP_LAYER:
    case SW_OP_SEMANTIC_TEXT:
        on_object(s, m);
        break;
    default:
        break;
    }
}

int sw_session_feed(sw_session *s, const sw_u8 *in, sw_size len, sw_size *used)
{
    int ev;
    /* during a paint the renderer holds pins and pixel pointers: refuse
       before touching anything (C2e; IMAGES.md 4.4) */
    if (s->painting) {
        s->misuse++;
        *used = 0;
        return SW_EV_BUSY;
    }
    s->nresp = 0;
    sw_store_quiesce(s);              /* no report across a message */
    if (s->stopped) {
        sw_size left = len;
        while (left) {
            /* the whole rest when it fits in 32 bits (always, where size_t
               is no wider), else 2^31 - 1 at a time */
            sw_u32 n = (sw_u32)left;
            if ((sw_size)n != left || n > 0x7FFFFFFFUL)
                n = 0x7FFFFFFFUL;
            s->after_stop = sw_wide_add(s->after_stop, n);
            left -= (sw_size)n;
        }
        *used = len;
        return SW_EV_NEED_INPUT;
    }
    ev = sw_feed(&s->dec, in, len, used);
    switch (ev) {
    case SW_EV_MESSAGE:
        on_message(s);
        break;
    case SW_EV_IMAGE_CHUNK:
        on_chunk(s, s->dec.chunk, s->dec.chunk_len);
        break;
    case SW_EV_IMAGE_END:
        on_image_end(s, s->dec.msg.u.image_data.image_id);
        break;
    case SW_EV_FATAL:
        s->fatal = s->dec.fatal;
        break;
    default:
        break;
    }
    if (s->stopped && ev != SW_EV_FATAL) {
        if (ev == SW_EV_IMAGE_CHUNK || ev == SW_EV_MESSAGE) {
            /* the rest of a stopped IMAGE_DATA frame counts as after the stop */
            if (s->dec.msg.op == SW_OP_IMAGE_DATA)
                s->after_stop = sw_wide_add(s->after_stop, s->dec.length - s->dec.got);
        }
        return SW_EV_FATAL;
    }
    return ev;
}

int sw_session_finish(sw_session *s)
{
    if (s->stopped) {
        if (s->after_stop.hi || s->after_stop.lo) {
            sw_problem p;
            memset(&p, 0, sizeof(p));
            p.code = SW_P_UNPROCESSED;
            p.scope = SW_SCOPE_STREAM;
            p.severity = SW_SEV_END;
            p.v[0] = s->after_stop.hi;
            p.v[1] = s->after_stop.lo;
            if (s->prm.dec.on_problem)
                s->prm.dec.on_problem(s->prm.dec.problem_user, &p);
        }
        return 0;
    }
    return sw_finish(&s->dec);
}

void sw_session_release(sw_session *s)
{
    sw_u16 i;
    sw_store_release(s);              /* every decoded copy, then the rest */
    sw_doc_free(s, s->building);
    sw_doc_free(s, s->shown);
    s->building = s->shown = 0;
    if (s->images) {
        for (i = 0; i < s->nslots; i++)
            if (s->images[i].state != SW_IMG_FREE)
                img_release(s, &s->images[i]);
        s->alloc.free(s->alloc.user, s->images, (sw_size)img_bytes(s));
        s->images = 0;
    }
    sw_pal8_map_free(&s->pal8_map, &s->alloc);
    palette_free(s);
    sw_release(&s->dec);
}

const sw_doc *sw_session_document(const sw_session *s)
{
    if (!s->prm.keep_previous && s->in_doc)
        return s->building;
    return s->shown;
}
