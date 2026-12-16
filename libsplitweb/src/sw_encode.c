/* Client message encoders (D-070; PROTOCOL.md 5, 6.3, 6.4, 10). Write into
 * a caller buffer; no allocation. */
#include <string.h>
#include "sw_internal.h"

void sw_w_init(sw_writer *w, sw_u8 *buf, sw_u32 cap, sw_u32 max_message)
{
    memset(w, 0, sizeof(*w));
    w->p = buf;
    w->cap = buf ? cap : 0;
    w->max_message = max_message;
}

int sw_w_status(const sw_writer *w)
{
    if (w->err)
        return w->err;
    if (w->in_frame || w->in_tlv)
        return SW_W_STATE;
    return w->len > w->cap ? SW_W_SPACE : SW_OK;
}

static int fail(sw_writer *w, sw_u8 err)
{
    if (!w->err)
        w->err = err;
    return 0;
}

/* Appends n bytes; past the end of the buffer only counts them. */
static void put(sw_writer *w, const sw_u8 *p, sw_u32 n)
{
    if (w->err)
        return;
    if (n > 0xFFFFFFFFUL - w->len) {
        fail(w, SW_W_TOO_BIG);
        return;
    }
    if (n && w->len <= w->cap && n <= w->cap - w->len)
        memcpy(w->p + w->len, p, (sw_size)n);
    w->len += n;
}

static void set32(sw_writer *w, sw_u32 at, sw_u32 v)
{
    if (at <= w->cap && w->cap - at >= 4) {
        w->p[at] = (sw_u8)(v & 0xFF);
        w->p[at + 1] = (sw_u8)((v >> 8) & 0xFF);
        w->p[at + 2] = (sw_u8)((v >> 16) & 0xFF);
        w->p[at + 3] = (sw_u8)((v >> 24) & 0xFF);
    }
}

void sw_w_u8(sw_writer *w, sw_u8 v)
{
    put(w, &v, 1);
}

void sw_w_u16(sw_writer *w, sw_u16 v)
{
    sw_u8 b[2];
    b[0] = (sw_u8)(v & 0xFF);
    b[1] = (sw_u8)((v >> 8) & 0xFF);
    put(w, b, 2);
}

void sw_w_u32(sw_writer *w, sw_u32 v)
{
    sw_u8 b[4];
    b[0] = (sw_u8)(v & 0xFF);
    b[1] = (sw_u8)((v >> 8) & 0xFF);
    b[2] = (sw_u8)((v >> 16) & 0xFF);
    b[3] = (sw_u8)((v >> 24) & 0xFF);
    put(w, b, 4);
}

void sw_w_bytes(sw_writer *w, const sw_u8 *p, sw_u32 n)
{
    if (n && !p) {
        fail(w, SW_W_RANGE);
        return;
    }
    put(w, p, n);
}

void sw_w_frame_begin(sw_writer *w, sw_u16 opcode)
{
    if (w->err)
        return;
    if (w->in_frame) {
        fail(w, SW_W_STATE);
        return;
    }
    w->frame = w->len;
    w->in_frame = 1;
    sw_w_u32(w, 0);
    sw_w_u16(w, opcode);
}

void sw_w_frame_end(sw_writer *w)
{
    sw_u32 n;
    if (w->err)
        return;
    if (!w->in_frame || w->in_tlv) {
        fail(w, SW_W_STATE);
        return;
    }
    w->in_frame = 0;
    n = w->len - w->frame - SW_HEADER_SIZE;
    if (w->max_message < SW_HEADER_SIZE || n > w->max_message - SW_HEADER_SIZE) {
        fail(w, SW_W_TOO_BIG);
        return;
    }
    set32(w, w->frame, n);
}

void sw_w_tlv_begin(sw_writer *w, sw_u16 type)
{
    if (w->err)
        return;
    if (!w->in_frame || w->in_tlv) {
        fail(w, SW_W_STATE);
        return;
    }
    if (type == 0 || type == 0xFFFFU) {
        fail(w, SW_W_RANGE);
        return;
    }
    w->tlv = w->len;
    w->in_tlv = 1;
    sw_w_u16(w, type);
    sw_w_u32(w, 0);
}

void sw_w_tlv_end(sw_writer *w)
{
    if (w->err)
        return;
    if (!w->in_tlv || (w->in_font && w->strikes_left)) {
        fail(w, SW_W_STATE);
        return;
    }
    w->in_tlv = 0;
    w->in_font = 0;
    set32(w, w->tlv + 2, w->len - w->tlv - 6);
}

/* ------------------------------------------------------------ strings */

/* Printable ASCII, the "ascii" strings of the protocol (no control bytes). */
static int ascii_ok(const char *s, sw_u32 *n, sw_u32 max)
{
    sw_u32 i = 0;
    if (!s) {
        *n = 0;
        return 1;
    }
    for (; s[i]; i++) {
        if (i >= max || (sw_u8)s[i] < 0x20 || (sw_u8)s[i] > 0x7E)
            return 0;
    }
    *n = i;
    return 1;
}

static void bstr8_ascii(sw_writer *w, const char *s)
{
    sw_u32 n;
    if (!ascii_ok(s, &n, 255)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_u8(w, (sw_u8)n);
    put(w, (const sw_u8 *)s, n);
}

/* Text in a charset (3.1): well formed, no control characters, no
 * undefined bytes. Charsets the library does not define are not checked. */
static int charset_ok(sw_u16 charset, const sw_u8 *p, sw_u32 n)
{
    sw_u32 i, count, bad, cp;
    if (!sw_charset_defined(charset))
        return 1;
    if (charset == SW_CS_UTF8) {
        if (!sw_utf8_count(p, n, &count, &bad))
            return 0;
        for (i = 0; i < n;) {
            int l = sw_utf8_decode(p + i, n - i, &cp);
            if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
                return 0;
            i += (sw_u32)l;
        }
        return 1;
    }
    for (i = 0; i < n; i++)
        if (sw_sb_byte_class(charset, p[i]) != 0)
            return 0;
    return 1;
}

/* ------------------------------------------------------------ preamble */

void sw_enc_preamble(sw_writer *w, sw_u8 major, sw_u8 minor)
{
    static const sw_u8 magic[4] = { 0x53, 0x50, 0x57, 0x42 };
    if (w->in_frame) {
        fail(w, SW_W_STATE);
        return;
    }
    put(w, magic, 4);
    sw_w_u8(w, major);
    sw_w_u8(w, minor);
    sw_w_u16(w, 0);
}

/* ---------------------------------------------------------------- TLVs */

static int viewport_ok(sw_u16 width, sw_u16 height)
{
    return width >= 64 && width <= 8192 && height >= 48 && height <= 8192;
}

void sw_tlv_viewport(sw_writer *w, sw_u16 width, sw_u16 height)
{
    if (!viewport_ok(width, height)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_tlv_begin(w, SW_TLV_VIEWPORT);
    sw_w_u16(w, width);
    sw_w_u16(w, height);
    sw_w_tlv_end(w);
}

void sw_tlv_pixel_formats(sw_writer *w, const sw_u8 *formats, sw_u16 count)
{
    sw_u16 i;
    if (count < 1 || count > 255 || !formats) {
        fail(w, SW_W_RANGE);
        return;
    }
    for (i = 0; i < count; i++) {
        sw_u8 f = formats[i];
        /* defined (4.1), platform-specific or experimental; never reserved */
        if (!(sw_format_bpp(f) || (f >= 0x70 && f <= 0xFE))) {
            fail(w, SW_W_RANGE);
            return;
        }
    }
    sw_w_tlv_begin(w, SW_TLV_PIXEL_FORMATS);
    sw_w_u8(w, (sw_u8)count);
    put(w, formats, count);
    sw_w_tlv_end(w);
}

void sw_tlv_palette(sw_writer *w, const sw_u8 *rgb, sw_u16 count)
{
    if (count < 1 || count > 256 || !rgb) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_tlv_begin(w, SW_TLV_PALETTE);
    sw_w_u16(w, count);
    put(w, rgb, 3U * (sw_u32)count);
    sw_w_tlv_end(w);
}

void sw_tlv_charsets(sw_writer *w, const sw_u16 *charsets, sw_u16 count)
{
    sw_u16 i;
    if (count < 1 || count > 255 || !charsets) {
        fail(w, SW_W_RANGE);
        return;
    }
    for (i = 0; i < count; i++) {
        sw_u16 c = charsets[i];
        if (!(sw_charset_defined(c) || (c >= 0x7000 && c <= 0xFFFE))) {
            fail(w, SW_W_RANGE);
            return;
        }
    }
    sw_w_tlv_begin(w, SW_TLV_CHARSETS);
    sw_w_u8(w, (sw_u8)count);
    for (i = 0; i < count; i++)
        sw_w_u16(w, charsets[i]);
    sw_w_tlv_end(w);
}

int sw_limits_valid(const sw_limits *l)
{
    return l->max_message >= SW_MIN_MAX_MESSAGE && l->max_images >= 1
           && l->decode_reserve <= l->image_budget
           && l->max_encoded <= l->image_budget - l->decode_reserve
           && l->max_decoded <= l->image_budget;
}

void sw_tlv_limits(sw_writer *w, const sw_limits *l)
{
    if (!l || !sw_limits_valid(l)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_tlv_begin(w, SW_TLV_LIMITS);
    sw_w_u32(w, l->max_message);
    sw_w_u32(w, l->document_budget);
    sw_w_u32(w, l->max_images);
    sw_w_u32(w, l->image_budget);
    sw_w_u32(w, l->decode_reserve);
    sw_w_u32(w, l->max_encoded);
    sw_w_u32(w, l->max_decoded);
    sw_w_tlv_end(w);
}

void sw_tlv_font_begin(sw_writer *w, sw_u16 face_id, sw_u8 style, sw_u8 flags,
                       sw_u16 charset, const char *family, sw_u16 strike_count)
{
    if (face_id == 0 || (style & ~3U) || (flags & ~1U)
        || (strike_count == 0 && !(flags & 1))) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_tlv_begin(w, SW_TLV_FONT);
    sw_w_u16(w, face_id);
    sw_w_u8(w, style);
    sw_w_u8(w, flags);
    sw_w_u16(w, charset);
    bstr8_ascii(w, family);
    sw_w_u16(w, strike_count);
    if (w->err)
        return;
    w->in_font = 1;
    w->font_charset = charset;
    w->strikes_left = strike_count;
}

void sw_tlv_font_strike(sw_writer *w, sw_u16 size, sw_i32 ascent, sw_i32 descent,
                        sw_u8 table, const sw_u8 *data, sw_u16 entries)
{
    sw_u16 i;
    if (w->err)
        return;
    if (!w->in_font || !w->strikes_left) {
        fail(w, SW_W_STATE);
        return;
    }
    /* table 1 only for a single-byte charset, table 2 only for utf-8 (5.7) */
    if (size == 0 || ascent <= 0 || descent < 0 || table > 2 || (table && !data)
        || (table == 1 && (!sw_charset_defined(w->font_charset)
                           || w->font_charset == SW_CS_UTF8))
        || (table == 2 && w->font_charset != SW_CS_UTF8)) {
        fail(w, SW_W_RANGE);
        return;
    }
    for (i = 1; table == 2 && i < entries; i++) {
        if (sw_get_u32(data + 6UL * i) <= sw_get_u32(data + 6UL * (i - 1))) {
            fail(w, SW_W_RANGE);
            return;
        }
    }
    sw_w_u16(w, size);
    sw_w_u32(w, (sw_u32)ascent);
    sw_w_u32(w, (sw_u32)descent);
    sw_w_u8(w, table);
    if (table == 1) {
        put(w, data, 512);
    } else if (table == 2) {
        sw_w_u16(w, entries);
        put(w, data, 6UL * entries);
    }
    w->strikes_left--;
}

void sw_tlv_peer_info(sw_writer *w, const char *name, const char *platform)
{
    sw_w_tlv_begin(w, SW_TLV_PEER_INFO);
    bstr8_ascii(w, name);
    bstr8_ascii(w, platform);
    sw_w_tlv_end(w);
}

void sw_tlv_features(sw_writer *w, const sw_u16 *ids, sw_u16 count)
{
    sw_u16 i;
    if (count && !ids) {
        fail(w, SW_W_RANGE);
        return;
    }
    for (i = 0; i < count; i++) {
        if (ids[i] == 0) {
            fail(w, SW_W_RANGE);
            return;
        }
    }
    sw_w_tlv_begin(w, SW_TLV_FEATURES);
    sw_w_u16(w, count);
    for (i = 0; i < count; i++)
        sw_w_u16(w, ids[i]);
    sw_w_tlv_end(w);
}

void sw_tlv_list(sw_writer *w, const sw_u8 *tlvs, sw_u32 len)
{
    sw_problem err;
    if (w->err)
        return;
    if (!w->in_frame || w->in_tlv) {
        fail(w, SW_W_STATE);
        return;
    }
    if ((len && !tlvs) || !sw_tlv_validate_list(tlvs, len, &err)) {
        fail(w, SW_W_RANGE);
        return;
    }
    put(w, tlvs, len);
}

/* ---------------------------------------------------- session messages */

void sw_enc_navigate(sw_writer *w, sw_u16 charset, const sw_u8 *url, sw_u32 len)
{
    if (len > 0xFFFFUL) {
        fail(w, SW_W_TOO_BIG);
        return;
    }
    if ((len && !url) || !charset_ok(charset, url, len)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_frame_begin(w, SW_OP_NAVIGATE);
    sw_w_u16(w, (sw_u16)len);
    put(w, url, len);
    sw_w_frame_end(w);
}

void sw_enc_click_at(sw_writer *w, sw_u32 revision, sw_u32 layer_id, sw_i32 x, sw_i32 y,
                     sw_u8 button, sw_u32 seq, sw_u32 target_node, sw_i32 scroll_x,
                     sw_i32 scroll_y)
{
    /* 10.3: button 0 only; scroll >= 0; seq and target both set (INTERACTION)
       or both 0 (without it) */
    if (button != 0 || scroll_x < 0 || scroll_y < 0 || (seq == 0) != (target_node == 0)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_frame_begin(w, SW_OP_CLICK);
    sw_w_u32(w, revision);
    sw_w_u32(w, layer_id);
    sw_w_u32(w, (sw_u32)x);
    sw_w_u32(w, (sw_u32)y);
    sw_w_u8(w, button);
    sw_w_u8(w, 0);
    sw_w_u32(w, seq);
    sw_w_u32(w, target_node);
    sw_w_u32(w, (sw_u32)scroll_x);
    sw_w_u32(w, (sw_u32)scroll_y);
    sw_w_frame_end(w);
}

void sw_enc_click(sw_writer *w, sw_u32 revision, const sw_hit *hit, sw_u32 seq,
                  sw_i32 scroll_x, sw_i32 scroll_y)
{
    sw_u32 target = 0;
    if (!hit) {
        fail(w, SW_W_RANGE);
        return;
    }
    if (seq) {
        const sw_rec_region *g = hit->region ? (const sw_rec_region *)sw_rec_body(hit->region) : 0;
        target = g ? g->target_node : 0;
    }
    sw_enc_click_at(w, revision, hit->layer_id, hit->x, hit->y, 0, seq, target, scroll_x, scroll_y);
}

int sw_input_text_valid(sw_u16 charset, const sw_u8 *p, sw_u32 n, int line_breaks)
{
    sw_u32 i, count, bad, cp;
    if (n > SW_INPUT_TEXT_MAX || (n && !p))
        return 0;
    for (i = 0; i < n; i++) {             /* line breaks: CR LF pairs only */
        if (p[i] != 0x0D && p[i] != 0x0A)
            continue;
        if (!line_breaks || p[i] == 0x0A || i + 1 == n || p[i + 1] != 0x0A)
            return 0;
        i++;
    }
    if (!sw_charset_defined(charset))
        return 1;
    if (charset == SW_CS_UTF8) {
        if (!sw_utf8_count(p, n, &count, &bad))
            return 0;
        for (i = 0; i < n;) {
            int l = sw_utf8_decode(p + i, n - i, &cp);
            if (cp == 0x0D) {             /* a checked pair */
                i += 2;
                continue;
            }
            if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F))
                return 0;
            i += (sw_u32)l;
        }
        return 1;
    }
    for (i = 0; i < n; i++) {
        if (p[i] == 0x0D) {
            i++;
            continue;
        }
        if (sw_sb_byte_class(charset, p[i]) != 0)
            return 0;
    }
    return 1;
}

void sw_enc_input_text(sw_writer *w, sw_u16 charset, sw_u32 revision, sw_u32 seq,
                       sw_u32 target_node, sw_u8 flags, const sw_u8 *text, sw_u32 len)
{
    if (seq == 0 || target_node == 0 || (flags & ~SW_INPUT_SUBMIT)
        || !sw_input_text_valid(charset, text, len, 1)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_frame_begin(w, SW_OP_INPUT_TEXT);
    sw_w_u32(w, revision);
    sw_w_u32(w, seq);
    sw_w_u32(w, target_node);
    sw_w_u8(w, flags);
    sw_w_u8(w, 0);
    sw_w_u16(w, (sw_u16)len);
    put(w, text, len);
    sw_w_frame_end(w);
}

void sw_enc_resize(sw_writer *w, sw_u16 width, sw_u16 height)
{
    if (!viewport_ok(width, height)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_frame_begin(w, SW_OP_RESIZE);
    sw_w_u16(w, width);
    sw_w_u16(w, height);
    sw_w_frame_end(w);
}

void sw_enc_back(sw_writer *w)
{
    sw_w_frame_begin(w, SW_OP_BACK);
    sw_w_frame_end(w);
}

void sw_enc_ping(sw_writer *w, sw_u32 token)
{
    sw_w_frame_begin(w, SW_OP_PING);
    sw_w_u32(w, token);
    sw_w_frame_end(w);
}

void sw_enc_pong(sw_writer *w, sw_u32 token)
{
    sw_w_frame_begin(w, SW_OP_PONG);
    sw_w_u32(w, token);
    sw_w_frame_end(w);
}

void sw_enc_client_error(sw_writer *w, sw_u16 code, sw_u32 subject, const char *message)
{
    sw_u8 fatal;
    sw_u32 n;
    switch (code) {
    case SW_ERR_PROTOCOL_VIOLATION:
    case SW_ERR_MESSAGE_TOO_LARGE:
    case SW_ERR_UNSUPPORTED_MESSAGE:
        fatal = 1;
        break;
    case SW_ERR_CACHE_OVERFLOW:
    case SW_ERR_DOCUMENT_OVERFLOW:
    case SW_ERR_OUT_OF_MEMORY:
    case SW_ERR_DECODE_FAILED:
    case SW_ERR_DECODE_NO_MEMORY:
        fatal = 0;
        break;
    default:
        fail(w, SW_W_RANGE);              /* a server's code (10.6) */
        return;
    }
    if (!ascii_ok(message, &n, 0xFFFFUL)) {
        fail(w, SW_W_RANGE);
        return;
    }
    sw_w_frame_begin(w, SW_OP_CLIENT_ERROR);
    sw_w_u16(w, code);
    sw_w_u8(w, fatal);
    sw_w_u8(w, 0);
    sw_w_u32(w, subject);
    sw_w_u16(w, (sw_u16)n);
    put(w, (const sw_u8 *)message, n);
    sw_w_frame_end(w);
}

/* ------------------------------------------- navigation controls, downloads (10.7, 10.8) */

void sw_w_u64(sw_writer *w, sw_wide v)
{
    sw_w_u32(w, v.lo);
    sw_w_u32(w, v.hi);
}

void sw_enc_forward(sw_writer *w)
{
    sw_w_frame_begin(w, SW_OP_FORWARD);
    sw_w_frame_end(w);
}

void sw_enc_reload(sw_writer *w)
{
    sw_w_frame_begin(w, SW_OP_RELOAD);
    sw_w_frame_end(w);
}

void sw_enc_stop(sw_writer *w)
{
    sw_w_frame_begin(w, SW_OP_STOP);
    sw_w_frame_end(w);
}

void sw_enc_download_accept(sw_writer *w, sw_u32 id, sw_u32 credit, sw_wide max_size)
{
    if (id == 0 || credit == 0)
        fail(w, SW_W_RANGE);
    sw_w_frame_begin(w, SW_OP_DOWNLOAD_ACCEPT);
    sw_w_u32(w, id);
    sw_w_u32(w, credit);
    sw_w_u64(w, max_size);
    sw_w_frame_end(w);
}

void sw_enc_download_credit(sw_writer *w, sw_u32 id, sw_u32 credit)
{
    if (id == 0 || credit == 0)
        fail(w, SW_W_RANGE);
    sw_w_frame_begin(w, SW_OP_DOWNLOAD_CREDIT);
    sw_w_u32(w, id);
    sw_w_u32(w, credit);
    sw_w_frame_end(w);
}

void sw_enc_download_cancel(sw_writer *w, sw_u32 id, sw_u8 reason)
{
    if (id == 0 || reason < SW_DL_REJECTED || reason > SW_DL_OTHER)
        fail(w, SW_W_RANGE);
    sw_w_frame_begin(w, SW_OP_DOWNLOAD_CANCEL);
    sw_w_u32(w, id);
    sw_w_u8(w, reason);
    sw_w_u8(w, 0);
    sw_w_frame_end(w);
}
