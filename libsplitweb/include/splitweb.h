/*
 * libsplitweb: portable C89 library for the Splitweb display protocol 1.0.
 *
 * Milestone 2.5a: the decoder for the client's direction (server to client):
 * preamble, framing, field-by-field decoding of every message and capability,
 * structural validation and the session rules that need only constant state.
 * Checks that need the font table, the image table or the display tree are
 * deferred to milestone 2.5b (see libsplitweb/README.md).
 *
 * docs/PROTOCOL.md is normative. Section numbers below refer to it.
 *
 * Rules (docs/ARCHITECTURE.md section 2.1): C89 only; no OS calls, no I/O, no
 * global state; memory only through the caller's allocator; every wire field
 * read byte by byte; no assumption about the size of int, long, size_t or
 * pointers beyond what C89 guarantees; no floating point.
 */
#ifndef SPLITWEB_H
#define SPLITWEB_H

#include <stddef.h>
#include <limits.h>

/* ------------------------------------------------------------------ types */

#if CHAR_BIT != 8
#error "libsplitweb needs 8-bit bytes"
#endif

typedef unsigned char sw_u8;

#if USHRT_MAX == 0xFFFF
typedef unsigned short sw_u16;
#else
#error "no 16-bit unsigned type"
#endif

#if UINT_MAX == 0xFFFFFFFFUL
typedef unsigned int sw_u32;
typedef int sw_i32;
#elif ULONG_MAX == 0xFFFFFFFFUL
typedef unsigned long sw_u32;
typedef long sw_i32;
#else
#error "no 32-bit integer type"
#endif

typedef size_t sw_size;

/* Compile-time checks (negative array size if wrong). */
typedef char sw_check_u16[(sizeof(sw_u16) == 2) ? 1 : -1];
typedef char sw_check_u32[(sizeof(sw_u32) == 4) ? 1 : -1];
typedef char sw_check_i32[(sizeof(sw_i32) == 4) ? 1 : -1];

/* An unsigned 64-bit quantity as two 32-bit halves, for counters that may
 * exceed 32 bits (stream offsets, cost sums) without needing long long. */
typedef struct sw_wide {
    sw_u32 hi;
    sw_u32 lo;
} sw_wide;

/* ------------------------------------------------------------- constants */

#define SW_VERSION_MAJOR 1
#define SW_VERSION_MINOR 0
#define SW_HEADER_SIZE 6
#define SW_MIN_MAX_MESSAGE 8192UL
#define SW_MAX_FONT_IDS 64
#define SW_OPTIONAL_BIT 0x8000U

/* Opcodes (section 7.3). */
#define SW_OP_PING               0x0001U
#define SW_OP_PONG               0x0002U
#define SW_OP_HELLO              0x0101U
#define SW_OP_NAVIGATE           0x0102U
#define SW_OP_CLICK              0x0103U
#define SW_OP_RESIZE             0x0104U
#define SW_OP_BACK               0x0105U
#define SW_OP_CLIENT_ERROR       0x0106U
#define SW_OP_HELLO_ACK          0x0201U
#define SW_OP_BEGIN_DOCUMENT     0x0202U
#define SW_OP_END_DOCUMENT       0x0203U
#define SW_OP_ERROR              0x0204U
#define SW_OP_RECT               0x0301U
#define SW_OP_TEXT               0x0302U
#define SW_OP_DRAW_IMAGE         0x0303U
#define SW_OP_INTERACTIVE_REGION 0x0304U
#define SW_OP_LAYER              0x0305U
#define SW_OP_DEFINE_FONT        0x0401U
#define SW_OP_REGISTER_IMAGE     0x0402U
#define SW_OP_IMAGE_DATA         0x0403U
#define SW_OP_FREE_IMAGE         0x0404U
#define SW_OP_SEMANTIC_TEXT      0x8301U

/* Charsets (3.1), pixel formats (4.1), features (5.9), TLV types (5.1). */
#define SW_CS_WINDOWS_1252 1
#define SW_CS_CP437        2
#define SW_CS_CP850        3
#define SW_CS_ISO_8859_1   4
#define SW_CS_ISO_8859_15  5
#define SW_CS_UTF8         6

#define SW_PF_PAL8   1
#define SW_PF_RGB555 2
#define SW_PF_RGB565 3
#define SW_PF_RGB888 4

#define SW_FEAT_SEMANTIC_TEXT     1
#define SW_FEAT_STICKY_LAYERS     2
#define SW_FEAT_IMAGE_STRETCH     3
#define SW_FEAT_IMPLICIT_ADVANCES 4
#define SW_FEAT_DEGRADED_TEXT     5
/* Bit for a known feature id in sw_params.features. */
#define SW_FEATURE_BIT(id) ((sw_u16)(1U << ((id) - 1)))

#define SW_TLV_VIEWPORT      1
#define SW_TLV_PIXEL_FORMATS 2
#define SW_TLV_PALETTE       3
#define SW_TLV_CHARSETS      4
#define SW_TLV_LIMITS        5
#define SW_TLV_FONT          6
#define SW_TLV_PEER_INFO     7
#define SW_TLV_FEATURES      8

/* Error codes (10.6). */
#define SW_ERR_PROTOCOL_VIOLATION     1
#define SW_ERR_MESSAGE_TOO_LARGE      2
#define SW_ERR_UNSUPPORTED_CAPABILITY 3
#define SW_ERR_NAVIGATION_FAILED      4
#define SW_ERR_LOAD_TIMEOUT           5
#define SW_ERR_SERVER_BUSY            6
#define SW_ERR_INTERNAL               7
#define SW_ERR_CACHE_OVERFLOW         8
#define SW_ERR_UNSUPPORTED_MESSAGE    9
#define SW_ERR_DOCUMENT_OVERFLOW      10
#define SW_ERR_OUT_OF_MEMORY          11

/* ------------------------------------------------------------- allocator */

/* The library never calls malloc. alloc returns NULL on failure; free is
 * given the size that was requested, so the caller can keep budgets. */
typedef struct sw_allocator {
    void *(*alloc)(void *user, sw_size n);
    void (*free)(void *user, void *p, sw_size n);
    void *user;
} sw_allocator;

/* --------------------------------------------------------------- problems */

/* Where a problem belongs: to the frame being decoded, or to the stream (the
 * preamble, framing and end-of-stream conditions). */
#define SW_SCOPE_FRAME  0
#define SW_SCOPE_STREAM 1

/* How a problem is handled in strict (client) mode. */
#define SW_SEV_VIOLATION 0 /* the server broke a rule: the decoder stops    */
#define SW_SEV_RESPONSE  1 /* the client answers with a non-fatal CLIENT_ERROR */
#define SW_SEV_INFO      2 /* allowed (forward compatibility): reported only */
#define SW_SEV_FATAL     3 /* the decoding itself failed: the decoder stops  */
#define SW_SEV_END       4 /* end of stream (truncation): reported only      */

/* Problem codes. The parameters are in sw_problem.v[]; "wide" values use two
 * entries, high half first. The canonical English text of each problem is
 * produced by the test tool (tests/describe.c), not by the library. */
enum sw_problem_code {
    /* stream scope: preamble */
    SW_P_TRUNC_PREAMBLE = 1,    /* -                                       */
    SW_P_BAD_MAGIC,             /* -                                       */
    SW_P_TRUNC_REASON,          /* -                                       */
    SW_P_UNKNOWN_STATUS,        /* v0 status                               */
    SW_P_AFTER_REFUSAL,         /* v0:v1 byte count (wide)                 */
    SW_P_VERSION_NOT_OFFERED,   /* v0 major, v1 minor                      */
    /* stream scope: framing */
    SW_P_TRUNC_HEADER,          /* v0:v1 offset (wide)                     */
    SW_P_TOO_LARGE,             /* v0:v1 offset, v2:v3 frame size, v4 max  */
    SW_P_TRUNC_FRAME,           /* v0:v1 offset, v2 length, v3 present     */
    SW_P_UNPROCESSED,           /* v0:v1 byte count (wide)                 */
    SW_P_ENDS_IN_DOCUMENT,      /* -                                       */
    SW_P_NOMEM,                 /* v0 bytes requested                      */
    /* frame scope: fatal decoding failures */
    SW_P_UNKNOWN_CRITICAL,      /* v0 opcode                               */
    SW_P_WRONG_DIRECTION,       /* v0 opcode                               */
    SW_P_SHORT,                 /* v0 need, v1 offset, v2 have             */
    SW_P_TLV_HEADER_TRUNC,      /* v0 offset                               */
    SW_P_TLV_OVERRUN,           /* v0 type, v1 offset, v2 length, v3 left  */
    /* frame scope: payload layout */
    SW_P_RESERVED_BYTE,
    SW_P_COLOR_RESERVED,
    SW_P_BORDER_RESERVED,
    SW_P_TRAILING,              /* v0 byte count                           */
    /* frame scope: session state */
    SW_P_AFTER_FATAL,
    SW_P_FIRST_NOT_ACK,
    SW_P_ACK_AFTER_HANDSHAKE,
    SW_P_OUTSIDE_DOCUMENT,
    /* frame scope: capabilities (HELLO_ACK) */
    SW_P_TLV_INVALID_TYPE,      /* v0 type                                 */
    SW_P_TLV_REPEATED,          /* v0 type                                 */
    SW_P_TLV_NOT_ALLOWED,       /* v0 type                                 */
    SW_P_TLV_SHORT,             /* v0 type, v1 need, v2 offset, v3 have    */
    SW_P_TLV_BAD_TABLE,         /* v0 strike size, v1 table type           */
    SW_P_ACK_MAX_MESSAGE,
    SW_P_ACK_PING_INTERVAL,
    SW_P_ACK_CHARSET,           /* v0 charset                              */
    SW_P_ACK_PIXEL_FORMAT,      /* v0 format                               */
    SW_P_FEATURE_RANGE,         /* v0 feature id (reserved or invalid)     */
    /* frame scope: ERROR */
    SW_P_ERROR_UNKNOWN_CODE,    /* v0 code, v1 fatal                       */
    SW_P_ERROR_SENDER,          /* v0 code                                 */
    SW_P_ERROR_FATAL_MISMATCH,  /* v0 code, v1 expected fatal              */
    SW_P_ERROR_FATAL_VALUE,
    SW_P_ERROR_INSIDE_DOCUMENT,
    /* frame scope: strings (v0 = SW_FIELD_*) */
    SW_P_STR_INVALID_UTF8,      /* v0 field, v1 byte index                 */
    SW_P_STR_FORBIDDEN_CHAR,    /* v0 field, v1 code point                 */
    SW_P_STR_UNDEFINED_BYTE,    /* v0 field, v1 byte, v2 charset           */
    SW_P_STR_FORBIDDEN_BYTE,    /* v0 field, v1 byte                       */
    /* frame scope: documents */
    SW_P_BEGIN_INSIDE_DOCUMENT,
    SW_P_REVISION_NOT_INCREASING, /* v0 revision, v1 previous              */
    SW_P_DOC_FLAGS,
    SW_P_DOC_NEGATIVE_SIZE,
    SW_P_DOC_WIDER_THAN_VIEWPORT,
    SW_P_DOC_OVER_BUDGET,       /* v0 cost, v1 budget                      */
    SW_P_URL_NOT_ASCII,
    SW_P_END_WITHOUT_BEGIN,
    SW_P_END_REVISION,          /* v0 revision, v1 BEGIN's revision        */
    SW_P_END_OBJECT_COUNT,      /* v0 object_count, v1 objects sent        */
    SW_P_END_COST,              /* v0:v1 objects cost (wide), v2 announced */
    /* frame scope: resources */
    SW_P_FONT_ID_RANGE,         /* v0 font id                              */
    SW_P_FONT_SIZE,
    SW_P_FONT_DECORATION,
    SW_P_IMAGE_ID_ZERO,
    SW_P_IMAGE_ZERO_SIZE,
    SW_P_IMAGE_NOT_SESSION_FORMAT, /* v0 format, v1 session format         */
    SW_P_IMAGE_FORMAT_UNDEFINED,   /* v0 format                            */
    SW_P_IMAGE_DATA_SIZE,       /* v0 data_size, v1:v2 stride*height (wide) */
    SW_P_IMAGE_EMPTY_CHUNK,
    /* frame scope: objects */
    SW_P_OBJECT_ID_ZERO,
    SW_P_HEADER_FLAGS,
    SW_P_PAINT_ORDER,           /* v0 paint_order, v1 previous             */
    SW_P_NEGATIVE_RECT,         /* v0 SW_FIELD_CLIP/BOUNDS/DEST            */
    SW_P_RECT_FLAGS,
    SW_P_BORDER_STYLE,
    SW_P_TEXT_FLAGS,
    SW_P_TEXT_EMPTY,
    SW_P_TEXT_COUNT_BYTES,      /* v0 char_count, v1 byte_count            */
    SW_P_TEXT_COUNT_CHARS,      /* v0 char_count, v1 characters in text    */
    SW_P_TEXT_IMPLICIT_FEATURE,
    SW_P_REGION_KIND,           /* v0 kind                                 */
    SW_P_REGION_ACTION,         /* v0 action                               */
    SW_P_REGION_FLAGS,
    SW_P_REGION_HREF_KIND,
    SW_P_REGION_HREF_LONG,
    SW_P_LAYER_PARENT,
    SW_P_LAYER_MODE,            /* v0 mode                                 */
    SW_P_LAYER_FIXED_VALUES,
    SW_P_LAYER_STICKY_FEATURE,
    SW_P_SEMANTIC_FEATURE,
    SW_P_SEMANTIC_FLAGS,
    SW_P_COUNT
};

/* Field names used in string and rectangle problems. */
#define SW_FIELD_TITLE  1
#define SW_FIELD_TEXT   2
#define SW_FIELD_CLIP   3
#define SW_FIELD_BOUNDS 4
#define SW_FIELD_DEST   5

typedef struct sw_problem {
    sw_u16 code;     /* enum sw_problem_code */
    sw_u8 scope;     /* SW_SCOPE_* */
    sw_u8 severity;  /* SW_SEV_* */
    sw_u32 v[6];
} sw_problem;

/* Called for every problem, in the order the rules are checked. It must not
 * call back into the decoder. */
typedef void (*sw_problem_fn)(void *user, const sw_problem *p);

/* --------------------------------------------------------------- messages */

typedef struct sw_str {
    const sw_u8 *p;  /* points into the input or the frame buffer */
    sw_u16 n;
} sw_str;

typedef struct sw_color {
    sw_u8 r, g, b;
} sw_color;

typedef struct sw_rect {
    sw_i32 x, y, w, h;   /* fx */
} sw_rect;

typedef struct sw_obj_header {
    sw_u32 object_id;
    sw_u32 parent_id;
    sw_u32 paint_order;
    sw_u8 header_flags;
    sw_u8 has_clip;
    sw_rect clip;
} sw_obj_header;

typedef struct sw_border {
    sw_u16 width;   /* ufx16 */
    sw_u8 style;
    sw_color color;
} sw_border;

typedef struct sw_msg_hello_ack {
    sw_u32 session_id;
    sw_u32 max_message;
    sw_u16 ping_interval;
    sw_u16 charset;
    sw_u8 pixel_format;
    const sw_u8 *tlvs;   /* TLV list, validated: iterate with sw_tlv_next */
    sw_u32 tlvs_len;
} sw_msg_hello_ack;

typedef struct sw_msg_begin {
    sw_u32 revision;
    sw_i32 width, height;
    sw_color background;
    sw_u16 flags;
    sw_u32 cost;
    sw_str url;
    sw_str title;
} sw_msg_begin;

typedef struct sw_msg_end {
    sw_u32 revision, object_count, build_ms;
} sw_msg_end;

typedef struct sw_msg_error {
    sw_u16 code;
    sw_u8 fatal;
    sw_u32 subject;
    sw_str message;
} sw_msg_error;

typedef struct sw_msg_rect {
    sw_obj_header h;
    sw_rect bounds;
    sw_u8 flags;
    sw_color fill;
    sw_border borders[4];   /* top, right, bottom, left */
} sw_msg_rect;

typedef struct sw_msg_text {
    sw_obj_header h;
    sw_u16 font_id;
    sw_color color;
    sw_i32 x, baseline;
    sw_u8 flags;            /* bit 0 IMPLICIT, bit 1 WIDE */
    sw_u16 char_count;
    sw_str text;
    const sw_u8 *advances;  /* raw; NULL if IMPLICIT. Use sw_text_advance */
} sw_msg_text;

typedef struct sw_msg_draw_image {
    sw_obj_header h;
    sw_u32 image_id;
    sw_rect dest;
} sw_msg_draw_image;

typedef struct sw_msg_region {
    sw_obj_header h;
    sw_rect bounds;
    sw_u8 kind, action;
    sw_u16 flags;
    sw_u32 target_node;
    sw_str href;
} sw_msg_region;

typedef struct sw_msg_layer {
    sw_obj_header h;
    sw_rect bounds;
    sw_u8 mode;
    sw_i32 sticky_top, limit_bottom;
} sw_msg_layer;

typedef struct sw_msg_semantic {
    sw_obj_header h;
    sw_rect bounds;
    sw_u8 flags;
    sw_u32 visual_id;
    sw_str text;
} sw_msg_semantic;

typedef struct sw_msg_define_font {
    sw_u16 font_id, face_id;
    sw_i32 size;
    sw_u16 strike;
    sw_u8 decoration;
} sw_msg_define_font;

typedef struct sw_msg_register_image {
    sw_u32 image_id;
    sw_u16 width, height;
    sw_u8 format;
    sw_u32 data_size;
} sw_msg_register_image;

typedef struct sw_msg_image_data {
    sw_u32 image_id;
    sw_u32 offset;
    sw_u32 data_len;    /* bytes that follow as SW_EV_IMAGE_CHUNK events */
} sw_msg_image_data;

typedef struct sw_message {
    sw_u16 op;
    sw_u32 length;       /* payload length */
    sw_wide offset;      /* stream offset of the frame header */
    sw_u32 cost;         /* document cost of an object (9.8), else 0 */
    sw_u8 checked;       /* 1 if the object rules ran (inside a document) */
    /* strict mode: a non-fatal CLIENT_ERROR the client must send, or 0 */
    sw_u16 response_code;
    sw_u32 response_subject;
    union {
        sw_u32 token;                    /* PING, PONG */
        sw_msg_hello_ack hello_ack;
        sw_msg_begin begin;
        sw_msg_end end;
        sw_msg_error error;
        sw_msg_rect rect;
        sw_msg_text text;
        sw_msg_draw_image draw_image;
        sw_msg_region region;
        sw_msg_layer layer;
        sw_msg_semantic semantic;
        sw_msg_define_font define_font;
        sw_msg_register_image register_image;
        sw_msg_image_data image_data;
        sw_u32 free_image_id;            /* FREE_IMAGE */
    } u;
} sw_message;

/* Server preamble (6.3). */
typedef struct sw_preamble {
    sw_u8 magic[4];
    sw_u8 major, minor;
    sw_u16 status;
    sw_u8 have;          /* bytes of the 8-byte preamble received */
    sw_u8 have_reason_len;
    sw_u16 reason_len;   /* announced */
    sw_str reason;       /* received so far (reason.n <= reason_len) */
} sw_preamble;

/* ----------------------------------------------------------------- events */

#define SW_EV_NEED_INPUT  0 /* all input consumed                          */
#define SW_EV_PREAMBLE    1 /* d->pre complete; status 0 = session started  */
#define SW_EV_MESSAGE     2 /* d->msg holds a decoded, checked message      */
#define SW_EV_IMAGE_CHUNK 3 /* d->chunk: IMAGE_DATA bytes (in the input)    */
#define SW_EV_IMAGE_END   4 /* the current IMAGE_DATA frame is complete     */
#define SW_EV_SKIPPED     5 /* an unknown optional frame was skipped        */
#define SW_EV_FATAL       6 /* terminal: d->fatal says why                  */

/* Why the decoder stopped (d->fatal.reason). */
#define SW_STOP_NONE        0
#define SW_STOP_PROTOCOL    1 /* the server broke a rule                     */
#define SW_STOP_TOO_LARGE   2 /* frame above max_message                     */
#define SW_STOP_UNSUPPORTED 3 /* unknown critical message                    */
#define SW_STOP_PREAMBLE    4 /* bad magic, refused, or unexpected version   */
#define SW_STOP_NOMEM       5 /* the frame buffer could not be allocated     */
#define SW_STOP_CLOSED      6 /* the server sent a fatal ERROR; no more input */

typedef struct sw_fatal {
    sw_u8 reason;          /* SW_STOP_* */
    sw_u16 problem;        /* the problem code that caused it */
    /* The CLIENT_ERROR the client sends before closing, or code 0: none. */
    sw_u16 client_error;
    sw_u32 subject;
    /* Set when the failing frame was complete (it is listed as a frame). */
    sw_u8 frame_complete;
    sw_u16 op;
    sw_u32 length;
    sw_wide offset;
} sw_fatal;

/* ------------------------------------------------------------- parameters */

typedef struct sw_params {
    sw_u32 max_message;      /* the client's LIMITS max_message (>= 6)       */
    sw_u8 preamble;          /* 1: the stream starts with the server preamble */
    sw_u8 strict;            /* 1: client mode, stop on the first violation;
                                0: checker mode, report and continue         */
    sw_u16 charset;          /* session charset (before HELLO_ACK)           */
    sw_u8 pixel_format;      /* session pixel format (before HELLO_ACK)      */
    sw_u16 features;         /* enabled features: SW_FEATURE_BIT(id), ids 1-5 */
    sw_u32 document_budget;  /* the client's LIMITS document_budget, 0 = none */
    sw_u16 viewport_width;   /* the client's VIEWPORT width, 0 = unknown      */
    sw_u32 reserve;          /* frame buffer bytes to allocate at init, 0 = on
                                demand                                       */
    sw_problem_fn on_problem;  /* optional */
    void *problem_user;
} sw_params;

void sw_params_default(sw_params *p);

/* ---------------------------------------------------------------- decoder */

/* The decoder state. Allocate it anywhere (static, stack or heap); its fields
 * are read-only for the caller. */
typedef struct sw_decoder {
    sw_params prm;
    sw_allocator mem;

    sw_u8 state;
    sw_u8 failed_frame;      /* stopped on a complete frame: count the rest */
    sw_wide pos;             /* bytes consumed so far */
    sw_wide after_stop;      /* bytes received after stopping */

    /* preamble and frame header */
    sw_preamble pre;
    sw_u8 hdr[8];
    sw_u8 hdr_have;
    sw_u16 op;
    sw_u32 length;
    sw_u32 got;              /* payload bytes received for this frame */
    sw_wide frame_offset;
    sw_u32 frames;           /* complete frames, saturating */

    /* frame buffer, grown on demand, reused */
    sw_u8 *buf;
    sw_size buf_cap;
    sw_u32 allocations;      /* successful allocations, for measurements */
    sw_size buf_peak;

    /* session state, all constant-size */
    sw_u16 charset;
    sw_u8 pixel_format;
    sw_u16 features;
    sw_u8 expect_ack;
    sw_u8 closed;            /* a fatal ERROR was received */
    sw_u8 in_doc;
    sw_u8 have_revision;
    sw_u32 last_revision;
    sw_u32 doc_revision;
    sw_u32 doc_objects;
    sw_wide doc_cost;
    sw_u32 doc_announced;
    sw_u8 doc_have_order;
    sw_u32 doc_order;
    sw_u8 doc_overflow_sent;

    /* per-frame */
    sw_u8 frame_violation;
    sw_u16 first_violation;
    sw_u8 nqueued;
    sw_problem queued[12];

    /* output */
    sw_message msg;
    sw_fatal fatal;
    const sw_u8 *chunk;
    sw_u32 chunk_len;
} sw_decoder;

/* Return values of sw_init. */
#define SW_OK      0
#define SW_E_PARAM 1
#define SW_E_NOMEM 2

int sw_init(sw_decoder *d, const sw_allocator *mem, const sw_params *prm);

/* Feeds input. Consumes bytes until an event is ready or the input is used
 * up, stores the number of bytes consumed in *used and returns the event.
 * Call again with the rest of the input after each event. Pointers in the
 * event (strings, chunks) stay valid until the next call. In the terminal
 * state every byte is consumed and counted, and SW_EV_NEED_INPUT returned. */
int sw_feed(sw_decoder *d, const sw_u8 *in, sw_size len, sw_size *used);

/* Ends the stream: reports truncation and an unfinished document through the
 * problem callback. Returns 1 if the stream ended cleanly, 0 otherwise. */
int sw_finish(sw_decoder *d);

/* Frees the frame buffer. The decoder may be initialized again afterwards. */
void sw_release(sw_decoder *d);

/* ---------------------------------------------------------------- helpers */

sw_u16 sw_get_u16(const sw_u8 *b);
sw_u32 sw_get_u32(const sw_u8 *b);
sw_i32 sw_get_i32(const sw_u8 *b);

/* Advance i of a TEXT run (fx). The run must not be IMPLICIT. */
sw_i32 sw_text_advance(const sw_msg_text *t, sw_u16 i);

/* Document cost of an object message (9.8). */
sw_u32 sw_object_cost(const sw_message *m);

/* Bits per pixel of a defined format (1-4), else 0. */
int sw_format_bpp(sw_u8 format);
/* stride * height for a defined format, as a wide value. */
sw_wide sw_image_data_size(sw_u16 width, sw_u16 height, sw_u8 format);

/* Wide arithmetic. */
sw_wide sw_wide_from(sw_u32 v);
sw_wide sw_wide_add(sw_wide a, sw_u32 b);
sw_wide sw_wide_mul(sw_u32 a, sw_u32 b);
int sw_wide_cmp(sw_wide a, sw_wide b);   /* -1, 0, 1 */

/* Checked 32-bit arithmetic: return 0 and leave *r unchanged on overflow. */
int sw_add_u32(sw_u32 a, sw_u32 b, sw_u32 *r);
int sw_mul_u32(sw_u32 a, sw_u32 b, sw_u32 *r);
int sw_add_i32(sw_i32 a, sw_i32 b, sw_i32 *r);
/* Device pixel of an fx value (2.3): floor((v + 32) / 64), any v. */
sw_i32 sw_fx_round(sw_i32 v);

/* Strings (3.1). */
int sw_charset_defined(sw_u16 charset);
/* UTF-8 (RFC 3629): returns 1 if valid and sets *count to the number of
 * scalar values, else 0 and *bad to the index of the first ill-formed
 * sequence. */
int sw_utf8_count(const sw_u8 *p, sw_u32 n, sw_u32 *count, sw_u32 *bad);
/* Decodes one UTF-8 scalar value at p (n bytes left); returns its length, or
 * 0 if no valid sequence starts there. */
int sw_utf8_decode(const sw_u8 *p, sw_u32 n, sw_u32 *cp);

/* ------------------------------------------------------------------- TLVs */

typedef struct sw_tlv_iter {
    const sw_u8 *p;
    sw_u32 len;
    sw_u32 pos;
} sw_tlv_iter;

void sw_tlv_begin(sw_tlv_iter *it, const sw_u8 *p, sw_u32 len);
/* Next entry of a validated list; returns 0 at the end. */
int sw_tlv_next(sw_tlv_iter *it, sw_u16 *type, const sw_u8 **value, sw_u32 *len);

typedef struct sw_tlv_value {
    sw_u16 type;
    sw_u32 extra;        /* bytes after the defined fields (ignored) */
    union {
        struct { sw_u16 width, height; } viewport;
        struct { sw_u8 count; const sw_u8 *formats; } pixel_formats;
        struct { sw_u16 count; const sw_u8 *rgb; } palette;
        struct { sw_u8 count; const sw_u8 *raw; } charsets;     /* u16 LE each */
        struct { sw_u32 max_message, image_cache, document_budget; } limits;
        struct {
            sw_u16 face_id;
            sw_u8 style, flags;
            sw_u16 charset;
            sw_str family;
            sw_u16 strike_count;
            const sw_u8 *strikes;     /* walk with sw_font_strike_next */
        } font;
        struct { sw_str name, platform; } peer_info;
        struct { sw_u16 count; const sw_u8 *raw; } features;     /* u16 LE each */
    } u;
} sw_tlv_value;

/* Decodes a known TLV value (types 1-8). Returns 1, or 0 with *err set to
 * SW_P_TLV_SHORT or SW_P_TLV_BAD_TABLE if the value is malformed. */
int sw_tlv_parse(sw_u16 type, const sw_u8 *v, sw_u32 n, sw_tlv_value *out, sw_problem *err);

typedef struct sw_strike {
    sw_u16 size;
    sw_i32 ascent, descent;
    sw_u8 table;          /* 0 none, 1 single-byte, 2 sparse */
    sw_u16 entries;       /* table 2: number of pairs */
    const sw_u8 *data;    /* table 1: 256 x ufx16; table 2: entries x (u32, ufx16) */
} sw_strike;

/* Walks the strikes of a FONT value that sw_tlv_parse accepted. */
const sw_u8 *sw_font_strike_next(const sw_u8 *p, sw_strike *s);

#endif /* SPLITWEB_H */
