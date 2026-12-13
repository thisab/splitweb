/* Image store tests (C2e; docs/c2/C2E-IMAGE-STORE.md 9, D-134).
 *
 * A fake platform (the default sink, copy ops over the session allocator with
 * guard bytes, a decode recorder and failure injection), a builder of server
 * streams, and a renderer that paints views of the shown document through the
 * paint API. sw_store_check runs after every feed event and every paint call;
 * every scenario ends with the session released and nothing left allocated. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "splitweb.h"
#include "testalloc.h"
#include "test_store.h"

static codec_check_fn chk;
#define CHECK(c, w) chk((c) ? 1 : 0, (w), __LINE__)

#define MAXID 256             /* test image ids 1 .. MAXID - 1 */
#define GUARD 8
#define YSTEP 100L            /* document pixels between placed images */
#define MAXDRAW 64
#define SF_MEMFAIL_T 0x0004    /* sw_store.c: a memory failure is recorded */
#define SF_SOFTFAIL_T 0x0100   /* sw_store.c: soft-limit / pressure refusal (D5.2) */

/* ------------------------------------------------------------ fake platform */

typedef struct fake {
    unsigned long attempts;   /* create calls */
    unsigned long creates;    /* copies made */
    unsigned long destroys;
    unsigned long live;
    unsigned long fail_create;  /* fail the create with this number (1-based) */
    int fail_all;             /* every create fails */
    unsigned long bad;        /* contract breaks: rows, guards, ids */
    unsigned long decodings;
    sw_u32 order[1024];       /* ids in decoding() order */
    unsigned norder;
} fake;

typedef struct fcopy {
    sw_u32 id, size, stride;
    sw_u16 height;
    sw_size bytes;
} fcopy;

static sw_u8 *fc_body(fcopy *c)
{
    return (sw_u8 *)(c + 1) + GUARD;
}

static int fc_guards(fcopy *c)
{
    sw_u8 *b = fc_body(c);
    int i;
    for (i = 0; i < GUARD; i++)
        if (b[-1 - i] != 0xA5 || b[c->size + (sw_u32)i] != 0xA5)
            return 0;
    return 1;
}

static void *fk_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    fake *f = (fake *)user;
    fcopy *c;
    sw_size n;
    f->attempts++;
    if (f->fail_all || f->attempts == f->fail_create)
        return 0;
    if (info->stride == 0 || info->stride * (sw_u32)info->height != info->decoded_size)
        f->bad++;
    n = (sw_size)sizeof(fcopy) + 2 * GUARD + (sw_size)info->decoded_size;
    c = (fcopy *)mem->alloc(mem->user, n);
    if (!c)
        return 0;
    c->id = info->image_id;
    c->size = info->decoded_size;
    c->stride = info->stride;
    c->height = info->height;
    c->bytes = n;
    memset(c + 1, 0xA5, GUARD);
    memset(fc_body(c), 0xEE, (sw_size)c->size);
    memset(fc_body(c) + c->size, 0xA5, GUARD);
    f->creates++;
    f->live++;
    return c;
}

static sw_u8 *fk_row(void *user, void *copy, const sw_image_info *info, sw_u16 y)
{
    fake *f = (fake *)user;
    fcopy *c = (fcopy *)copy;
    if (c->id != info->image_id || y >= c->height) {
        f->bad++;
        return fc_body(c);
    }
    return fc_body(c) + (sw_size)y * c->stride;
}

static void fk_destroy(void *user, const sw_allocator *mem, void *copy, const sw_image_info *info)
{
    fake *f = (fake *)user;
    fcopy *c = (fcopy *)copy;
    if (c->id != info->image_id || !fc_guards(c))
        f->bad++;
    f->destroys++;
    f->live--;
    mem->free(mem->user, c, c->bytes);
}

static void fk_decoding(void *user, const sw_image_info *info)
{
    fake *f = (fake *)user;
    f->decodings++;
    if (f->norder < sizeof(f->order) / sizeof(f->order[0]))
        f->order[f->norder++] = info->image_id;
}

/* ------------------------------------------------------------ the session */

typedef struct timg {
    sw_u16 w, h;
    sw_u8 fmt, codec, used;
    sw_u8 bad;                /* data made to fail decoding */
    sw_u32 stride, dsize, esize;
    sw_u8 *raw;               /* the expected decoded bytes, or NULL (JPEG) */
} timg;

typedef struct env {
    sw_session s;
    sw_session_params sp;
    sw_testalloc ta;
    sw_allocator a;
    fake fk;
    timg img[MAXID];
    sw_u32 rev;               /* last document revision sent */
    sw_u32 next_oid;
    unsigned long overflow, oom, other_resp;
    unsigned long fatal, bad;
    int inv;                  /* first sw_store_check failure */
    const char *inv_at;
    sw_u32 extra_want;        /* an id wanted besides the view (0: none) */
    int up;
    int open;                 /* a BEGIN_DOCUMENT was sent without its END */
    int allow_fatal;          /* failure injection: the session may stop */
    long cost_at;             /* offset in sb of the open BEGIN's cost, or -1 */
} env;

static sw_u8 sb[1UL << 19];   /* the stream being built */
static unsigned long sn;

static void le(unsigned long v, int n)
{
    while (n--) {
        sb[sn++] = (sw_u8)(v & 0xFF);
        v >>= 8;
    }
}

static void hdr(unsigned op, unsigned long len)
{
    le(len, 4);
    le(op, 2);
}

static unsigned bpp_of(sw_u8 f)
{
    switch (f) {
    case SW_PF_PAL8: return 8;
    case SW_PF_RGB555: case SW_PF_RGB565: return 16;
    case SW_PF_RGB888: return 24;
    case SW_PF_MASK1: return 1;
    case SW_PF_MASK2: return 2;
    }
    return 0;
}

static void inv(env *e, const char *where)
{
    int r = sw_store_check(&e->s);
    if (r && !e->inv) {
        e->inv = r;
        e->inv_at = where;
        printf("store: invariant %d fails after %s\n", r, where);
    }
}

static void env_params(env *e, sw_u8 fmt, sw_u32 A, sw_u32 R, sw_u32 ws_max)
{
    memset(e, 0, sizeof(*e));
    sw_testalloc_init(&e->ta, &e->a);
    sw_session_params_default(&e->sp);
    e->sp.dec.preamble = 0;
    e->sp.dec.strict = 1;
    e->sp.dec.features = (sw_u16)(SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
                                  | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)
                                  | SW_FEATURE_BIT(SW_FEAT_MASKS)
                                  | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP));
    e->sp.dec.pixel_format = fmt;
    e->sp.dec.offered_formats = SW_FORMAT_BIT(fmt);   /* as a client: its own format */
    e->sp.image_budget = A;
    e->sp.decode_reserve = R;
    e->sp.budget_check = 1;
    e->sp.max_images = 32;
    e->sp.palette = 256;
    sw_sink_default(&e->sp.sink);
    e->sp.store = 1;
    e->sp.copy.create = fk_create;
    e->sp.copy.row = fk_row;
    e->sp.copy.destroy = fk_destroy;
    e->sp.copy.decoding = fk_decoding;
    e->sp.copy.user = &e->fk;
    e->sp.ws_max = 384UL * 1024;
    if (ws_max)
        e->sp.ws_max = ws_max;
    e->next_oid = 1;
    e->cost_at = -1;
}

static int env_start(env *e)
{
    int st = sw_session_init(&e->s, &e->a, &e->sp);
    e->up = st == SW_OK;
    if (e->up)
        inv(e, "init");
    return st;
}

static void env_free_images(env *e)
{
    int i;
    for (i = 0; i < MAXID; i++) {
        free(e->img[i].raw);
        e->img[i].raw = 0;
    }
}

/* Releases the session and checks that nothing is left (M8). misuse: the
   caller errors the scenario commits on purpose. */
static void env_close(env *e, sw_u32 misuse, const char *what)
{
    int ok;
    if (e->up) {
        CHECK(e->s.misuse == misuse, what);
        sw_session_release(&e->s);
        e->up = 0;
    }
    ok = e->ta.live == 0 && e->ta.errors == 0 && e->fk.live == 0
         && e->fk.creates == e->fk.destroys && e->fk.bad == 0;
    if (!ok)
        printf("store: %s: live %lu, errors %lu, copies %lu/%lu, bad %lu\n", what, e->ta.live,
               e->ta.errors, e->fk.creates, e->fk.destroys, e->fk.bad);
    CHECK(ok, what);
    CHECK(e->inv == 0 && e->bad == 0 && (e->fatal == 0 || e->allow_fatal), what);
    env_free_images(e);
}

static void feed(env *e)
{
    unsigned long pos = 0;
    sw_size used;
    int ev, k;
    while (pos < sn) {
        ev = sw_session_feed(&e->s, sb + pos, (sw_size)(sn - pos), &used);
        pos += (unsigned long)used;
        for (k = 0; k < e->s.nresp; k++) {
            if (e->s.resp[k].code == SW_ERR_CACHE_OVERFLOW)
                e->overflow++;
            else if (e->s.resp[k].code == SW_ERR_OUT_OF_MEMORY)
                e->oom++;
            else
                e->other_resp++;
        }
        inv(e, "feed");
        if (ev == SW_EV_FATAL) {
            if (!e->fatal && !e->allow_fatal)
                printf("store: fatal, problem %u\n", (unsigned)e->s.fatal.problem);
            e->fatal++;
            break;
        }
        if (ev == SW_EV_NEED_INPUT || ev == SW_EV_BUSY)
            break;                         /* BUSY: a test feeding inside a paint */
    }
    sn = 0;
    e->cost_at = -1;
}

static sw_u32 adler(const sw_u8 *p, sw_u32 n)
{
    sw_u32 a = 1, b = 0, i;
    for (i = 0; i < n; i++) {
        a = (a + p[i]) % 65521UL;
        b = (b + a) % 65521UL;
    }
    return (b << 16) | a;
}

/* zlib with stored blocks (RFC 1950/1951). */
static sw_u32 zl_stored(sw_u8 *out, const sw_u8 *p, sw_u32 n, int corrupt)
{
    sw_u32 o = 0, ad = adler(p, n) ^ (corrupt ? 1UL : 0UL);
    out[o++] = 0x78;
    out[o++] = 0x01;
    do {
        sw_u32 k = n > 65535UL ? 65535UL : n;
        out[o++] = (sw_u8)(k == n ? 1 : 0);
        out[o++] = (sw_u8)(k & 0xFF);
        out[o++] = (sw_u8)(k >> 8);
        out[o++] = (sw_u8)(~k & 0xFF);
        out[o++] = (sw_u8)((~k >> 8) & 0xFF);
        memcpy(out + o, p, (size_t)k);
        o += k;
        p += k;
        n -= k;
    } while (n);
    out[o++] = (sw_u8)(ad >> 24);
    out[o++] = (sw_u8)(ad >> 16);
    out[o++] = (sw_u8)(ad >> 8);
    out[o++] = (sw_u8)ad;
    return o;
}

static void put_register(sw_u32 id, const timg *t)
{
    hdr(SW_OP_REGISTER_IMAGE, 20);
    le(id, 4);
    le(t->w, 2);
    le(t->h, 2);
    le(t->fmt, 1);
    le(t->codec, 1);
    le(0, 2);
    le(t->dsize, 4);
    le(t->esize, 4);
}

static void put_data(sw_u32 id, const sw_u8 *p, sw_u32 n)
{
    sw_u32 off = 0;
    while (off < n) {
        sw_u32 k = n - off > 30000UL ? 30000UL : n - off;
        hdr(SW_OP_IMAGE_DATA, 8 + k);
        le(id, 4);
        le(off, 4);
        memcpy(sb + sn, p + off, (size_t)k);
        sn += k;
        off += k;
    }
}

static void put_free(sw_u32 id)
{
    hdr(SW_OP_FREE_IMAGE, 4);
    le(id, 4);
}

/* Resources travel inside a document (PROTOCOL.md 9.4): the first one opens
   the next document, which put_doc completes. */
static void doc_begin(env *e)
{
    if (e->open)
        return;
    e->open = 1;
    hdr(SW_OP_BEGIN_DOCUMENT, 26);
    le(++e->rev, 4);
    le(640UL * 64, 4);
    le(4000UL * 64, 4);
    le(0xFFFFFFUL, 4);
    le(0, 2);
    e->cost_at = (long)sn;
    le(0, 4);                 /* announced cost (9.8): set by put_doc */
    le(0, 2);
    le(0, 2);
}

/* Discards the stream built so far (sizes probed before the session). */
static void stream_reset(env *e)
{
    sn = 0;
    e->open = 0;
    e->rev = 0;
    e->cost_at = -1;
}

static timg *img_shape(env *e, sw_u32 id, unsigned w, unsigned h, sw_u8 fmt, sw_u8 codec)
{
    timg *t = &e->img[id];
    doc_begin(e);
    free(t->raw);
    memset(t, 0, sizeof(*t));
    t->w = (sw_u16)w;
    t->h = (sw_u16)h;
    t->fmt = fmt;
    t->codec = codec;
    t->used = 1;
    t->stride = sw_image_data_size((sw_u16)w, 1, fmt).lo;
    t->dsize = sw_image_data_size((sw_u16)w, (sw_u16)h, fmt).lo;
    return t;
}

/* An image of pattern pixels, RAW or DEFLATE (stored blocks): REGISTER and
   its IMAGE_DATA. corrupt: a wrong Adler-32; badidx: PAL8 index 255 at (0,0). */
static void add_img(env *e, sw_u32 id, unsigned w, unsigned h, sw_u8 fmt, sw_u8 codec,
                    int corrupt, int badidx)
{
    timg *t = img_shape(e, id, w, h, fmt, codec);
    sw_u32 rowb = ((sw_u32)w * bpp_of(fmt) + 7) / 8, x, y;
    sw_u8 *enc;
    t->raw = (sw_u8 *)calloc(1, (size_t)t->dsize);
    for (y = 0; y < h; y++)
        for (x = 0; x < rowb; x++) {
            sw_u32 v = (id * 37UL + y * 11UL + x * 3UL) & 0xFF;
            if (fmt == SW_PF_PAL8)
                v %= e->sp.palette;
            t->raw[y * t->stride + x] = (sw_u8)v;
        }
    if (badidx)
        t->raw[0] = 255;
    t->bad = (sw_u8)(corrupt || badidx);
    if (codec == SW_CODEC_RAW) {
        t->esize = t->dsize;
        put_register(id, t);
        put_data(id, t->raw, t->dsize);
        return;
    }
    enc = (sw_u8 *)malloc((size_t)t->dsize + 64 + 5 * (t->dsize / 65535 + 1));
    t->esize = zl_stored(enc, t->raw, t->dsize, corrupt);
    put_register(id, t);
    put_data(id, enc, t->esize);
    free(enc);
}

/* An image from encoded bytes (the C2d fixtures). */
static void add_bytes(env *e, sw_u32 id, unsigned w, unsigned h, sw_u8 fmt, sw_u8 codec,
                      const sw_u8 *p, sw_u32 n)
{
    timg *t = img_shape(e, id, w, h, fmt, codec);
    t->esize = n;
    put_register(id, t);
    put_data(id, p, n);
}

static const jpeg_case *jcase(const char *name)
{
    unsigned i;
    for (i = 0; i < jpeg_ncases; i++)
        if (strcmp(jpeg_cases[i].name, name) == 0)
            return &jpeg_cases[i];
    return 0;
}

static void add_jpeg(env *e, sw_u32 id, const char *name)
{
    const jpeg_case *c = jcase(name);
    if (!c) {
        CHECK(0, "store: JPEG fixture");
        return;
    }
    add_bytes(e, id, c->width, c->height, e->sp.dec.pixel_format, SW_CODEC_JPEG, c->data,
              (sw_u32)c->size);
}

/* Completes a document (opening one if needed; one whose BEGIN was already
   fed is ended empty first) placing ids[i] at (0, i * YSTEP), in order; ids that
   are not registered are drawn 1 x 1. */
static void put_doc(env *e, const sw_u32 *ids, unsigned n)
{
    unsigned i;
    if (e->open && e->cost_at < 0) {
        /* its BEGIN went out with cost 0: end it empty, start another */
        hdr(SW_OP_END_DOCUMENT, 12);
        le(e->rev, 4);
        le(0, 4);
        le(0, 4);
        e->open = 0;
    }
    doc_begin(e);
    for (i = 0; i < n; i++) {
        const timg *t = ids[i] < MAXID ? &e->img[ids[i]] : 0;
        unsigned long w = t && t->used ? t->w : 1, h = t && t->used ? t->h : 1;
        int mask = t && t->used && (t->fmt == SW_PF_MASK1 || t->fmt == SW_PF_MASK2);
        sw_u32 oid = e->next_oid++;
        hdr(mask ? SW_OP_DRAW_MASK : SW_OP_DRAW_IMAGE, mask ? 37 : 33);
        le(oid, 4);
        le(0, 4);
        le(oid, 4);
        le(0, 1);
        le(ids[i], 4);
        if (mask)
            le(0x102030UL, 4);
        le(0, 4);
        le((unsigned long)(i * YSTEP * 64), 4);
        le(w * 64, 4);
        le(h * 64, 4);
    }
    if (e->cost_at >= 0) {             /* 32 per object (sw_object_cost) */
        unsigned long at = sn;
        sn = (unsigned long)e->cost_at;
        le(32UL * n, 4);
        sn = at;
    }
    hdr(SW_OP_END_DOCUMENT, 12);
    le(e->rev, 4);
    e->open = 0;
    le(n, 4);
    le(0, 4);
}

static sw_wide wide(sw_u32 v)
{
    return sw_wide_from(v);
}

static sw_u32 ec(const env *e, sw_u32 id)
{
    return e->img[id].esize + 64;
}

static sw_u32 dc(const env *e, sw_u32 id)
{
    return e->img[id].dsize + 64;
}

static const sw_image *img(const env *e, sw_u32 id)
{
    return sw_session_image(&e->s, id);
}

static void *copy_of(const env *e, sw_u32 id)
{
    const sw_image *im = img(e, id);
    return im ? im->copy : 0;
}

static sw_u16 slot_of(const env *e, sw_u32 id)
{
    const sw_image *im = img(e, id);
    return im ? (sw_u16)(im - e->s.images) : (sw_u16)SW_NIL;
}

/* ------------------------------------------------------------ the renderer */

typedef struct pres {
    unsigned n;               /* records drawn */
    sw_u32 id[MAXDRAW];
    sw_u8 kind[MAXDRAW], ph[MAXDRAW];
    unsigned listed;          /* paint-list entries */
    unsigned long decodes;    /* decode attempts in prepare */
    unsigned nrep;
    sw_response rep[MAXDRAW];
} pres;

static int rec_image(const sw_rec *r, sw_u32 *id, const sw_rect **dest)
{
    if (r->type == SW_REC_IMAGE) {
        const sw_rec_image *b = (const sw_rec_image *)sw_rec_body(r);
        *id = b->image_id;
        *dest = &b->dest;
        return 1;
    }
    if (r->type == SW_REC_MASK) {
        const sw_rec_mask *b = (const sw_rec_mask *)sw_rec_body(r);
        *id = b->image_id;
        *dest = &b->dest;
        return 1;
    }
    return 0;
}

static int visible(const sw_rect *d, long y0, long y1)
{
    return d->y < y1 * 64 && d->y + d->h > y0 * 64;
}

static void verify(env *e, sw_u32 id, const sw_draw *dr)
{
    const timg *t = id < MAXID ? &e->img[id] : 0;
    const sw_u8 *px;
    if (dr->kind != SW_DRAW_PIXELS)
        return;
    if (!t || !t->used || !dr->img || dr->img->id != id || !dr->pixels) {
        e->bad++;
        return;
    }
    if (t->codec == SW_CODEC_RAW) {
        px = (const sw_u8 *)dr->pixels;
    } else {
        fcopy *c = (fcopy *)dr->pixels;
        if (c->id != id || !fc_guards(c)) {
            e->bad++;
            return;
        }
        px = fc_body(c);
    }
    if (t->raw) {
        if (memcmp(px, t->raw, (size_t)t->dsize) != 0) {
            printf("store: image %lu: pixels differ\n", (unsigned long)id);
            e->bad++;
        }
    } else {
        sw_u32 i, untouched = 0;
        for (i = 0; i < t->dsize; i++)
            untouched += px[i] == 0xEE;
        if (untouched == t->dsize)
            e->bad++;
    }
}

/* One paint of rows [y0, y1) of the shown document. */
static void paint(env *e, long y0, long y1, pres *r)
{
    const sw_doc *d;
    const sw_rec *rec;
    sw_iter it;
    sw_u32 id;
    const sw_rect *dest;
    unsigned long dec0, att0;
    sw_u16 i;
    sw_draw dr;
    sw_response rp;
    memset(r, 0, sizeof(*r));
    if (sw_paint_begin(&e->s) != SW_OK) {
        CHECK(0, "store: sw_paint_begin");
        return;
    }
    inv(e, "begin");
    d = sw_session_document(&e->s);
    for (rec = d ? sw_doc_first(d, &it) : 0; rec; rec = sw_doc_next(&it))
        if (rec_image(rec, &id, &dest) && visible(dest, y0, y1)) {
            sw_paint_want(&e->s, id);
            inv(e, "want");
        }
    if (e->extra_want) {
        sw_paint_want(&e->s, e->extra_want);
        inv(e, "want");
    }
    for (i = e->s.paint_head; i != SW_NIL; i = e->s.images[i].paint_next)
        r->listed++;
    dec0 = e->s.stats.decodes;
    sw_paint_prepare(&e->s);
    inv(e, "prepare");
    r->decodes = e->s.stats.decodes - dec0;
    dec0 = e->s.stats.decodes;
    att0 = e->fk.attempts;
    for (rec = d ? sw_doc_first(d, &it) : 0; rec; rec = sw_doc_next(&it))
        if (rec_image(rec, &id, &dest) && visible(dest, y0, y1)) {
            sw_paint_get(&e->s, id, &dr);
            verify(e, id, &dr);
            if (r->n < MAXDRAW) {
                r->id[r->n] = id;
                r->kind[r->n] = dr.kind;
                r->ph[r->n] = dr.placeholder;
                r->n++;
            }
        }
    if (e->s.stats.decodes != dec0 || e->fk.attempts != att0)
        e->bad++;                          /* sw_paint_get never decodes */
    inv(e, "get");
    sw_paint_end(&e->s);
    inv(e, "end");
    while (sw_paint_report(&e->s, &rp))
        if (r->nrep < MAXDRAW)
            r->rep[r->nrep++] = rp;
    inv(e, "report");
}

/* The result of the k-th drawn record for id (0: the first). */
static int drawn(const pres *r, sw_u32 id, sw_u8 kind, sw_u8 ph)
{
    unsigned i;
    int seen = 0;
    for (i = 0; i < r->n; i++)
        if (r->id[i] == id) {
            if (r->kind[i] != kind || (kind == SW_DRAW_PLACEHOLDER && r->ph[i] != ph))
                return 0;
            seen = 1;
        }
    return seen;
}

static unsigned reports(const pres *r, sw_u16 code, sw_u32 id)
{
    unsigned i, n = 0;
    for (i = 0; i < r->nrep; i++)
        if (r->rep[i].code == code && r->rep[i].subject == id)
            n++;
    return n;
}

#define PIX(r, id) drawn((r), (id), SW_DRAW_PIXELS, 0)
#define PH(r, id, ph) drawn((r), (id), SW_DRAW_PLACEHOLDER, (ph))

/* ------------------------------------------------------------ e1 */

static void test_params(void)
{
    env e;
    static const sw_u8 pal[16 * 3] = { 1, 2, 3, 4, 5, 6 };
    sw_u8 mine[16 * 3];
    unsigned long k;
    int st;
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.pal8_mode = SW_PAL8_MAP_COMPLETE_FORCE + 1;
    CHECK(env_start(&e) == SW_E_PARAM, "session: invalid PAL8 map mode");
    env_close(&e, 0, "session: invalid PAL8 map mode: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.simd = SW_SIMD_OFF + 1;
    CHECK(env_start(&e) == SW_E_PARAM, "session: invalid SIMD mode");
    env_close(&e, 0, "session: invalid SIMD mode: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.jpeg_opts = SW_JPEG_OPTS_ALL + 1;
    CHECK(env_start(&e) == SW_E_PARAM, "session: invalid jpeg_opts (bit 2)");
    env_close(&e, 0, "session: invalid jpeg_opts: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.jpeg_opts = 0xFF;
    CHECK(env_start(&e) == SW_E_PARAM, "session: invalid jpeg_opts (0xFF)");
    env_close(&e, 0, "session: invalid jpeg_opts 0xFF: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.copy.row = 0;
    CHECK(env_start(&e) == SW_E_PARAM, "store: copy ops required");
    env_close(&e, 0, "store: copy ops required: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.ws_max = 0;
    CHECK(env_start(&e) == SW_E_PARAM, "store: ws_max required");
    env_close(&e, 0, "store: ws_max required: nothing allocated");
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    e.sp.decode_at_completion = 1;
    CHECK(env_start(&e) == SW_E_PARAM, "store: excludes decode_at_completion");
    env_close(&e, 0, "store: excludes decode_at_completion: nothing allocated");
    /* E7: the session's own copy of the palette, fixed for the session */
    memcpy(mine, pal, sizeof(mine));
    env_params(&e, SW_PF_PAL8, 100000, 0, 0);
    e.sp.palette = 16;
    e.sp.palette_rgb = mine;
    CHECK(env_start(&e) == SW_OK, "store: palette session");
    memset(mine, 0x77, sizeof(mine));
    CHECK(e.s.palette_rgb && e.s.palette_rgb != mine
          && memcmp(e.s.palette_rgb, pal, sizeof(pal)) == 0, "store: palette copied at init");
    env_close(&e, 0, "store: palette freed at release");
    /* every allocation of init failing in turn */
    for (k = 1;; k++) {
        env_params(&e, SW_PF_PAL8, 100000, 0, 0);
        e.sp.palette = 16;
        e.sp.palette_rgb = pal;
        e.ta.fail_at = k;
        st = env_start(&e);
        if (st == SW_OK) {
            env_close(&e, 0, "store: init after failures");
            break;
        }
        CHECK(st == SW_E_NOMEM, "store: init failure is NOMEM");
        env_close(&e, 0, "store: failed init leaves nothing");
    }
    CHECK(k > 2, "store: init allocations tried");
}

/* T1, T12, T13, M8: registration evicts what it needs, from the LRU tail. */
static void test_register_evict(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2, 3 };
    sw_u32 E, D;
    sw_wide rel;
    env_params(&e, SW_PF_RGB888, 0, 0, 0);
    /* the budget is set from the image costs: 3 encoded forms and 3 copies */
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    E = ec(&e, 1);
    D = dc(&e, 1);
    e.sp.image_budget = 3 * E + 3 * D;
    stream_reset(&e);
    if (env_start(&e) != SW_OK) {
        CHECK(0, "store: start");
        return;
    }
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 3, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 3);
    feed(&e);
    paint(&e, 0, 3 * YSTEP, &r);
    CHECK(r.decodes == 3 && PIX(&r, 1) && PIX(&r, 2) && PIX(&r, 3), "store: three decoded");
    CHECK(e.s.l1_used == 3 * D, "store: L is three copies");
    CHECK(e.s.lru_head == slot_of(&e, 3) && e.s.lru_tail == slot_of(&e, 1),
          "store: LRU order follows the paint list");
    /* T1: the fourth registration needs ec: two copies go, oldest first */
    rel = e.s.released;
    add_img(&e, 4, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    feed(&e);
    CHECK(e.s.stats.evictions == 2 && !copy_of(&e, 1) && !copy_of(&e, 2) && copy_of(&e, 3),
          "store: T1 evicts the LRU tail, only what it needs");
    CHECK(e.overflow == 0 && e.oom == 0 && img(&e, 4) != 0, "store: T1 registration accepted");
    CHECK(sw_wide_cmp(e.s.released, sw_wide_add(rel, 2 * D)) == 0, "store: evictions released");
    /* T13: FREE_IMAGE of a resident image */
    rel = e.s.released;
    put_free(3);
    feed(&e);
    CHECK(e.s.l1_used == 0 && e.fk.live == 0 && !img(&e, 3), "store: FREE drops the copy");
    CHECK(sw_wide_cmp(e.s.released, sw_wide_add(rel, E + D)) == 0,
          "store: FREE releases ec + dc");
    CHECK(sw_wide_cmp(e.s.image_used, wide(3 * E)) == 0, "store: U after FREE");
    /* the shown document still names 3: unavailable now */
    paint(&e, 0, 3 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && PH(&r, 3, SW_PH_UNAVAILABLE),
          "store: freed image unavailable, others decoded again");
    env_close(&e, 0, "store: T14 release with copies");
}

/* T14 at awkward points: inside a paint before and after prepare, and with
   reports pending after it. */
static void test_release_points(void)
{
    env e;
    static const sw_u32 ids[] = { 1, 2 };
    int point;
    for (point = 0; point < 3; point++) {
        env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
        env_start(&e);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 1, 0);   /* bad Adler */
        put_doc(&e, ids, 2);
        feed(&e);
        sw_paint_begin(&e.s);
        sw_paint_want(&e.s, 1);
        sw_paint_want(&e.s, 2);
        if (point >= 1)
            sw_paint_prepare(&e.s);
        if (point == 2)
            sw_paint_end(&e.s);
        inv(&e, "release point");
        CHECK(point < 1 || (copy_of(&e, 1) && e.fk.live == 1), "store: release point state");
        env_close(&e, 0, "store: release inside a paint or with reports pending");
    }
}

/* ------------------------------------------------------------ e2 */

/* Collection, order, single decode, repeated paints. */
static void test_collect(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 3, 1, 3, 2, 1, 2 };
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 8, SW_PF_MASK1, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 3, 8, 8, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 4, 5, 3, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 6);
    feed(&e);
    e.extra_want = 40;                     /* not registered: not listed */
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(r.listed == 3 && r.decodes == 3, "store: one list entry per id");
    CHECK(e.fk.norder == 3 && e.fk.order[0] == 3 && e.fk.order[1] == 1 && e.fk.order[2] == 2,
          "store: decode order is first appearance");
    CHECK(r.n == 6 && PIX(&r, 1) && PIX(&r, 2) && PIX(&r, 3), "store: every use drawn");
    CHECK(r.nrep == 0, "store: no reports");
    /* the same view again: all hits, nothing decoded or evicted */
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(r.decodes == 0 && e.s.stats.hits == 3 && e.s.stats.misses == 3
          && e.s.stats.evictions == 0, "store: repeated paint is all hits");
    e.extra_want = 0;
    env_close(&e, 0, "store: collection");
}

/* A RAW image is drawn from the sink, never copied. */
static void test_raw(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 5 };
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 5, 7, 3, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 5) && r.decodes == 0 && e.fk.attempts == 0 && e.s.l1_used == 0,
          "store: RAW drawn from L2");
    env_close(&e, 0, "store: RAW");
}

/* Returns a digest of a scenario's observable results (determinism). */
static unsigned long digest_add(unsigned long h, unsigned long v)
{
    return (h ^ (v & 0xFFFFFFFFUL)) * 16777619UL & 0xFFFFFFFFUL;
}

static unsigned long digest_pres(unsigned long h, const pres *r)
{
    unsigned i;
    for (i = 0; i < r->n; i++)
        h = digest_add(digest_add(digest_add(h, r->id[i]), r->kind[i]), r->ph[i]);
    for (i = 0; i < r->nrep; i++)
        h = digest_add(digest_add(h, r->rep[i].code), r->rep[i].subject);
    return h;
}

/* Eviction and pins: LRU tail first, pinned never evicted, pin-blocked
   images drawn "Image cache full" and decoded once scrolling frees room. */
static unsigned long run_evict_pin(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2, 3 };
    void *c2;
    unsigned long h = 2166136261UL;
    unsigned i;
    sw_u32 E, D;
    env_params(&e, SW_PF_RGB888, 0, 0, 0);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    E = ec(&e, 1);
    D = dc(&e, 1);
    stream_reset(&e);
    e.sp.image_budget = 3 * E + 2 * D;     /* two copies */
    env_start(&e);
    for (i = 0; i < 3; i++)
        add_img(&e, ids[i], 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 3);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);           /* 1, 2 */
    h = digest_pres(h, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && r.decodes == 2, "store: view 1-2");
    c2 = copy_of(&e, 2);
    paint(&e, YSTEP, 3 * YSTEP, &r);       /* 2 (hit, pinned), 3: evicts 1 */
    h = digest_pres(h, &r);
    CHECK(PIX(&r, 2) && PIX(&r, 3) && r.decodes == 1, "store: view 2-3");
    CHECK(!copy_of(&e, 1) && copy_of(&e, 2) == c2 && e.s.stats.evictions == 1,
          "store: the unpinned copy is evicted, the pinned one kept");
    /* all three: 2 and 3 pinned, 1 cannot fit: pin-blocked (E3) */
    paint(&e, 0, 3 * YSTEP, &r);
    h = digest_pres(h, &r);
    CHECK(PIX(&r, 2) && PIX(&r, 3) && PH(&r, 1, SW_PH_CACHE_FULL), "store: pin-blocked");
    CHECK(e.s.stats.pressure == 1 && e.s.stats.memfail == 0 && r.nrep == 0
          && !(img(&e, 1)->sflags & SF_MEMFAIL_T), "store: pin-blocked: no stamp, no report");
    CHECK(e.s.lru_head == slot_of(&e, 3) && e.s.lru_tail == slot_of(&e, 2),
          "store: LRU after the paint follows the list");
    /* scrolling to 1 alone: it is decoded, evicting the LRU tail (2) */
    paint(&e, 0, YSTEP, &r);
    h = digest_pres(h, &r);
    CHECK(PIX(&r, 1) && r.decodes == 1 && !copy_of(&e, 2) && copy_of(&e, 3),
          "store: excluded image decoded after scrolling");
    h = digest_add(h, e.s.stats.evictions);
    h = digest_add(h, e.s.stats.decodes);
    for (i = 0; i < e.fk.norder; i++)
        h = digest_add(h, e.fk.order[i]);
    env_close(&e, 0, "store: eviction and pins");
    return h;
}

static void test_evict_pin(void)
{
    unsigned long a = run_evict_pin(), b = run_evict_pin();
    CHECK(a == b, "store: same input, same decodes, evictions and placeholders");
}

/* Fit boundaries: U + L + dc = A fits, one more does not. */
static void test_fit(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2 };
    sw_u32 E, D;
    int delta;
    for (delta = -1; delta <= 1; delta++) {
        env_params(&e, SW_PF_RGB888, 0, 0, 0);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        E = ec(&e, 1);
        D = dc(&e, 1);
        stream_reset(&e);
        e.sp.image_budget = (sw_u32)((long)(2 * E + 2 * D) + delta);
        env_start(&e);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        put_doc(&e, ids, 2);
        feed(&e);
        paint(&e, 0, 2 * YSTEP, &r);
        if (delta < 0)
            CHECK(PIX(&r, 1) && PH(&r, 2, SW_PH_CACHE_FULL) && e.s.stats.pressure == 1
                  && r.nrep == 0, "store: one byte short: pin-blocked");
        else
            CHECK(PIX(&r, 1) && PIX(&r, 2) && e.s.stats.pressure == 0,
                  "store: exact fit and one byte more");
        env_close(&e, 0, "store: fit boundaries");
    }
    /* dc > A - U: a memory failure, reported */
    for (delta = -1; delta <= 0; delta++) {
        env_params(&e, SW_PF_RGB888, 0, 0, 0);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        E = ec(&e, 1);
        D = dc(&e, 1);
        stream_reset(&e);
        e.sp.image_budget = (sw_u32)((long)(E + D) + delta);
        env_start(&e);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        put_doc(&e, ids, 1);
        feed(&e);
        paint(&e, 0, YSTEP, &r);
        if (delta < 0)
            CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && e.s.stats.memfail == 1 && r.decodes == 0
                  && e.fk.attempts == 0 && reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == 1
                  && r.nrep == 1, "store: dc > A - U: memory failure before any work");
        else
            CHECK(PIX(&r, 1) && e.s.stats.memfail == 0, "store: dc = A - U fits");
        env_close(&e, 0, "store: structural fit");
    }
}

/* Data failures (T6): FAILED, sticky, DECODE_FAILED once. */
static void test_data_failures(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1 };
    static const char *names[] = { "adler", "overrun_1", "overrun_big", "short", "trailing",
                                   "truncated", "invalid_btype" };
    unsigned i, k;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const codec_case *c = 0;
        for (k = 0; k < codec_ncases; k++)
            if (strcmp(codec_cases[k].name, names[i]) == 0)
                c = &codec_cases[k];
        if (!c || c->format != SW_PF_RGB888 || c->status != SW_DEC_FAILED) {
            CHECK(0, "store: DEFLATE failure fixture");
            continue;
        }
        env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
        env_start(&e);
        add_bytes(&e, 1, c->width, c->height, SW_PF_RGB888, SW_CODEC_DEFLATE, c->data,
                  (sw_u32)c->size);
        put_doc(&e, ids, 1);
        feed(&e);
        paint(&e, 0, YSTEP, &r);
        CHECK(PH(&r, 1, SW_PH_DECODING_FAILED) && img(&e, 1)->status == SW_IS_FAILED
              && img(&e, 1)->fail_reason == c->reason
              && reports(&r, SW_ERR_DECODE_FAILED, 1) == 1 && r.nrep == 1,
              "store: data failure: FAILED, its reason, reported");
        CHECK(e.s.l1_used == 0 && e.fk.live == 0, "store: the partial copy is freed at once");
        paint(&e, 0, YSTEP, &r);
        CHECK(PH(&r, 1, SW_PH_DECODING_FAILED) && r.decodes == 0 && r.nrep == 0,
              "store: FAILED is sticky and reported once");
        env_close(&e, 0, "store: data failure");
    }
}

/* Memory failures (T7): from W, from copy.create, from the session limit. */
static void test_mem_failures(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2 };
    int src;
    for (src = 0; src < 4; src++) {
        env_params(&e, SW_PF_RGB888, 1000000, 0, src == 0 ? 64 : 0);
        env_start(&e);
        add_jpeg(&e, 1, "j420_q75_33x17");
        add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        put_doc(&e, ids, src == 3 ? 2 : 1);
        feed(&e);
        if (src == 1)
            e.fk.fail_all = 1;
        if (src == 2)
            e.s.mem.limit = e.s.mem.live + dc(&e, 1) + 4096;   /* the copy fits, W does not */
        if (src == 3)
            e.s.mem.limit = e.s.mem.live + 100;    /* no copy fits */
        paint(&e, 0, 2 * YSTEP, &r);
        CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && img(&e, 1)->status == SW_IS_AVAILABLE
              && (img(&e, 1)->sflags & SF_MEMFAIL_T) && reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == 1
              && reports(&r, SW_ERR_DECODE_FAILED, 1) == 0,
              "store: memory failure: A0m, CACHE_FULL, DECODE_NO_MEMORY");
        CHECK(e.s.l1_used == 0 && e.fk.live == 0 && e.s.stats.failed == 0,
              "store: memory failure leaves no copy and no FAILED");
        if (src == 3)
            CHECK(PH(&r, 2, SW_PH_CACHE_FULL) && reports(&r, SW_ERR_DECODE_NO_MEMORY, 2) == 1,
                  "store: DEFLATE copy refused by the session limit");
        e.s.mem.limit = 0;
        e.fk.fail_all = 0;
        env_close(&e, 0, "store: memory failure");
    }
}

/* I1 (D-133): DEFLATE PAL8 indices are checked, RAW PAL8 is not; JPEG to
   PAL8 uses the negotiated palette. */
static void test_pal8(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2, 3, 4 };
    sw_u8 pal[16 * 3];
    unsigned i;
    for (i = 0; i < sizeof(pal); i++)
        pal[i] = (sw_u8)(i * 17);
    env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
    e.sp.palette = 16;
    e.sp.palette_rgb = pal;
    env_start(&e);
    add_img(&e, 1, 13, 5, SW_PF_PAL8, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 13, 5, SW_PF_PAL8, SW_CODEC_DEFLATE, 0, 1);
    add_jpeg(&e, 3, "j420_q75_33x17");
    add_img(&e, 4, 13, 5, SW_PF_PAL8, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 4);
    feed(&e);
    paint(&e, 0, 4 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 3) && PIX(&r, 4), "store: PAL8 decoded and drawn");
    CHECK(PH(&r, 2, SW_PH_DECODING_FAILED) && img(&e, 2)->fail_reason == SW_DR_PAL8_INDEX
          && reports(&r, SW_ERR_DECODE_FAILED, 2) == 1, "store: I1 index out of the palette");
    {
        fcopy *c = (fcopy *)copy_of(&e, 3);
        sw_u32 k, over = 0;
        for (k = 0; c && k < c->size; k++)
            over += fc_body(c)[k] >= 16;
        CHECK(c && over == 0, "store: JPEG to PAL8 uses the session palette");
    }
    env_close(&e, 0, "store: PAL8");
    /* E7 validation at init */
    env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
    e.sp.palette = 16;
    CHECK(env_start(&e) == SW_E_PARAM, "store: PAL8 with JPEG needs the palette");
    env_close(&e, 0, "store: PAL8 without palette refused");
    env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
    e.sp.palette = 0;
    e.sp.palette_rgb = pal;
    CHECK(env_start(&e) == SW_E_PARAM, "store: palette count 0");
    env_close(&e, 0, "store: palette count 0 refused");
    env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
    e.sp.palette = 257;
    e.sp.palette_rgb = pal;
    CHECK(env_start(&e) == SW_E_PARAM, "store: palette count 257");
    env_close(&e, 0, "store: palette count 257 refused");
    /* defensive (E6): an inconsistent state that negotiation cannot reach
       (PAL8 active, no palette), set by hand: the decode answers PARAM, a
       caller error, and the image is FAILED */
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    e.s.dec.pixel_format = SW_PF_PAL8;
    e.sp.dec.pixel_format = SW_PF_PAL8;    /* the format add_jpeg registers */
    add_jpeg(&e, 3, "j420_q75_33x17");
    put_doc(&e, ids + 2, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(PH(&r, 3, SW_PH_DECODING_FAILED) && e.s.misuse == 1,
          "store: JPEG PAL8 without a palette is a caller error");
    env_close(&e, 1, "store: PAL8 without palette");
    /* D2: persistent PAL8 map lifecycle, accounting, reuse and allocation failure */
    {
        sw_u8 standin[768], custom[768];
        sw_u32 live_before, ws_static, ws_lazy;
        static const sw_u32 jids[] = { 10, 11 };
        /* reconstruct stand-in palette (matches pc_standin(NULL)) */
        {
            static const sw_u8 rlo[10][3] = {
                { 0, 0, 0 }, { 128, 0, 0 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 0, 128 },
                { 128, 0, 128 }, { 0, 128, 128 }, { 192, 192, 192 }, { 192, 220, 192 },
                { 166, 202, 240 } };
            static const sw_u8 rhi[10][3] = {
                { 255, 251, 240 }, { 160, 160, 164 }, { 128, 128, 128 }, { 255, 0, 0 },
                { 0, 255, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 },
                { 0, 255, 255 }, { 255, 255, 255 } };
            unsigned idx = 0, rr, gg, bb;
            for (i = 0; i < 10; i++, idx++) {
                standin[3 * idx] = rlo[i][0];
                standin[3 * idx + 1] = rlo[i][1];
                standin[3 * idx + 2] = rlo[i][2];
            }
            for (rr = 0; rr < 6; rr++)
                for (gg = 0; gg < 6; gg++)
                    for (bb = 0; bb < 6; bb++, idx++) {
                        standin[3 * idx] = (sw_u8)(51 * rr);
                        standin[3 * idx + 1] = (sw_u8)(51 * gg);
                        standin[3 * idx + 2] = (sw_u8)(51 * bb);
                    }
            for (i = 1; i <= 20; i++, idx++) {
                sw_u8 v = (sw_u8)((i * 512 + 21) / 42);
                standin[3 * idx] = standin[3 * idx + 1] = standin[3 * idx + 2] = v;
            }
            for (i = 0; i < 10; i++, idx++) {
                standin[3 * idx] = rhi[i][0];
                standin[3 * idx + 1] = rhi[i][1];
                standin[3 * idx + 2] = rhi[i][2];
            }
        }
        memcpy(custom, standin, 768);
        custom[3 * 9] ^= 1;     /* machine-specific static entry -> not stand-in */

        /* 1. stand-in palette: 0 bytes allocated before and after JPEG decode */
        env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
        e.sp.palette = 256;
        e.sp.palette_rgb = standin;
        env_start(&e);
        CHECK(e.s.pal8_map.kind == SW_PAL8_KIND_NONE, "D2 store: uninit before first JPEG");
        add_jpeg(&e, 10, "j420_q75_33x17");
        add_jpeg(&e, 11, "j420_q75_33x17");
        put_doc(&e, jids, 2);
        feed(&e);
        paint(&e, 0, 2 * YSTEP, &r);
        CHECK(PIX(&r, 10) && PIX(&r, 11) && e.s.pal8_map.kind == SW_PAL8_KIND_STATIC
              && e.s.pal8_map.owned == 0, "D2 store: stand-in uses static LUT (0 heap)");
        ws_static = e.s.stats.ws_peak;
        env_close(&e, 0, "D2 store: stand-in");

        /* 2. machine-dependent palette: default AUTO allocates 32 KiB COMPLETE map once,
              reused across decodes, not in W, freed on release */
        env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
        e.sp.palette = 256;
        e.sp.palette_rgb = custom;
        env_start(&e);
        add_img(&e, 1, 13, 5, SW_PF_PAL8, SW_CODEC_DEFLATE, 0, 0);
        put_doc(&e, ids, 1);
        feed(&e);
        paint(&e, 0, YSTEP, &r);
        CHECK(e.s.pal8_map.kind == SW_PAL8_KIND_NONE,
              "D2 store: DEFLATE alone does not allocate PAL8 map");
        add_jpeg(&e, 10, "j420_q75_33x17");
        add_jpeg(&e, 11, "j420_q75_33x17");
        put_doc(&e, jids, 2);
        feed(&e);
        e.s.stats.ws_peak = 0;  /* measure JPEG workspace peak apart from DEFLATE */
        live_before = e.s.mem.live;
        paint(&e, 0, 2 * YSTEP, &r);
        CHECK(PIX(&r, 10) && PIX(&r, 11) && e.s.pal8_map.kind == SW_PAL8_KIND_COMPLETE
              && e.s.pal8_map.owned_bytes == SW_PAL8_MAP_BYTES_COMPLETE,
              "D5.4 store: custom palette AUTO allocates persistent 32 KiB complete map");
        CHECK(e.s.mem.live > live_before + SW_PAL8_MAP_BYTES_COMPLETE,
              "D5.4 store: persistent map charged to session mem");
        ws_lazy = e.s.stats.ws_peak;
        CHECK(ws_lazy == ws_static, "D2 store: no duplicate 32 KiB table in workspace W");
        env_close(&e, 0, "D5.4 store: custom AUTO complete");

        /* 2b. explicit SW_PAL8_MAP_LAZY remains selectable (36 KiB) */
        env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
        e.sp.palette = 256;
        e.sp.palette_rgb = custom;
        e.sp.pal8_mode = SW_PAL8_MAP_LAZY;
        env_start(&e);
        add_jpeg(&e, 10, "j420_q75_33x17");
        put_doc(&e, jids, 1);
        feed(&e);
        paint(&e, 0, YSTEP, &r);
        CHECK(PIX(&r, 10) && e.s.pal8_map.kind == SW_PAL8_KIND_LAZY
              && e.s.pal8_map.owned_bytes == SW_PAL8_MAP_BYTES_LAZY,
              "D5.4 store: explicit SW_PAL8_MAP_LAZY allocates 36 KiB lazy map");
        env_close(&e, 0, "D5.4 store: explicit lazy");

        /* 3. allocation failure on persistent map: clean NOMEM, retry succeeds when room opens */
        env_params(&e, SW_PF_PAL8, 1000000, 0, 0);
        e.sp.palette = 256;
        e.sp.palette_rgb = custom;
        env_start(&e);
        add_jpeg(&e, 10, "j420_q75_33x17");
        put_doc(&e, jids, 1);
        feed(&e);
        /* fail the allocation right after copy_create (which is 1 allocation) */
        e.ta.fail_at = e.ta.attempts + 2;
        paint(&e, 0, YSTEP, &r);
        CHECK(PH(&r, 10, SW_PH_CACHE_FULL) && e.s.pal8_map.kind == SW_PAL8_KIND_NONE
              && e.s.pal8_map.owned == 0 && e.s.stats.memfail == 1,
              "D2 store: map alloc failure -> NOMEM, map stays uninit");
        e.ta.fail_at = 0;
        /* new document allows retry (D-134 retry rule) */
        put_doc(&e, jids, 1);
        feed(&e);
        paint(&e, 0, YSTEP, &r);
        CHECK(PIX(&r, 10) && e.s.pal8_map.kind == SW_PAL8_KIND_COMPLETE,
              "D2 store: retry succeeds after map alloc failure");
        env_close(&e, 0, "D2 store: map alloc failure & retry");
    }
}

/* One paint at a time. */
static void test_misuse(void)
{
    env e;
    static const sw_u32 ids[] = { 1 };
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 1);
    feed(&e);
    CHECK(sw_paint_begin(&e.s) == SW_OK && sw_paint_begin(&e.s) == SW_E_PARAM,
          "store: one paint at a time");
    sw_paint_want(&e.s, 1);
    sw_paint_prepare(&e.s);
    inv(&e, "misuse");
    sw_paint_end(&e.s);
    env_close(&e, 0, "store: misuse");
}

/* Feeds the whole of p[0..n) outside a paint; returns 0 if an event other
   than the usual ones stopped it. */
static int feed_all(env *e, const sw_u8 *p, unsigned long n)
{
    unsigned long pos = 0;
    sw_size used;
    int ev;
    while (pos < n) {
        ev = sw_session_feed(&e->s, p + pos, (sw_size)(n - pos), &used);
        pos += (unsigned long)used;
        inv(e, "feed_all");
        if (ev == SW_EV_FATAL || ev == SW_EV_BUSY)
            return 0;
    }
    return 1;
}

/* A feed during a paint is refused (SW_EV_BUSY): nothing consumed, the
   paint, its pins, the pixel pointers handed out, the pending reports, the
   parser (here in the middle of an IMAGE_DATA frame) and the session's
   answers stay exactly as they were; the paint then completes normally and
   the same input is accepted afterwards. */
static void test_feed_busy(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2, 3 }, ids2[] = { 3, 4 };
    sw_u8 *tail = 0, *table = 0, *snap = 0, *px = 0;
    unsigned long tn, half, k, tbytes;
    sw_session before;
    sw_testalloc ta0;
    fake fk0;
    sw_draw d1, d3, g;
    sw_response rp;
    sw_size used;
    unsigned nfailed = 0, nother = 0;
    int ev, ok;
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 1, 0);   /* bad Adler */
    add_img(&e, 3, 7, 3, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 3);
    feed(&e);
    /* the next input: image 4, FREE of the shown image 1, a document */
    add_img(&e, 4, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_free(1);
    put_doc(&e, ids2, 2);
    tn = sn;
    tail = (sw_u8 *)malloc((size_t)tn);
    if (!tail) {
        CHECK(0, "store: busy: buffer");
        return;
    }
    memcpy(tail, sb, (size_t)tn);
    sn = 0;
    /* stop the parser inside image 4's IMAGE_DATA frame */
    half = 0;
    for (k = 0; k + 6 <= tn; k++)
        if (tail[k + 4] == (SW_OP_IMAGE_DATA & 0xFF) && tail[k + 5] == (SW_OP_IMAGE_DATA >> 8)) {
            half = k + 6 + 8 + 100;
            break;
        }
    CHECK(half > 0 && half < tn, "store: busy: split inside IMAGE_DATA");
    CHECK(feed_all(&e, tail, half), "store: busy: first part fed");
    CHECK(img(&e, 4) && img(&e, 4)->status == SW_IS_RECEIVING && e.s.cur != 0,
          "store: busy: the parser is inside the frame");
    /* the paint: 1 decoded and pinned, 2 FAILED with DECODE_FAILED queued, 3 RAW */
    CHECK(sw_paint_begin(&e.s) == SW_OK, "store: busy: begin");
    sw_paint_want(&e.s, 1);
    sw_paint_want(&e.s, 2);
    sw_paint_want(&e.s, 3);
    sw_paint_prepare(&e.s);
    sw_paint_get(&e.s, 1, &d1);
    sw_paint_get(&e.s, 3, &d3);
    verify(&e, 1, &d1);
    verify(&e, 3, &d3);
    CHECK(d1.kind == SW_DRAW_PIXELS && d3.kind == SW_DRAW_PIXELS && e.s.nresp == 0,
          "store: busy: pixels handed out");
    /* snapshot: the session, its image table, the copy's bytes, the allocator */
    tbytes = (unsigned long)e.s.nslots * (unsigned long)sizeof(sw_image);
    table = (sw_u8 *)malloc((size_t)tbytes);
    snap = (sw_u8 *)malloc((size_t)tbytes);
    px = (sw_u8 *)malloc((size_t)((fcopy *)d1.pixels)->size);
    if (!table || !snap || !px) {
        CHECK(0, "store: busy: buffers");
        free(tail);
        free(table);
        free(snap);
        free(px);
        return;
    }
    memcpy(&before, &e.s, sizeof(before));
    memcpy(table, e.s.images, (size_t)tbytes);
    memcpy(px, fc_body((fcopy *)d1.pixels), (size_t)((fcopy *)d1.pixels)->size);
    ta0 = e.ta;
    fk0 = e.fk;
    /* refused three times: the rest of the stream, an empty input, one byte */
    ok = 1;
    used = 12345;
    ev = sw_session_feed(&e.s, tail + half, (sw_size)(tn - half), &used);
    ok = ok && ev == SW_EV_BUSY && used == 0;
    used = 12345;
    ev = sw_session_feed(&e.s, tail + half, 0, &used);
    ok = ok && ev == SW_EV_BUSY && used == 0;
    used = 12345;
    ev = sw_session_feed(&e.s, tail + half, 1, &used);
    ok = ok && ev == SW_EV_BUSY && used == 0;
    CHECK(ok, "store: busy: refused, nothing consumed");
    CHECK(e.s.misuse == before.misuse + 3, "store: busy: counted as misuse");
    before.misuse = e.s.misuse;
    CHECK(memcmp(&before, &e.s, sizeof(before)) == 0,
          "store: busy: session state unchanged (paint, lists, accounts, parser, answers)");
    memcpy(snap, e.s.images, (size_t)tbytes);
    CHECK(memcmp(table, snap, (size_t)tbytes) == 0,
          "store: busy: image table unchanged (pins, copies, queued reports)");
    CHECK(fc_guards((fcopy *)d1.pixels)
          && memcmp(px, fc_body((fcopy *)d1.pixels), (size_t)((fcopy *)d1.pixels)->size) == 0,
          "store: busy: the copy handed out is intact");
    CHECK(e.ta.live == ta0.live && e.ta.count == ta0.count && e.ta.frees == ta0.frees
          && e.fk.creates == fk0.creates && e.fk.destroys == fk0.destroys
          && e.fk.attempts == fk0.attempts, "store: busy: nothing allocated or freed");
    inv(&e, "busy");
    /* the paint continues and completes normally */
    sw_paint_get(&e.s, 1, &g);
    CHECK(g.kind == SW_DRAW_PIXELS && g.pixels == d1.pixels, "store: busy: same copy after");
    sw_paint_get(&e.s, 3, &g);
    CHECK(g.kind == SW_DRAW_PIXELS && g.pixels == d3.pixels, "store: busy: same RAW pixels after");
    sw_paint_get(&e.s, 2, &g);
    CHECK(g.kind == SW_DRAW_PLACEHOLDER && g.placeholder == SW_PH_DECODING_FAILED,
          "store: busy: FAILED image after");
    verify(&e, 1, &d1);
    sw_paint_end(&e.s);
    inv(&e, "busy end");
    while (sw_paint_report(&e.s, &rp)) {
        if (rp.code == SW_ERR_DECODE_FAILED && rp.subject == 2)
            nfailed++;
        else
            nother++;
    }
    CHECK(nfailed == 1 && nother == 0, "store: busy: the queued report survives");
    /* the same input is accepted now, from where it stopped */
    CHECK(feed_all(&e, tail + half, tn - half), "store: busy: rest fed after the paint");
    CHECK(!img(&e, 1) && img(&e, 4) && img(&e, 4)->status == SW_IS_AVAILABLE,
          "store: busy: FREE and IMAGE_DATA applied after the paint");
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 3) && PIX(&r, 4) && r.nrep == 0,
          "store: busy: the interrupted frame decodes as sent");
    free(tail);
    free(table);
    free(snap);
    free(px);
    env_close(&e, 3, "store: feed during a paint");
}

/* ------------------------------------------------------------ RAW-only store */

/* HELLO_ACK choosing pixel format fmt and enabling n features (PROTOCOL.md
   6.4, 5.9). */
static void put_ack_fmt(env *e, sw_u8 fmt, unsigned n, const sw_u16 *feat)
{
    unsigned i;
    hdr(SW_OP_HELLO_ACK, 14 + (n ? 6 + 2 + 2 * (unsigned long)n : 0));
    le(1, 4);
    le(65536UL, 4);
    le(30, 2);
    le(e->sp.dec.charset, 2);
    le(fmt, 1);
    le(0, 1);
    if (n) {
        le(SW_TLV_FEATURES, 2);
        le(2 + 2 * (unsigned long)n, 4);
        le(n, 2);
        for (i = 0; i < n; i++)
            le(feat[i], 2);
    }
}

/* HELLO_ACK keeping the session's pixel format. */
static void put_ack(env *e, unsigned n, const sw_u16 *feat)
{
    put_ack_fmt(e, e->sp.dec.pixel_format, n, feat);
}

#define F_MASKS ((sw_u16)(SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)))
#define F_DEFLATE SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
#define F_JPEG SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)

/* A store session whose copy operations are the subset ops (bit 0 create,
   1 row, 2 destroy), with features and offered as given. */
static void raw_params(env *e, int ops, sw_u16 features, sw_u16 offered)
{
    env_params(e, SW_PF_RGB888, 1000000, 0, 0);
    if (!(ops & 1))
        e->sp.copy.create = 0;
    if (!(ops & 2))
        e->sp.copy.row = 0;
    if (!(ops & 4))
        e->sp.copy.destroy = 0;
    e->sp.dec.features = features;
    e->sp.dec.offered = offered;
}

/* The copy operations are required exactly when a compressed codec is
   enabled or can be negotiated, and come as a set. */
static void test_raw_only_config(void)
{
    env e;
    int ops, ok = 1;
    /* RAW-only: no copy operations, no codec enabled or offered */
    raw_params(&e, 0, F_MASKS, F_MASKS);
    CHECK(env_start(&e) == SW_OK, "store: RAW-only session without copy operations");
    env_close(&e, 0, "store: RAW-only init");
    raw_params(&e, 0, 0, 0);
    e.sp.copy.decoding = 0;
    CHECK(env_start(&e) == SW_OK, "store: RAW-only session, no features at all");
    env_close(&e, 0, "store: RAW-only init, no features");
    raw_params(&e, 0, F_MASKS, F_MASKS);         /* decoding alone is not a copy set */
    CHECK(env_start(&e) == SW_OK, "store: RAW-only with only the optional decoding hook");
    env_close(&e, 0, "store: RAW-only init with decoding");
    /* a codec enabled now, or negotiable later: the operations are required */
    raw_params(&e, 0, (sw_u16)(F_MASKS | F_DEFLATE), F_MASKS);
    CHECK(env_start(&e) == SW_E_PARAM, "store: DEFLATE enabled without copy operations");
    env_close(&e, 0, "store: refused, nothing allocated");
    raw_params(&e, 0, (sw_u16)(F_MASKS | F_JPEG), (sw_u16)(F_MASKS | F_JPEG));
    CHECK(env_start(&e) == SW_E_PARAM, "store: JPEG enabled without copy operations");
    env_close(&e, 0, "store: refused, nothing allocated");
    raw_params(&e, 0, F_MASKS, (sw_u16)(F_MASKS | F_DEFLATE));
    CHECK(env_start(&e) == SW_E_PARAM, "store: DEFLATE offered without copy operations");
    env_close(&e, 0, "store: refused, nothing allocated");
    raw_params(&e, 0, F_MASKS, (sw_u16)(F_MASKS | F_JPEG));
    CHECK(env_start(&e) == SW_E_PARAM, "store: JPEG offered without copy operations");
    env_close(&e, 0, "store: refused, nothing allocated");
    raw_params(&e, 0, F_MASKS, SW_OFFERED_ANY);
    CHECK(env_start(&e) == SW_E_PARAM, "store: offered not checked: a codec may come");
    env_close(&e, 0, "store: refused, nothing allocated");
    /* incomplete sets: refused with or without codecs */
    for (ops = 1; ops < 7; ops++) {
        raw_params(&e, ops, F_MASKS, F_MASKS);
        ok = ok && env_start(&e) == SW_E_PARAM;
        env_close(&e, 0, "store: incomplete set refused, nothing allocated");
        raw_params(&e, ops, (sw_u16)(F_MASKS | F_DEFLATE | F_JPEG), SW_OFFERED_ANY);
        ok = ok && env_start(&e) == SW_E_PARAM;
        env_close(&e, 0, "store: incomplete set refused, nothing allocated");
    }
    CHECK(ok, "store: an incomplete set of copy operations is refused");
    /* the complete set with codecs, and also without (allowed) */
    raw_params(&e, 7, F_MASKS, F_MASKS);
    CHECK(env_start(&e) == SW_OK, "store: copy operations without codecs");
    env_close(&e, 0, "store: copy operations without codecs");
}

/* RAW images are painted from the sink without copy operations: no copy,
   no L, no decode; frees and documents work as with them. */
static void test_raw_only_paint(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2 }, ids2[] = { 2 };
    raw_params(&e, 0, F_MASKS, F_MASKS);
    e.sp.copy.decoding = 0;
    if (env_start(&e) != SW_OK) {
        CHECK(0, "store: RAW-only start");
        return;
    }
    add_img(&e, 1, 7, 3, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 2);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && r.decodes == 0 && r.nrep == 0,
          "store: RAW-only: pixels from the sink");
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && e.s.l1_used == 0 && e.s.lru_head == SW_NIL
          && e.s.stats.misses == 0 && e.s.stats.decodes == 0 && e.fk.attempts == 0,
          "store: RAW-only: no copy, no L, no decode");
    put_free(1);
    put_doc(&e, ids2, 1);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 2) && !img(&e, 1), "store: RAW-only: frees and documents");
    env_close(&e, 0, "store: RAW-only paint");
}

/* Negotiation cannot enable a codec the store has no copy operations for:
   HELLO_ACK enables only what was offered. A non-strict session that still
   receives a compressed image cannot decode it (FAILED, counted). With
   the operations and the codec offered, the negotiated codec decodes. */
static void test_raw_only_negotiation(void)
{
    env e;
    pres r;
    static const sw_u16 codecs[] = { SW_FEAT_IMAGE_DEFLATE, SW_FEAT_IMAGE_JPEG, SW_FEAT_MASKS };
    static const sw_u32 ids[] = { 1, 2 };
    /* strict: a HELLO_ACK enabling a codec not offered is a violation */
    raw_params(&e, 0, F_MASKS, F_MASKS);
    env_start(&e);
    e.allow_fatal = 1;
    put_ack(&e, 3, codecs);
    feed(&e);
    CHECK(e.fatal == 1 && !(e.s.dec.features & (F_DEFLATE | F_JPEG)),
          "store: RAW-only, strict: an unoffered codec stops the session, never enabled");
    env_close(&e, 0, "store: RAW-only negotiation, strict");
    /* non-strict: the codecs stay disabled; a DEFLATE image kept anyway
       fails safely, RAW still draws */
    raw_params(&e, 0, F_MASKS, F_MASKS);
    e.sp.dec.strict = 0;
    env_start(&e);
    put_ack(&e, 3, codecs);
    feed(&e);
    CHECK(!(e.s.dec.features & (F_DEFLATE | F_JPEG))
          && (e.s.dec.features & SW_FEATURE_BIT(SW_FEAT_MASKS)),
          "store: RAW-only, non-strict: only offered features enabled");
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 7, 3, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 2);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 2), "store: RAW-only, non-strict: RAW drawn");
    CHECK(img(&e, 1) && PH(&r, 1, SW_PH_DECODING_FAILED) && img(&e, 1)->status == SW_IS_FAILED
          && e.s.misuse == 1 && reports(&r, SW_ERR_DECODE_FAILED, 1) == 1,
          "store: RAW-only: a compressed image kept by a non-strict session fails safely");
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PH(&r, 1, SW_PH_DECODING_FAILED) && r.nrep == 0 && e.s.misuse == 1,
          "store: RAW-only: FAILED is sticky, reported and counted once");
    CHECK(e.s.l1_used == 0 && e.s.stats.decodes == 0, "store: RAW-only: still no copy");
    env_close(&e, 1, "store: RAW-only negotiation, non-strict");
    /* with the operations and DEFLATE offered: negotiated, and it decodes */
    raw_params(&e, 7, 0, (sw_u16)(F_MASKS | F_DEFLATE));
    env_start(&e);
    put_ack(&e, 1, codecs);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 1);
    feed(&e);
    CHECK((e.s.dec.features & F_DEFLATE) && !(e.s.dec.features & F_JPEG),
          "store: DEFLATE negotiated");
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && r.decodes == 1 && e.s.l1_used == dc(&e, 1),
          "store: the negotiated codec decodes into a copy");
    env_close(&e, 0, "store: codec negotiation");
}

/* ------------------------------------------------------------ pixel formats */

static unsigned long nf_count;            /* SW_P_ACK_FORMAT_NOT_OFFERED seen */
static unsigned long nsf_count;           /* SW_P_IMAGE_NOT_SESSION_FORMAT seen */

static void nf_problem(void *user, const sw_problem *p)
{
    (void)user;
    if (p->code == SW_P_ACK_FORMAT_NOT_OFFERED)
        nf_count++;
    else if (p->code == SW_P_IMAGE_NOT_SESSION_FORMAT)
        nsf_count++;
}

/* A store session offering the formats in fmts (SW_FORMAT_BIT), starting in
   fmt, with JPEG offered and the palette pal of 16 entries (or none). */
static void fmt_params(env *e, sw_u8 fmt, sw_u16 fmts, const sw_u8 *pal)
{
    env_params(e, fmt, 1000000, 0, 0);
    e->sp.dec.features = 0;
    e->sp.dec.offered = (sw_u16)(F_MASKS | F_DEFLATE | F_JPEG);
    e->sp.dec.offered_formats = fmts;
    e->sp.dec.on_problem = nf_problem;
    e->sp.palette = pal ? 16 : 256;
    e->sp.palette_rgb = pal;
    nf_count = nsf_count = 0;
}

/* Number of bytes of the copy of id at or above 16 (outside the palette). */
static sw_u32 over16(env *e, sw_u32 id)
{
    fcopy *c = (fcopy *)copy_of(e, id);
    sw_u32 k, over = 0;
    if (!c)
        return 0xFFFFFFFFUL;
    for (k = 0; k < c->size; k++)
        over += fc_body(c)[k] >= 16;
    return over;
}

/* E7 with negotiation (D-134): the palette is required when PAL8 and JPEG can
   both be negotiated, judged from the offered formats; HELLO_ACK selects a
   format the client offered, or the format is not activated. Every case goes
   through real HELLO_ACK messages. */
static void test_format_negotiation(void)
{
    env e;
    pres r;
    static const sw_u16 jpeg[] = { SW_FEAT_IMAGE_JPEG, SW_FEAT_IMAGE_DEFLATE };
    static const sw_u32 ids[] = { 1, 2 };
    const sw_u16 rgb = SW_FORMAT_BIT(SW_PF_RGB888), pal8 = SW_FORMAT_BIT(SW_PF_PAL8);
    sw_u8 pal[16 * 3];
    unsigned i;
    unsigned long k;
    int st;
    for (i = 0; i < sizeof(pal); i++)
        pal[i] = (sw_u8)(i * 13);

    /* RGB-only JPEG: no palette needed; the ACK selects RGB888, JPEG decodes */
    fmt_params(&e, SW_PF_RGB888, rgb, 0);
    CHECK(env_start(&e) == SW_OK && e.s.palette_rgb == 0,
          "formats: RGB-only JPEG session without a palette");
    put_ack_fmt(&e, SW_PF_RGB888, 2, jpeg);
    add_jpeg(&e, 1, "j420_q75_33x17");
    put_doc(&e, ids, 1);
    feed(&e);
    CHECK((e.s.dec.features & F_JPEG) && e.s.dec.pixel_format == SW_PF_RGB888,
          "formats: RGB888 and JPEG negotiated");
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && r.decodes == 1 && nf_count == 0, "formats: RGB-only JPEG decodes");
    env_close(&e, 0, "formats: RGB-only JPEG");

    /* PAL8 and JPEG offered: the palette is required, and copied */
    fmt_params(&e, SW_PF_PAL8, pal8, 0);
    CHECK(env_start(&e) == SW_E_PARAM, "formats: PAL8 + JPEG offered without a palette");
    env_close(&e, 0, "formats: PAL8 + JPEG without a palette: nothing allocated");
    fmt_params(&e, SW_PF_PAL8, pal8, pal);
    CHECK(env_start(&e) == SW_OK && e.s.palette_rgb && e.s.palette_rgb != pal
          && memcmp(e.s.palette_rgb, pal, sizeof(pal)) == 0,
          "formats: PAL8 + JPEG offered with a palette");
    env_close(&e, 0, "formats: PAL8 + JPEG with a palette");
    /* PAL8 offered besides the pre-ACK format: still required */
    fmt_params(&e, SW_PF_RGB888, (sw_u16)(rgb | pal8), 0);
    CHECK(env_start(&e) == SW_E_PARAM, "formats: PAL8 among several offered needs the palette");
    env_close(&e, 0, "formats: several offered without a palette: nothing allocated");
    /* PAL8 without JPEG: no JPEG to PAL8, no palette needed (D-133 I1 unchanged) */
    fmt_params(&e, SW_PF_PAL8, pal8, 0);
    e.sp.dec.offered = (sw_u16)(F_MASKS | F_DEFLATE);
    CHECK(env_start(&e) == SW_OK, "formats: PAL8 without JPEG needs no palette");
    env_close(&e, 0, "formats: PAL8 without JPEG");
    /* the unchecked default (checker tools): PAL8 is possible, so required */
    fmt_params(&e, SW_PF_RGB888, SW_OFFERED_ANY, 0);
    CHECK(env_start(&e) == SW_E_PARAM, "formats: unchecked offered formats keep the rule");
    env_close(&e, 0, "formats: unchecked without a palette: nothing allocated");

    /* several offered: the ACK selects either; negotiated PAL8 JPEG decodes
       with the session palette */
    fmt_params(&e, SW_PF_RGB888, (sw_u16)(rgb | pal8), pal);
    env_start(&e);
    put_ack_fmt(&e, SW_PF_PAL8, 2, jpeg);
    feed(&e);
    CHECK(e.s.dec.pixel_format == SW_PF_PAL8 && (e.s.dec.features & F_JPEG) && nf_count == 0,
          "formats: PAL8 selected among the offered");
    e.sp.dec.pixel_format = SW_PF_PAL8;    /* the format the test registers in */
    add_jpeg(&e, 1, "j420_q75_33x17");
    add_img(&e, 2, 13, 5, SW_PF_PAL8, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 2);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && over16(&e, 1) == 0 && e.s.misuse == 0,
          "formats: negotiated PAL8 JPEG decodes into the palette");
    env_close(&e, 0, "formats: negotiated PAL8 JPEG");
    fmt_params(&e, SW_PF_PAL8, (sw_u16)(rgb | pal8), pal);
    env_start(&e);
    put_ack_fmt(&e, SW_PF_RGB888, 2, jpeg);
    feed(&e);
    e.sp.dec.pixel_format = SW_PF_RGB888;
    add_jpeg(&e, 1, "j420_q75_33x17");
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(e.s.dec.pixel_format == SW_PF_RGB888 && PIX(&r, 1) && nf_count == 0,
          "formats: RGB888 selected among the offered, JPEG decodes");
    env_close(&e, 0, "formats: RGB888 among several");

    /* an unoffered format, strict: fatal, never activated */
    fmt_params(&e, SW_PF_RGB888, rgb, 0);
    env_start(&e);
    e.allow_fatal = 1;
    put_ack_fmt(&e, SW_PF_PAL8, 2, jpeg);
    feed(&e);
    CHECK(e.fatal == 1 && e.s.fatal.problem == SW_P_ACK_FORMAT_NOT_OFFERED
          && e.s.dec.pixel_format == SW_PF_RGB888 && e.s.palette_rgb == 0,
          "formats: strict: an unoffered format stops the session, not activated");
    env_close(&e, 0, "formats: unoffered, strict");
    /* non-strict: reported, the session keeps its format; an image in the
       unoffered format is a violation, kept as non-strict mode keeps it, and
       fails safely in the store (E6); the session stays consistent */
    fmt_params(&e, SW_PF_RGB888, rgb, 0);
    e.sp.dec.strict = 0;
    env_start(&e);
    put_ack_fmt(&e, SW_PF_PAL8, 2, jpeg);
    feed(&e);
    CHECK(nf_count == 1 && e.s.dec.pixel_format == SW_PF_RGB888
          && (e.s.dec.features & F_JPEG),
          "formats: non-strict: an unoffered format reported and not activated");
    e.sp.dec.pixel_format = SW_PF_PAL8;
    add_jpeg(&e, 1, "j420_q75_33x17");
    e.sp.dec.pixel_format = SW_PF_RGB888;
    add_jpeg(&e, 2, "j420_q75_33x17");
    put_doc(&e, ids, 2);
    feed(&e);
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(nsf_count == 1 && PIX(&r, 2) && e.s.palette_rgb == 0,
          "formats: non-strict: a PAL8 image is not in the session format; RGB888 decodes");
    CHECK(!PIX(&r, 1) && PH(&r, 1, SW_PH_DECODING_FAILED) && img(&e, 1)->status == SW_IS_FAILED
          && e.s.misuse == 1,
          "formats: non-strict: the kept PAL8 image fails safely (E6), never decoded");
    env_close(&e, 1, "formats: unoffered, non-strict");

    /* every allocation of init failing in turn, PAL8 + JPEG with the palette */
    for (k = 1;; k++) {
        fmt_params(&e, SW_PF_RGB888, (sw_u16)(rgb | pal8), pal);
        e.ta.fail_at = k;
        st = env_start(&e);
        if (st == SW_OK) {
            env_close(&e, 0, "formats: init after failures");
            break;
        }
        CHECK(st == SW_E_NOMEM, "formats: init failure is NOMEM");
        env_close(&e, 0, "formats: failed init leaves nothing");
    }
    CHECK(k > 2, "formats: init allocations tried");
}

/* ------------------------------------------------------------ e3 */

/* Frees a RAW image of 1 x rows (RGB888, cost 64 + 4 x rows) through the
   stream: the released-bytes counter grows by exactly that. */
static void release_raw(env *e, sw_u32 id, unsigned rows)
{
    add_img(e, id, 1, rows, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    feed(e);
    put_free(id);
    feed(e);
}

/* Retry rule (IMAGES.md 4.8): released >= dc since the failure, or a new
   END_DOCUMENT; allocations do not count; the counter is wide. */
static void test_retry(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1 };
    int first, wide_start;
    sw_u32 D;
    for (wide_start = 0; wide_start < 2; wide_start++)
        for (first = 1; first <= 2; first++) {
            env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
            env_start(&e);
            add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
            put_doc(&e, ids, 1);
            feed(&e);
            D = dc(&e, 1);                  /* 832 */
            if (wide_start) {               /* the counter crosses 2^32 below */
                e.s.released.lo = 0xFFFFFF00UL;
                e.s.released.hi = 0;
            }
            e.fk.fail_all = 1;
            paint(&e, 0, YSTEP, &r);
            CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == 1,
                  "store: memory failure recorded");
            e.fk.fail_all = 0;
            paint(&e, 0, YSTEP, &r);
            CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && e.s.stats.skipped == 1 && r.nrep == 0
                  && e.fk.attempts == 1, "store: no retry without released bytes");
            /* registrations (allocations) do not count */
            add_img(&e, 2, 1, 1, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
            feed(&e);
            paint(&e, 0, YSTEP, &r);
            CHECK(e.s.stats.skipped == 2, "store: allocations do not count");
            /* first: 64 + 4 x first, then 64 + 696: 828 (one row short) or 832 = dc */
            release_raw(&e, 3, (unsigned)first);
            paint(&e, 0, YSTEP, &r);
            CHECK(e.s.stats.skipped == 3, "store: a small release is not enough");
            release_raw(&e, 4, 174);
            paint(&e, 0, YSTEP, &r);
            if (first == 2) {
                CHECK(64 + 8 + 64 + 696 == D && PIX(&r, 1) && e.s.stats.skipped == 3
                      && !(img(&e, 1)->sflags & SF_MEMFAIL_T),
                      "store: retried once released reaches dc, and decoded");
                CHECK(!wide_start || e.s.released.hi == 1, "store: the counter is wide");
            } else {
                CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && e.s.stats.skipped == 4,
                      "store: released one row short of dc: no retry");
            }
            env_close(&e, 0, "store: retry rule");
        }
    /* a new END_DOCUMENT allows the retry */
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 1);
    feed(&e);
    e.fk.fail_all = 1;
    paint(&e, 0, YSTEP, &r);
    e.fk.fail_all = 0;
    paint(&e, 0, YSTEP, &r);
    CHECK(e.s.stats.skipped == 1, "store: skipped before the document ends");
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && e.s.stats.skipped == 1, "store: retried after END_DOCUMENT");
    env_close(&e, 0, "store: retry after a document");
}

/* Reports: DECODE_FAILED once per image ever; DECODE_NO_MEMORY once per
   image and revision; none with report_nomem 0. */
static void test_reports(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2 };
    int quiet;
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 1, 0);   /* bad Adler */
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(reports(&r, SW_ERR_DECODE_FAILED, 1) == 1, "store: DECODE_FAILED");
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(r.nrep == 0 && r.decodes == 0 && PH(&r, 1, SW_PH_DECODING_FAILED),
          "store: DECODE_FAILED once across documents");
    env_close(&e, 0, "store: DECODE_FAILED once");
    for (quiet = 0; quiet < 2; quiet++) {
        env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
        e.sp.report_nomem = (sw_u8)!quiet;
        env_start(&e);
        add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 1, 0);  /* fails later */
        put_doc(&e, ids, 2);
        feed(&e);
        e.fk.fail_all = 1;
        paint(&e, 0, YSTEP, &r);
        CHECK(reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == (unsigned)!quiet && r.nrep == !quiet,
              "store: DECODE_NO_MEMORY, unless report_nomem is 0");
        /* the retry rule holds again (a release of dc), same revision */
        release_raw(&e, 3, 192);
        paint(&e, 0, YSTEP, &r);
        CHECK(e.fk.attempts == 2 && e.s.stats.memfail == 2 && r.nrep == 0,
              "store: retried and failed again: not reported twice in a revision");
        /* a new revision: reported again; the other image's data failure too */
        put_doc(&e, ids, 2);
        feed(&e);
        e.fk.fail_all = 0;
        e.fk.fail_create = e.fk.attempts + 1;
        paint(&e, 0, 2 * YSTEP, &r);
        CHECK(reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == (unsigned)!quiet
              && reports(&r, SW_ERR_DECODE_FAILED, 2) == 1
              && r.nrep == (unsigned)(1 + !quiet), "store: reported again in a new revision");
        CHECK(r.rep[0].subject == (quiet ? 2UL : 1UL), "store: reports in paint order");
        e.fk.fail_create = 0;
        env_close(&e, 0, "store: DECODE_NO_MEMORY suppression");
    }
}

/* Transitions: refused ids, images across documents, a document in
   progress. */
static void test_transitions(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2 };
    sw_u32 E, D;
    env_params(&e, SW_PF_RGB888, 0, 0, 0);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    E = ec(&e, 1);
    D = dc(&e, 1);
    stream_reset(&e);
    e.sp.image_budget = E + D;
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);   /* refused */
    put_doc(&e, ids, 2);
    feed(&e);
    CHECK(e.overflow == 1 && !img(&e, 2), "store: the second registration is refused");
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PH(&r, 2, SW_PH_CACHE_FULL) && r.nrep == 0,
          "store: a refused id draws Image cache full");
    /* the next document uses the same image: resident, not decoded again */
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && r.decodes == 0 && e.s.stats.hits == 1,
          "store: images persist across documents");
    env_close(&e, 0, "store: transitions");
    /* BEGIN without END: the shown document stays paintable */
    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids, 1);
    feed(&e);
    paint(&e, 0, YSTEP, &r);
    add_img(&e, 3, 1, 1, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    feed(&e);
    CHECK(e.s.in_doc, "store: a document is in progress");
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && r.decodes == 0, "store: shown document painted during a transition");
    env_close(&e, 0, "store: document in progress");
}

/* ------------------------------------------------------------ e4 */

static sw_store_stats agg;     /* the harness totals, reported at the end */

static void agg_add(const sw_store_stats *s)
{
    agg.paints += s->paints;
    agg.hits += s->hits;
    agg.misses += s->misses;
    agg.decodes += s->decodes;
    agg.evictions += s->evictions;
    agg.pressure += s->pressure;
    agg.memfail += s->memfail;
    agg.failed += s->failed;
    agg.skipped += s->skipped;
    if (s->ws_peak > agg.ws_peak)
        agg.ws_peak = s->ws_peak;
}

/* No image with good data is FAILED (a memory failure never makes FAILED). */
static int no_false_failed(env *e)
{
    sw_u32 id;
    for (id = 1; id < MAXID; id++) {
        const sw_image *im = e->img[id].used && !e->img[id].bad ? img(e, id) : 0;
        if (im && im->status == SW_IS_FAILED)
            return 0;
    }
    return 1;
}

/* A scripted session: registrations (DEFLATE, JPEG, RAW, a mask, a bad
   image), documents, paints over views with evictions and pin-blocks, a
   FREE of a shown image, a document in progress. Stops after stop steps
   (-1: all); returns the steps run. */
static int script(env *e, int stop)
{
    pres r;
    static const sw_u32 d1[] = { 1, 2, 3, 4 }, d2[] = { 5, 1, 6, 2 }, d3[] = { 7, 5 };
    int n = 0;
#define STEP() do { if (++n == stop) return n; } while (0)
    if (env_start(e) != SW_OK)
        return n;
    STEP();
    add_img(e, 1, 32, 32, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_jpeg(e, 2, "j420_q75_33x17");
    add_img(e, 3, 8, 8, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    add_img(e, 4, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 1, 0);
    put_doc(e, d1, 4);
    feed(e);
    STEP();
    paint(e, 0, 4 * YSTEP, &r);
    STEP();
    paint(e, YSTEP, 3 * YSTEP, &r);
    STEP();
    add_img(e, 5, 32, 32, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(e, 6, 32, 16, SW_PF_MASK1, SW_CODEC_DEFLATE, 0, 0);
    put_doc(e, d2, 4);
    feed(e);
    STEP();
    paint(e, 0, 4 * YSTEP, &r);
    STEP();
    paint(e, 0, YSTEP, &r);
    STEP();
    put_free(1);
    feed(e);
    STEP();
    paint(e, 0, 4 * YSTEP, &r);
    STEP();
    add_img(e, 7, 8, 8, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    feed(e);
    STEP();
    paint(e, 0, 4 * YSTEP, &r);
    STEP();
    put_doc(e, d3, 2);
    feed(e);
    STEP();
    paint(e, 0, 2 * YSTEP, &r);
    STEP();
#undef STEP
    return n;
}

static void script_params(env *e)
{
    env_params(e, SW_PF_RGB888, 14000, 0, 0);
}

/* Release at every point, and failure at every allocation. */
static void test_script(void)
{
    env e;
    int steps, k;
    unsigned long fail_at, runs = 0;
    script_params(&e);
    steps = script(&e, -1);
    CHECK(steps == 13 && e.s.stats.evictions > 0 && e.s.stats.failed == 1
          && e.s.stats.pressure + e.s.stats.memfail > 0,
          "store: the script evicts, blocks and fails as designed");
    agg_add(&e.s.stats);
    env_close(&e, 0, "store: script");
    for (k = 1; k < steps; k++) {
        script_params(&e);
        script(&e, k);
        env_close(&e, 0, "store: release at every step of the script");
    }
    for (fail_at = 1;; fail_at++) {
        script_params(&e);
        e.ta.fail_at = fail_at;
        e.allow_fatal = 1;             /* a decoder allocation failure stops the session */
        script(&e, -1);
        CHECK(no_false_failed(&e), "store: no FAILED from a memory failure");
        runs++;
        if (e.ta.attempts < fail_at) {
            env_close(&e, 0, "store: script without an injected failure");
            break;
        }
        env_close(&e, 0, "store: failure injected at one allocation");
    }
    printf("image store: script of %d steps, released at each; %lu injected failures\n",
           steps, runs - 1);
}

/* A small seeded generator (the test needs no library random). */
static sw_u32 rnd_state;

static sw_u32 rnd(sw_u32 n)
{
    rnd_state = (rnd_state * 1103515245UL + 12345UL) & 0xFFFFFFFFUL;
    return (sw_u32)((rnd_state >> 8) % n);
}

/* The reference model: what each id is, and U. */
#define M_NONE    0
#define M_LIVE    1
#define M_REFUSED 2
#define M_FREED   3

static void test_random(void)
{
    static const char *jpegs[] = { "j420_q75_33x17", "j420_8x8", "j444_q75_33x17" };
    env e;
    pres r;
    sw_u8 mstate[MAXID];
    sw_u32 mU, next, ids[8];
    sw_u16 mlive;
    unsigned seed, op, k, nops = 0, mism = 0, nref = 0;
    for (seed = 1; seed <= 8; seed++) {
        rnd_state = seed * 2654435761UL;
        env_params(&e, SW_PF_RGB888, seed & 1 ? 20000 : 60000, seed & 2 ? 2000 : 0, 0);
        e.sp.max_images = (sw_u16)(seed & 4 ? 6 : 32);
        if (env_start(&e) != SW_OK) {
            CHECK(0, "store: random start");
            continue;
        }
        memset(mstate, 0, sizeof(mstate));
        mU = 0;
        mlive = 0;
        next = 1;
        for (op = 0; op < 300; op++, nops++) {
            sw_u32 c = rnd(10);
            if (c < 3 && next < MAXID) {               /* register */
                /* one rnd() per statement: argument order is unspecified, and the
                   sequence must be the same on every platform */
                sw_u32 id = next++, ecost, kind = rnd(10), w, h;
                unsigned long ov0 = e.overflow;
                if (kind < 2)
                    add_jpeg(&e, id, jpegs[rnd(3)]);
                else if (kind < 4) {
                    w = 1 + rnd(24);
                    h = 1 + rnd(24);
                    add_img(&e, id, w, h, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
                } else if (kind < 5) {
                    w = 1 + rnd(40);
                    h = 1 + rnd(16);
                    add_img(&e, id, w, h, SW_PF_MASK1, SW_CODEC_DEFLATE, 0, 0);
                } else {
                    w = 1 + rnd(40);
                    h = 1 + rnd(40);
                    add_img(&e, id, w, h, SW_PF_RGB888, SW_CODEC_DEFLATE, kind == 9, 0);
                }
                ecost = ec(&e, id);
                feed(&e);
                if (mU + ecost > e.sp.image_budget - e.sp.decode_reserve
                    || mlive >= e.sp.max_images) {
                    mstate[id] = M_REFUSED;
                    nref++;
                    CHECK(e.overflow == ov0 + 1, "store: model: refusal answered");
                } else {
                    mstate[id] = M_LIVE;
                    mU += ecost;
                    mlive++;
                }
            } else if (c < 4 && mlive) {               /* free a live image */
                sw_u32 id;
                do
                    id = 1 + rnd(next - 1);
                while (mstate[id] != M_LIVE);
                put_free(id);
                feed(&e);
                mstate[id] = M_FREED;
                mU -= ec(&e, id);
                mlive--;
            } else if (c < 6 && next > 1) {            /* a document */
                unsigned n = 1 + rnd(8);
                for (k = 0; k < n; k++)
                    ids[k] = 1 + rnd(next - 1);
                put_doc(&e, ids, n);
                feed(&e);
            } else {                                   /* a paint */
                long y0 = (long)rnd(800);
                long y1 = y0 + 100 + (long)rnd(300);
                paint(&e, y0, y1, &r);
                for (k = 0; k < r.n; k++) {
                    sw_u32 id = r.id[k];
                    int ok;
                    switch (mstate[id]) {
                    case M_LIVE:
                        ok = r.kind[k] == SW_DRAW_PIXELS
                             || r.ph[k] == SW_PH_CACHE_FULL
                             || (r.ph[k] == SW_PH_DECODING_FAILED && e.img[id].bad);
                        break;
                    case M_REFUSED:
                        ok = r.kind[k] == SW_DRAW_PLACEHOLDER
                             && (r.ph[k] == SW_PH_CACHE_FULL || r.ph[k] == SW_PH_UNAVAILABLE);
                        break;
                    default:
                        ok = r.kind[k] == SW_DRAW_PLACEHOLDER && r.ph[k] == SW_PH_UNAVAILABLE;
                        break;
                    }
                    if (!ok)
                        mism++;
                }
            }
            /* the model and the session agree on U and on what is live */
            if (sw_wide_cmp(e.s.image_used, sw_wide_from(mU)) != 0 || e.s.live != mlive)
                mism++;
            for (k = 1; k < next; k++)
                if ((img(&e, k) != 0) != (mstate[k] == M_LIVE))
                    mism++;
        }
        CHECK(no_false_failed(&e), "store: model: no FAILED from memory");
        agg_add(&e.s.stats);
        env_close(&e, 0, "store: randomized model");
    }
    CHECK(mism == 0, "store: model agrees with the session");
    printf("image store: randomized model: 8 seeds, %u operations, %u refusals, %u mismatches\n",
           nops, nref, mism);
}

/* 1 000 paints over alternating views: no drift; with room for all, no
   repeated decoding. */
static void test_repetition(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 2, 3, 4, 5, 6 };
    unsigned long live[2] = { 0, 0 }, peak = 0, drift = 0;
    sw_u32 E, D;
    int roomy, i;
    for (roomy = 0; roomy < 2; roomy++) {
        env_params(&e, SW_PF_RGB888, 0, 0, 0);
        add_img(&e, 1, 24, 24, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        E = ec(&e, 1);
        D = dc(&e, 1);
        stream_reset(&e);
        e.sp.image_budget = 6 * E + (roomy ? 6 : 3) * D;
        env_start(&e);
        for (i = 0; i < 6; i++)
            add_img(&e, ids[i], 24, 24, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
        put_doc(&e, ids, 6);
        feed(&e);
        for (i = 0; i < 1000; i++) {
            long y0 = (i & 1) ? 3 * YSTEP : 0;
            paint(&e, y0, y0 + 3 * YSTEP, &r);
            if (r.n != 3 || r.nrep)
                drift++;
            /* both views have been painted twice by i = 3: from there on the
               allocator's live bytes repeat with the view and its peak holds */
            if (i == 3)
                peak = e.ta.peak;
            if (i < 4)
                live[i & 1] = e.ta.live;
            else if (e.ta.live != live[i & 1])
                drift++;
        }
        CHECK(drift == 0 && e.ta.peak == peak, "store: 1000 paints: constant memory");
        if (roomy)
            CHECK(e.s.stats.decodes == 6 && e.s.stats.evictions == 0,
                  "store: 1000 paints with room: decoded once each");
        else
            CHECK(e.s.stats.decodes == 1000 * 3 && e.s.stats.evictions == 999 * 3
                  && e.s.stats.pressure == 0,
                  "store: 1000 paints without room: LRU replaces the other view");
        agg_add(&e.s.stats);
        env_close(&e, 0, "store: repetition");
    }
    printf("image store: 1000 paints x 2 budgets, constant allocator peak\n");
}

/* ------------------------------------------------------------ e5 */

/* Measurements (not checks): the table entry, the table at max_images
   1024, and the host cost of the paint API when every image is resident
   (the bookkeeping per paint, without decoding or drawing). */
void store_measure(void)
{
    env e;
    pres r;
    sw_u32 ids[32];
    sw_draw dr;
    sw_response rp;
    clock_t t0;
    unsigned long ticks, us, reps = 20000, k;
    unsigned i;
    printf("image store:\n  sizeof(sw_image) = %lu bytes; table at max_images 1024: %lu bytes;"
           " sizeof(sw_session) = %lu bytes\n", (unsigned long)sizeof(sw_image),
           (unsigned long)((1024UL + SW_REFUSED_SLOTS) * sizeof(sw_image)),
           (unsigned long)sizeof(sw_session));
    env_params(&e, SW_PF_RGB888, 4000000UL, 0, 0);
    if (env_start(&e) != SW_OK)
        return;
    for (i = 0; i < 32; i++) {
        ids[i] = i + 1;
        add_img(&e, ids[i], 8, 8, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    }
    put_doc(&e, ids, 32);
    feed(&e);
    paint(&e, 0, 32 * YSTEP, &r);
    t0 = clock();
    for (k = 0; k < reps; k++) {
        sw_paint_begin(&e.s);
        for (i = 0; i < 32; i++)
            sw_paint_want(&e.s, ids[i]);
        sw_paint_prepare(&e.s);
        for (i = 0; i < 32; i++)
            sw_paint_get(&e.s, ids[i], &dr);
        sw_paint_end(&e.s);
        while (sw_paint_report(&e.s, &rp))
            ;
    }
    ticks = (unsigned long)(clock() - t0);
    env_close(&e, 0, "store: measurement");
    if (t0 == (clock_t)-1)
        return;
    /* integer only; CLOCKS_PER_SEC is 1000 or more where this runs */
    us = ticks * 1000UL / ((unsigned long)CLOCKS_PER_SEC / 1000UL);
    printf("  paint API, 32 resident images, %lu paints: %lu us (%lu ns per paint)\n", reps, us,
           us / (reps / 1000UL));
}

/* D5.1: session jpeg_opts propagation (s0..s3), exact scalar/MMX equivalence
   through the image store, workspace bounds and malformed-input handling. */
static void test_jpeg_opts_store(void)
{
    static const sw_u32 ids[] = { 1 };
    sw_u8 *ref[4];
    sw_u32 ref_sz[4];
    unsigned opts, simd_i;
    unsigned has_mmx = (sw_simd_caps() & (SW_SIMD_CAP_BUILD | SW_SIMD_CAP_MMX))
                       == (SW_SIMD_CAP_BUILD | SW_SIMD_CAP_MMX);
    const jpeg_case *bad = jcase("huffman_all_ones");
    memset(ref, 0, sizeof(ref));
    memset(ref_sz, 0, sizeof(ref_sz));
    for (opts = 0; opts <= SW_JPEG_OPTS_ALL; opts++) {
        for (simd_i = 0; simd_i < 2; simd_i++) {
            env e;
            sw_draw dr;
            fcopy *fc;
            env_params(&e, SW_PF_RGB555, 1000000, 0, 0);
            e.sp.jpeg_opts = (sw_u8)opts;
            e.sp.simd = (sw_u8)(simd_i ? SW_SIMD_AUTO : SW_SIMD_OFF);
            CHECK(env_start(&e) == SW_OK, "store jpeg_opts: start");
            add_jpeg(&e, 1, "j420_q50_64x48");
            put_doc(&e, ids, 1);
            feed(&e);
            CHECK(sw_paint_begin(&e.s) == SW_OK, "store jpeg_opts: paint begin");
            sw_paint_want(&e.s, 1);
            sw_paint_prepare(&e.s);
            sw_paint_get(&e.s, 1, &dr);
            CHECK(dr.kind == SW_DRAW_PIXELS && dr.pixels != 0, "store jpeg_opts: decoded");
            fc = (fcopy *)dr.pixels;
            if (dr.kind == SW_DRAW_PIXELS && fc) {
                CHECK(fc_guards(fc), "store jpeg_opts: copy guards intact");
                if (simd_i == 0) {
                    ref_sz[opts] = fc->size;
                    ref[opts] = (sw_u8 *)malloc((size_t)fc->size);
                    if (ref[opts])
                        memcpy(ref[opts], fc_body(fc), (size_t)fc->size);
                } else {
                    CHECK(ref[opts] && fc->size == ref_sz[opts]
                          && memcmp(ref[opts], fc_body(fc), (size_t)fc->size) == 0,
                          "store jpeg_opts: scalar/MMX exact equivalence");
                }
            }
            CHECK(e.s.stats.ws_peak > 0 && e.s.stats.ws_peak <= e.sp.ws_max,
                  "store jpeg_opts: workspace bounded");
            if (simd_i == 0) {
                CHECK(e.s.stats.simd_decodes == 0 && e.s.stats.simd_calls == 0,
                      "store jpeg_opts: SW_SIMD_OFF runs scalar");
            } else if (has_mmx) {
                CHECK(e.s.stats.simd_decodes == 1 && e.s.stats.simd_calls > 0,
                      "store jpeg_opts: SW_SIMD_AUTO executes MMX");
            }
            sw_paint_end(&e.s);
            inv(&e, "jpeg_opts");
            env_close(&e, 0, "store jpeg_opts: clean release");
        }
        /* Malformed JPEG input fails safely under every setting */
        if (bad) {
            env e;
            pres r;
            env_params(&e, SW_PF_RGB555, 1000000, 0, 0);
            e.sp.jpeg_opts = (sw_u8)opts;
            e.sp.simd = SW_SIMD_AUTO;
            CHECK(env_start(&e) == SW_OK, "store jpeg_opts bad: start");
            add_bytes(&e, 1, bad->width, bad->height, SW_PF_RGB555, SW_CODEC_JPEG,
                      bad->data, (sw_u32)bad->size);
            put_doc(&e, ids, 1);
            feed(&e);
            paint(&e, 0, YSTEP, &r);
            CHECK(PH(&r, 1, SW_PH_DECODING_FAILED) && img(&e, 1)->status == SW_IS_FAILED
                  && reports(&r, SW_ERR_DECODE_FAILED, 1) == 1 && e.s.l1_used == 0
                  && e.fk.live == 0, "store jpeg_opts: malformed JPEG fails safely");
            env_close(&e, 0, "store jpeg_opts bad: clean release");
        }
    }
    /* s2 (SW_JPEG_NO_FANCY) must actually change decoded pixels vs s0 on 4:2:0 */
    CHECK(ref[0] && ref[SW_JPEG_NO_FANCY] && ref_sz[0] == ref_sz[SW_JPEG_NO_FANCY]
          && memcmp(ref[0], ref[SW_JPEG_NO_FANCY], (size_t)ref_sz[0]) != 0,
          "store jpeg_opts: s2 differs from s0 on 4:2:0");
    /* s1 (SW_JPEG_FAST_IDCT) must also differ from s0 */
    CHECK(ref[0] && ref[SW_JPEG_FAST_IDCT] && ref_sz[0] == ref_sz[SW_JPEG_FAST_IDCT]
          && memcmp(ref[0], ref[SW_JPEG_FAST_IDCT], (size_t)ref_sz[0]) != 0,
          "store jpeg_opts: s1 differs from s0 on 4:2:0");
    for (opts = 0; opts <= SW_JPEG_OPTS_ALL; opts++)
        free(ref[opts]);
}

/* D5.2: adaptive local L1 soft ceiling, deferred trimming at paint boundaries,
   retry eligibility on soft-budget recovery without fabricating s->released,
   L2 independence and RAW-only behaviour. */
static void test_l1_soft_cap(void)
{
    env e;
    pres r;
    static const sw_u32 ids3[] = { 1, 2, 3 };
    static const sw_u32 ids4[] = { 1, 2, 3, 4 };
    sw_u32 dc1, ev0;
    sw_wide rel0;
    sw_draw dr;
    sw_response rp;

    /* 1. Immediate trim outside paint, deferred trim during paint (never evicts pins),
          soft refusal + retry on soft-cap recovery without fabricating s->released. */
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 3, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids3, 3);
    feed(&e);
    dc1 = dc(&e, 1);
    paint(&e, 0, 3 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && PIX(&r, 3) && e.s.l1_used == 3 * dc1,
          "soft cap: all 3 copies resident initially");

    /* Trim outside paint down to 1 copy */
    sw_store_set_l1_cap(&e.s, dc1);
    CHECK(e.s.l1_used == dc1 && e.s.stats.soft_evictions == 2,
          "soft cap: immediate LRU trim outside paint leaves 1 copy");
    inv(&e, "soft_trim_outside");

    /* Deferred trim during active paint: pinned image must NOT be evicted until sw_paint_end */
    CHECK(sw_paint_begin(&e.s) == SW_OK, "soft cap: begin paint for deferred trim");
    sw_paint_want(&e.s, 3);
    sw_paint_prepare(&e.s);
    sw_paint_get(&e.s, 3, &dr);
    CHECK(dr.kind == SW_DRAW_PIXELS && e.s.l1_used == dc1, "soft cap: image 3 pinned");
    sw_store_set_l1_cap(&e.s, 0);
    CHECK(e.s.l1_used == dc1 && e.s.l1_trim_pending == 1,
          "soft cap: trim deferred while image 3 is pinned");
    sw_paint_end(&e.s);
    while (sw_paint_report(&e.s, &rp))
        ;
    CHECK(e.s.l1_used == 0 && e.s.l1_trim_pending == 0 && e.s.stats.soft_evictions == 3,
          "soft cap: deferred trim completes at sw_paint_end");
    inv(&e, "soft_trim_deferred");

    /* Temporary soft-limit refusal at L_soft = 0: DECODE_NO_MEMORY once, no continuous retry */
    rel0 = e.s.released;
    paint(&e, 0, YSTEP, &r);
    CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && e.s.stats.soft_refusals == 1
          && reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == 1 && r.decodes == 0,
          "soft cap: L_soft=0 produces soft refusal and DECODE_NO_MEMORY once");
    paint(&e, 0, YSTEP, &r);
    CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && r.decodes == 0 && r.nrep == 0
          && e.s.stats.skipped == 1,
          "soft cap: no continuous retry and no duplicate report while L_soft unchanged");

    /* Raising L_soft below dc1 does not trigger futile decode */
    sw_store_set_l1_cap(&e.s, dc1 - 1);
    paint(&e, 0, YSTEP, &r);
    CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && r.decodes == 0 && e.s.stats.skipped == 2,
          "soft cap: partial recovery below dc does not retry");

    CHECK(sw_store_soft_retry_due(&e.s) == 0, "soft cap: nothing due while the cap is below dc");

    /* Raising L_soft >= dc1 makes soft-refused image eligible EVEN WITH ZERO released growth */
    CHECK(sw_wide_cmp(e.s.released, rel0) == 0, "soft cap: s->released was not fabricated");
    sw_store_set_l1_cap(&e.s, dc1);
    CHECK(sw_store_soft_retry_due(&e.s) == 1, "soft cap: raised cap makes the refused image due (D7.1)");
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && r.decodes == 1 && e.s.l1_used == dc1,
          "soft cap: retry succeeds on soft-budget recovery without released bytes");
    CHECK(sw_store_soft_retry_due(&e.s) == 0, "soft cap: nothing due after the retry");

    /* Pinning constraint under L_soft = dc1: image 1 pinned, image 2 pin-blocked (not memfail) */
    ev0 = e.s.stats.memfail;
    paint(&e, 0, 2 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PH(&r, 2, SW_PH_CACHE_FULL) && e.s.stats.pressure == 1
          && e.s.stats.memfail == ev0 && r.nrep == 0,
          "soft cap: pinned image 1 blocks image 2 without DECODE_NO_MEMORY");

    /* One-shot trim (D7.1): during a paint the lowest requested target is kept
       and honoured at sw_paint_end; the cap is a limit and does not change */
    sw_store_set_l1_cap(&e.s, 3 * dc1);
    paint(&e, 0, 3 * YSTEP, &r);
    CHECK(e.s.l1_used == 3 * dc1, "trim: 3 copies resident under cap 3 dc");
    CHECK(sw_paint_begin(&e.s) == SW_OK, "trim: begin paint");
    sw_paint_want(&e.s, 3);
    sw_paint_prepare(&e.s);
    CHECK(sw_store_trim_l1(&e.s, dc1) == 0 && sw_store_trim_l1(&e.s, 2 * dc1) == 0
          && e.s.l1_trim_pending == 1 && e.s.l1_trim_target == dc1 && e.s.l1_used == 3 * dc1,
          "trim: deferred during a paint, lowest target kept, pinned copy intact");
    sw_paint_end(&e.s);
    while (sw_paint_report(&e.s, &rp))
        ;
    CHECK(e.s.l1_used == dc1 && e.s.l1_soft_cap == 3 * dc1 && e.s.l1_trim_target == 0xFFFFFFFFUL,
          "trim: one-shot target reached at sw_paint_end; cap unchanged");
    CHECK(sw_store_trim_l1(&e.s, 0) == 1 && e.s.l1_used == 0, "trim: outside a paint, immediate");
    inv(&e, "trim_one_shot");

    /* Changes in U (new L2 registration) must NOT reset L_soft and must succeed within A */
    sw_store_set_l1_cap(&e.s, 0);
    CHECK(e.s.l1_used == 0 && e.s.l1_soft_cap == 0, "soft cap: trimmed to 0");
    add_img(&e, 4, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    put_doc(&e, ids4, 4);
    feed(&e);
    CHECK(img(&e, 4) != 0 && img(&e, 4)->state == SW_IMG_LIVE && e.s.l1_soft_cap == 0,
          "soft cap: L2 registration succeeds at L_soft=0 and does not reset L_soft");
    env_close(&e, 0, "soft cap: clean release");

    /* 2. RAW-only workload: L_soft = 0 leaves RAW drawing intact (L = 0) */
    env_params(&e, SW_PF_RGB888, 100000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids3, 1);
    feed(&e);
    sw_store_set_l1_cap(&e.s, 0);
    paint(&e, 0, YSTEP, &r);
    CHECK(PIX(&r, 1) && e.s.l1_used == 0, "soft cap: RAW draws directly even with L_soft=0");
    env_close(&e, 0, "soft cap: RAW clean release");

    /* 3. Workspace SW_DEC_NOMEM (D5-WIN9X-MEMORY 13.4 case 3): under an active
          soft cap (L_soft < A) it is a soft failure, retried once the cap is
          raised again; without a soft cap it stays a hard failure. */
    {
        int pressured;
        for (pressured = 0; pressured < 2; pressured++) {
            sw_u32 d1;
            env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
            env_start(&e);
            add_jpeg(&e, 1, "j420_q75_33x17");
            put_doc(&e, ids3, 1);
            feed(&e);
            d1 = dc(&e, 1);
            if (pressured)
                sw_store_set_l1_cap(&e.s, d1);         /* L_soft < A, still >= dc */
            e.s.mem.limit = e.s.mem.live + d1 + 4096;   /* the copy fits, W does not */
            rel0 = e.s.released;
            paint(&e, 0, YSTEP, &r);
            CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && (img(&e, 1)->sflags & SF_MEMFAIL_T)
                  && reports(&r, SW_ERR_DECODE_NO_MEMORY, 1) == 1,
                  "soft cap: workspace NOMEM is a memory failure");
            CHECK(!(img(&e, 1)->sflags & SF_SOFTFAIL_T) == !pressured,
                  pressured ? "soft cap: workspace NOMEM under L_soft < A is soft"
                            : "soft cap: workspace NOMEM without soft cap is hard");
            e.s.mem.limit = 0;
            sw_store_set_l1_cap(&e.s, 1000000);         /* recovery to A */
            paint(&e, 0, YSTEP, &r);
            CHECK(sw_wide_cmp(e.s.released, rel0) == 0, "soft cap: NOMEM: released not fabricated");
            if (pressured)
                CHECK(PIX(&r, 1) && r.decodes == 1 && !(img(&e, 1)->sflags & SF_SOFTFAIL_T),
                      "soft cap: soft workspace NOMEM retried after recovery");
            else
                CHECK(PH(&r, 1, SW_PH_CACHE_FULL) && r.decodes == 0,
                      "soft cap: hard workspace NOMEM not retried by a cap change");
            env_close(&e, 0, "soft cap: NOMEM clean release");
        }
    }
}

/* E6: RAW images stay resident and drawable while L1 copies of DEFLATE images come
   and go under the soft cap; client decoded-cache eviction never touches L2 or RAW. */
static void test_raw_mixed_pressure(void)
{
    env e;
    pres r;
    static const sw_u32 ids[] = { 1, 10, 2, 11, 3, 12 };
    sw_u32 dc1;
    sw_wide u0;

    env_params(&e, SW_PF_RGB888, 1000000, 0, 0);
    env_start(&e);
    add_img(&e, 1, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 2, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 3, 16, 16, SW_PF_RGB888, SW_CODEC_DEFLATE, 0, 0);
    add_img(&e, 10, 16, 16, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    add_img(&e, 11, 16, 16, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    add_img(&e, 12, 16, 16, SW_PF_RGB888, SW_CODEC_RAW, 0, 0);
    put_doc(&e, ids, 6);
    feed(&e);
    dc1 = dc(&e, 1);
    u0 = e.s.image_used;
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && PIX(&r, 3) && PIX(&r, 10) && PIX(&r, 11) && PIX(&r, 12)
          && e.s.l1_used == 3 * dc1 && r.decodes == 3,
          "RAW mix: 3 copies, RAW drawn from L2 (no decoded copy)");
    inv(&e, "raw_mix_all");

    sw_store_set_l1_cap(&e.s, dc1);
    CHECK(e.s.l1_used == dc1 && sw_wide_cmp(e.s.image_used, u0) == 0,
          "RAW mix: soft trim drops copies only; L2 (U) is unchanged");
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(PIX(&r, 10) && PIX(&r, 11) && PIX(&r, 12) && e.s.l1_used <= dc1
          && sw_wide_cmp(e.s.image_used, u0) == 0, "RAW mix: RAW drawn while copies compete for one slot");
    inv(&e, "raw_mix_one_slot");

    sw_store_set_l1_cap(&e.s, 0);
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(PIX(&r, 10) && PIX(&r, 11) && PIX(&r, 12) && PH(&r, 1, SW_PH_CACHE_FULL)
          && e.s.l1_used == 0 && sw_wide_cmp(e.s.image_used, u0) == 0,
          "RAW mix: L_soft=0 leaves every RAW image drawn, copies refused");
    inv(&e, "raw_mix_zero");

    sw_store_set_l1_cap(&e.s, 1000000);
    paint(&e, 0, 6 * YSTEP, &r);
    CHECK(PIX(&r, 1) && PIX(&r, 2) && PIX(&r, 3) && PIX(&r, 10) && e.s.l1_used == 3 * dc1
          && sw_wide_cmp(e.s.image_used, u0) == 0, "RAW mix: recovery redecodes the copies, RAW untouched");
    inv(&e, "raw_mix_recovered");
    env_close(&e, 0, "RAW mix: clean release");
}

void test_store(codec_check_fn check)
{
    chk = check;
    test_params();
    test_jpeg_opts_store();
    test_l1_soft_cap();
    test_raw_mixed_pressure();
    test_register_evict();
    test_release_points();
    test_collect();
    test_raw();
    test_evict_pin();
    test_fit();
    test_data_failures();
    test_mem_failures();
    test_pal8();
    test_misuse();
    test_feed_busy();
    test_raw_only_config();
    test_raw_only_paint();
    test_raw_only_negotiation();
    test_format_negotiation();
    test_retry();
    test_reports();
    test_transitions();
    test_script();
    test_random();
    test_repetition();
    printf("image store harness: %lu paints, %lu hits, %lu misses, %lu decodes, %lu evictions,"
           " %lu cache-pressure placeholders, %lu memory failures, %lu FAILED, %lu skipped,"
           " workspace peak %lu\n", (unsigned long)agg.paints, (unsigned long)agg.hits,
           (unsigned long)agg.misses, (unsigned long)agg.decodes, (unsigned long)agg.evictions,
           (unsigned long)agg.pressure, (unsigned long)agg.memfail, (unsigned long)agg.failed,
           (unsigned long)agg.skipped, (unsigned long)agg.ws_peak);
    printf("image store: registration, eviction, pins, fit, outcomes, I1, misuse, retry,"
           " reports, transitions\n");
}
