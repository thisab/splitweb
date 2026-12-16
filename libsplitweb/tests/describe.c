/* Canonical description of a server-to-client stream (PROTOCOL.md section
 * 11), produced from libsplitweb's events. It reproduces the text of
 * describe_stream in refclient/splitweb/protocol.py for everything the
 * library decodes and checks. Test tool only. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "describe.h"
#include "sha256.h"

extern const unsigned short sw_cp_high[6][128];

/* ------------------------------------------------------- dynamic strings */

typedef struct ds {
    char *p;
    size_t n, cap;
    int oom;
} ds;

static void ds_add(ds *s, const char *t, size_t k)
{
    if (s->oom)
        return;
    if (s->n + k + 1 > s->cap) {
        size_t cap = s->cap ? s->cap : 256;
        char *q;
        while (cap < s->n + k + 1)
            cap *= 2;
        q = (char *)realloc(s->p, cap);
        if (!q) {
            s->oom = 1;
            return;
        }
        s->p = q;
        s->cap = cap;
    }
    memcpy(s->p + s->n, t, k);
    s->n += k;
    s->p[s->n] = 0;
}

static void ds_puts(ds *s, const char *t) { ds_add(s, t, strlen(t)); }

/* Bounded formats only (numbers and short names). */
static void ds_fmt(ds *s, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsprintf(buf, fmt, ap);
    va_end(ap);
    ds_puts(s, buf);
}

static void ds_utf8(ds *s, unsigned long cp)
{
    char b[4];
    if (cp < 0x80) {
        b[0] = (char)cp;
        ds_add(s, b, 1);
    } else if (cp < 0x800) {
        b[0] = (char)(0xC0 | (cp >> 6));
        b[1] = (char)(0x80 | (cp & 0x3F));
        ds_add(s, b, 2);
    } else if (cp < 0x10000UL) {
        b[0] = (char)(0xE0 | (cp >> 12));
        b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F));
        ds_add(s, b, 3);
    } else {
        b[0] = (char)(0xF0 | (cp >> 18));
        b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (char)(0x80 | (cp & 0x3F));
        ds_add(s, b, 4);
    }
}

/* ---------------------------------------------------------------- numbers */

/* Unsigned 64-bit value (two halves) to decimal. */
static void wide_dec(char *out, sw_u32 hi, sw_u32 lo)
{
    unsigned long limb[4];
    char tmp[24];
    int k = 0, i;
    limb[0] = (unsigned long)(hi >> 16);
    limb[1] = (unsigned long)(hi & 0xFFFFUL);
    limb[2] = (unsigned long)(lo >> 16);
    limb[3] = (unsigned long)(lo & 0xFFFFUL);
    do {
        unsigned long rem = 0;
        int nz = 0;
        for (i = 0; i < 4; i++) {
            unsigned long cur = (rem << 16) | limb[i];
            limb[i] = cur / 10;
            rem = cur % 10;
            if (limb[i])
                nz = 1;
        }
        tmp[k++] = (char)('0' + rem);
        if (!nz)
            break;
    } while (1);
    for (i = 0; i < k; i++)
        out[i] = tmp[k - 1 - i];
    out[k] = 0;
}

static void ds_wide(ds *s, sw_u32 hi, sw_u32 lo)
{
    char b[24];
    wide_dec(b, hi, lo);
    ds_puts(s, b);
}

/* Signed 64-bit two's complement in two halves, for text device positions
 * (the reference accumulates them in unbounded integers). */
typedef struct s64 {
    sw_u32 hi, lo;
} s64;

static s64 s64_from(sw_i32 v)
{
    s64 r;
    r.lo = (sw_u32)v;
    r.hi = v < 0 ? 0xFFFFFFFFUL : 0;
    return r;
}

static s64 s64_add(s64 a, s64 b)
{
    s64 r;
    r.lo = (a.lo + b.lo) & 0xFFFFFFFFUL;
    r.hi = (a.hi + b.hi + (r.lo < a.lo ? 1 : 0)) & 0xFFFFFFFFUL;
    return r;
}

static s64 s64_neg(s64 a)
{
    s64 one;
    a.lo = ~a.lo & 0xFFFFFFFFUL;
    a.hi = ~a.hi & 0xFFFFFFFFUL;
    one.hi = 0;
    one.lo = 1;
    return s64_add(a, one);
}

/* floor((v + 32) / 64): add 32, arithmetic shift right by 6 */
static s64 s64_round(s64 v)
{
    s64 r;
    v = s64_add(v, s64_from(32));
    r.lo = ((v.lo >> 6) | (v.hi << 26)) & 0xFFFFFFFFUL;
    r.hi = (v.hi >> 6) | ((v.hi & 0x80000000UL) ? 0xFC000000UL : 0);
    return r;
}

static void ds_s64(ds *s, s64 v)
{
    if (v.hi & 0x80000000UL) {
        ds_puts(s, "-");
        v = s64_neg(v);
    }
    ds_wide(s, v.hi, v.lo);
}

/* fx value in its exact decimal form (1/64 px has at most six decimals). */
static void ds_fx(ds *s, sw_i32 v)
{
    sw_u32 a = v < 0 ? (0UL - (sw_u32)v) & 0xFFFFFFFFUL : (sw_u32)v;
    sw_u32 whole = a >> 6, frac = a & 63;
    char b[16];
    int k;
    ds_fmt(s, "%s%lu", v < 0 ? "-" : "", (unsigned long)whole);
    if (!frac)
        return;
    sprintf(b, "%06lu", (unsigned long)(frac * 15625UL));
    for (k = 5; k > 0 && b[k] == '0'; k--)
        b[k] = 0;
    ds_puts(s, ".");
    ds_puts(s, b);
}

static void ds_rect(ds *s, const sw_rect *r)
{
    ds_puts(s, "x=");
    ds_fx(s, r->x);
    ds_puts(s, " y=");
    ds_fx(s, r->y);
    ds_puts(s, " w=");
    ds_fx(s, r->w);
    ds_puts(s, " h=");
    ds_fx(s, r->h);
}

static void ds_color(ds *s, const sw_color *c)
{
    ds_fmt(s, "#%02x%02x%02x", c->r, c->g, c->b);
}

static void ds_bits(ds *s, unsigned long v, const char *const *names, int n)
{
    int i, first = 1;
    ds_puts(s, "[");
    for (i = 0; i < n; i++) {
        if ((v >> i) & 1) {
            if (!first)
                ds_puts(s, ", ");
            ds_puts(s, names[i]);
            first = 0;
        }
    }
    ds_puts(s, "]");
}

/* ds_bits, with the set bits that have no name shown as bitN (the reference's
 * fmt_bits_all). */
static void ds_bits_all(ds *s, unsigned long v, const char *const *names, int n)
{
    int i, first = 1;
    ds_puts(s, "[");
    for (i = 0; i < 32; i++) {
        if ((v >> i) & 1) {
            if (!first)
                ds_puts(s, ", ");
            if (i < n)
                ds_puts(s, names[i]);
            else
                ds_fmt(s, "bit%d", i);
            first = 0;
        }
    }
    ds_puts(s, "]");
}

/* ------------------------------------------------------------------ names */

static const char *op_name(unsigned op)
{
    switch (op) {
    case 0x0001: return "PING";
    case 0x0002: return "PONG";
    case 0x0101: return "HELLO";
    case 0x0102: return "NAVIGATE";
    case 0x0103: return "CLICK";
    case 0x0104: return "RESIZE";
    case 0x0105: return "BACK";
    case 0x0106: return "CLIENT_ERROR";
    case 0x0201: return "HELLO_ACK";
    case 0x0202: return "BEGIN_DOCUMENT";
    case 0x0203: return "END_DOCUMENT";
    case 0x0204: return "ERROR";
    case 0x0301: return "RECT";
    case 0x0302: return "TEXT";
    case 0x0303: return "DRAW_IMAGE";
    case 0x0304: return "INTERACTIVE_REGION";
    case 0x0305: return "LAYER";
    case 0x0401: return "DEFINE_FONT";
    case 0x0402: return "REGISTER_IMAGE";
    case 0x0403: return "IMAGE_DATA";
    case 0x0404: return "FREE_IMAGE";
    case 0x8301: return "SEMANTIC_TEXT";
    case 0x0107: return "FORWARD";
    case 0x0108: return "RELOAD";
    case 0x0109: return "STOP";
    case 0x010A: return "DOWNLOAD_ACCEPT";
    case 0x010B: return "DOWNLOAD_CREDIT";
    case 0x010C: return "DOWNLOAD_CANCEL";
    case 0x0205: return "DOWNLOAD_OFFER";
    case 0x0206: return "DOWNLOAD_DATA";
    case 0x0207: return "DOWNLOAD_END";
    case 0x0208: return "SCROLL_TO";
    case 0x010D: return "INPUT_TEXT";
    case 0x0209: return "INTERACTION_RESULT";
    case 0x0306: return "DRAW_MASK";
    case 0x0307: return "IMAGE_PLACEHOLDER";
    default: return 0;
    }
}

static const char *reserved_op(unsigned op)
{
    switch ((op & 0x7FFFU) >> 8) {
    case 5: return "patches";
    case 6: return "form controls";
    case 7: return "scroll events";
    case 8: return "local interactions";
    case 9: return "status";
    default: return 0;
    }
}

static const char *range_kind(unsigned long v, unsigned long std_hi, unsigned long plo,
                              unsigned long phi, unsigned long elo, unsigned long ehi, int upper)
{
    if (v >= plo && v <= phi)
        return upper ? "PLATFORM-SPECIFIC" : "platform-specific";
    if (v >= elo && v <= ehi)
        return upper ? "EXPERIMENTAL" : "experimental";
    if (v > 0 && v <= std_hi)
        return upper ? "RESERVED" : "reserved";
    return upper ? "INVALID" : "invalid";
}

static const char *const CHARSET_NAMES[] = {
    0, "windows-1252", "cp437", "cp850", "iso-8859-1", "iso-8859-15", "utf-8"
};
static const char *const FORMAT_NAMES[] = {
    0, "PAL8", "RGB555", "RGB565", "RGB888", "MONO1", "GRAY8", "RGBA8888", "MASK1", "MASK2"
};
static const char *const FEATURE_NAMES[] = {
    0, "SEMANTIC_TEXT", "STICKY_LAYERS", "IMAGE_STRETCH", "IMPLICIT_ADVANCES", "DEGRADED_TEXT",
    0, "DOWNLOADS", "SCROLL_POSITION", "MASKS", "MASKS_2BPP", "IMAGE_DEFLATE", "IMAGE_JPEG",
    "INTERACTION"
};
static const char *const PH_REASONS[][2] = {
    { 0, 0 }, { "TOO_LARGE", "Image too large" }, { "CACHE_FULL", "Image cache full" },
    { "UNAVAILABLE", "Image unavailable" }, { "DECODING_FAILED", "Image decoding failed" }
};
static const char *const DL_STATUS[] = { "COMPLETE", "CANCELLED", "FAILED", "TOO_LARGE" };
static const char *const SIZE_KNOWN[] = { "SIZE_KNOWN" };
static const char *const URL_ONLY[] = { "URL_ONLY" };
static unsigned long chk_lost;   /* images whose data the checker sink lost (below) */
/* SHA-256 of the images decoded at completion (checker mode, D-133), for the
 * "decoded:" notes: the session reports the note after decoded_close. */
#define DEC_HASHES 8
static struct {
    sw_u32 id;
    char hex[65];
} dec_hash[DEC_HASHES];
static unsigned dec_next;
static const char *const ERROR_NAMES[] = {
    0, "PROTOCOL_VIOLATION", "MESSAGE_TOO_LARGE", "UNSUPPORTED_CAPABILITY", "NAVIGATION_FAILED",
    "LOAD_TIMEOUT", "SERVER_BUSY", "INTERNAL", "CACHE_OVERFLOW", "UNSUPPORTED_MESSAGE",
    "DOCUMENT_OVERFLOW", "OUT_OF_MEMORY", "DECODE_FAILED", "DECODE_NO_MEMORY"
};
static const char *const TLV_NAMES[] = {
    0, "VIEWPORT", "PIXEL_FORMATS", "PALETTE", "CHARSETS", "LIMITS", "FONT", "PEER_INFO", "FEATURES"
};
static const char *const DOC_FLAGS[] = { "WIDTH_CLAMPED", "TRUNCATED", "SAME_PAGE" };
static const char *const RF_BUTTON[] = { "SUBMIT" };
static const char *const RF_TEXT_INPUT[] = { "MULTILINE", "PASSWORD", "TRUNCATED", "LOSSY" };
static const char *const RF_CHECKBOX[] = { "CHECKED", "RADIO" };
static const char *const NOT_SUBMITTED[] = { "NOT_SUBMITTED" };
static const char *const OUTCOMES[] = {
    "NO_CHANGE", "REFRESHED", "NAVIGATED", "STALE", "REFUSED", "SUPERSEDED", "FAILED"
};
static const char *const TEXT_FLAGS[] = { "IMPLICIT", "WIDE" };
static const char *const DECORATION[] = { "underline", "strikeout" };
static const char *const FONT_STYLE[] = { "bold", "italic" };
static const char *const SCALABLE[] = { "SCALABLE" };
static const char *const LOSSY[] = { "LOSSY" };
static const char *const BORDER_STYLES[] = { "none", "solid", "dashed", "dotted" };
static const char *const REGION_KINDS[] = { 0, "LINK", "BUTTON", "TEXT_INPUT", "CHECKBOX", "SELECT" };
static const char *const SIDES[] = { "top", "right", "bottom", "left" };

static void ds_charset_name(ds *s, unsigned long c)
{
    if (c >= 1 && c <= 6)
        ds_puts(s, CHARSET_NAMES[c]);
    else
        ds_fmt(s, "%s(%lu)", range_kind(c, 0x6FFF, 0x7000, 0x7FFF, 0x8000, 0xFFFE, 1), c);
}

static void ds_format_name(ds *s, unsigned long f)
{
    if (f >= 1 && f <= 9)
        ds_puts(s, FORMAT_NAMES[f]);
    else
        ds_fmt(s, "%s(%lu)", range_kind(f, 0x6F, 0x70, 0x7F, 0x80, 0xFE, 1), f);
}

/* 4.4: codec ids, as the reference names them. */
static void ds_codec_name(ds *s, unsigned long c)
{
    static const char *const names[] = { "RAW", "DEFLATE", "JPEG" };
    if (c <= 2)
        ds_puts(s, names[c]);
    else if (c >= 0x70 && c <= 0x7F)
        ds_fmt(s, "PLATFORM(%lu)", c);
    else if (c >= 0x80 && c <= 0xFE)
        ds_fmt(s, "EXPERIMENTAL(%lu)", c);
    else
        ds_fmt(s, "RESERVED(%lu)", c);
}

static void ds_feature_name(ds *s, unsigned long f)
{
    if (f >= 1 && f <= SW_FEAT_LAST && FEATURE_NAMES[f])
        ds_puts(s, FEATURE_NAMES[f]);
    else
        ds_fmt(s, "%s(%lu)", range_kind(f, 0x6FFF, 0x7000, 0x7FFF, 0x8000, 0xFFFE, 1), f);
}

/* ---------------------------------------------------------------- quoting */

/* charset 0 = ascii */
static void ds_q(ds *s, const sw_u8 *p, unsigned long n, unsigned cs)
{
    unsigned long i = 0;
    ds_puts(s, "\"");
    if (cs == SW_CS_UTF8) {
        while (i < n) {
            sw_u32 cp;
            int l = sw_utf8_decode(p + i, n - i, &cp);
            if (l == 0) {
                ds_fmt(s, "\\x%02x", p[i]);
                i++;
                continue;
            }
            if (cp == '\\' || cp == '"') {
                ds_puts(s, "\\");
                ds_add(s, (const char *)p + i, 1);
            } else if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) {
                ds_fmt(s, "\\u{%04lx}", (unsigned long)cp);
            } else {
                ds_add(s, (const char *)p + i, (size_t)l);
            }
            i += (unsigned long)l;
        }
    } else {
        int known = cs >= 1 && cs <= 5;
        for (i = 0; i < n; i++) {
            sw_u8 b = p[i];
            if (b == '\\' || b == '"') {
                ds_puts(s, "\\");
                ds_add(s, (const char *)&b, 1);
            } else if (b < 0x20 || b == 0x7F
                       || (cs == SW_CS_WINDOWS_1252 && b >= 0x80 && sw_cp_high[1][b - 0x80] == 0)
                       || (!known && b > 0x7F)) {
                ds_fmt(s, "\\x%02x", b);
            } else if (b > 0x7F) {
                ds_utf8(s, sw_cp_high[cs][b - 0x80]);
            } else {
                ds_add(s, (const char *)&b, 1);
            }
        }
    }
    ds_puts(s, "\"");
}

static unsigned quote_cs(unsigned charset)
{
    return (charset >= 1 && charset <= 6) ? charset : 0;
}

/* --------------------------------------------------------------- problems */

typedef struct plist {
    sw_problem *v;
    size_t n, cap;
    int oom;
} plist;

static void pl_add(plist *l, const sw_problem *p)
{
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        sw_problem *q = (sw_problem *)realloc(l->v, cap * sizeof(*q));
        if (!q) {
            l->oom = 1;
            return;
        }
        l->v = q;
        l->cap = cap;
    }
    l->v[l->n++] = *p;
}

static const char *field_name(unsigned long f)
{
    switch (f) {
    case SW_FIELD_TITLE: return "title";
    case SW_FIELD_TEXT: return "text";
    case SW_FIELD_CLIP: return "clip";
    case SW_FIELD_BOUNDS: return "bounds";
    case SW_FIELD_DEST: return "dest";
    case SW_FIELD_FILENAME: return "filename";
    case SW_FIELD_VALUE: return "value";
    default: return "?";
    }
}

/* The reference's text of a JPEG structure problem (4.6.1). */
static void ds_jpeg_problem(ds *s, unsigned long w, unsigned long a, unsigned long b,
                            unsigned long c, unsigned long d)
{
    switch (w) {
    case SW_JS_NO_SOI: ds_puts(s, "JPEG does not start with SOI"); break;
    case SW_JS_ENDS_BEFORE_SOS: ds_puts(s, "JPEG ends before SOS"); break;
    case SW_JS_NO_MARKER: ds_fmt(s, "JPEG: no marker at offset %lu", a); break;
    case SW_JS_MARKER_BEFORE_SOS: ds_fmt(s, "JPEG marker FF%02lX before SOS is not allowed", a); break;
    case SW_JS_SEG_TRUNC: ds_fmt(s, "JPEG segment FF%02lX truncated", a); break;
    case SW_JS_SEG_LENGTH: ds_fmt(s, "JPEG segment FF%02lX has an invalid length %lu", a, b); break;
    case SW_JS_SEG_PAST_END:
        ds_fmt(s, "JPEG segment FF%02lX length %lu runs past the end", a, b);
        break;
    case SW_JS_DQT_PRECISION: ds_fmt(s, "DQT precision Pq=%lu (only 8-bit tables)", a); break;
    case SW_JS_DQT_ID: ds_fmt(s, "DQT table id %lu above 3", a); break;
    case SW_JS_DQT_SHORT: ds_puts(s, "DQT table shorter than 64 values"); break;
    case SW_JS_DQT_ZERO: ds_fmt(s, "DQT table %lu has a zero value", a); break;
    case SW_JS_DHT_CLASS: ds_fmt(s, "DHT class/id %lu/%lu (baseline allows 0-1/0-1)", a, b); break;
    case SW_JS_DHT_COUNTS_TRUNC: ds_puts(s, "DHT counts truncated"); break;
    case SW_JS_DHT_TOTAL: ds_fmt(s, "DHT table %lu/%lu has %lu codes", a, b, c); break;
    case SW_JS_DHT_SYMS_TRUNC: ds_puts(s, "DHT symbols truncated"); break;
    case SW_JS_DHT_PREFIX:
        ds_fmt(s, "DHT table %lu/%lu is not a valid prefix code (%s)", a, b,
               c ? "over-subscribed" : "has an all-ones code");
        break;
    case SW_JS_DHT_DC_SYMBOL: ds_fmt(s, "DHT DC table %lu has a symbol above 11", a); break;
    case SW_JS_SOF_SECOND: ds_puts(s, "second SOF0"); break;
    case SW_JS_SOF_TRUNC: ds_puts(s, "SOF0 truncated"); break;
    case SW_JS_SOF_PRECISION: ds_fmt(s, "SOF0 precision %lu, not 8", a); break;
    case SW_JS_SOF_SIZE:
        ds_fmt(s, "SOF0 size %lux%lu differs from REGISTER_IMAGE %lux%lu", a, b, c, d);
        break;
    case SW_JS_SOF_NF: ds_fmt(s, "SOF0 has %lu components (1 or 3 allowed)", a); break;
    case SW_JS_SOF_LENGTH: ds_puts(s, "SOF0 length does not match its components"); break;
    case SW_JS_SOF_IDS: ds_puts(s, "SOF0 component ids are not distinct"); break;
    case SW_JS_SOF_GREY_SAMPLING: ds_puts(s, "grey SOF0 sampling is not 1x1"); break;
    case SW_JS_SOF_LUMA: ds_fmt(s, "SOF0 luma sampling %lux%lu not allowed", a, b); break;
    case SW_JS_SOF_CHROMA: ds_puts(s, "SOF0 chroma sampling is not 1x1"); break;
    case SW_JS_SOF_QT:
        ds_fmt(s, "SOF0 component %lu refers to undefined quantization table %lu", a, b);
        break;
    case SW_JS_SOS_BEFORE_SOF: ds_puts(s, "SOS before SOF0"); break;
    case SW_JS_SOS_LENGTH: ds_puts(s, "SOS length does not match its components"); break;
    case SW_JS_SOS_COMPONENTS: ds_puts(s, "SOS components differ from SOF0 (all, in SOF0 order)"); break;
    case SW_JS_SOS_SELECTORS: ds_fmt(s, "SOS table selectors %lu/%lu above 1", a, b); break;
    case SW_JS_SOS_NO_DC: ds_fmt(s, "SOS refers to undefined DC table %lu", a); break;
    case SW_JS_SOS_NO_AC: ds_fmt(s, "SOS refers to undefined AC table %lu", a); break;
    case SW_JS_SOS_PARAMS:
        ds_fmt(s, "SOS Ss=%lu Se=%lu Ah/Al=%02lx (baseline: 0, 63, 0)", a, b, c);
        break;
    case SW_JS_NO_EOI: ds_puts(s, "JPEG has no EOI after the entropy-coded data"); break;
    case SW_JS_AFTER_EOI: ds_puts(s, "JPEG has bytes after EOI"); break;
    case SW_JS_RST: ds_fmt(s, "JPEG restart marker RST%lu is not allowed", a); break;
    case SW_JS_FILL: ds_puts(s, "JPEG fill bytes not followed by EOI"); break;
    case SW_JS_MARKER_AFTER_SOS: ds_fmt(s, "JPEG marker FF%02lX after SOS is not allowed", a); break;
    case SW_JS_NOT_ALLOWED: {
        ds_puts(s, "JPEG ");
        if (a == 0xDD)
            ds_puts(s, "DRI");
        else if (a == 0xDE)
            ds_puts(s, "DHP");
        else if (a == 0xDF)
            ds_puts(s, "EXP");
        else if (a == 0xDC)
            ds_puts(s, "DNL");
        else if (a == 0xC8)
            ds_puts(s, "JPG");
        else if (a == 0xCC)
            ds_puts(s, "DAC");
        else if (a >= 0xC1 && a <= 0xCF)
            ds_fmt(s, "SOF%lu", a - 0xC0);
        else
            ds_fmt(s, "marker FF%02lX", a);
        ds_puts(s, " is not allowed");
        break;
    }
    default: ds_puts(s, "JPEG data could not be read"); break;
    }
}

static void ds_problem(ds *s, const sw_problem *p)
{
    const sw_u32 *v = p->v;
    switch (p->code) {
    case SW_P_TRUNC_PREAMBLE: ds_puts(s, "truncated preamble"); break;
    case SW_P_BAD_MAGIC: ds_puts(s, "bad magic: the peer is not a Splitweb peer, connection closed"); break;
    case SW_P_TRUNC_REASON: ds_puts(s, "truncated refusal reason"); break;
    case SW_P_UNKNOWN_STATUS: ds_fmt(s, "unknown preamble status %lu", (unsigned long)v[0]); break;
    case SW_P_AFTER_REFUSAL:
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " bytes after a refusing preamble");
        break;
    case SW_P_VERSION_NOT_OFFERED:
        ds_fmt(s, "server accepted version %lu.%lu, which this client did not offer",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_TRUNC_HEADER:
        ds_puts(s, "truncated frame header at offset ");
        ds_wide(s, v[0], v[1]);
        break;
    case SW_P_TOO_LARGE:
        ds_puts(s, "frame at offset ");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " is ");
        ds_wide(s, v[2], v[3]);
        ds_fmt(s, " bytes, above max_message %lu: MESSAGE_TOO_LARGE, connection closed",
               (unsigned long)v[4]);
        break;
    case SW_P_TRUNC_FRAME:
        ds_puts(s, "truncated frame at offset ");
        ds_wide(s, v[0], v[1]);
        ds_fmt(s, ": %lu bytes announced, %lu present", (unsigned long)v[2], (unsigned long)v[3]);
        break;
    case SW_P_UNPROCESSED:
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " bytes after the failure were not processed");
        break;
    case SW_P_ENDS_IN_DOCUMENT: ds_puts(s, "stream ends inside a document"); break;
    case SW_P_NOMEM: ds_fmt(s, "out of memory buffering %lu bytes", (unsigned long)v[0]); break;
    case SW_P_UNKNOWN_CRITICAL:
        ds_puts(s, "unknown message: UNSUPPORTED_MESSAGE, connection closed");
        break;
    case SW_P_WRONG_DIRECTION:
        ds_fmt(s, "%s is not valid in direction s2c: PROTOCOL_VIOLATION, connection closed",
               op_name((unsigned)v[0]));
        break;
    case SW_P_SHORT:
        ds_fmt(s, "payload too short: need %lu bytes at offset %lu, have %lu: "
               "PROTOCOL_VIOLATION, connection closed",
               (unsigned long)v[0], (unsigned long)v[1], (unsigned long)v[2]);
        break;
    case SW_P_TLV_HEADER_TRUNC:
        ds_fmt(s, "TLV header truncated at offset %lu: PROTOCOL_VIOLATION, connection closed",
               (unsigned long)v[0]);
        break;
    case SW_P_TLV_OVERRUN:
        ds_fmt(s, "TLV 0x%04lx at offset %lu has length %lu, only %lu bytes left: "
               "PROTOCOL_VIOLATION, connection closed", (unsigned long)v[0],
               (unsigned long)v[1], (unsigned long)v[2], (unsigned long)v[3]);
        break;
    case SW_P_RESERVED_BYTE: ds_puts(s, "reserved byte is not 0"); break;
    case SW_P_COLOR_RESERVED: ds_puts(s, "color reserved byte is not 0"); break;
    case SW_P_BORDER_RESERVED: ds_puts(s, "border reserved byte is not 0"); break;
    case SW_P_TRAILING: ds_fmt(s, "%lu trailing bytes in payload", (unsigned long)v[0]); break;
    case SW_P_AFTER_FATAL: ds_puts(s, "frame after a fatal error (the connection is closed)"); break;
    case SW_P_FIRST_NOT_ACK: ds_puts(s, "first frame must be HELLO_ACK or a fatal ERROR"); break;
    case SW_P_ACK_AFTER_HANDSHAKE: ds_puts(s, "HELLO_ACK after the handshake"); break;
    case SW_P_OUTSIDE_DOCUMENT: ds_puts(s, "object or resource outside a document"); break;
    case SW_P_TLV_INVALID_TYPE: ds_fmt(s, "TLV type 0x%04lx is invalid", (unsigned long)v[0]); break;
    case SW_P_TLV_REPEATED: ds_fmt(s, "TLV %s appears more than once", TLV_NAMES[v[0]]); break;
    case SW_P_TLV_NOT_ALLOWED: ds_fmt(s, "TLV %s is not valid in HELLO_ACK", TLV_NAMES[v[0]]); break;
    case SW_P_TLV_SHORT:
        ds_fmt(s, "TLV %s too short: need %lu bytes at offset %lu, have %lu", TLV_NAMES[v[0]],
               (unsigned long)v[1], (unsigned long)v[2], (unsigned long)v[3]);
        break;
    case SW_P_TLV_BAD_TABLE:
        ds_fmt(s, "FONT strike %lu: unknown advance table type %lu",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_ACK_MAX_MESSAGE: ds_puts(s, "max_message below 8192"); break;
    case SW_P_ACK_PING_INTERVAL: ds_puts(s, "ping_interval must be at least 1"); break;
    case SW_P_ACK_CHARSET:
        ds_fmt(s, "session charset %lu is not defined", (unsigned long)v[0]);
        break;
    case SW_P_ACK_FORMAT_NOT_OFFERED:
        ds_puts(s, "session pixel format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " was not offered by the client");
        break;
    case SW_P_ACK_PIXEL_FORMAT:
        ds_puts(s, "session pixel format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " is not a defined pixel format");
        break;
    case SW_P_FEATURE_RANGE:
        ds_fmt(s, "feature %lu is %s", (unsigned long)v[0],
               range_kind(v[0], 0x6FFF, 0x7000, 0x7FFF, 0x8000, 0xFFFE, 0));
        break;
    case SW_P_ERROR_UNKNOWN_CODE:
        ds_fmt(s, "error code %lu is not defined (handled as fatal=%lu)",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_ERROR_SENDER: ds_fmt(s, "%s is not sent by the server", ERROR_NAMES[v[0]]); break;
    case SW_P_ERROR_FATAL_MISMATCH:
        ds_fmt(s, "%s must have fatal=%lu", ERROR_NAMES[v[0]], (unsigned long)v[1]);
        break;
    case SW_P_ERROR_FATAL_VALUE: ds_puts(s, "fatal must be 0 or 1"); break;
    case SW_P_ERROR_INSIDE_DOCUMENT: ds_puts(s, "non-fatal ERROR inside a document"); break;
    case SW_P_STR_INVALID_UTF8:
        ds_fmt(s, "%s: invalid utf-8 at byte %lu", field_name(v[0]), (unsigned long)v[1]);
        break;
    case SW_P_STR_FORBIDDEN_CHAR:
        ds_fmt(s, "%s: forbidden character U+%04lX", field_name(v[0]), (unsigned long)v[1]);
        break;
    case SW_P_STR_UNDEFINED_BYTE:
        ds_fmt(s, "%s: byte 0x%02lx is undefined in ", field_name(v[0]), (unsigned long)v[1]);
        ds_charset_name(s, v[2]);
        break;
    case SW_P_STR_FORBIDDEN_BYTE:
        ds_fmt(s, "%s: forbidden byte 0x%02lx", field_name(v[0]), (unsigned long)v[1]);
        break;
    case SW_P_BEGIN_INSIDE_DOCUMENT: ds_puts(s, "BEGIN_DOCUMENT inside a document"); break;
    case SW_P_REVISION_NOT_INCREASING:
        ds_fmt(s, "revision %lu does not increase (previous %lu)",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_DOC_FLAGS: ds_puts(s, "undefined BEGIN_DOCUMENT flags set"); break;
    case SW_P_DOC_NEGATIVE_SIZE: ds_puts(s, "negative document size"); break;
    case SW_P_DOC_WIDER_THAN_VIEWPORT: ds_puts(s, "document wider than the viewport"); break;
    case SW_P_DOC_OVER_BUDGET:
        ds_fmt(s, "document cost %lu exceeds document_budget %lu: the client answers "
               "DOCUMENT_OVERFLOW", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_URL_NOT_ASCII: ds_puts(s, "url is not printable ascii"); break;
    case SW_P_END_WITHOUT_BEGIN: ds_puts(s, "END_DOCUMENT without BEGIN_DOCUMENT"); break;
    case SW_P_END_REVISION:
        ds_fmt(s, "revision %lu does not match BEGIN_DOCUMENT %lu",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_END_OBJECT_COUNT:
        ds_fmt(s, "object_count %lu but %lu objects were sent",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_END_COST:
        ds_puts(s, "objects cost ");
        ds_wide(s, v[0], v[1]);
        ds_fmt(s, " but BEGIN_DOCUMENT announced %lu", (unsigned long)v[2]);
        break;
    case SW_P_FONT_ID_RANGE: ds_fmt(s, "font_id %lu outside 1-64", (unsigned long)v[0]); break;
    case SW_P_FONT_SIZE: ds_puts(s, "font size must be positive"); break;
    case SW_P_FONT_DECORATION: ds_puts(s, "undefined decoration bits set"); break;
    case SW_P_IMAGE_ID_ZERO: ds_puts(s, "image_id 0 is invalid"); break;
    case SW_P_IMAGE_ZERO_SIZE: ds_puts(s, "image has zero width or height"); break;
    case SW_P_IMAGE_NOT_SESSION_FORMAT:
        ds_puts(s, "format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " is not the session pixel format ");
        ds_format_name(s, v[1]);
        break;
    case SW_P_IMAGE_FORMAT_UNDEFINED:
        ds_puts(s, "pixel format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " is not a defined pixel format: image not registered");
        break;
    case SW_P_IMAGE_DATA_SIZE:
        ds_fmt(s, "decoded_size %lu != stride*height ", (unsigned long)v[0]);
        ds_wide(s, v[1], v[2]);
        break;
    case SW_P_RESERVED_FIELD: ds_puts(s, "reserved field is not 0"); break;
    case SW_P_IMAGE_ID_NOT_ABOVE:
        ds_fmt(s, "image_id %lu is not above the highest image_id so far (%lu)",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_IMAGE_CODEC_UNDEFINED:
        ds_puts(s, "codec ");
        ds_codec_name(s, v[0]);
        ds_puts(s, " is not defined");
        break;
    case SW_P_IMAGE_CODEC_FEATURE:
        ds_puts(s, "codec ");
        ds_codec_name(s, v[0]);
        ds_puts(s, " without the ");
        ds_feature_name(s, v[1]);
        ds_puts(s, " feature");
        break;
    case SW_P_IMAGE_JPEG_MASK:
        ds_puts(s, "JPEG for the mask format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " (masks are lossless)");
        break;
    case SW_P_IMAGE_JPEG_WIDTH:
        ds_fmt(s, "JPEG width %lu above 4096", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_RAW_SIZE:
        ds_fmt(s, "RAW encoded_size %lu != decoded_size %lu", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_IMAGE_DEFLATE_SMALL:
        ds_fmt(s, "DEFLATE encoded_size %lu below 7", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_JPEG_SMALL:
        ds_fmt(s, "JPEG encoded_size %lu below 136", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_MAX_ENCODED:
        ds_fmt(s, "encoded_size %lu above max_encoded %lu", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_IMAGE_MAX_DECODED:
        ds_puts(s, "decoded_cost ");
        ds_wide(s, v[0], v[1]);
        ds_fmt(s, " above max_decoded %lu", (unsigned long)v[2]);
        break;
    case SW_P_PLACEHOLDER_REASON:
        ds_fmt(s, "placeholder reason %lu is not defined", (unsigned long)v[0]);
        break;
    case SW_P_PLACEHOLDER_EMPTY: ds_puts(s, "placeholder dest is empty"); break;
    case SW_P_IMAGE_EMPTY_CHUNK: ds_puts(s, "empty IMAGE_DATA chunk"); break;
    case SW_P_IMAGE_MASK_FEATURE:
        ds_puts(s, "format ");
        ds_format_name(s, v[0]);
        ds_puts(s, " without the ");
        ds_feature_name(s, v[1]);
        ds_puts(s, " feature");
        break;
    case SW_P_OBJECT_ID_ZERO: ds_puts(s, "object_id 0 is invalid"); break;
    case SW_P_HEADER_FLAGS: ds_puts(s, "undefined header_flags set"); break;
    case SW_P_PAINT_ORDER:
        ds_fmt(s, "paint_order %lu < previous %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_NEGATIVE_RECT: ds_fmt(s, "%s has negative size", field_name(v[0])); break;
    case SW_P_RECT_FLAGS: ds_puts(s, "undefined RECT flags set"); break;
    case SW_P_BORDER_STYLE: ds_puts(s, "unknown border style"); break;
    case SW_P_TEXT_FLAGS: ds_puts(s, "undefined TEXT flags set"); break;
    case SW_P_TEXT_EMPTY: ds_puts(s, "empty text run"); break;
    case SW_P_TEXT_COUNT_BYTES:
        ds_fmt(s, "char_count %lu != byte_count %lu in a single-byte charset",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_TEXT_COUNT_CHARS:
        ds_fmt(s, "char_count %lu but the text has %lu characters",
               (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_TEXT_IMPLICIT_FEATURE:
        ds_puts(s, "IMPLICIT used without the IMPLICIT_ADVANCES feature");
        break;
    case SW_P_REGION_KIND:
        ds_fmt(s, "region kind %lu is %s", (unsigned long)v[0], v[0] ? "reserved" : "invalid");
        break;
    case SW_P_REGION_ACTION:
        ds_fmt(s, "region action %lu is %s", (unsigned long)v[0], v[0] ? "reserved" : "invalid");
        break;
    case SW_P_REGION_ACTION_KIND:
        ds_fmt(s, "action %s does not match kind %s", v[0] == 1 ? "REMOTE_CLICK" : "TEXT_ENTRY",
               REGION_KINDS[v[1]]);
        break;
    case SW_P_REGION_FLAGS: ds_fmt(s, "undefined %s region flags set", REGION_KINDS[v[0]]); break;
    case SW_P_REGION_TEXT_KIND: ds_fmt(s, "text must be empty for %s", REGION_KINDS[v[0]]); break;
    case SW_P_REGION_TEXT_LONG: ds_puts(s, "text longer than 1024 bytes"); break;
    case SW_P_REGION_PASSWORD_VALUE: ds_puts(s, "PASSWORD region with a value"); break;
    case SW_P_REGION_TEXT_ASCII: ds_puts(s, "text is not printable ascii"); break;
    case SW_P_REGION_TARGET_ZERO: ds_puts(s, "target_node 0 with INTERACTION"); break;
    case SW_P_REGION_FEATURE:
        if (v[0] >= 1 && v[0] <= 5)
            ds_fmt(s, "%s region without INTERACTION", REGION_KINDS[v[0]]);
        else
            ds_fmt(s, "kind %lu region without INTERACTION", (unsigned long)v[0]);
        break;
    case SW_P_REGION_VALUES_TOTAL:
        ds_puts(s, "TEXT_INPUT values of the document exceed 16384 bytes");
        break;
    case SW_P_LINE_BREAK:
        ds_fmt(s, "%s: %s", field_name(v[0]), v[1] == SW_LB_NOT_MULTILINE ? "line break without MULTILINE"
               : v[1] == SW_LB_LF_WITHOUT_CR ? "LF without CR" : "CR without LF");
        break;
    case SW_P_SAME_PAGE_FEATURE: ds_puts(s, "SAME_PAGE without INTERACTION"); break;
    case SW_P_SAME_PAGE_FIRST: ds_puts(s, "SAME_PAGE on the first document of the session"); break;
    case SW_P_RESTORE_FEATURE: ds_puts(s, "RESTORE without INTERACTION"); break;
    case SW_P_RESTORE_OUTSIDE: ds_puts(s, "RESTORE outside a document"); break;
    case SW_P_RESTORE_REVISION:
        ds_fmt(s, "RESTORE for revision %lu inside document %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_RESTORE_NOT_SAME_PAGE: ds_puts(s, "RESTORE in a document without SAME_PAGE"); break;
    case SW_P_RESTORE_POSITION: ds_puts(s, "RESTORE with a non-zero position"); break;
    case SW_P_RESTORE_URL: ds_puts(s, "RESTORE with flags or a url"); break;
    case SW_P_RESULT_INSIDE_DOCUMENT: ds_puts(s, "INTERACTION_RESULT inside a document"); break;
    case SW_P_RESULT_OUTCOME: ds_fmt(s, "outcome %lu is reserved", (unsigned long)v[0]); break;
    case SW_P_RESULT_FLAGS: ds_puts(s, "undefined INTERACTION_RESULT flags set"); break;
    case SW_P_RESULT_NOT_SUBMITTED:
        ds_fmt(s, "NOT_SUBMITTED with %s, which was not dispatched", OUTCOMES[v[0]]);
        break;
    case SW_P_SEQ_ZERO: ds_puts(s, "seq 0 is invalid"); break;
    case SW_P_SEQ_NOT_INCREASING:
        ds_fmt(s, "seq %lu is not greater than the previous %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_RESULT_REVISION:
        ds_fmt(s, "revision %lu is not the latest completed document (%lu)", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_RESULT_REFRESH_NO_DOC:
        ds_puts(s, "REFRESHED without a document since the previous result");
        break;
    case SW_P_RESULT_REFRESH_NOT_SAME: ds_puts(s, "REFRESHED after a document without SAME_PAGE"); break;
    case SW_P_RESULT_NAVIGATED:
        ds_puts(s, "NAVIGATED without a document or a FRAGMENT since the previous result");
        break;
    case SW_P_LAYER_PARENT: ds_puts(s, "LAYER must have parent_id 0"); break;
    case SW_P_LAYER_MODE: ds_fmt(s, "unknown layer mode %lu", (unsigned long)v[0]); break;
    case SW_P_LAYER_FIXED_VALUES:
        ds_puts(s, "FIXED layer must have sticky_top = limit_bottom = 0");
        break;
    case SW_P_LAYER_STICKY_FEATURE:
        ds_puts(s, "STICKY layer without the STICKY_LAYERS feature");
        break;
    case SW_P_SEMANTIC_FEATURE:
        ds_puts(s, "SEMANTIC_TEXT without the SEMANTIC_TEXT feature");
        break;
    case SW_P_SEMANTIC_FLAGS: ds_puts(s, "undefined SEMANTIC_TEXT flags set"); break;
    case SW_P_MASK_DEST_RANGE: ds_puts(s, "dest ends outside the fx range"); break;
    case SW_P_FEATURE_REPEATED:
        ds_puts(s, "feature ");
        ds_feature_name(s, v[0]);
        ds_puts(s, " listed twice");
        break;
    case SW_P_FEATURE_REQUIRES:
        ds_puts(s, "feature ");
        ds_feature_name(s, v[0]);
        ds_puts(s, " without ");
        ds_feature_name(s, v[1]);
        ds_puts(s, ", which it requires");
        break;
    case SW_P_TLV_UNDEFINED:
        ds_fmt(s, "TLV type 0x%04lx is not defined", (unsigned long)v[0]);
        break;
    case SW_P_TLV_EXTRA:
        ds_fmt(s, "TLV %s has %lu bytes after its fields", TLV_NAMES[v[0]], (unsigned long)v[1]);
        break;
    case SW_P_UNIMPLEMENTED_MESSAGE:
        ds_fmt(s, "%s without the ", op_name((unsigned)v[0]));
        ds_feature_name(s, v[1]);
        ds_puts(s, " feature: PROTOCOL_VIOLATION, connection closed");
        break;
    case SW_P_FEATURE_NOT_OFFERED:
        ds_puts(s, "feature ");
        ds_feature_name(s, v[0]);
        ds_puts(s, " enabled but not offered by the client");
        break;
    case SW_P_FEATURE_MISSING:
        ds_fmt(s, "%s without the ", op_name((unsigned)v[0]));
        ds_feature_name(s, v[1]);
        ds_puts(s, " feature");
        break;
    case SW_P_DL_IN_DOCUMENT: ds_puts(s, "download message inside a document"); break;
    case SW_P_DL_ID_ZERO: ds_puts(s, "download_id 0 is invalid"); break;
    case SW_P_DL_ID_NOT_INCREASING:
        ds_fmt(s, "download_id %lu does not increase (previous %lu)", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_DL_OFFER_FLAGS: ds_puts(s, "undefined DOWNLOAD_OFFER flags set"); break;
    case SW_P_DL_SIZE_UNKNOWN: ds_puts(s, "size must be 0 without SIZE_KNOWN"); break;
    case SW_P_DL_FILENAME_LONG: ds_puts(s, "filename longer than 255 bytes"); break;
    case SW_P_DL_URL_LONG: ds_puts(s, "url longer than 1024 bytes"); break;
    case SW_P_DL_OFFER_OPEN:
        ds_fmt(s, "DOWNLOAD_OFFER while download %lu is open", (unsigned long)v[0]);
        break;
    case SW_P_DL_NONE: ds_fmt(s, "%s without an open download", op_name((unsigned)v[0])); break;
    case SW_P_DL_WRONG_ID:
        ds_fmt(s, "download_id %lu is not the open download %lu", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_DL_EMPTY: ds_puts(s, "empty DOWNLOAD_DATA chunk"); break;
    case SW_P_DL_OFFSET:
        ds_puts(s, "download offset ");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, ", expected ");
        ds_wide(s, v[2], v[3]);
        break;
    case SW_P_DL_CREDIT:
    case SW_P_DL_SIZE:
    case SW_P_DL_MAX_SIZE:
        ds_fmt(s, "download data beyond %s (", p->code == SW_P_DL_CREDIT ? "the credit"
               : p->code == SW_P_DL_SIZE ? "size" : "max_size");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " > ");
        ds_wide(s, v[2], v[3]);
        ds_puts(s, ")");
        break;
    case SW_P_DL_MESSAGE_LONG: ds_puts(s, "message longer than 256 bytes"); break;
    case SW_P_DL_TOTAL:
        ds_puts(s, "total ");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " but ");
        ds_wide(s, v[2], v[3]);
        ds_puts(s, " bytes were sent");
        break;
    case SW_P_DL_COMPLETE_SIZE:
        ds_puts(s, "COMPLETE with total ");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " but size ");
        ds_wide(s, v[2], v[3]);
        break;
    /* SCROLL_TO (10.9) */
    case SW_P_SCROLL_NEGATIVE: ds_puts(s, "negative scroll position"); break;
    case SW_P_SCROLL_REASON: ds_fmt(s, "scroll reason %lu is reserved", (unsigned long)v[0]); break;
    case SW_P_SCROLL_FLAGS: ds_puts(s, "undefined SCROLL_TO flags set"); break;
    case SW_P_SCROLL_URL_LONG: ds_puts(s, "url longer than 1024 bytes"); break;
    case SW_P_SCROLL_INITIAL_OUTSIDE: ds_puts(s, "INITIAL outside a document"); break;
    case SW_P_SCROLL_INITIAL_REVISION:
        ds_fmt(s, "INITIAL for revision %lu inside document %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_SCROLL_INITIAL_TWICE: ds_puts(s, "second SCROLL_TO in one document"); break;
    case SW_P_SCROLL_INITIAL_URL: ds_puts(s, "INITIAL with URL_ONLY or a url"); break;
    case SW_P_SCROLL_FRAGMENT_INSIDE: ds_puts(s, "FRAGMENT inside a document"); break;
    /* session (2.5b) */
    case SW_P_FONT_REDEFINED:
        ds_fmt(s, "font_id %lu redefined in this session", (unsigned long)v[0]);
        break;
    case SW_P_FACE_UNDECLARED:
        ds_fmt(s, "face_id %lu was not declared by the client", (unsigned long)v[0]);
        break;
    case SW_P_STRIKE0_NOT_SCALABLE: ds_puts(s, "strike 0 needs a SCALABLE face"); break;
    case SW_P_STRIKE_UNDECLARED:
        ds_fmt(s, "strike %lu was not declared for face %lu", (unsigned long)v[0],
               (unsigned long)v[1]);
        break;
    case SW_P_FONT_UNDEFINED:
        ds_fmt(s, "font_id %lu not defined in this session", (unsigned long)v[0]);
        break;
    case SW_P_IMPLICIT_NO_TABLE:
        ds_puts(s, "IMPLICIT needs a matched strike with an advance table");
        break;
    case SW_P_CACHE_OVER:
        ds_puts(s, "image budget: ");
        ds_wide(s, v[0], v[1]);
        ds_puts(s, " + ");
        ds_wide(s, v[2], v[3]);
        ds_fmt(s, " > image_budget - decode_reserve %lu: the client refuses it with CACHE_OVERFLOW",
               (unsigned long)v[4]);
        break;
    case SW_P_IMAGE_COUNT:
        ds_fmt(s, "%lu images already registered (max_images %lu): the client refuses it with "
               "CACHE_OVERFLOW", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_DATA_UNREGISTERED:
        ds_fmt(s, "IMAGE_DATA for image %lu, which was never registered", (unsigned long)v[0]);
        break;
    case SW_P_DATA_STALE:
        ds_fmt(s, "IMAGE_DATA for image %lu, which is not registered (freed): the client ignores it",
               (unsigned long)v[0]);
        break;
    case SW_P_DATA_REFUSED:
        ds_fmt(s, "note: image %lu was refused: IMAGE_DATA ignored", (unsigned long)v[0]);
        break;
    case SW_P_DATA_COMPLETE:
        ds_fmt(s, "IMAGE_DATA for image %lu, which is already complete", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_AVAILABLE:
        ds_fmt(s, "image %lu complete: AVAILABLE", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_DECODED: {
        unsigned i;
        const char *hex = "?";
        for (i = 0; i < DEC_HASHES; i++)
            if (dec_hash[i].id == v[0] && dec_hash[i].hex[0])
                hex = dec_hash[i].hex;
        ds_fmt(s, "decoded: %lu bytes sha256=%s", (unsigned long)v[1], hex);
        break;
    }
    case SW_P_DEFLATE_DECODE:
        ds_fmt(s, "image %lu: DEFLATE decoding fails: ", (unsigned long)v[0]);
        switch (v[1]) {
        case SW_DR_ADLER: ds_puts(s, "the Adler-32 does not match"); break;
        case SW_DR_OVERRUN:
            ds_fmt(s, "the output exceeds decoded_size %lu", (unsigned long)v[3]);
            break;
        case SW_DR_TRUNCATED: ds_puts(s, "the stream is truncated (no end of stream)"); break;
        case SW_DR_TRAILING: ds_puts(s, "bytes follow the end of the stream"); break;
        case SW_DR_SHORT:
            ds_fmt(s, "the stream ends after %lu of %lu bytes", (unsigned long)v[2],
                   (unsigned long)v[3]);
            break;
        case SW_DR_UNREADABLE: ds_puts(s, "the data cannot be read"); break;
        default: ds_puts(s, "the data is invalid"); break;
        }
        ds_puts(s, ": FAILED, the client answers DECODE_FAILED");
        break;
    case SW_P_MASK_FAILED:
        ds_fmt(s, "note: mask %lu is FAILED: nothing drawn", (unsigned long)v[0]);
        break;
    case SW_P_DECODE_NOMEM:
        ds_fmt(s, "image %lu: checker out of memory, not decoded", (unsigned long)v[0]);
        break;
    case SW_P_ZLIB_HEADER:
        ds_fmt(s, "image %lu: ", (unsigned long)v[0]);
        switch (v[1]) {
        case SW_ZH_MISSING: ds_puts(s, "zlib header missing"); break;
        case SW_ZH_CM: ds_fmt(s, "zlib CM is %lu, not 8", (unsigned long)v[2]); break;
        case SW_ZH_CINFO: ds_fmt(s, "zlib CINFO is %lu, above 7", (unsigned long)v[2]); break;
        case SW_ZH_FCHECK:
            ds_puts(s, "zlib FCHECK does not make the header a multiple of 31");
            break;
        default: ds_puts(s, "zlib FDICT is set"); break;
        }
        break;
    case SW_P_JPEG_STRUCTURE:
        ds_fmt(s, "image %lu: ", (unsigned long)v[0]);
        ds_jpeg_problem(s, v[1], v[2], v[3], v[4], v[5]);
        break;
    case SW_P_JPEG_VALID:
        ds_fmt(s, "JPEG structure valid: %lu component(s), ", (unsigned long)v[1]);
        if (v[1] == 1)
            ds_puts(s, "grey");
        else
            ds_puts(s, v[2] == 1 && v[3] == 1 ? "YCbCr 4:4:4" : v[2] == 2 && v[3] == 1
                    ? "YCbCr 4:2:2" : v[2] == 2 && v[3] == 2 ? "YCbCr 4:2:0" : "YCbCr ?");
        break;
    case SW_P_IMAGE_INCOMPLETE_END:
        ds_fmt(s, "image %lu is incomplete at END_DOCUMENT", (unsigned long)v[0]);
        break;
    case SW_P_CHUNK_OFFSET:
        ds_fmt(s, "chunk offset %lu, expected %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_DATA_EXCEEDS:
        ds_puts(s, "image data exceeds encoded_size (");
        ds_wide(s, v[0], v[1]);
        ds_fmt(s, " > %lu)", (unsigned long)v[2]);
        break;
    case SW_P_PIXEL_PADDING:
        ds_fmt(s, "image %lu: padding not 0 in row %lu", (unsigned long)v[0], (unsigned long)v[1]);
        break;
    case SW_P_PIXEL_PAL8:
        ds_fmt(s, "image %lu: PAL8 index %lu at (%lu,%lu) outside the %lu-entry palette",
               (unsigned long)v[0], (unsigned long)v[1], (unsigned long)v[2],
               (unsigned long)v[3], (unsigned long)v[4]);
        break;
    case SW_P_PIXEL_RGB555:
        ds_fmt(s, "image %lu: RGB555 pixel (%lu,%lu) has bit 15 set", (unsigned long)v[0],
               (unsigned long)v[1], (unsigned long)v[2]);
        break;
    case SW_P_FREE_UNKNOWN:
        ds_fmt(s, "FREE_IMAGE for image %lu, which was never registered", (unsigned long)v[0]);
        break;
    case SW_P_FREE_STALE:
        ds_fmt(s, "FREE_IMAGE for image %lu, which is not registered (freed): the client ignores it",
               (unsigned long)v[0]);
        break;
    case SW_P_FREE_REFUSED:
        ds_fmt(s, "note: image %lu was refused: FREE_IMAGE ignored", (unsigned long)v[0]);
        break;
    case SW_P_FREE_REFERENCED:
        ds_fmt(s, v[1] ? "image %lu freed outside a document although the last document refers to it"
                       : "image %lu freed although the document being sent refers to it",
               (unsigned long)v[0]);
        break;
    case SW_P_DRAW_UNREGISTERED:
        ds_fmt(s, "image %lu is not registered: the client draws \"Image unavailable\"",
               (unsigned long)v[0]);
        break;
    case SW_P_DRAW_REFUSED:
        ds_fmt(s, "note: image %lu was refused: the client draws \"Image cache full\"",
               (unsigned long)v[0]);
        break;
    case SW_P_DRAW_FAILED:
        ds_fmt(s, "note: image %lu is FAILED: the client draws \"Image decoding failed\"",
               (unsigned long)v[0]);
        break;
    case SW_P_DRAW_INCOMPLETE:
        ds_fmt(s, "image %lu drawn before all its data arrived", (unsigned long)v[0]);
        break;
    case SW_P_DRAW_STRETCH:
        ds_puts(s, "dest size differs from the image size without IMAGE_STRETCH");
        break;
    case SW_P_OBJECT_ID_TWICE:
        ds_fmt(s, "object_id %lu used twice", (unsigned long)v[0]);
        break;
    case SW_P_PARENT_NOT_LAYER:
        ds_fmt(s, "parent_id %lu is not a LAYER sent earlier", (unsigned long)v[0]);
        break;
    case SW_P_VISUAL_UNKNOWN:
        ds_fmt(s, "visual_id %lu is not an object sent earlier", (unsigned long)v[0]);
        break;
    case SW_P_DRAW_IMAGE_MASK:
        ds_fmt(s, "image %lu is a mask: DRAW_IMAGE needs a pixel image", (unsigned long)v[0]);
        break;
    case SW_P_DRAW_MASK_PIXEL:
        ds_fmt(s, "image %lu is a pixel image: DRAW_MASK needs a mask", (unsigned long)v[0]);
        break;
    case SW_P_MASK_INCOMPLETE:
        ds_fmt(s, "mask %lu drawn before all its data arrived", (unsigned long)v[0]);
        break;
    case SW_P_MASK_SIZE:
        ds_puts(s, "dest size differs from the mask size (masks are never stretched)");
        break;
    case SW_P_MASK_MISSING:
        ds_fmt(s, "note: mask %lu not held: nothing drawn", (unsigned long)v[0]);
        break;
    case SW_P_IMAGE_NOMEM:
        ds_fmt(s, "image %lu cannot be stored: the client answers OUT_OF_MEMORY",
               (unsigned long)v[0]);
        break;
    case SW_P_DOC_NOMEM:
        ds_fmt(s, "document %lu cannot be stored completely: the client answers OUT_OF_MEMORY",
               (unsigned long)v[0]);
        break;
    default: ds_fmt(s, "problem %u", (unsigned)p->code); break;
    }
}

/* ------------------------------------------------------------------- TLVs */

typedef struct pair {
    sw_u32 cp;
    sw_u16 adv;
} pair;

static void ds_strike(ds *s, const sw_strike *k)
{
    unsigned long i, count = 0;
    ds_fmt(s, "    strike %u: ascent=", (unsigned)k->size);
    ds_fx(s, k->ascent);
    ds_puts(s, " descent=");
    ds_fx(s, k->descent);
    if (k->table == 0) {
        ds_puts(s, " advances=none\n");
        return;
    }
    if (k->table == 1) {
        for (i = 0; i < 256; i++)
            if (sw_get_u16(k->data + 2 * i) != 0xFFFF)
                count++;
        ds_fmt(s, " advances=single-byte, %lu glyphs: ", count);
        count = 0;
        for (i = 0; i < 256; i++) {
            sw_u16 a = sw_get_u16(k->data + 2 * i);
            if (a == 0xFFFF)
                continue;
            if (count++)
                ds_puts(s, " ");
            ds_fmt(s, "0x%02lx=", i);
            ds_fx(s, a);
        }
        ds_puts(s, "\n");
        return;
    }
    {
        /* a dictionary in the reference: the last of equal code points wins */
        pair *v = (pair *)malloc((k->entries ? k->entries : 1) * sizeof(pair));
        unsigned long n = 0, j;
        if (!v) {
            s->oom = 1;
            return;
        }
        for (i = 0; i < k->entries; i++) {
            v[i].cp = sw_get_u32(k->data + 6 * i);
            v[i].adv = sw_get_u16(k->data + 6 * i + 4);
        }
        /* stable "last wins": sort indexes by code point, keep the last */
        for (i = 1; i < k->entries; i++) {
            pair t = v[i];
            j = i;
            while (j > 0 && v[j - 1].cp > t.cp) {
                v[j] = v[j - 1];
                j--;
            }
            v[j] = t;
        }
        for (i = 0; i < k->entries; i++)
            if (i + 1 == k->entries || v[i + 1].cp != v[i].cp)
                v[n++] = v[i];
        ds_fmt(s, " advances=sparse, %lu glyphs: ", n);
        for (i = 0; i < n; i++) {
            if (i)
                ds_puts(s, " ");
            ds_fmt(s, "U+%04lX=", (unsigned long)v[i].cp);
            ds_fx(s, v[i].adv);
        }
        ds_puts(s, "\n");
        free(v);
    }
}

static void ds_tlv(ds *s, sw_u16 t, const sw_u8 *val, sw_u32 n)
{
    sw_tlv_value v;
    sw_problem err;
    unsigned long i;
    const char *name = (t >= 1 && t <= 8) ? TLV_NAMES[t] : 0;
    ds_fmt(s, "  tlv %s (0x%04x) len=%lu", name ? name : "UNKNOWN", (unsigned)t, (unsigned long)n);
    if (!name) {
        int ignored = t >= 0x7000 && t <= 0xFFFE;   /* platform-specific, experimental */
        ds_fmt(s, ": %s%s\n", (t == 0 || t == 0xFFFF) ? "invalid"
               : range_kind(t, 0x6FFF, 0x7000, 0x7FFF, 0x8000, 0xFFFE, 0),
               ignored ? ", ignored" : "");
        return;
    }
    if (!sw_tlv_parse(t, val, n, &v, &err)) {
        ds_puts(s, ": not decoded\n");
        return;
    }
    ds_puts(s, "\n");
    switch (t) {
    case SW_TLV_VIEWPORT:
        ds_fmt(s, "    size: %ux%u\n", (unsigned)v.u.viewport.width, (unsigned)v.u.viewport.height);
        break;
    case SW_TLV_PIXEL_FORMATS:
        ds_puts(s, "    formats: [");
        for (i = 0; i < v.u.pixel_formats.count; i++) {
            if (i)
                ds_puts(s, ", ");
            ds_format_name(s, v.u.pixel_formats.formats[i]);
        }
        ds_puts(s, "]\n");
        break;
    case SW_TLV_PALETTE: {
        const sw_u8 *c = v.u.palette.rgb;
        unsigned long k = v.u.palette.count;
        ds_fmt(s, "    colors: %lu entries", k);
        if (k)
            ds_fmt(s, ", [0]=(%u,%u,%u) [%lu]=(%u,%u,%u)", c[0], c[1], c[2], k - 1,
                   c[3 * (k - 1)], c[3 * (k - 1) + 1], c[3 * (k - 1) + 2]);
        ds_puts(s, "\n");
        break;
    }
    case SW_TLV_CHARSETS:
        ds_puts(s, "    charsets: [");
        for (i = 0; i < v.u.charsets.count; i++) {
            if (i)
                ds_puts(s, ", ");
            ds_charset_name(s, sw_get_u16(v.u.charsets.raw + 2 * i));
        }
        ds_puts(s, "]\n");
        break;
    case SW_TLV_LIMITS:
        ds_fmt(s, "    max_message: %lu\n", (unsigned long)v.u.limits.max_message);
        if (v.u.limits.document_budget)
            ds_fmt(s, "    document_budget: %lu\n", (unsigned long)v.u.limits.document_budget);
        else
            ds_puts(s, "    document_budget: none\n");
        ds_fmt(s, "    max_images: %lu\n    image_budget: %lu\n    decode_reserve: %lu\n"
               "    max_encoded: %lu\n    max_decoded: %lu\n",
               (unsigned long)v.u.limits.max_images, (unsigned long)v.u.limits.image_budget,
               (unsigned long)v.u.limits.decode_reserve, (unsigned long)v.u.limits.max_encoded,
               (unsigned long)v.u.limits.max_decoded);
        break;
    case SW_TLV_FONT: {
        const sw_u8 *p = v.u.font.strikes;
        sw_strike k;
        ds_fmt(s, "    face_id: %u\n    family: ", (unsigned)v.u.font.face_id);
        ds_q(s, v.u.font.family.p, v.u.font.family.n, 0);
        ds_puts(s, "\n    style: ");
        ds_bits(s, v.u.font.style, FONT_STYLE, 2);
        ds_puts(s, "\n    flags: ");
        ds_bits(s, v.u.font.flags, SCALABLE, 1);
        ds_puts(s, "\n    charset: ");
        ds_charset_name(s, v.u.font.charset);
        ds_puts(s, "\n");
        for (i = 0; i < v.u.font.strike_count; i++) {
            p = sw_font_strike_next(p, &k);
            ds_strike(s, &k);
        }
        break;
    }
    case SW_TLV_PEER_INFO:
        ds_puts(s, "    name: ");
        ds_q(s, v.u.peer_info.name.p, v.u.peer_info.name.n, 0);
        ds_puts(s, "\n    platform: ");
        ds_q(s, v.u.peer_info.platform.p, v.u.peer_info.platform.n, 0);
        ds_puts(s, "\n");
        break;
    case SW_TLV_FEATURES:
        ds_puts(s, "    features: [");
        for (i = 0; i < v.u.features.count; i++) {
            if (i)
                ds_puts(s, ", ");
            ds_feature_name(s, sw_get_u16(v.u.features.raw + 2 * i));
        }
        ds_puts(s, "]\n");
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------- messages */

static void ds_header(ds *s, const sw_obj_header *h)
{
    ds_fmt(s, "  object_id: %lu\n  parent_id: %lu\n  paint_order: %lu\n  clip: ",
           (unsigned long)h->object_id, (unsigned long)h->parent_id,
           (unsigned long)h->paint_order);
    if (h->has_clip)
        ds_rect(s, &h->clip);
    else
        ds_puts(s, "none");
    ds_puts(s, "\n");
}

static void ds_line_fx(ds *s, const char *name, sw_i32 v)
{
    ds_fmt(s, "  %s: ", name);
    ds_fx(s, v);
    ds_puts(s, "\n");
}

static void ds_line_rect(ds *s, const char *name, const sw_rect *r)
{
    ds_fmt(s, "  %s: ", name);
    ds_rect(s, r);
    ds_puts(s, "\n");
}

static void ds_line_str(ds *s, const char *name, const sw_str *v, unsigned cs)
{
    ds_fmt(s, "  %s: ", name);
    ds_q(s, v->p, v->n, cs);
    ds_puts(s, "\n");
}

static void ds_text(ds *s, const sw_msg_text *t, unsigned cs)
{
    unsigned long i;
    s64 o, prev, cur;
    ds_puts(s, "  flags: ");
    ds_bits(s, t->flags, TEXT_FLAGS, 2);
    ds_fmt(s, "\n  char_count: %u\n", (unsigned)t->char_count);
    ds_line_str(s, "text", &t->text, cs);
    if (t->flags & 1) {
        ds_puts(s, "  advances: implicit\n");
        return;
    }
    ds_puts(s, "  advances: [");
    for (i = 0; i < t->char_count; i++) {
        if (i)
            ds_puts(s, ", ");
        ds_fx(s, sw_text_advance(t, (sw_u16)i));
    }
    ds_puts(s, "]\n  device: x=");
    o = s64_from(t->x);
    prev = s64_round(o);
    ds_s64(s, prev);
    ds_fmt(s, " y=%ld dx=[", (long)sw_fx_round(t->baseline));
    for (i = 0; i < t->char_count; i++) {
        o = s64_add(o, s64_from(sw_text_advance(t, (sw_u16)i)));
        cur = s64_round(o);
        if (i)
            ds_puts(s, ", ");
        ds_s64(s, s64_add(cur, s64_neg(prev)));
        prev = cur;
    }
    ds_puts(s, "]\n");
}

static void ds_message(ds *s, const sw_message *m, unsigned charset, const sw_u8 *data16,
                       unsigned long data_len)
{
    unsigned cs = quote_cs(charset);
    int i;
    switch (m->op) {
    case SW_OP_PING:
    case SW_OP_PONG:
        ds_fmt(s, "  token: %lu\n", (unsigned long)m->u.token);
        break;
    case SW_OP_HELLO_ACK: {
        const sw_msg_hello_ack *a = &m->u.hello_ack;
        sw_tlv_iter it;
        sw_u16 t;
        const sw_u8 *v;
        sw_u32 n;
        ds_fmt(s, "  session_id: %lu\n  max_message: %lu\n  ping_interval: %u\n  charset: ",
               (unsigned long)a->session_id, (unsigned long)a->max_message,
               (unsigned)a->ping_interval);
        ds_charset_name(s, a->charset);
        ds_puts(s, "\n  pixel_format: ");
        ds_format_name(s, a->pixel_format);
        ds_puts(s, "\n");
        sw_tlv_begin(&it, a->tlvs, a->tlvs_len);
        while (sw_tlv_next(&it, &t, &v, &n))
            ds_tlv(s, t, v, n);
        break;
    }
    case SW_OP_BEGIN_DOCUMENT: {
        const sw_msg_begin *b = &m->u.begin;
        ds_fmt(s, "  revision: %lu\n", (unsigned long)b->revision);
        ds_line_fx(s, "width", b->width);
        ds_line_fx(s, "height", b->height);
        ds_puts(s, "  background: ");
        ds_color(s, &b->background);
        ds_puts(s, "\n  flags: ");
        ds_bits_all(s, b->flags, DOC_FLAGS, 3);
        ds_fmt(s, "\n  cost: %lu\n", (unsigned long)b->cost);
        ds_line_str(s, "url", &b->url, 0);
        ds_line_str(s, "title", &b->title, cs);
        break;
    }
    case SW_OP_END_DOCUMENT:
        ds_fmt(s, "  revision: %lu\n  object_count: %lu\n  build_ms: %lu\n",
               (unsigned long)m->u.end.revision, (unsigned long)m->u.end.object_count,
               (unsigned long)m->u.end.build_ms);
        break;
    case SW_OP_ERROR: {
        const sw_msg_error *e = &m->u.error;
        ds_fmt(s, "  code: %s (%u)\n  fatal: %s\n  subject: %lu\n",
               (e->code >= 1 && e->code <= 13) ? ERROR_NAMES[e->code] : "UNKNOWN",
               (unsigned)e->code, e->fatal ? "yes" : "no", (unsigned long)e->subject);
        ds_line_str(s, "message", &e->message, 0);
        break;
    }
    case SW_OP_RECT: {
        const sw_msg_rect *r = &m->u.rect;
        ds_header(s, &r->h);
        ds_line_rect(s, "bounds", &r->bounds);
        ds_puts(s, "  fill: ");
        if (r->flags & 1)
            ds_color(s, &r->fill);
        else
            ds_puts(s, "none");
        ds_puts(s, "\n");
        for (i = 0; i < 4; i++) {
            const sw_border *b = &r->borders[i];
            ds_fmt(s, "  border_%s: ", SIDES[i]);
            if (b->width == 0 || b->style == 0) {
                ds_puts(s, "none");
            } else {
                ds_fx(s, b->width);
                if (b->style <= 3)
                    ds_fmt(s, " %s ", BORDER_STYLES[b->style]);
                else
                    ds_fmt(s, " style%u ", (unsigned)b->style);
                ds_color(s, &b->color);
            }
            ds_puts(s, "\n");
        }
        break;
    }
    case SW_OP_TEXT: {
        const sw_msg_text *t = &m->u.text;
        ds_header(s, &t->h);
        ds_fmt(s, "  font_id: %u\n  color: ", (unsigned)t->font_id);
        ds_color(s, &t->color);
        ds_puts(s, "\n");
        ds_line_fx(s, "x", t->x);
        ds_line_fx(s, "baseline", t->baseline);
        ds_text(s, t, cs);
        break;
    }
    case SW_OP_DRAW_IMAGE:
        ds_header(s, &m->u.draw_image.h);
        ds_fmt(s, "  image_id: %lu\n", (unsigned long)m->u.draw_image.image_id);
        ds_line_rect(s, "dest", &m->u.draw_image.dest);
        break;
    case SW_OP_DRAW_MASK:
        ds_header(s, &m->u.draw_mask.h);
        ds_fmt(s, "  image_id: %lu\n  color: ", (unsigned long)m->u.draw_mask.image_id);
        ds_color(s, &m->u.draw_mask.color);
        ds_puts(s, "\n");
        ds_line_rect(s, "dest", &m->u.draw_mask.dest);
        break;
    case SW_OP_IMAGE_PLACEHOLDER: {
        const sw_msg_placeholder *g = &m->u.placeholder;
        ds_header(s, &g->h);
        ds_line_rect(s, "dest", &g->dest);
        if (g->reason >= 1 && g->reason <= 4)
            ds_fmt(s, "  reason: %s\n", PH_REASONS[g->reason][0]);
        else if (g->reason)
            ds_fmt(s, "  reason: RESERVED(%u)\n", (unsigned)g->reason);
        else
            ds_puts(s, "  reason: INVALID(0)\n");
        break;
    }
    case SW_OP_INTERACTIVE_REGION: {
        const sw_msg_region *g = &m->u.region;
        ds_header(s, &g->h);
        ds_line_rect(s, "bounds", &g->bounds);
        ds_puts(s, "  kind: ");
        if (g->kind >= 1 && g->kind <= 5)
            ds_puts(s, REGION_KINDS[g->kind]);
        else if (g->kind)
            ds_fmt(s, "RESERVED(%u)", (unsigned)g->kind);
        else
            ds_puts(s, "INVALID(0)");
        ds_puts(s, "\n  action: ");
        if (g->action == 1)
            ds_puts(s, "REMOTE_CLICK");
        else if (g->action == 2)
            ds_puts(s, "TEXT_ENTRY");
        else if (g->action)
            ds_fmt(s, "RESERVED(%u)", (unsigned)g->action);
        else
            ds_puts(s, "INVALID(0)");
        ds_puts(s, "\n  flags: ");
        if (g->kind == SW_RK_BUTTON)
            ds_bits_all(s, g->flags, RF_BUTTON, 1);
        else if (g->kind == SW_RK_TEXT_INPUT)
            ds_bits_all(s, g->flags, RF_TEXT_INPUT, 4);
        else if (g->kind == SW_RK_CHECKBOX)
            ds_bits_all(s, g->flags, RF_CHECKBOX, 2);
        else
            ds_bits_all(s, g->flags, 0, 0);
        ds_fmt(s, "\n  target_node: %lu\n", (unsigned long)g->target_node);
        ds_line_str(s, "text", &g->text, g->kind == SW_RK_TEXT_INPUT ? cs : 0);
        break;
    }
    case SW_OP_LAYER: {
        const sw_msg_layer *l = &m->u.layer;
        ds_header(s, &l->h);
        ds_line_rect(s, "bounds", &l->bounds);
        if (l->mode == 1)
            ds_puts(s, "  mode: FIXED\n");
        else if (l->mode == 2)
            ds_puts(s, "  mode: STICKY\n");
        else
            ds_fmt(s, "  mode: UNKNOWN(%u)\n", (unsigned)l->mode);
        ds_line_fx(s, "sticky_top", l->sticky_top);
        ds_line_fx(s, "limit_bottom", l->limit_bottom);
        break;
    }
    case SW_OP_DEFINE_FONT: {
        const sw_msg_define_font *f = &m->u.define_font;
        ds_fmt(s, "  font_id: %u\n  face_id: %u\n", (unsigned)f->font_id, (unsigned)f->face_id);
        ds_line_fx(s, "size", f->size);
        if (f->strike)
            ds_fmt(s, "  strike: %u\n", (unsigned)f->strike);
        else
            ds_puts(s, "  strike: scalable\n");
        ds_puts(s, "  decoration: ");
        ds_bits(s, f->decoration, DECORATION, 2);
        ds_puts(s, "\n");
        break;
    }
    case SW_OP_REGISTER_IMAGE: {
        const sw_msg_register_image *g = &m->u.register_image;
        ds_fmt(s, "  image_id: %lu\n  width: %u\n  height: %u\n  format: ",
               (unsigned long)g->image_id, (unsigned)g->width, (unsigned)g->height);
        ds_format_name(s, g->format);
        ds_puts(s, "\n  codec: ");
        ds_codec_name(s, g->codec);
        ds_fmt(s, "\n  decoded_size: %lu\n  encoded_size: %lu\n", (unsigned long)g->decoded_size,
               (unsigned long)g->encoded_size);
        break;
    }
    case SW_OP_IMAGE_DATA: {
        unsigned long k, shown = data_len < 16 ? data_len : 16;
        ds_fmt(s, "  image_id: %lu\n  offset: %lu\n",
               (unsigned long)m->u.image_data.image_id, (unsigned long)m->u.image_data.offset);
        if (!data_len) {
            ds_puts(s, "  data: 0 bytes\n");
            break;
        }
        ds_fmt(s, "  data: %lu bytes: ", data_len);
        for (k = 0; k < shown; k++)
            ds_fmt(s, k ? " %02x" : "%02x", data16[k]);
        ds_puts(s, data_len > 16 ? " ...\n" : "\n");
        break;
    }
    case SW_OP_FREE_IMAGE:
        ds_fmt(s, "  image_id: %lu\n", (unsigned long)m->u.free_image_id);
        break;
    case SW_OP_DOWNLOAD_OFFER: {
        const sw_msg_download_offer *o = &m->u.download_offer;
        ds_fmt(s, "  download_id: %lu\n  flags: ", (unsigned long)o->download_id);
        ds_bits(s, o->flags, SIZE_KNOWN, 1);
        ds_puts(s, "\n  size: ");
        ds_wide(s, o->size.hi, o->size.lo);
        ds_puts(s, "\n  filename: ");
        ds_q(s, o->filename.p, o->filename.n, cs);
        ds_puts(s, "\n  url: ");
        ds_q(s, o->url.p, o->url.n, 0);
        ds_puts(s, "\n");
        break;
    }
    case SW_OP_DOWNLOAD_DATA: {
        unsigned long k, shown = data_len < 16 ? data_len : 16;
        ds_fmt(s, "  download_id: %lu\n  offset: ", (unsigned long)m->u.download_data.download_id);
        ds_wide(s, m->u.download_data.offset.hi, m->u.download_data.offset.lo);
        ds_puts(s, "\n");
        if (!data_len) {
            ds_puts(s, "  data: 0 bytes\n");
            break;
        }
        ds_fmt(s, "  data: %lu bytes: ", data_len);
        for (k = 0; k < shown; k++)
            ds_fmt(s, k ? " %02x" : "%02x", data16[k]);
        ds_puts(s, data_len > 16 ? " ...\n" : "\n");
        break;
    }
    case SW_OP_DOWNLOAD_END: {
        const sw_msg_download_end *e = &m->u.download_end;
        ds_fmt(s, "  download_id: %lu\n  status: ", (unsigned long)e->download_id);
        if (e->status <= 3)
            ds_puts(s, DL_STATUS[e->status]);
        else
            ds_fmt(s, "RESERVED(%u), handled as FAILED", (unsigned)e->status);
        ds_puts(s, "\n  total: ");
        ds_wide(s, e->total.hi, e->total.lo);
        ds_puts(s, "\n  message: ");
        ds_q(s, e->message.p, e->message.n, 0);
        ds_puts(s, "\n");
        break;
    }
    case SW_OP_INTERACTION_RESULT: {
        const sw_msg_result *g = &m->u.result;
        ds_fmt(s, "  seq: %lu\n  outcome: ", (unsigned long)g->seq);
        if (g->outcome <= SW_OUT_FAILED)
            ds_puts(s, OUTCOMES[g->outcome]);
        else
            ds_fmt(s, "RESERVED(%u)", (unsigned)g->outcome);
        ds_puts(s, "\n  flags: ");
        ds_bits_all(s, g->flags, NOT_SUBMITTED, 1);
        ds_fmt(s, "\n  revision: %lu\n", (unsigned long)g->revision);
        break;
    }
    case SW_OP_SCROLL_TO: {
        const sw_msg_scroll_to *t = &m->u.scroll_to;
        ds_fmt(s, "  revision: %lu\n", (unsigned long)t->revision);
        ds_line_fx(s, "x", t->x);
        ds_line_fx(s, "y", t->y);
        if (t->reason == SW_SCROLL_INITIAL)
            ds_puts(s, "  reason: INITIAL\n");
        else if (t->reason == SW_SCROLL_FRAGMENT)
            ds_puts(s, "  reason: FRAGMENT\n");
        else if (t->reason == SW_SCROLL_RESTORE)
            ds_puts(s, "  reason: RESTORE\n");
        else
            ds_fmt(s, "  reason: RESERVED(%u)\n", (unsigned)t->reason);
        ds_puts(s, "  flags: ");
        ds_bits(s, t->flags, URL_ONLY, 1);
        ds_puts(s, "\n  url: ");
        ds_q(s, t->url.p, t->url.n, 0);
        ds_puts(s, "\n");
        switch (t->disposition) {
        case SW_SCROLL_AT_END:
            ds_fmt(s, "  scroll: applies to revision %lu at END_DOCUMENT\n", (unsigned long)t->revision);
            break;
        case SW_SCROLL_NOW:
            ds_fmt(s, "  scroll: applies to revision %lu\n", (unsigned long)t->revision);
            break;
        case SW_SCROLL_IGNORED:
            ds_fmt(s, "  scroll: ignored (revision %lu is not the last completed document)\n",
                   (unsigned long)t->revision);
            break;
        case SW_SCROLL_KEEP:
            ds_fmt(s, "  scroll: revision %lu keeps the position at END_DOCUMENT\n",
                   (unsigned long)t->revision);
            break;
        default:
            ds_puts(s, "  scroll: invalid, not applied\n");
            break;
        }
        break;
    }
    case SW_OP_SEMANTIC_TEXT: {
        const sw_msg_semantic *t = &m->u.semantic;
        ds_header(s, &t->h);
        ds_line_rect(s, "bounds", &t->bounds);
        ds_puts(s, "  flags: ");
        ds_bits(s, t->flags, LOSSY, 1);
        ds_fmt(s, "\n  visual_id: %lu\n", (unsigned long)t->visual_id);
        ds_line_str(s, "text", &t->text, cs);
        break;
    }
    default:
        break;
    }
    if (m->op >= SW_OP_RECT
        && (m->op <= SW_OP_IMAGE_PLACEHOLDER || m->op == SW_OP_SEMANTIC_TEXT))
        ds_fmt(s, "  cost: %lu\n", (unsigned long)m->cost);
    /* notes, as the reference checker adds them */
    if (m->op == SW_OP_IMAGE_PLACEHOLDER && m->checked && m->u.placeholder.reason >= 1
        && m->u.placeholder.reason <= 4)
        ds_fmt(s, "  note: the client draws \"%s\"\n", PH_REASONS[m->u.placeholder.reason][1]);
    if (m->op == SW_OP_REGISTER_IMAGE && sw_resource_bpp(m->u.register_image.format)) {
        const sw_msg_register_image *g = &m->u.register_image;
        sw_wide c = sw_wide_add(sw_wide_from(g->encoded_size), 64);
        ds_puts(s, "  encoded_cost: ");
        ds_wide(s, c.hi, c.lo);
        ds_puts(s, "\n");
        if (g->codec != SW_CODEC_RAW) {
            c = sw_wide_add(sw_wide_from(g->decoded_size), 64);
            ds_puts(s, "  decoded_cost: ");
            ds_wide(s, c.hi, c.lo);
            ds_puts(s, "\n");
        }
    }
    if (m->op == SW_OP_TEXT && m->checked && (m->u.text.flags & 3) == 2) {
        unsigned long k;
        int fits = 1;
        for (k = 0; k < m->u.text.char_count; k++) {
            sw_i32 a = sw_text_advance(&m->u.text, (sw_u16)k);
            if (a < 0 || a > 0xFFFFL)
                fits = 0;
        }
        if (fits)
            ds_puts(s, "  note: WIDE although every advance fits ufx16 (SHOULD use ufx16)\n");
    }
}

/* ----------------------------------------------------------------- driver */

typedef struct ctx {
    plist frame;     /* problems of the frame in progress */
    plist stream;    /* stream problems */
    ds frames;       /* described frames */
    unsigned long nframes;
    unsigned long nproblems;
    /* IMAGE_DATA in progress */
    int img;
    sw_message img_msg;
    sw_u8 img16[16];
    unsigned long img_len;
} ctx;

static void on_problem(void *user, const sw_problem *p)
{
    ctx *c = (ctx *)user;
    pl_add(p->scope == SW_SCOPE_STREAM ? &c->stream : &c->frame, p);
}

static void frame_head(ctx *c, unsigned op, unsigned long len)
{
    const char *name = op_name(op);
    c->nframes++;
    ds_fmt(&c->frames, "#%lu %s op=0x%04x len=%lu\n", c->nframes, name ? name : "UNKNOWN", op, len);
}

/* The reference checker's order of a frame's problems (D-065). The library
 * reports the session's problems after the decoder's; each problem code has a
 * fixed rank, and a stable sort by rank restores the reference order. Codes
 * of the same rank keep the order in which they were reported. */
static int rank(unsigned code)
{
    switch (code) {
    case SW_P_RESERVED_BYTE: case SW_P_COLOR_RESERVED: case SW_P_BORDER_RESERVED:
    case SW_P_TRAILING: case SW_P_RESERVED_FIELD:
        return 0;                               /* found while decoding */
    case SW_P_FONT_REDEFINED:
    case SW_P_OBJECT_ID_TWICE: case SW_P_PARENT_NOT_LAYER:
        return 2;
    case SW_P_FONT_SIZE: case SW_P_FONT_DECORATION:
    case SW_P_IMAGE_ZERO_SIZE: case SW_P_IMAGE_NOT_SESSION_FORMAT: case SW_P_IMAGE_MASK_FEATURE:
    case SW_P_IMAGE_FORMAT_UNDEFINED: case SW_P_IMAGE_DATA_SIZE:
    case SW_P_IMAGE_CODEC_UNDEFINED: case SW_P_IMAGE_CODEC_FEATURE: case SW_P_IMAGE_JPEG_MASK:
    case SW_P_IMAGE_JPEG_WIDTH: case SW_P_IMAGE_RAW_SIZE: case SW_P_IMAGE_DEFLATE_SMALL:
    case SW_P_IMAGE_JPEG_SMALL: case SW_P_IMAGE_MAX_ENCODED: case SW_P_IMAGE_MAX_DECODED:
    case SW_P_HEADER_FLAGS: case SW_P_PAINT_ORDER: case SW_P_NEGATIVE_RECT:
        return 3;
    case SW_P_FONT_UNDEFINED:
        return 4;
    case SW_P_RECT_FLAGS: case SW_P_BORDER_STYLE: case SW_P_TEXT_FLAGS:
    case SW_P_TEXT_EMPTY: case SW_P_TEXT_COUNT_BYTES: case SW_P_TEXT_COUNT_CHARS:
    case SW_P_REGION_KIND: case SW_P_REGION_ACTION: case SW_P_REGION_FLAGS:
    case SW_P_REGION_ACTION_KIND: case SW_P_LAYER_PARENT:
    case SW_P_LAYER_MODE: case SW_P_LAYER_FIXED_VALUES: case SW_P_LAYER_STICKY_FEATURE:
    case SW_P_SEMANTIC_FEATURE: case SW_P_SEMANTIC_FLAGS: case SW_P_MASK_DEST_RANGE:
    case SW_P_PLACEHOLDER_REASON: case SW_P_PLACEHOLDER_EMPTY:
        return 5;
    case SW_P_VISUAL_UNKNOWN:
        return 6;
    case SW_P_STR_INVALID_UTF8: case SW_P_STR_FORBIDDEN_CHAR:
    case SW_P_STR_UNDEFINED_BYTE: case SW_P_STR_FORBIDDEN_BYTE:
    case SW_P_REGION_TEXT_KIND: case SW_P_REGION_TEXT_LONG: case SW_P_REGION_PASSWORD_VALUE:
    case SW_P_REGION_TEXT_ASCII: case SW_P_LINE_BREAK:
        return 7;
    case SW_P_URL_NOT_ASCII: case SW_P_TEXT_IMPLICIT_FEATURE:
    case SW_P_SCROLL_INITIAL_OUTSIDE: case SW_P_SCROLL_INITIAL_REVISION:
    case SW_P_SCROLL_INITIAL_TWICE: case SW_P_SCROLL_INITIAL_URL:
    case SW_P_SCROLL_FRAGMENT_INSIDE:
    case SW_P_REGION_TARGET_ZERO: case SW_P_REGION_FEATURE: case SW_P_REGION_VALUES_TOTAL:
    case SW_P_RESTORE_FEATURE: case SW_P_RESTORE_OUTSIDE: case SW_P_RESTORE_REVISION:
    case SW_P_RESTORE_NOT_SAME_PAGE: case SW_P_RESTORE_POSITION: case SW_P_RESTORE_URL:
        return 8;
    case SW_P_SAME_PAGE_FEATURE: case SW_P_SAME_PAGE_FIRST:
    case SW_P_RESULT_INSIDE_DOCUMENT: case SW_P_RESULT_OUTCOME: case SW_P_RESULT_FLAGS:
    case SW_P_RESULT_NOT_SUBMITTED: case SW_P_SEQ_ZERO: case SW_P_SEQ_NOT_INCREASING:
    case SW_P_RESULT_REVISION: case SW_P_RESULT_REFRESH_NO_DOC: case SW_P_RESULT_REFRESH_NOT_SAME:
    case SW_P_RESULT_NAVIGATED:
        return 1;
    case SW_P_DL_URL_LONG:                      /* after the filename's string checks */
        return 7;
    case SW_P_DL_OFFER_OPEN:                    /* after the url's checks */
        return 9;
    default:
        return code >= SW_P_FONT_REDEFINED ? 9 : 1;
    }
}

/* Session reports that the reference checker prints as notes. */
static int is_note(unsigned code)
{
    switch (code) {
    case SW_P_MASK_MISSING: case SW_P_DATA_REFUSED: case SW_P_FREE_REFUSED:
    case SW_P_DRAW_REFUSED: case SW_P_DRAW_FAILED: case SW_P_IMAGE_AVAILABLE:
    case SW_P_JPEG_VALID: case SW_P_IMAGE_DECODED: case SW_P_MASK_FAILED:
        return 1;
    default:
        return 0;
    }
}

static void frame_problems(ctx *c)
{
    size_t i, j;
    for (i = 1; i < c->frame.n; i++) {          /* stable insertion sort */
        sw_problem t = c->frame.v[i];
        int r = rank(t.code);
        for (j = i; j > 0 && rank(c->frame.v[j - 1].code) > r; j--)
            c->frame.v[j] = c->frame.v[j - 1];
        c->frame.v[j] = t;
    }
    /* notes of the reference checker are not problems; they come before the
       problems */
    for (i = 0; i < c->frame.n; i++) {
        if (!is_note(c->frame.v[i].code))
            continue;
        ds_puts(&c->frames, "  ");
        ds_problem(&c->frames, &c->frame.v[i]);
        ds_puts(&c->frames, "\n");
    }
    for (i = 0; i < c->frame.n; i++) {
        if (is_note(c->frame.v[i].code))
            continue;
        ds_puts(&c->frames, "  !! ");
        ds_problem(&c->frames, &c->frame.v[i]);
        ds_puts(&c->frames, "\n");
        c->nproblems++;
    }
    c->frame.n = 0;
}

/* Credits and limits the client granted, from the vector's metadata
 * (credit=ID:G,... max_size=ID:N,...): the client accepts an offer whose id
 * has a credit, as the reference checker assumes. Test tool state. */
#define META_DL 16
static struct {
    sw_u32 id, credit;
    sw_wide max_size;
    int have_max;
} meta_dl[META_DL];
static int meta_ndl;

static void meta_accept(sw_decoder *d)
{
    int i;
    sw_wide mx = sw_wide_max();
    if (d->dl.state != SW_DLS_OFFERED)
        return;
    for (i = 0; i < meta_ndl; i++)
        if (meta_dl[i].id == d->dl.id && meta_dl[i].have_max)
            mx = meta_dl[i].max_size;
    for (i = 0; i < meta_ndl; i++)
        if (meta_dl[i].id == d->dl.id && meta_dl[i].credit)
            sw_dl_accept(d, 0, meta_dl[i].credit, mx);
}

static int meta_slot(sw_u32 id)
{
    int i;
    for (i = 0; i < meta_ndl; i++)
        if (meta_dl[i].id == id)
            return i;
    if (meta_ndl == META_DL)
        return -1;
    meta_dl[meta_ndl].id = id;
    meta_dl[meta_ndl].credit = 0;
    meta_dl[meta_ndl].have_max = 0;
    return meta_ndl++;
}

static void handle(ctx *c, const sw_decoder *d, const sw_fatal *fatal, int ev)
{
    const sw_message *m = &d->msg;
    switch (ev) {
    case SW_EV_MESSAGE:
        if (m->op == SW_OP_DOWNLOAD_OFFER)
            meta_accept((sw_decoder *)d);
        if (m->op == SW_OP_IMAGE_DATA || m->op == SW_OP_DOWNLOAD_DATA) {
            c->img = 1;
            c->img_msg = *m;
            c->img_len = 0;
            break;
        }
        frame_head(c, m->op, m->length);
        ds_message(&c->frames, m, d->charset, 0, 0);
        frame_problems(c);
        break;
    case SW_EV_IMAGE_CHUNK:
    case SW_EV_DOWNLOAD_CHUNK: {
        unsigned long k;
        for (k = 0; k < d->chunk_len && c->img_len + k < 16; k++)
            c->img16[c->img_len + k] = d->chunk[k];
        c->img_len += d->chunk_len;
        break;
    }
    case SW_EV_IMAGE_END:
    case SW_EV_DOWNLOAD_END:
        frame_head(c, c->img_msg.op, c->img_msg.length);
        ds_message(&c->frames, &c->img_msg, d->charset, c->img16, c->img_len);
        frame_problems(c);
        c->img = 0;
        break;
    case SW_EV_SKIPPED:
        frame_head(c, m->op, m->length);
        ds_puts(&c->frames, "  skipped (platform-specific or experimental)\n");
        frame_problems(c);
        break;
    case SW_EV_FATAL:
        if (fatal->frame_complete) {
            frame_head(c, fatal->op, fatal->length);
            if (fatal->reason == SW_STOP_UNSUPPORTED) {
                const char *r = reserved_op(fatal->op);
                if (r)
                    ds_fmt(&c->frames, "  rejected (reserved: %s)\n", r);
                else
                    ds_puts(&c->frames, "  rejected (not defined)\n");
            }
            frame_problems(c);
        }
        break;
    default:
        break;
    }
}

unsigned long sw_test_rand(unsigned long *state)
{
    /* 32-bit LCG (Numerical Recipes constants) */
    *state = (*state * 1664525UL + 1013904223UL) & 0xFFFFFFFFUL;
    return *state >> 8;
}

/* Feeds a stream through the decoder or the session, as the plan says. */
typedef struct runner {
    sw_decoder *dec;           /* decoder only, or NULL */
    sw_session *ses;           /* session, or NULL */
} runner;

static int run_feed(runner *r, const sw_u8 *in, sw_size len, sw_size *used)
{
    return r->ses ? sw_session_feed(r->ses, in, len, used) : sw_feed(r->dec, in, len, used);
}

static const sw_decoder *run_dec(const runner *r)
{
    return r->ses ? &r->ses->dec : r->dec;
}

static const sw_fatal *run_fatal(const runner *r)
{
    return r->ses ? &r->ses->fatal : &r->dec->fatal;
}

static char *run_describe(runner *r, ctx *c, const unsigned char *data, unsigned long n,
                          int preamble, const sw_feed_plan *plan)
{
    ds out;
    unsigned long pos = 0, rng = plan ? plan->seed : 0;
    int ev, st;
    size_t i;
    const sw_decoder *d = run_dec(r);
    memset(&out, 0, sizeof(out));
    while (pos < n) {
        unsigned long k = n - pos;
        size_t off = 0, used;
        if (plan && plan->mode == SW_FEED_BYTES)
            k = 1;
        else if (plan && plan->mode == SW_FEED_RANDOM)
            k = 1 + sw_test_rand(&rng) % (plan->max_chunk ? plan->max_chunk : 1);
        if (k > n - pos)
            k = n - pos;
        do {
            ev = run_feed(r, data + pos + off, (sw_size)(k - off), &used);
            off += used;
            handle(c, d, run_fatal(r), ev);
        } while (ev != SW_EV_NEED_INPUT);
        pos += k;
    }
    if (n == 0) {
        size_t used;
        do {
            ev = run_feed(r, data, 0, &used);
            handle(c, d, run_fatal(r), ev);
        } while (ev != SW_EV_NEED_INPUT);
    }
    if (r->ses)
        sw_session_finish(r->ses);
    else
        sw_finish(r->dec);

    ds_fmt(&out, "stream s2c, %lu bytes\n", n);
    if (preamble && d->pre.have == 8) {
        int magic_ok = memcmp(d->pre.magic, "SPWB", 4) == 0;
        ds_puts(&out, "PREAMBLE magic=");
        ds_q(&out, d->pre.magic, 4, 0);
        ds_fmt(&out, " version=%u.%u", (unsigned)d->pre.major, (unsigned)d->pre.minor);
        if (magic_ok) {
            if (d->pre.status == 0)
                ds_puts(&out, " status=OK");
            else if (d->pre.status == 1)
                ds_puts(&out, " status=VERSION_UNSUPPORTED");
            else if (d->pre.status == 2)
                ds_puts(&out, " status=SERVER_BUSY");
            else
                ds_fmt(&out, " status=%u", (unsigned)d->pre.status);
        }
        ds_puts(&out, "\n");
        if (magic_ok && d->pre.have_reason_len) {
            ds_puts(&out, "  reason: ");
            ds_q(&out, d->pre.reason.p, d->pre.reason.n, 0);
            ds_puts(&out, "\n");
        }
    }
    if (c->frames.n)
        ds_add(&out, c->frames.p, c->frames.n);
    for (i = 0; i < c->stream.n; i++) {
        ds_puts(&out, "!! ");
        ds_problem(&out, &c->stream.v[i]);
        ds_puts(&out, "\n");
    }
    if (chk_lost) {
        /* the checker's own storage, not the library's (production sinks
           allocate the encoded block at registration, IMAGES.md 4.8) */
        ds_fmt(&out, "!! checker sink: out of memory, data of %lu image(s) lost\n", chk_lost);
        chk_lost = 0;
    }
    ds_fmt(&out, "-- %lu frames, %lu problems\n", c->nframes,
           (unsigned long)(c->nproblems + c->stream.n));
    st = c->frames.oom || c->frame.oom || c->stream.oom || out.oom;
    free(c->frames.p);
    free(c->frame.v);
    free(c->stream.v);
    if (st) {
        free(out.p);
        return 0;
    }
    return out.p;
}

char *sw_describe(const unsigned char *data, unsigned long n, const sw_params *prm_in,
                  const sw_allocator *mem, const sw_feed_plan *plan, int *init_status)
{
    sw_decoder d;
    sw_params prm = *prm_in;
    ctx c;
    runner r;
    char *out;
    int st;
    memset(&c, 0, sizeof(c));
    prm.on_problem = on_problem;
    prm.problem_user = &c;
    st = sw_init(&d, mem, &prm);
    if (init_status)
        *init_status = st;
    if (st != SW_OK)
        return 0;
    r.dec = &d;
    r.ses = 0;
    out = run_describe(&r, &c, data, n, prm.preamble, plan);
    sw_release(&d);
    return out;
}

char *sw_describe_session(const unsigned char *data, unsigned long n,
                          const sw_session_params *prm_in, const sw_allocator *mem,
                          const sw_feed_plan *plan, int *init_status, sw_session *keep)
{
    sw_session local, *s = keep ? keep : &local;
    sw_session_params prm = *prm_in;
    ctx c;
    runner r;
    char *out;
    int st;
    memset(&c, 0, sizeof(c));
    prm.dec.on_problem = on_problem;
    prm.dec.problem_user = &c;
    st = sw_session_init(s, mem, &prm);
    if (init_status)
        *init_status = st;
    if (st != SW_OK)
        return 0;
    r.dec = 0;
    r.ses = s;
    out = run_describe(&r, &c, data, n, prm.dec.preamble, plan);
    if (!keep)
        sw_session_release(s);
    return out;
}

/* ------------------------------------------------------- metadata, filter */

static unsigned long parse_num(const char *s, const char **end)
{
    unsigned long v = 0;
    int base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }
    for (;; s++) {
        int dgt;
        if (*s >= '0' && *s <= '9')
            dgt = *s - '0';
        else if (base == 16 && *s >= 'a' && *s <= 'f')
            dgt = *s - 'a' + 10;
        else if (base == 16 && *s >= 'A' && *s <= 'F')
            dgt = *s - 'A' + 10;
        else
            break;
        v = v * (unsigned long)base + (unsigned long)dgt;
    }
    *end = s;
    return v;
}

static int key_is(const char *p, const char *key, const char **val)
{
    size_t k = strlen(key);
    if (strncmp(p, key, k) == 0 && p[k] == '=') {
        *val = p + k + 1;
        return 1;
    }
    return 0;
}

int sw_meta_parse(const char *line, sw_params *p)
{
    const char *s = line, *v, *e;
    int s2c = 0, have_a = 0, have_e = 0, have_d = 0;
    unsigned long a = 0;
    sw_params_default(p);
    p->preamble = 0;
    p->strict = 0;
    meta_ndl = 0;
    if (strncmp(s, "#!", 2) == 0)
        s += 2;
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s || *s == '\n' || *s == '\r')
            break;
        if (key_is(s, "direction", &v)) {
            s2c = strncmp(v, "s2c", 3) == 0;
        } else if (key_is(s, "preamble", &v)) {
            p->preamble = strncmp(v, "yes", 3) == 0;
        } else if (key_is(s, "max_message", &v)) {
            p->max_message = (sw_u32)parse_num(v, &e);
        } else if (key_is(s, "charset", &v)) {
            p->charset = (sw_u16)parse_num(v, &e);
        } else if (key_is(s, "pixel_format", &v)) {
            p->pixel_format = (sw_u8)parse_num(v, &e);
        } else if (key_is(s, "document_budget", &v)) {
            p->document_budget = (sw_u32)parse_num(v, &e);
        } else if (key_is(s, "image_budget", &v)) {
            a = parse_num(v, &e);
            have_a = 1;
        } else if (key_is(s, "max_encoded", &v)) {
            p->max_encoded = (sw_u32)parse_num(v, &e);
            have_e = 1;
        } else if (key_is(s, "max_decoded", &v)) {
            p->max_decoded = (sw_u32)parse_num(v, &e);
            have_d = 1;
        } else if (key_is(s, "viewport", &v)) {
            p->viewport_width = (sw_u16)parse_num(v, &e);
        } else if (key_is(s, "features", &v)) {
            for (;;) {
                unsigned long f = parse_num(v, &e);
                if (f >= 1 && f <= SW_FEAT_LAST)
                    p->features = (sw_u16)(p->features | SW_FEATURE_BIT(f));
                if (*e != ',')
                    break;
                v = e + 1;
            }
        } else if (key_is(s, "offered", &v)) {
            p->offered = 0;
            for (;;) {
                unsigned long f = parse_num(v, &e);
                if (f >= 1 && f <= 16)
                    p->offered = (sw_u16)(p->offered | SW_FEATURE_BIT(f));
                if (*e != ',')
                    break;
                v = e + 1;
            }
        } else if (key_is(s, "credit", &v) || key_is(s, "max_size", &v)) {
            int is_credit = s[0] == 'c';
            for (;;) {   /* ID:N,... */
                int k = meta_slot((sw_u32)parse_num(v, &e));
                unsigned long hi = 0, lo;
                if (*e != ':')
                    break;
                v = e + 1;
                lo = parse_num(v, &e);
                if (k >= 0) {
                    if (is_credit) {
                        meta_dl[k].credit = (sw_u32)lo;
                    } else {
                        meta_dl[k].max_size.hi = (sw_u32)hi;
                        meta_dl[k].max_size.lo = (sw_u32)lo;
                        meta_dl[k].have_max = 1;
                    }
                }
                if (*e != ',')
                    break;
                v = e + 1;
            }
        }
        /* palette, the image budget and faces: session only (sw_meta_session) */
        while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r')
            s++;
    }
    /* as the reference's Session: max_encoded and max_decoded default to
       image_budget; with neither, they are not checked */
    if (!have_e && have_a)
        p->max_encoded = (sw_u32)a;
    if (!have_d && have_a)
        p->max_decoded = (sw_u32)a;
    p->image_limits = (sw_u8)(have_a || have_e || have_d);
    return s2c;
}

static size_t put16(unsigned char *b, size_t at, size_t cap, unsigned long v)
{
    if (at + 2 <= cap) {
        b[at] = (unsigned char)(v & 0xFF);
        b[at + 1] = (unsigned char)((v >> 8) & 0xFF);
    }
    return at + 2;
}

static size_t put32(unsigned char *b, size_t at, size_t cap, unsigned long v)
{
    at = put16(b, at, cap, v & 0xFFFFUL);
    return put16(b, at, cap, (v >> 16) & 0xFFFFUL);
}

/* The checker's sink (D-131): RAW data is checked as it arrives and not kept;
 * DEFLATE and JPEG data is kept for the completion checks, in a buffer that
 * grows with the data received (at most encoded_size), so a large declared
 * size costs nothing until its data arrives. If growing fails, the data is
 * lost and read() returns NULL (the session then ends the image FAILED). */

typedef struct chk_img {
    const sw_allocator *mem;
    sw_u8 *buf;
    sw_u32 cap, len;
    int lost;
} chk_img;

static void *chk_create(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    chk_img *h = (chk_img *)mem->alloc(mem->user, sizeof(chk_img));
    (void)user;
    (void)info;
    if (!h)
        return 0;
    h->mem = mem;
    h->buf = 0;
    h->cap = h->len = 0;
    h->lost = 0;
    return h;
}

static void chk_write(void *user, void *image, const sw_image_info *info,
                      sw_u32 offset, const sw_u8 *p, sw_u32 n)
{
    chk_img *h = (chk_img *)image;
    (void)user;
    if (info->codec == SW_CODEC_RAW || h->lost)
        return;
    if (offset + n > h->cap) {
        sw_u32 cap = h->cap ? h->cap : 256;
        sw_u8 *nb;
        while (cap < offset + n)
            cap = cap > 0x7FFFFFFFUL ? 0xFFFFFFFFUL : cap * 2;
        if (cap > info->encoded_size)
            cap = info->encoded_size;
        nb = (sw_u8 *)h->mem->alloc(h->mem->user, (sw_size)cap);
        if (!nb) {
            if (h->buf)
                h->mem->free(h->mem->user, h->buf, (sw_size)h->cap);
            h->buf = 0;
            h->cap = h->len = 0;
            h->lost = 1;
            chk_lost++;
            return;
        }
        if (h->len)
            memcpy(nb, h->buf, (size_t)h->len);
        if (h->buf)
            h->mem->free(h->mem->user, h->buf, (sw_size)h->cap);
        h->buf = nb;
        h->cap = cap;
    }
    memcpy(h->buf + offset, p, (size_t)n);
    if (offset + n > h->len)
        h->len = offset + n;
}

static const sw_u8 *chk_read(void *user, void *image, const sw_image_info *info,
                             sw_u32 offset, sw_u32 *n)
{
    chk_img *h = (chk_img *)image;
    (void)user;
    (void)info;
    if (h->lost || offset >= h->len) {
        *n = 0;
        return 0;
    }
    *n = h->len - offset;
    return h->buf + offset;
}

static void chk_destroy(void *user, const sw_allocator *mem, void *image,
                        const sw_image_info *info)
{
    chk_img *h = (chk_img *)image;
    (void)user;
    (void)info;
    if (h->buf)
        mem->free(mem->user, h->buf, (sw_size)h->cap);
    mem->free(mem->user, h, sizeof(chk_img));
}

/* Checker decoding at completion: one block per decode, hashed when it is
 * given back. The block has the declared decoded_size, which a hostile stream
 * sets up to 4 GiB with a few encoded bytes. The reference (inflate_bounded)
 * uses memory only for the bytes it decodes, so this checker must too: a
 * block above DEC_FILL_MAX comes from calloc, whose untouched pages a host
 * libc leaves unmapped, and not from the session allocator, which writes a
 * pattern over every byte (testalloc.c) and so makes the whole declared size
 * resident. Blocks up to DEC_FILL_MAX keep the pattern, which shows a decode
 * that reports success without writing every byte. */
#define DEC_FILL_MAX (16UL << 20)

static sw_u8 *dec_open(void *user, const sw_allocator *mem, const sw_image_info *info)
{
    (void)user;
    if ((sw_u32)(sw_size)info->decoded_size != info->decoded_size)
        return 0;
    if (info->decoded_size > DEC_FILL_MAX)
        return (sw_u8 *)calloc((size_t)info->decoded_size, 1);
    return (sw_u8 *)mem->alloc(mem->user, (sw_size)info->decoded_size);
}

static void dec_close(void *user, const sw_allocator *mem, sw_u8 *buf,
                      const sw_image_info *info, int status)
{
    (void)user;
    if (status == SW_DEC_OK) {
        unsigned i;
        for (i = 0; i < DEC_HASHES; i++)    /* an earlier description's image */
            if (dec_hash[i].id == info->image_id)
                dec_hash[i].hex[0] = 0;
        dec_hash[dec_next].id = info->image_id;
        sha256_hex(buf, info->decoded_size, dec_hash[dec_next].hex);
        dec_next = (dec_next + 1) % DEC_HASHES;
    }
    if (info->decoded_size > DEC_FILL_MAX)
        free(buf);
    else
        mem->free(mem->user, buf, (sw_size)info->decoded_size);
}

void sw_check_decoding(sw_session_params *p)
{
    p->decode_at_completion = 1;
    p->decode_ws_cap = 0;
    p->decoded_open = dec_open;
    p->decoded_close = dec_close;
    p->decoded_user = 0;
}

void sw_sink_check(sw_image_sink *s)
{
    s->create = chk_create;
    s->write = chk_write;
    s->read = chk_read;
    s->destroy = chk_destroy;
    s->user = 0;
}

int sw_meta_session(const char *line, sw_session_params *p, unsigned char *fonts, size_t cap)
{
    const char *s = line, *v, *e;
    int s2c;
    sw_session_params_default(p);
    s2c = sw_meta_parse(line, &p->dec);
    sw_sink_check(&p->sink);
    sw_check_decoding(p);
    p->keep_previous = 1;
    p->budget_check = 0;
    p->count_check = 0;
    if (strncmp(s, "#!", 2) == 0)
        s += 2;
    while (*s) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s || *s == '\n' || *s == '\r')
            break;
        if (key_is(s, "palette", &v)) {
            p->palette = (sw_u16)parse_num(v, &e);
        } else if (key_is(s, "image_budget", &v)) {
            p->image_budget = (sw_u32)parse_num(v, &e);
            p->budget_check = 1;
        } else if (key_is(s, "decode_reserve", &v)) {
            p->decode_reserve = (sw_u32)parse_num(v, &e);
        } else if (key_is(s, "max_images", &v)) {
            p->max_images = (sw_u16)parse_num(v, &e);
            p->count_check = 1;
        } else if (key_is(s, "faces", &v)) {
            /* faces=1:scalable,2:13/16: FONT entries with strikes without
               advance tables, as the reference's Session.from_meta reads them */
            size_t at = 0;
            for (;;) {
                unsigned long face = parse_num(v, &e), sizes[32];
                size_t ns = 0, start, k;
                int scalable = 0;
                if (*e != ':')
                    break;
                v = e + 1;
                if (strncmp(v, "scalable", 8) == 0) {
                    scalable = 1;
                    e = v + 8;
                } else {
                    for (;;) {
                        if (ns < 32)
                            sizes[ns++] = parse_num(v, &e);
                        if (*e != '/')
                            break;
                        v = e + 1;
                    }
                }
                start = at;
                at = put16(fonts, at, cap, SW_TLV_FONT);
                at = put32(fonts, at, cap, 0);              /* length, below */
                at = put16(fonts, at, cap, face);
                if (at + 2 <= cap) {
                    fonts[at] = 0;                          /* style */
                    fonts[at + 1] = (unsigned char)scalable;
                }
                at += 2;
                at = put16(fonts, at, cap, 1);              /* charset */
                if (at + 2 <= cap) {
                    fonts[at] = 1;                          /* family "F" */
                    fonts[at + 1] = 'F';
                }
                at += 2;
                at = put16(fonts, at, cap, ns);
                for (k = 0; k < ns; k++) {
                    at = put16(fonts, at, cap, sizes[k]);
                    at = put32(fonts, at, cap, sizes[k] * 64UL);   /* ascent */
                    at = put32(fonts, at, cap, 0);                 /* descent */
                    if (at < cap)
                        fonts[at] = 0;                             /* no table */
                    at++;
                }
                put32(fonts, start + 2, cap, (unsigned long)(at - start - 6));
                if (*e != ',')
                    break;
                v = e + 1;
            }
            if (at <= cap) {
                p->fonts = fonts;
                p->fonts_len = (sw_u32)at;
            }
        }
        while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r')
            s++;
    }
    return s2c;
}

/* Problem lines of the reference checker that need the font table, the
 * image table or the display tree (milestone 2.5b). Each entry is a prefix
 * and a text that must follow it somewhere (empty = prefix only). */
static const char *const DEFERRED[][2] = {
    { "font_id ", " redefined in this session" },
    { "font_id ", " not defined in this session" },
    { "face_id ", " was not declared by the client" },
    { "strike 0 needs a SCALABLE face", "" },
    { "strike ", " was not declared for face " },
    { "IMPLICIT needs a matched strike with an advance table", "" },
    { "image budget: ", "" },
    { "", " images already registered (max_images " },
    { "IMAGE_DATA for image ", "" },
    { "FREE_IMAGE for image ", "" },
    { "image ", " freed although the document being sent refers to it" },
    { "image ", " freed outside a document although the last document refers to it" },
    { "chunk offset ", ", expected " },
    { "image data exceeds encoded_size ", "" },
    { "image ", ": " },
    { "image ", " is not registered: the client draws " },
    { "image ", " is incomplete at END_DOCUMENT" },
    { "image ", " drawn before all its data arrived" },
    { "dest size differs from the image size without IMAGE_STRETCH", "" },
    { "object_id ", " used twice" },
    { "parent_id ", " is not a LAYER sent earlier" },
    { "visual_id ", " is not an object sent earlier" },
    { "image ", " is a mask: DRAW_IMAGE needs a pixel image" },
    { "image ", " is a pixel image: DRAW_MASK needs a mask" },
    { "mask ", " drawn before all its data arrived" },
    { "dest size differs from the mask size (masks are never stretched)", "" }
};

/* A note of the session's image table (9.9.2): not a problem, so it is removed
   without changing the problem count. */
static int has_prefix(const char *line, size_t len, const char *pre)
{
    size_t pl = strlen(pre);
    return len >= pl && strncmp(line, pre, pl) == 0;
}

static int has_suffix(const char *line, size_t len, const char *suf)
{
    size_t sl = strlen(suf);
    return len >= sl && strncmp(line + len - sl, suf, sl) == 0;
}

static int is_deferred_note(const char *line, size_t len)
{
    return (has_prefix(line, len, "  note: mask ") && has_suffix(line, len, " not held: nothing drawn"))
           || has_prefix(line, len, "  note: image ")         /* refused, FAILED */
           || has_prefix(line, len, "  note: mask ")
           || (has_prefix(line, len, "  image ") && has_suffix(line, len, " complete: AVAILABLE"))
           || has_prefix(line, len, "  JPEG structure valid: ")
           || has_prefix(line, len, "  decoded: ");
}

static int is_deferred(const char *line, size_t len)
{
    size_t i, k;
    const char *t;
    if (len >= 5 && strncmp(line, "  !! ", 5) == 0)
        t = line + 5, len -= 5;
    else if (len >= 3 && strncmp(line, "!! ", 3) == 0)
        t = line + 3, len -= 3;
    else
        return 0;
    for (i = 0; i < sizeof(DEFERRED) / sizeof(DEFERRED[0]); i++) {
        size_t pl = strlen(DEFERRED[i][0]), sl = strlen(DEFERRED[i][1]);
        if (len < pl || strncmp(t, DEFERRED[i][0], pl) != 0)
            continue;
        if (!sl)
            return 1;
        for (k = pl; k + sl <= len; k++)
            if (strncmp(t + k, DEFERRED[i][1], sl) == 0)
                return 1;
    }
    return 0;
}

char *sw_filter_deferred(const char *expected, int *removed)
{
    ds out;
    const char *p = expected;
    int nrem = 0;
    memset(&out, 0, sizeof(out));
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (is_deferred(p, len)) {
            nrem++;
        } else if (is_deferred_note(p, len)) {
            /* removed, not counted */
        } else if (strncmp(p, "-- ", 3) == 0) {
            unsigned long fr, pr;
            if (sscanf(p, "-- %lu frames, %lu problems", &fr, &pr) == 2)
                ds_fmt(&out, "-- %lu frames, %lu problems", fr, pr - (unsigned long)nrem);
            else
                ds_add(&out, p, len);
            if (nl)
                ds_puts(&out, "\n");
        } else {
            ds_add(&out, p, len + (nl ? 1 : 0));
        }
        p += len + (nl ? 1 : 0);
    }
    if (removed)
        *removed = nrem;
    if (out.oom) {
        free(out.p);
        return 0;
    }
    if (!out.p) {
        out.p = (char *)malloc(1);
        if (out.p)
            out.p[0] = 0;
    }
    return out.p;
}

unsigned long sw_fuzz_params(const unsigned char hdr[2], sw_params *p)
{
    unsigned c = hdr[0], fs = (c >> 6) & 3;
    sw_params_default(p);
    meta_ndl = 0;
    p->max_message = 4096UL;
    p->image_limits = 0;
    p->preamble = (sw_u8)(c & 1);
    p->strict = 0;
    p->charset = (sw_u16)(((c >> 1) & 7) % 6 + 1);
    p->pixel_format = (sw_u8)(((c >> 4) & 3) + 1);
    if (fs == 1)
        p->features = (sw_u16)(SW_FEATURE_BIT(1) | SW_FEATURE_BIT(2));
    else if (fs == 2) {
        /* every implemented feature: 1-5 and 7-13 */
        p->features = (sw_u16)(0x1F | SW_FEATURE_BIT(SW_FEAT_DOWNLOADS)
                               | SW_FEATURE_BIT(SW_FEAT_SCROLL_POSITION)
                               | SW_FEATURE_BIT(SW_FEAT_MASKS) | SW_FEATURE_BIT(SW_FEAT_MASKS_2BPP)
                               | SW_FEATURE_BIT(SW_FEAT_IMAGE_DEFLATE)
                               | SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG)
                               | SW_FEATURE_BIT(SW_FEAT_INTERACTION));
    }
    else if (fs == 3)
        p->features = (sw_u16)SW_FEATURE_BIT(3);
    if (hdr[1] & 0x80) {
        p->document_budget = 200;
        p->viewport_width = 800;
    }
    return (unsigned long)(hdr[1] & 0x7F);
}

int sw_fuzz_session(const unsigned char hdr[2], sw_session_params *sp, unsigned char *fonts,
                    size_t cap)
{
    sw_params p;
    unsigned c = hdr[1];
    sw_fuzz_params(hdr, &p);
    sw_meta_session(c & 0x10 ? "faces=1:scalable,2:13/16" : "", sp, fonts, cap);
    sp->dec = p;
    if (c & 0x40) {
        /* A 4096, R 0; max_encoded and max_decoded default to A; 16 images */
        sp->image_budget = 4096;
        sp->budget_check = 1;
        sp->max_images = 16;
        sp->count_check = 1;
        sp->dec.max_encoded = sp->dec.max_decoded = 4096;
        sp->dec.image_limits = 1;
    }
    if (c & 0x20)
        sp->palette = 16;
    return 1;
}
