/* Client image store: the L1 cache of decoded copies, pins, the paint
 * pre-pass and its reports (C2e; docs/c2/C2E-IMAGE-STORE.md, D-134,
 * IMAGES.md 4-5).
 *
 * Accounts, in cost units (PROTOCOL.md 10.5): U = s->image_used (encoded
 * forms, charged by the session at registration), L = s->l1_used (decoded
 * copies), U + L <= A = image_budget before and after every allocation. The
 * workspace W of each decode is a nested sw_mem capped at ws_max, outside A.
 * Every byte stays under the session allocator's limit.
 *
 * Lists are intrusive (slot indices, SW_NIL): the LRU list holds the
 * resident copies that are not pinned, most recent first; the paint list
 * holds the images wanted by the current paint, in paint order, and after
 * the paint the images whose reports are pending. Nothing here allocates
 * metadata. */
#include <string.h>
#include "sw_internal.h"
#include "sw_codec.h"

/* Store flags (sw_image.sflags). */
#define SF_PINNED    0x0001
#define SF_WANTED    0x0002
#define SF_MEMFAIL   0x0004   /* memory failure recorded (IMAGES.md 4.8) */
#define SF_BLOCKED   0x0008   /* pin-blocked in this paint (D-134 E3) */
#define SF_Q_FAILED  0x0010   /* DECODE_FAILED queued */
#define SF_Q_NOMEM   0x0020   /* DECODE_NO_MEMORY queued */
#define SF_NOMEM_SENT 0x0040  /* nomem_rev is meaningful */
#define SF_LISTED    0x0080   /* on the paint list */
#define SF_SOFTFAIL  0x0100   /* soft-limit / pressure refusal: eligible on soft recovery */

static sw_u16 slot(const sw_session *s, const sw_image *im)
{
    return (sw_u16)(im - s->images);
}

/* ------------------------------------------------------------- costs */

static sw_wide dcost(const sw_image *im)
{
    return sw_wide_add(sw_wide_from(im->decoded_size), 64);
}

static sw_wide add_w(sw_wide a, sw_wide b)
{
    sw_wide r = sw_wide_add(a, b.lo);
    r.hi = (r.hi + b.hi) & 0xFFFFFFFFUL;
    return r;
}

static sw_wide sub_w(sw_wide a, sw_wide b)
{
    sw_wide r;
    r.lo = (a.lo - b.lo) & 0xFFFFFFFFUL;
    r.hi = (a.hi - b.hi - (a.lo < b.lo ? 1 : 0)) & 0xFFFFFFFFUL;
    return r;
}

/* U + L + need <= A */
static int fits(const sw_session *s, sw_wide need)
{
    sw_wide t = add_w(add_w(s->image_used, sw_wide_from(s->l1_used)), need);
    return sw_wide_cmp(t, sw_wide_from(s->prm.image_budget)) <= 0;
}

/* U + L + need <= A  AND  L + need <= l1_soft_cap */
static int fits_l1(const sw_session *s, sw_wide need)
{
    sw_wide lnew;
    if (!fits(s, need))
        return 0;
    lnew = add_w(sw_wide_from(s->l1_used), need);
    return sw_wide_cmp(lnew, sw_wide_from(s->l1_soft_cap)) <= 0;
}

static int store_on(const sw_session *s)
{
    return s->prm.store != 0 && s->images != 0;
}

/* --------------------------------------------------------------- LRU */

static void lru_unlink(sw_session *s, sw_image *im)
{
    sw_u16 i = slot(s, im);
    if (im->lru_prev != SW_NIL)
        s->images[im->lru_prev].lru_next = im->lru_next;
    else if (s->lru_head == i)
        s->lru_head = im->lru_next;
    if (im->lru_next != SW_NIL)
        s->images[im->lru_next].lru_prev = im->lru_prev;
    else if (s->lru_tail == i)
        s->lru_tail = im->lru_prev;
    im->lru_prev = im->lru_next = SW_NIL;
}

static void lru_push_head(sw_session *s, sw_image *im)
{
    sw_u16 i = slot(s, im);
    im->lru_prev = SW_NIL;
    im->lru_next = s->lru_head;
    if (s->lru_head != SW_NIL)
        s->images[s->lru_head].lru_prev = i;
    else
        s->lru_tail = i;
    s->lru_head = i;
}

/* --------------------------------------------------------- copies (L1) */

static void copy_free(sw_session *s, sw_image *im)
{
    sw_image_info info;
    sw_img_info(im, &info);
    s->prm.copy.destroy(s->prm.copy.user, &s->alloc, im->copy, &info);
    im->copy = 0;
    s->l1_used -= dcost(im).lo;     /* dc <= A: one 32-bit word */
}

/* Drops the copy of im, if any (eviction, FREE_IMAGE, release): the cost
 * counts as released (the retry rule). */
void sw_store_drop(sw_session *s, sw_image *im)
{
    if (!im->copy)
        return;
    if (!(im->sflags & SF_PINNED))
        lru_unlink(s, im);
    copy_free(s, im);
    s->released = add_w(s->released, dcost(im));
}

/* Evicts least-recently-used copies (none is pinned outside a paint, and
 * pinned ones are not on the list) until U + L + need <= A or the list is
 * empty. Returns whether it fits. */
static int evict_for(sw_session *s, sw_wide need)
{
    while (!fits(s, need) && s->lru_tail != SW_NIL) {
        sw_store_drop(s, &s->images[s->lru_tail]);
        s->stats.evictions++;
    }
    return fits(s, need);
}

/* Same for L1 decodes: enforces L <= min(l1_soft_cap, A - U). */
static int evict_for_l1(sw_session *s, sw_wide need)
{
    while (!fits_l1(s, need) && s->lru_tail != SW_NIL) {
        sw_store_drop(s, &s->images[s->lru_tail]);
        s->stats.evictions++;
    }
    return fits_l1(s, need);
}

static sw_u32 trim_l1_now(sw_session *s, sw_u32 target_l1)
{
    sw_u32 n = 0;
    while (s->l1_used > target_l1 && s->lru_tail != SW_NIL) {
        sw_store_drop(s, &s->images[s->lru_tail]);
        s->stats.evictions++;
        s->stats.soft_evictions++;
        n++;
    }
    return n;
}

void sw_store_set_l1_cap(sw_session *s, sw_u32 cap)
{
    sw_u32 prev;
    if (!s || !store_on(s))
        return;
    prev = s->l1_soft_cap;
    s->l1_soft_cap = cap;
    if (cap > prev)
        s->l1_soft_gen++;
    if (s->l1_used > s->l1_soft_cap) {
        if (s->painting)
            s->l1_trim_pending = 1;
        else
            trim_l1_now(s, s->l1_soft_cap);
    }
}

sw_u32 sw_store_trim_l1(sw_session *s, sw_u32 target_l1)
{
    if (!s || !store_on(s))
        return 0;
    if (s->painting) {
        if (s->l1_used > target_l1) {
            s->l1_trim_pending = 1;
            if (target_l1 < s->l1_trim_target)
                s->l1_trim_target = target_l1;
        }
        return 0;
    }
    return trim_l1_now(s, target_l1);
}

int sw_store_soft_retry_due(const sw_session *s)
{
    sw_u16 i;
    if (!s || !store_on(s))
        return 0;
    for (i = 0; i < s->nslots; i++) {
        const sw_image *im = &s->images[i];
        if (im->state == SW_IMG_LIVE && (im->sflags & SF_SOFTFAIL)
            && im->mf_soft_gen != s->l1_soft_gen
            && sw_wide_cmp(sw_wide_from(s->l1_soft_cap), dcost(im)) >= 0)
            return 1;
    }
    return 0;
}

/* Registration (T1): room for a new encoded form of cost need. */
void sw_store_room(sw_session *s, sw_wide need)
{
    if (store_on(s))
        evict_for(s, need);
}

/* A message is about to be fed (sw_session_feed has refused it during a
 * paint): every report should have been taken. Any left is a caller error,
 * undone safely. */
void sw_store_quiesce(sw_session *s)
{
    if (!store_on(s))
        return;
    if (s->paint_head != SW_NIL) {
        sw_response r;
        sw_u32 n = 0;
        while (sw_paint_report(s, &r))
            n++;
        if (n)
            s->misuse++;
    }
}

/* Session release (T14): every copy first, then the session frees the
 * encoded forms. */
void sw_store_release(sw_session *s)
{
    sw_u16 i;
    if (!store_on(s))
        return;
    if (s->painting)
        sw_paint_end(s);
    while (s->paint_head != SW_NIL) {
        sw_response r;
        if (!sw_paint_report(s, &r))
            break;
    }
    for (i = 0; i < s->nslots; i++)
        if (s->images[i].state == SW_IMG_LIVE && s->images[i].copy)
            sw_store_drop(s, &s->images[i]);
}

/* ------------------------------------------------------------- paint */

static void list_clear(sw_session *s)
{
    sw_u16 i = s->paint_head;
    while (i != SW_NIL) {
        sw_image *im = &s->images[i];
        i = im->paint_next;
        im->paint_next = SW_NIL;
        im->sflags &= (sw_u16)~(SF_LISTED | SF_Q_FAILED | SF_Q_NOMEM);
    }
    s->paint_head = s->paint_tail = s->report_at = SW_NIL;
}

int sw_paint_begin(sw_session *s)
{
    const sw_doc *d;
    if (!store_on(s) || s->painting)
        return SW_E_PARAM;
    if (s->paint_head != SW_NIL) {        /* reports not taken */
        s->misuse++;
        list_clear(s);
    }
    s->painting = 1;
    s->prepared = 0;
    d = sw_session_document(s);
    s->paint_rev = d ? d->revision : 0;
    s->stats.paints++;
    return SW_OK;
}

void sw_paint_want(sw_session *s, sw_u32 image_id)
{
    sw_image *im;
    if (!store_on(s) || !s->painting || s->prepared)
        return;
    im = sw_img_find(s, image_id);
    if (!im || im->state != SW_IMG_LIVE || (im->sflags & SF_WANTED))
        return;
    im->sflags |= SF_WANTED | SF_LISTED;
    im->paint_next = SW_NIL;
    if (s->paint_tail != SW_NIL)
        s->images[s->paint_tail].paint_next = slot(s, im);
    else
        s->paint_head = slot(s, im);
    s->paint_tail = slot(s, im);
}

static void pin(sw_session *s, sw_image *im)
{
    if (im->copy && !(im->sflags & SF_PINNED))
        lru_unlink(s, im);
    im->sflags |= SF_PINNED;
}

typedef struct st_reader {
    sw_session *s;
    sw_image *im;
    sw_image_info info;
} st_reader;

static const sw_u8 *st_read(void *user, sw_u32 offset, sw_u32 *n)
{
    st_reader *r = (st_reader *)user;
    return r->s->prm.sink.read(r->s->prm.sink.user, r->im->handle, &r->info, offset, n);
}

typedef struct st_rows {
    sw_session *s;
    void *copy;
    const sw_image_info *info;
} st_rows;

static sw_u8 *st_row(void *user, sw_u16 y)
{
    st_rows *w = (st_rows *)user;
    return w->s->prm.copy.row(w->s->prm.copy.user, w->copy, w->info, y);
}

/* Memory failure (T7): the stamps of the retry rule, and DECODE_NO_MEMORY
 * once per image per painted revision (10.5). soft != 0 marks a temporary
 * soft-limit / pressure refusal eligible for retry upon soft-cap recovery. */
static void mem_failed_ex(sw_session *s, sw_image *im, int soft)
{
    im->sflags |= SF_MEMFAIL;
    if (soft) {
        im->sflags |= SF_SOFTFAIL;
        im->mf_soft_gen = s->l1_soft_gen;
        s->stats.soft_refusals++;
    } else {
        im->sflags &= (sw_u16)~SF_SOFTFAIL;
    }
    im->mf_released = s->released;
    im->mf_docs = s->docs_ended;
    s->stats.memfail++;
    if (s->prm.report_nomem
        && !((im->sflags & SF_NOMEM_SENT) && im->nomem_rev == s->paint_rev)) {
        im->sflags |= SF_Q_NOMEM | SF_NOMEM_SENT;
        im->nomem_rev = s->paint_rev;
    }
}

static void mem_failed(sw_session *s, sw_image *im)
{
    mem_failed_ex(s, im, 0);
}

/* An allocation failure while the adaptive L1 ceiling is below A happens under
 * active local memory pressure: it is retried once the ceiling is raised
 * (D5-WIN9X-MEMORY 13.4 case 3: copy creation, workspace and PAL8 map). */
static int under_soft_cap(const sw_session *s)
{
    return s->l1_soft_cap < s->prm.image_budget;
}

/* Data failure (T6): sticky FAILED, DECODE_FAILED once. */
static void data_failed(sw_session *s, sw_image *im, sw_u8 reason)
{
    im->status = SW_IS_FAILED;
    im->fail_reason = reason;
    im->sflags &= (sw_u16)~(SF_MEMFAIL | SF_SOFTFAIL);
    im->sflags |= SF_Q_FAILED;
    s->stats.failed++;
}

/* The retry rule (IMAGES.md 4.8, extended for D5.2 soft-budget recovery without
 * fabricating released-byte counts). */
static int may_retry(const sw_session *s, const sw_image *im)
{
    sw_wide dc = dcost(im);
    sw_wide grown;
    if (s->docs_ended != im->mf_docs)
        return 1;
    grown = sub_w(s->released, im->mf_released);
    if (sw_wide_cmp(grown, dc) >= 0)
        return 1;
    if ((im->sflags & SF_SOFTFAIL) && s->l1_soft_gen != im->mf_soft_gen
        && sw_wide_cmp(sw_wide_from(s->l1_soft_cap), dc) >= 0)
        return 1;
    return 0;
}

/* Step 3 for one image: fit, copy, decode (IMAGES.md 5; plan 4.4). */
static sw_u32 store_clk(const sw_session *s, sw_decode_phase *ph)
{
    ph->clock_calls++;
    return s->prm.decode_clock(s->prm.decode_clock_user);
}

static void decode_one(sw_session *s, sw_image *im)
{
    sw_wide dc = dcost(im);
    sw_image_info info;
    st_reader rd;
    st_rows rows;
    sw_mem w;
    sw_decode_req q;
    sw_decode_result res;
    sw_decode_phase ph;
    int timed = s->prm.decode_clock != 0;
    sw_u32 t0 = 0, t1 = 0;
    if ((im->sflags & SF_MEMFAIL) && !may_retry(s, im)) {
        s->stats.skipped++;
        return;
    }
    /* a RAW-only store has no copy operations: init refuses them only when no
       codec can be enabled, so a compressed image here broke a rule that a
       non-strict session kept; it cannot be decoded (internal, as E6) */
    if (!s->prm.copy.create || !s->prm.copy.row || !s->prm.copy.destroy) {
        s->misuse++;
        data_failed(s, im, SW_DR_NONE);
        return;
    }
    /* 3b: hard budget exhaustion: cannot fit even with every copy discarded */
    if (sw_wide_cmp(add_w(s->image_used, dc), sw_wide_from(s->prm.image_budget)) > 0) {
        mem_failed(s, im);
        return;
    }
    /* 3b2: temporary soft-limit refusal (D5.2): exceeds current adaptive L1 ceiling */
    if (sw_wide_cmp(dc, sw_wide_from(s->l1_soft_cap)) > 0) {
        mem_failed_ex(s, im, 1);
        return;
    }
    /* 3c: evict unpinned copies; only pins left in the way: pin-blocked */
    if (!evict_for_l1(s, dc)) {
        im->sflags |= SF_BLOCKED;
        s->stats.pressure++;
        return;
    }
    /* 3d: charge L, then the copy */
    memset(&ph, 0, sizeof(ph));
    sw_img_info(im, &info);
    s->l1_used += dc.lo;
    if (s->prm.copy.decoding)
        s->prm.copy.decoding(s->prm.copy.user, &info);
    if (timed)
        t0 = store_clk(s, &ph);
    im->copy = s->prm.copy.create(s->prm.copy.user, &s->alloc, &info);
    if (timed)
        ph.t_copy = store_clk(s, &ph) - t0;
    if (!im->copy) {
        s->l1_used -= dc.lo;
        mem_failed_ex(s, im, under_soft_cap(s));
        ph.status = SW_DEC_NOMEM;
        if (s->prm.decode_done)
            s->prm.decode_done(s->prm.decode_done_user, &info, &ph);
        return;
    }
    /* 3e: decode into the copy's rows, with a workspace capped at W_max */
    rd.s = s;
    rd.im = im;
    rd.info = info;
    rows.s = s;
    rows.copy = im->copy;
    rows.info = &info;
    sw_mem_init(&w, &s->alloc, s->prm.ws_max, s->prm.mem_granule, s->prm.mem_overhead);
    memset(&q, 0, sizeof(q));
    q.info = &info;
    q.read = st_read;
    q.read_user = &rd;
    q.row = st_row;
    q.row_user = &rows;
    q.ws = &w;
    q.simd = s->prm.simd;
    q.jpeg_opts = s->prm.jpeg_opts;
    q.clock = s->prm.decode_clock;
    q.clock_user = s->prm.decode_clock_user;
    if (info.format == SW_PF_PAL8) {
        q.palette = s->palette_rgb;
        q.palette_n = s->prm.palette;
        q.check_pal8 = (sw_u8)(info.codec == SW_CODEC_DEFLATE);   /* D-133 I1 */
        if (info.codec == SW_CODEC_JPEG && s->palette_rgb) {
            int ok;
            if (timed)
                t0 = store_clk(s, &ph);
            ok = sw_pal8_map_prepare(&s->pal8_map, &s->alloc, s->palette_rgb,
                                     s->prm.palette, s->prm.pal8_mode);
            if (timed)
                ph.t_lut = store_clk(s, &ph) - t0;
            if (!ok) {
                s->stats.decodes++;
                copy_free(s, im);
                mem_failed_ex(s, im, under_soft_cap(s));
                ph.status = SW_DEC_NOMEM;
                if (s->prm.decode_done)
                    s->prm.decode_done(s->prm.decode_done_user, &info, &ph);
                return;
            }
            q.pal8_map = &s->pal8_map;
            ph.pal8_kind = s->pal8_map.kind;
        }
    }
    s->stats.decodes++;
    if (timed)
        t0 = store_clk(s, &ph);
    sw_image_decode(&q, &res);
    if (timed) {
        t1 = store_clk(s, &ph);
        ph.t_codec = t1 - t0;
    }
    ph.t_setup = res.t_setup;
    ph.t_scan = res.t_scan;
    ph.t_conv = res.t_conv;
    ph.t_scan_max = res.t_scan_max;
    ph.t_conv_max = res.t_conv_max;
    ph.scan_max_y = res.scan_max_y;
    ph.conv_max_y = res.conv_max_y;
    ph.pal8_new = res.pal8_new;
    ph.simd_calls = res.simd_calls;
    ph.clock_calls += res.clock_calls;
    ph.status = res.status;
    if (w.live != 0 || w.blocks != 0)
        s->misuse++;                       /* the adapter left workspace: M5 */
    if (w.peak > s->stats.ws_peak)
        s->stats.ws_peak = w.peak;
    s->stats.last_simd_calls = res.simd_calls;
    if (res.simd_calls) {
        s->stats.simd_decodes++;
        s->stats.simd_calls += res.simd_calls;
    }
    if (res.status == SW_DEC_OK) {
        im->sflags &= (sw_u16)~(SF_MEMFAIL | SF_SOFTFAIL);
        pin(s, im);                        /* not on the LRU list yet */
        ph.ok = 1;
        if (s->prm.decode_done)
            s->prm.decode_done(s->prm.decode_done_user, &info, &ph);
        return;
    }
    copy_free(s, im);                      /* the partial copy, at once */
    if (res.status == SW_DEC_NOMEM) {
        mem_failed_ex(s, im, under_soft_cap(s));
    } else {
        if (res.status != SW_DEC_FAILED)
            s->misuse++;                   /* PARAM or UNSUPPORTED: internal (E6) */
        data_failed(s, im, res.status == SW_DEC_FAILED ? res.reason : SW_DR_NONE);
    }
    if (s->prm.decode_done)
        s->prm.decode_done(s->prm.decode_done_user, &info, &ph);
}

void sw_paint_prepare(sw_session *s)
{
    sw_u16 i;
    if (!store_on(s) || !s->painting || s->prepared)
        return;
    s->prepared = 1;
    /* step 2: pin what is free, in paint order */
    for (i = s->paint_head; i != SW_NIL; i = s->images[i].paint_next) {
        sw_image *im = &s->images[i];
        if (im->status != SW_IS_AVAILABLE)
            continue;
        if (im->codec == SW_CODEC_RAW || im->copy) {
            if (im->codec != SW_CODEC_RAW)
                s->stats.hits++;
            pin(s, im);
        }
    }
    /* step 3: decode what fits, in paint order, each image once */
    for (i = s->paint_head; i != SW_NIL; i = s->images[i].paint_next) {
        sw_image *im = &s->images[i];
        if (im->status != SW_IS_AVAILABLE || im->codec == SW_CODEC_RAW || im->copy)
            continue;
        s->stats.misses++;
        decode_one(s, im);
    }
}

void sw_paint_get(sw_session *s, sw_u32 image_id, sw_draw *out)
{
    sw_image *im = sw_img_find(s, image_id);
    memset(out, 0, sizeof(*out));
    out->kind = SW_DRAW_PLACEHOLDER;
    if (!im) {
        out->placeholder = SW_PH_UNAVAILABLE;
        return;
    }
    if (im->state == SW_IMG_REFUSED) {
        out->placeholder = SW_PH_CACHE_FULL;
        return;
    }
    if (im->status == SW_IS_FAILED) {
        out->placeholder = SW_PH_DECODING_FAILED;
        return;
    }
    if (im->status != SW_IS_AVAILABLE) {
        out->placeholder = SW_PH_UNAVAILABLE;   /* RECEIVING: never in a shown document */
        return;
    }
    if (im->codec == SW_CODEC_RAW || im->copy) {
        out->kind = SW_DRAW_PIXELS;
        out->img = im;
        out->pixels = im->codec == SW_CODEC_RAW ? im->handle : im->copy;
        return;
    }
    out->placeholder = SW_PH_CACHE_FULL;
}

void sw_paint_end(sw_session *s)
{
    sw_u16 i;
    if (!store_on(s) || !s->painting)
        return;
    /* step 5: unpin; each image drawn from a copy becomes the most recent,
       in paint order (the last listed ends at the head) */
    for (i = s->paint_head; i != SW_NIL; i = s->images[i].paint_next) {
        sw_image *im = &s->images[i];
        if ((im->sflags & SF_PINNED) && im->copy)
            lru_push_head(s, im);
        im->sflags &= (sw_u16)~(SF_PINNED | SF_WANTED | SF_BLOCKED);
    }
    s->painting = 0;
    s->prepared = 0;
    s->report_at = s->paint_head;
    /* complete any L1 trim deferred while pins were held (D5.2) */
    if (s->l1_trim_pending) {
        sw_u32 t = s->l1_trim_target < s->l1_soft_cap ? s->l1_trim_target : s->l1_soft_cap;
        s->l1_trim_pending = 0;
        s->l1_trim_target = 0xFFFFFFFFUL;
        trim_l1_now(s, t);
    }
}

int sw_paint_report(sw_session *s, sw_response *out)
{
    if (!store_on(s) || s->painting)
        return 0;
    while (s->report_at != SW_NIL) {
        sw_image *im = &s->images[s->report_at];
        if (im->sflags & SF_Q_FAILED) {
            im->sflags &= (sw_u16)~SF_Q_FAILED;
            out->code = SW_ERR_DECODE_FAILED;
            out->subject = im->id;
            return 1;
        }
        if (im->sflags & SF_Q_NOMEM) {
            im->sflags &= (sw_u16)~SF_Q_NOMEM;
            out->code = SW_ERR_DECODE_NO_MEMORY;
            out->subject = im->id;
            return 1;
        }
        s->report_at = im->paint_next;
    }
    list_clear(s);
    return 0;
}

/* ------------------------------------------------------------ checks */

int sw_store_check(const sw_session *s)
{
    sw_wide u = sw_wide_from(0);
    sw_u32 l = 0, onlru = 0, copies = 0;
    sw_u16 i, n;
    if (!store_on(s))
        return 0;
    for (i = 0; i < s->nslots; i++) {
        const sw_image *im = &s->images[i];
        if (im->state != SW_IMG_LIVE) {
            if (im->copy || (im->sflags & ~SF_LISTED))
                return 3;
            continue;
        }
        u = add_w(u, im->encoded_cost);
        if (im->copy) {
            if (im->status != SW_IS_AVAILABLE || im->codec == SW_CODEC_RAW)
                return 3;
            l += dcost(im).lo;
            copies++;
            if (!(im->sflags & SF_PINNED))
                onlru++;
        }
        if ((im->sflags & (SF_PINNED | SF_WANTED | SF_BLOCKED)) && !s->painting)
            return 4;
        if (im->status == SW_IS_FAILED && (im->copy || (im->sflags & (SF_MEMFAIL | SF_SOFTFAIL))))
            return 6;
    }
    if (sw_wide_cmp(u, s->image_used) != 0 || l != s->l1_used)
        return 2;
    if (s->prm.budget_check && !fits(s, sw_wide_from(0)))
        return 1;
    /* the LRU list: exactly the unpinned copies, consistent links */
    n = 0;
    for (i = s->lru_head; i != SW_NIL; i = s->images[i].lru_next) {
        const sw_image *im = &s->images[i];
        if (!im->copy || (im->sflags & SF_PINNED) || ++n > onlru)
            return 3;
        if (im->lru_next == SW_NIL && s->lru_tail != i)
            return 3;
    }
    if (n != onlru)
        return 3;
    (void)copies;
    return 0;
}
