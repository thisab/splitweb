/* Splitweb Win32 client: memory profiles and the image budget (C2f). */
#include "caps.h"

/* Profiles 2, 4 and 8 of 2.5b (IMAGES.md 4.5). lib_kib = the former library
 * allotment minus the former image cache: 1048 - 640, 1882 - 896, 5210 - 3072. */
static const caps_profile profiles[3] = {
    { 2, 16384UL, 384, 408, 256, 0, 64UL * 1024 },
    { 4, 65536UL, 448, 986, 1024, 1, 256UL * 1024 },
    { 8, 65536UL, 1024, 2138, 1024, 1, 1024UL * 1024 },
};

const caps_profile *caps_profile_for(unsigned mib, sw_u32 phys)
{
    int i;
    if (!mib)
        mib = phys < 12UL * CAPS_MIB ? 2 : phys < 24UL * CAPS_MIB ? 4 : 8;
    for (i = 0; i < 3; i++)
        if (profiles[i].mib == mib)
            return &profiles[i];
    return 0;
}

void caps_over_none(caps_over *o)
{
    o->budget_kib = o->reserve_kib = o->max_enc_kib = o->max_dec_kib = CAPS_UNSET;
    o->codecs = -1;
}

static sw_u32 add_sat(sw_u32 a, sw_u32 b)
{
    return a > 0xFFFFFFFFUL - b ? 0xFFFFFFFFUL : a + b;
}

static sw_u32 sub_sat(sw_u32 a, sw_u32 b)
{
    return a > b ? a - b : 0;
}

/* KiB setting in bytes, saturating */
static sw_u32 kib(sw_u32 k)
{
    return k > 0xFFFFFFFFUL / CAPS_KIB ? 0xFFFFFFFFUL : k * CAPS_KIB;
}

sw_u32 caps_other(const caps_profile *pf, sw_u32 draw_cap)
{
    sw_u32 o = kib(pf->lib_kib);
    o = add_sat(o, draw_cap);
    o = add_sat(o, 2UL * pf->max_message);
    return add_sat(o, 256UL * CAPS_KIB);
}

/* floor(v * num / den) without overflow, for num < den <= 16 */
static sw_u32 frac(sw_u32 v, sw_u32 num, sw_u32 den)
{
    return v / den * num + v % den * num / den;
}

/* min(0.30 P, V - O - W - H, manual) */
static sw_u32 safe_for(const caps_budget *b, sw_u32 ws, sw_u32 manual)
{
    sw_u32 a = sub_sat(sub_sat(sub_sat(b->avail, b->other), ws), b->headroom);
    if (a > b->cap30)
        a = b->cap30;
    if (a > manual)
        a = manual;
    return a;
}

void caps_budget_compute(caps_budget *b, sw_u32 phys, sw_u32 avail, sw_u32 other, const caps_over *o)
{
    sw_u32 manual = 0xFFFFFFFFUL, a, ws = 0;
    int allowed = o->codecs < 0 ? (CAPS_DEFLATE | CAPS_JPEG) : o->codecs;
    b->phys = phys;
    b->avail = avail;
    b->other = other;
    b->headroom = phys / 16 > 2UL * CAPS_MIB ? phys / 16 : 2UL * CAPS_MIB;
    b->cap30 = frac(phys, 3, 10);
    b->lowered = b->ignored = 0;
    if (o->budget_kib != CAPS_UNSET)
        manual = kib(o->budget_kib);
    /* 4.2: both codecs, else DEFLATE only, else none; a setting that lists no
       codec at all asks for RAW only, whose W is 0 */
    b->tier = 0;
    b->codecs = 0;
    b->safe = 0;
    if (allowed & CAPS_JPEG) {
        b->safe = safe_for(b, CAPS_WS_JPEG, manual);
        ws = CAPS_WS_JPEG;
        if (b->safe >= CAPS_A_MIN) {
            b->tier = 1;
            b->codecs = allowed & (CAPS_DEFLATE | CAPS_JPEG);
        }
    }
    if (!b->tier && (allowed & CAPS_DEFLATE)) {
        b->safe = safe_for(b, CAPS_WS_DEFLATE, manual);
        ws = CAPS_WS_DEFLATE;
        if (b->safe >= CAPS_A_MIN) {
            b->tier = 2;
            b->codecs = CAPS_DEFLATE;
        }
    }
    if (!b->tier && !allowed) {
        b->safe = safe_for(b, 0, manual);
        ws = 0;
        if (b->safe >= CAPS_A_MIN)
            b->tier = 3;
    }
    if (o->budget_kib != CAPS_UNSET) {
        if (manual < safe_for(b, ws, 0xFFFFFFFFUL))
            b->lowered = 1;
        else
            b->ignored = 1;     /* not below the computed value: no effect */
    }
    b->ws_max = (b->codecs & CAPS_JPEG) ? CAPS_WS_JPEG : CAPS_WS_DEFLATE;
    if (!b->tier) {
        b->budget = b->reserve = b->max_encoded = b->max_decoded = 0;
        b->codecs = 0;
        return;
    }
    a = b->safe;
    b->budget = a;
    b->reserve = a / 6;
    b->max_encoded = a - b->reserve;
    b->max_decoded = frac(a, 15, 16);
    if (b->max_decoded > CAPS_MAX_DEC)
        b->max_decoded = CAPS_MAX_DEC;
    /* 4.6: the other settings only lower */
    if (o->reserve_kib != CAPS_UNSET) {
        if (kib(o->reserve_kib) < b->reserve) {
            b->reserve = kib(o->reserve_kib);
            b->lowered = 1;
        } else {
            b->ignored = 1;
        }
    }
    if (b->max_encoded > a - b->reserve)
        b->max_encoded = a - b->reserve;
    if (o->max_enc_kib != CAPS_UNSET) {
        if (kib(o->max_enc_kib) < b->max_encoded) {
            b->max_encoded = kib(o->max_enc_kib);
            b->lowered = 1;
        } else {
            b->ignored = 1;
        }
    }
    if (o->max_dec_kib != CAPS_UNSET) {
        if (kib(o->max_dec_kib) < b->max_decoded) {
            b->max_decoded = kib(o->max_dec_kib);
            b->lowered = 1;
        } else {
            b->ignored = 1;
        }
    }
    /* the relations of 5.6, re-established by lowering R, then max_encoded,
       then max_decoded (they hold already: values are only lowered) */
    if (b->reserve > a)
        b->reserve = a;
    if (b->max_encoded > a - b->reserve)
        b->max_encoded = a - b->reserve;
    if (b->max_decoded > a)
        b->max_decoded = a;
}

/* one block of n bytes as the library charges it with granule 8, overhead 8 */
static sw_u32 charged(sw_u32 n)
{
    return add_sat(add_sat(n, 7) & ~7UL, 8);
}

sw_u32 caps_meta_bytes(sw_u32 max_images, sw_u32 max_message, sw_u32 image_entry, int pal8_jpeg)
{
    sw_u32 m = charged((max_images + SW_REFUSED_SLOTS) * image_entry);   /* the image table */
    m = add_sat(m, charged(3UL * 256));                                  /* the palette copy */
    if (pal8_jpeg)
        m = add_sat(m, charged(SW_PAL8_MAP_BYTES_LAZY));                 /* persistent PAL8 map (D2) */
    m = add_sat(m, charged(max_message));                                /* the frame buffer */
    return add_sat(m, CAPS_SLACK);
}

sw_u32 caps_mem_limit(const caps_profile *pf, sw_u32 max_message, const caps_budget *b,
                      sw_u32 image_entry, int pal8)
{
    int pal8_jpeg = pal8 && (b->codecs & CAPS_JPEG) != 0;
    sw_u32 m = caps_meta_bytes(pf->max_images, max_message, image_entry, pal8_jpeg);
    /* documents: doc_bytes_max each (charged bytes), two with keep_previous */
    m = add_sat(m, kib(pf->doc_kib) * (pf->keep_previous ? 2UL : 1UL));
    /* images: U + L <= A in cost units, which bound their charged bytes
       (n + 15 < n + 64, C2e plan 5.1); one decode's workspace, charged,
       within W_max */
    m = add_sat(m, b->budget);
    if (b->codecs)
        m = add_sat(m, b->ws_max);
    return m;
}

/* "deflate", "jpeg", separated by commas or spaces, any case; unknown names
   are ignored; empty: RAW only (IMAGES.md 4.6). */
int caps_parse_codecs(const char *s)
{
    int m = 0;
    while (*s) {
        char w[8];
        int n = 0;
        while (*s == ',' || *s == ' ' || *s == '\t')
            s++;
        while (*s && *s != ',' && *s != ' ' && *s != '\t') {
            if (n < 7)
                w[n++] = (char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s);
            else
                n = 8;          /* too long: no name */
            s++;
        }
        if (n > 7)
            continue;
        w[n] = 0;
        if (n == 7 && w[0] == 'd' && w[1] == 'e' && w[2] == 'f' && w[3] == 'l' && w[4] == 'a' && w[5] == 't'
            && w[6] == 'e')
            m |= CAPS_DEFLATE;
        else if (n == 4 && w[0] == 'j' && w[1] == 'p' && w[2] == 'e' && w[3] == 'g')
            m |= CAPS_JPEG;
    }
    return m;
}

int caps_codecs_setting(const char *read_a, const char *read_b)
{
    const char *s = read_a, *t = read_b;
    while (*s && *s == *t) {
        s++;
        t++;
    }
    if (*s != *t)
        return -1;          /* the defaults came back: not set */
    return caps_parse_codecs(read_a);
}

/* Normalise a short INI setting token: trim ASCII whitespace, lowercase.
   Returns 0 if too long (never matches any known name). */
static int norm_tok(const char *s, char *out, unsigned cap)
{
    unsigned n = 0;
    if (!s) {
        out[0] = 0;
        return 1;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    while (*s) {
        char c = *s++;
        if (n + 1 >= cap) {
            /* allow trailing whitespace after a valid token */
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
                    s++;
                break;
            }
            out[0] = 0;
            return 0;
        }
        out[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t'
                     || out[n - 1] == '\r' || out[n - 1] == '\n'))
        n--;
    out[n] = 0;
    return *s == 0;
}

static int tok_eq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

sw_u8 caps_parse_jpeg_idct(const char *s, int *valid)
{
    char t[24];
    if (valid)
        *valid = 1;
    if (!norm_tok(s, t, sizeof(t))) {
        if (valid)
            *valid = 0;
        return 0;
    }
    if (t[0] == 0 || tok_eq(t, "accurate") || tok_eq(t, "islow")
        || tok_eq(t, "slow") || tok_eq(t, "default"))
        return 0;
    if (tok_eq(t, "fast") || tok_eq(t, "ifast"))
        return SW_JPEG_FAST_IDCT;
    if (valid)
        *valid = 0;
    return 0;
}

sw_u8 caps_parse_jpeg_upsampling(const char *s, int *valid)
{
    char t[24];
    if (valid)
        *valid = 1;
    if (!norm_tok(s, t, sizeof(t))) {
        if (valid)
            *valid = 0;
        return SW_JPEG_NO_FANCY;
    }
    if (t[0] == 0 || tok_eq(t, "merged") || tok_eq(t, "no-fancy")
        || tok_eq(t, "nofancy") || tok_eq(t, "fast") || tok_eq(t, "0")
        || tok_eq(t, "default"))
        return SW_JPEG_NO_FANCY;
    if (tok_eq(t, "fancy") || tok_eq(t, "1"))
        return 0;
    if (valid)
        *valid = 0;
    return SW_JPEG_NO_FANCY;
}

sw_u8 caps_parse_jpeg_mmx(const char *s, int *valid)
{
    char t[24];
    if (valid)
        *valid = 1;
    if (!norm_tok(s, t, sizeof(t))) {
        if (valid)
            *valid = 0;
        return SW_SIMD_AUTO;
    }
    if (t[0] == 0 || tok_eq(t, "auto") || tok_eq(t, "1")
        || tok_eq(t, "yes") || tok_eq(t, "on") || tok_eq(t, "default"))
        return SW_SIMD_AUTO;
    if (tok_eq(t, "0") || tok_eq(t, "off") || tok_eq(t, "no") || tok_eq(t, "scalar"))
        return SW_SIMD_OFF;
    if (valid)
        *valid = 0;
    return SW_SIMD_AUTO;
}

sw_u8 caps_parse_pal8_map(const char *s, int *valid)
{
    char t[24];
    if (valid)
        *valid = 1;
    if (!norm_tok(s, t, sizeof(t))) {
        if (valid)
            *valid = 0;
        return SW_PAL8_MAP_AUTO;
    }
    if (t[0] == 0 || tok_eq(t, "auto") || tok_eq(t, "default"))
        return SW_PAL8_MAP_AUTO;
    if (tok_eq(t, "lazy"))
        return SW_PAL8_MAP_LAZY;
    if (tok_eq(t, "complete"))
        return SW_PAL8_MAP_COMPLETE;
    if (valid)
        *valid = 0;
    return SW_PAL8_MAP_AUTO;
}

sw_u8 caps_parse_pixel_format(const char *s, int *valid)
{
    char t[24];
    if (valid)
        *valid = 1;
    if (!norm_tok(s, t, sizeof(t))) {
        if (valid)
            *valid = 0;
        return CAPS_PIXFMT_AUTO;
    }
    if (t[0] == 0 || tok_eq(t, "auto") || tok_eq(t, "default"))
        return CAPS_PIXFMT_AUTO;
    if (tok_eq(t, "rgb555") || tok_eq(t, "555"))
        return CAPS_PIXFMT_RGB555;
    if (valid)
        *valid = 0;
    return CAPS_PIXFMT_AUTO;
}

sw_u8 caps_choose_format(int pal8, int native565, sw_u8 setting)
{
    if (pal8)
        return SW_PF_PAL8;
    return (native565 && setting == CAPS_PIXFMT_AUTO) ? SW_PF_RGB565 : SW_PF_RGB555;
}

/* LIMITS (5.6, 10.5) of a session with this profile and budget. The document
   budget is in cost units: what the profile's byte cap holds at about 1.25
   bytes per unit (as in 2.5b). */
void caps_limits(sw_limits *l, const caps_profile *pf, const caps_budget *b)
{
    l->max_message = pf->max_message;
    l->document_budget = kib(pf->doc_kib) / 5UL * 4UL;
    l->max_images = pf->max_images;
    l->image_budget = b->budget;
    l->decode_reserve = b->reserve;
    l->max_encoded = b->max_encoded;
    l->max_decoded = b->max_decoded;
}

/* The session parameters the client uses, apart from the platform's parts
   (sink, copy operations, fonts, viewport): from the same values as HELLO. */
void caps_session_params(sw_session_params *p, const caps_profile *pf, const caps_budget *b,
                         const sw_limits *l, sw_u16 features, sw_u8 format, sw_u16 formats,
                         const sw_u8 *palette_rgb)
{
    sw_session_params_default(p);
    p->dec.preamble = 1;
    p->dec.max_message = l->max_message;
    p->dec.document_budget = l->document_budget;
    p->dec.offered = features;
    p->dec.offered_formats = formats;
    p->dec.pixel_format = format;
    p->dec.max_encoded = l->max_encoded;
    p->dec.max_decoded = l->max_decoded;
    p->image_budget = l->image_budget;
    p->decode_reserve = l->decode_reserve;
    p->max_images = (sw_u16)l->max_images;
    p->palette = 256;
    p->palette_rgb = palette_rgb;
    p->doc_bytes_max = kib(pf->doc_kib);
    p->keep_previous = pf->keep_previous;
    p->mem_granule = 8;
    p->mem_overhead = 8;
    p->mem_limit = caps_mem_limit(
        pf, l->max_message, b, (sw_u32)sizeof(sw_image),
        format == SW_PF_PAL8 || formats == SW_OFFERED_ANY
            || (formats & SW_FORMAT_BIT(SW_PF_PAL8)) != 0);
    p->store = 1;
    p->ws_max = b->ws_max;
    p->jpeg_opts = CAPS_JPEG_OPTS_DEFAULT;
}

sw_u16 caps_codec_features(const caps_budget *b)
{
    sw_u16 f = 0;
    if (b->budget && (b->codecs & CAPS_DEFLATE))
        f = (sw_u16)(f | SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE));
    if (b->budget && (b->codecs & CAPS_JPEG))
        f = (sw_u16)(f | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG));
    return f;
}

int caps_guard_ok(sw_u32 avail, sw_u32 size, sw_u32 headroom)
{
    return avail >= size && avail - size >= headroom;
}

void caps_hello(sw_writer *w, sw_u16 vw, sw_u16 vh, sw_u8 format, const sw_u8 *palette_rgb,
                const sw_limits *l, const sw_u8 *fonts, sw_u32 fonts_len, const char *peer,
                const char *platform, sw_u16 offer)
{
    sw_u16 cs = SW_CS_WINDOWS_1252, features[SW_FEAT_LAST];
    int nf = 0, i;
    sw_w_frame_begin(w, SW_OP_HELLO);
    sw_tlv_viewport(w, vw, vh);
    sw_tlv_pixel_formats(w, &format, 1);
    if (palette_rgb)
        sw_tlv_palette(w, palette_rgb, 256);
    sw_tlv_charsets(w, &cs, 1);
    sw_tlv_limits(w, l);
    if (fonts_len)
        sw_tlv_list(w, fonts, fonts_len);
    sw_tlv_peer_info(w, peer, platform);
    for (i = 1; i <= SW_FEAT_LAST; i++)
        if (offer & SW_FEATURE_BIT(i))
            features[nf++] = (sw_u16)i;
    sw_tlv_features(w, features, (sw_u16)nf);
    sw_w_frame_end(w);
}

int caps_band_bytes(int bits)
{
    if (bits <= 8)
        return 1;
    if (bits > 1024)
        bits = 1024;            /* no real display; keeps the products below 2^32 */
    return (bits + 7) / 8;
}

static int clamp_dim(int v)
{
    return v < 1 ? 1 : v > 32767 ? 32767 : v;
}

void caps_band_size(unsigned long draw_cap, int screen_w, int screen_h, int bits, int *w, int *h)
{
    unsigned long bpb = (unsigned long)caps_band_bytes(bits), rows;
    int sw = clamp_dim(screen_w), sh = clamp_dim(screen_h);
    rows = draw_cap / ((unsigned long)sw * bpb);
    *w = sw;
    *h = rows > (unsigned long)sh ? sh : (int)rows;
    if (*h < 16) {
        unsigned long cols = draw_cap / (16UL * bpb);
        *h = 16;
        if (cols > 32767UL)
            cols = 32767UL;
        *w = (int)cols & ~7;
        if (*w < 64)
            *w = 64;
    }
}
