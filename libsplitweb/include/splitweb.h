/*
 * libsplitweb: portable C89 library for the Splitweb display protocol 0.3.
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

#define SW_VERSION_MAJOR 0
#define SW_VERSION_MINOR 5
#define SW_HEADER_SIZE 6
#define SW_NO_LIMIT 0xFFFFFFFFUL
#define SW_MIN_MAX_MESSAGE 8192UL
#define SW_MAX_FONT_IDS 64
#define SW_OPTIONAL_BIT 0x8000U
#define SW_PLATFORM_OPS 0xF000U   /* 0xF000-0xFFFF: skipped if unknown (7.1) */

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
/* Navigation controls (10.7) and downloads (10.8) */
#define SW_OP_FORWARD            0x0107U
#define SW_OP_RELOAD             0x0108U
#define SW_OP_STOP               0x0109U
#define SW_OP_DOWNLOAD_ACCEPT    0x010AU
#define SW_OP_DOWNLOAD_CREDIT    0x010BU
#define SW_OP_DOWNLOAD_CANCEL    0x010CU
#define SW_OP_DOWNLOAD_OFFER     0x0205U
#define SW_OP_DOWNLOAD_DATA      0x0206U
#define SW_OP_DOWNLOAD_END       0x0207U
/* Scroll position (10.9, feature 8) and coverage masks (9.9, feature 9) */
#define SW_OP_SCROLL_TO          0x0208U
#define SW_OP_DRAW_MASK          0x0306U
/* Image placeholders (9.10, protocol 0.4) */
#define SW_OP_IMAGE_PLACEHOLDER  0x0307U
/* protocol 0.5, feature 13 INTERACTION (10.10, 10.11) */
#define SW_OP_INPUT_TEXT         0x010DU
#define SW_OP_INTERACTION_RESULT 0x0209U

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
/* coverage formats (9.9.1): mask resources, never a session pixel format */
#define SW_PF_MASK1  8
#define SW_PF_MASK2  9

#define SW_FEAT_SEMANTIC_TEXT     1
#define SW_FEAT_STICKY_LAYERS     2
#define SW_FEAT_IMAGE_STRETCH     3
#define SW_FEAT_IMPLICIT_ADVANCES 4
#define SW_FEAT_DEGRADED_TEXT     5
/* 6 is reserved (formerly NAVIGATION_CONTROLS) */
#define SW_FEAT_DOWNLOADS         7
#define SW_FEAT_SCROLL_POSITION   8
#define SW_FEAT_MASKS             9
#define SW_FEAT_MASKS_2BPP        10  /* requires 9 */
#define SW_FEAT_IMAGE_DEFLATE     11
#define SW_FEAT_IMAGE_JPEG        12
#define SW_FEAT_INTERACTION       13  /* requires 8 (protocol 0.5) */
#define SW_FEAT_LAST              13

/* Image codecs (4.4) and placeholder reasons (9.10.1). */
#define SW_CODEC_RAW     0
#define SW_CODEC_DEFLATE 1
#define SW_CODEC_JPEG    2
#define SW_DEFLATE_MIN_SIZE 7UL      /* 9.4.2 */
#define SW_JPEG_MIN_SIZE    136UL    /* 9.4.2: the shortest stream 4.6.1 allows */
#define SW_JPEG_MAX_WIDTH   4096U    /* 4.4 */
#define SW_PH_TOO_LARGE       1
#define SW_PH_CACHE_FULL      2
#define SW_PH_UNAVAILABLE     3
#define SW_PH_DECODING_FAILED 4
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
#define SW_ERR_DECODE_FAILED          12  /* client only, non-fatal (protocol 0.4) */
#define SW_ERR_DECODE_NO_MEMORY       13  /* client only, non-fatal (protocol 0.4) */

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
#define SW_SEV_SERVER_ERROR 5 /* the server broke a rule that the client does
                                 not enforce: reported only, never a stop or
                                 a response (10.5, D-131)                     */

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
    SW_P_RESERVED_FIELD,        /* a reserved u16 is not 0                 */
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
    SW_P_IMAGE_DATA_SIZE,       /* v0 decoded_size, v1:v2 stride*height (wide) */
    SW_P_IMAGE_EMPTY_CHUNK,
    SW_P_IMAGE_MASK_FEATURE,    /* v0 coverage format, v1 the feature it needs */
    SW_P_IMAGE_ID_NOT_ABOVE,    /* v0 image id, v1 highest id so far (9.4.5) */
    SW_P_IMAGE_CODEC_UNDEFINED, /* v0 codec                                 */
    SW_P_IMAGE_CODEC_FEATURE,   /* v0 codec, v1 the feature it needs         */
    SW_P_IMAGE_JPEG_MASK,       /* v0 coverage format                        */
    SW_P_IMAGE_JPEG_WIDTH,      /* v0 width                                  */
    SW_P_IMAGE_RAW_SIZE,        /* v0 encoded_size, v1 decoded_size          */
    SW_P_IMAGE_DEFLATE_SMALL,   /* v0 encoded_size                           */
    SW_P_IMAGE_JPEG_SMALL,      /* v0 encoded_size                           */
    SW_P_IMAGE_MAX_ENCODED,     /* v0 encoded_size, v1 max_encoded           */
    SW_P_IMAGE_MAX_DECODED,     /* v0:v1 decoded_cost (wide), v2 max_decoded */
    SW_P_PLACEHOLDER_REASON,    /* v0 reason                                 */
    SW_P_PLACEHOLDER_EMPTY,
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
    SW_P_REGION_KIND,           /* v0 kind (invalid or reserved)           */
    SW_P_REGION_ACTION,         /* v0 action (invalid or reserved)         */
    SW_P_REGION_FLAGS,          /* v0 kind: undefined flags for it         */
    SW_P_REGION_TEXT_KIND,      /* v0 kind: text must be empty for it      */
    SW_P_REGION_TEXT_LONG,
    SW_P_LAYER_PARENT,
    SW_P_LAYER_MODE,            /* v0 mode                                 */
    SW_P_LAYER_FIXED_VALUES,
    SW_P_LAYER_STICKY_FEATURE,
    SW_P_SEMANTIC_FEATURE,
    SW_P_SEMANTIC_FLAGS,
    SW_P_MASK_DEST_RANGE,       /* DRAW_MASK dest ends outside the fx range */
    /* frame scope: features and downloads (10.8.5) */
    SW_P_FEATURE_REPEATED,      /* v0 feature                              */
    SW_P_FEATURE_REQUIRES,      /* v0 feature, v1 the feature it requires  */
    SW_P_TLV_UNDEFINED,         /* v0 type (standard range, not defined)   */
    SW_P_TLV_EXTRA,             /* v0 type, v1 bytes after its fields      */
    SW_P_UNIMPLEMENTED_MESSAGE, /* v0 opcode, v1 feature (fatal)           */
    SW_P_FEATURE_NOT_OFFERED,   /* v0 feature                              */
    SW_P_FEATURE_MISSING,       /* v0 opcode, v1 feature                   */
    SW_P_DL_IN_DOCUMENT,
    SW_P_DL_ID_ZERO,
    SW_P_DL_ID_NOT_INCREASING,  /* v0 id, v1 previous                      */
    SW_P_DL_OFFER_FLAGS,
    SW_P_DL_SIZE_UNKNOWN,       /* size != 0 without SIZE_KNOWN            */
    SW_P_DL_FILENAME_LONG,
    SW_P_DL_URL_LONG,
    SW_P_DL_OFFER_OPEN,         /* v0 open id                              */
    SW_P_DL_NONE,               /* v0 opcode                               */
    SW_P_DL_WRONG_ID,           /* v0 id, v1 open id                       */
    SW_P_DL_EMPTY,
    SW_P_DL_OFFSET,             /* v0:v1 offset, v2:v3 expected            */
    SW_P_DL_CREDIT,             /* v0:v1 end of the data, v2:v3 credit     */
    SW_P_DL_SIZE,               /* v0:v1 end of the data, v2:v3 size       */
    SW_P_DL_MAX_SIZE,           /* v0:v1 end of the data, v2:v3 max_size   */
    SW_P_DL_MESSAGE_LONG,
    SW_P_DL_TOTAL,              /* v0:v1 total, v2:v3 bytes received       */
    SW_P_DL_COMPLETE_SIZE,      /* v0:v1 total, v2:v3 size                 */
    /* frame scope: SCROLL_TO (10.9) */
    SW_P_SCROLL_NEGATIVE,
    SW_P_SCROLL_REASON,         /* v0 reason (reserved)                    */
    SW_P_SCROLL_FLAGS,
    SW_P_SCROLL_URL_LONG,
    SW_P_SCROLL_INITIAL_OUTSIDE,
    SW_P_SCROLL_INITIAL_REVISION, /* v0 revision, v1 the open document's   */
    SW_P_SCROLL_INITIAL_TWICE,
    SW_P_SCROLL_INITIAL_URL,
    SW_P_SCROLL_FRAGMENT_INSIDE,
    /* session (milestone 2.5b): checks that need the tables */
    SW_P_FONT_REDEFINED,        /* v0 font id                              */
    SW_P_FACE_UNDECLARED,       /* v0 face id                              */
    SW_P_STRIKE0_NOT_SCALABLE,
    SW_P_STRIKE_UNDECLARED,     /* v0 strike, v1 face id                   */
    SW_P_FONT_UNDEFINED,        /* v0 font id                              */
    SW_P_IMPLICIT_NO_TABLE,
    SW_P_CACHE_OVER,            /* refused (10.5): v0:v1 U, v2:v3 encoded_cost
                                   (wide), v4 image_budget - decode_reserve    */
    SW_P_IMAGE_COUNT,           /* refused (10.5): v0 images held, v1 max_images */
    SW_P_DATA_UNREGISTERED,     /* v0 image id, never registered (above the
                                   highest id, or 0): a violation (9.4.5)      */
    SW_P_DATA_STALE,            /* v0 image id: not registered, at most the
                                   highest id: ignored (9.4.5)                 */
    SW_P_DATA_REFUSED,          /* v0 image id: a refused image's data, ignored */
    SW_P_DATA_COMPLETE,         /* v0 image id: no longer RECEIVING          */
    SW_P_CHUNK_OFFSET,          /* v0 offset, v1 expected                  */
    SW_P_DATA_EXCEEDS,          /* v0:v1 bytes received (wide), v2 encoded_size */
    SW_P_IMAGE_AVAILABLE,       /* v0 image id: complete and checked (a note) */
    SW_P_ZLIB_HEADER,           /* v0 image id, v1 SW_ZH_*, v2 value (4.5)   */
    SW_P_JPEG_STRUCTURE,        /* v0 image id, v1 SW_JS_*, v2-v4 values (4.6.1) */
    SW_P_JPEG_VALID,            /* v0 image id, v1 Nf, v2 luma H, v3 luma V (a note) */
    SW_P_IMAGE_INCOMPLETE_END,  /* v0 image id: RECEIVING at END_DOCUMENT (9.1) */
    SW_P_PIXEL_PADDING,         /* v0 image id, v1 row                     */
    SW_P_PIXEL_PAL8,            /* v0 image id, v1 index, v2 x, v3 y, v4 palette */
    SW_P_PIXEL_RGB555,          /* v0 image id, v1 x, v2 y                 */
    SW_P_FREE_UNKNOWN,          /* v0 image id, never registered: a violation */
    SW_P_FREE_STALE,            /* v0 image id: not registered, at most the
                                   highest id: ignored (9.4.5)                 */
    SW_P_FREE_REFUSED,          /* v0 image id: refused, ignored            */
    SW_P_FREE_REFERENCED,       /* v0 image id, v1 0: the document being
                                   received refers to it, 1: outside a
                                   document, the last document does (10.5) */
    SW_P_DRAW_UNREGISTERED,     /* v0 image id: not held, "Image unavailable" */
    SW_P_DRAW_REFUSED,          /* v0 image id: refused, "Image cache full"  */
    SW_P_DRAW_FAILED,           /* v0 image id: FAILED, "Image decoding failed" */
    SW_P_DRAW_INCOMPLETE,       /* v0 image id                             */
    SW_P_DRAW_STRETCH,
    SW_P_OBJECT_ID_TWICE,       /* v0 object id                            */
    SW_P_PARENT_NOT_LAYER,      /* v0 parent id                            */
    SW_P_VISUAL_UNKNOWN,        /* v0 visual id                            */
    SW_P_DRAW_IMAGE_MASK,       /* v0 image id: DRAW_IMAGE of a mask       */
    SW_P_DRAW_MASK_PIXEL,       /* v0 image id: DRAW_MASK of a pixel image */
    SW_P_MASK_INCOMPLETE,       /* v0 image id                             */
    SW_P_MASK_SIZE,             /* DRAW_MASK dest size differs from the mask's */
    SW_P_MASK_MISSING,          /* v0 image id: not held, nothing drawn (9.9.2);
                                   informational, a local diagnostic       */
    /* session: client resource limits (not protocol violations) */
    SW_P_IMAGE_NOMEM,           /* v0 image id: refused, OUT_OF_MEMORY     */
    SW_P_DOC_NOMEM,             /* v0 revision: document incomplete, OUT_OF_MEMORY */
    /* session, checker decoding at completion (D-133) */
    SW_P_IMAGE_DECODED,         /* v0 image id, v1 decoded_size: informational */
    SW_P_DEFLATE_DECODE,        /* v0 image id, v1 SW_DR_*, v2 bytes produced,
                                   v3 decoded_size: FAILED, the client answers
                                   DECODE_FAILED                           */
    SW_P_DECODE_NOMEM,          /* v0 image id: the checker could not decode it */
    SW_P_MASK_FAILED,           /* v0 image id: DRAW_MASK of a FAILED mask, nothing
                                   drawn: informational                    */
    /* frame scope: session state (added after the list above, C2e) */
    SW_P_ACK_FORMAT_NOT_OFFERED,/* v0 format: HELLO_ACK chose a pixel format the
                                   client did not offer; not activated     */
    /* frame scope: protocol 0.5, interaction (9.1, 9.5, 10.9, 10.11) */
    SW_P_REGION_ACTION_KIND,    /* v0 action, v1 kind: they do not match   */
    SW_P_REGION_PASSWORD_VALUE, /* a PASSWORD region carries a value       */
    SW_P_REGION_TEXT_ASCII,     /* LINK or experimental text not ascii     */
    SW_P_REGION_TARGET_ZERO,    /* target_node 0 with INTERACTION          */
    SW_P_REGION_FEATURE,        /* v0 kind: not LINK without INTERACTION   */
    SW_P_REGION_VALUES_TOTAL,   /* values of the document over 16384 bytes */
    SW_P_LINE_BREAK,            /* v0 SW_LB_*: a line-break rule broken    */
    SW_P_SAME_PAGE_FEATURE,     /* SAME_PAGE without INTERACTION           */
    SW_P_SAME_PAGE_FIRST,       /* SAME_PAGE on the first document         */
    SW_P_RESTORE_FEATURE,
    SW_P_RESTORE_OUTSIDE,
    SW_P_RESTORE_REVISION,      /* v0 revision, v1 the open document's     */
    SW_P_RESTORE_NOT_SAME_PAGE,
    SW_P_RESTORE_POSITION,
    SW_P_RESTORE_URL,
    SW_P_RESULT_INSIDE_DOCUMENT,
    SW_P_RESULT_OUTCOME,        /* v0 outcome (reserved)                   */
    SW_P_RESULT_FLAGS,
    SW_P_RESULT_NOT_SUBMITTED,  /* v0 outcome: NOT_SUBMITTED with it       */
    SW_P_SEQ_ZERO,
    SW_P_SEQ_NOT_INCREASING,    /* v0 seq, v1 previous                     */
    SW_P_RESULT_REVISION,       /* v0 revision, v1 latest completed        */
    SW_P_RESULT_REFRESH_NO_DOC,
    SW_P_RESULT_REFRESH_NOT_SAME,
    SW_P_RESULT_NAVIGATED,
    SW_P_COUNT
};

/* Field names used in string and rectangle problems. */
#define SW_FIELD_TITLE  1
#define SW_FIELD_TEXT   2
#define SW_FIELD_CLIP   3
#define SW_FIELD_BOUNDS 4
#define SW_FIELD_DEST   5
#define SW_FIELD_FILENAME 6
#define SW_FIELD_VALUE    7     /* a TEXT_INPUT region's value */
/* SW_P_LINE_BREAK kinds */
#define SW_LB_NOT_MULTILINE 0   /* a line break without MULTILINE */
#define SW_LB_LF_WITHOUT_CR 1
#define SW_LB_CR_WITHOUT_LF 2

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

typedef struct sw_msg_draw_mask {
    sw_obj_header h;
    sw_u32 image_id;
    sw_color color;
    sw_rect dest;
} sw_msg_draw_mask;

/* Region kinds, actions and flags (9.5). */
#define SW_RK_LINK       1
#define SW_RK_BUTTON     2
#define SW_RK_TEXT_INPUT 3
#define SW_RK_CHECKBOX   4
#define SW_RK_SELECT     5
#define SW_RA_REMOTE_CLICK 1
#define SW_RA_TEXT_ENTRY   2
#define SW_RF_SUBMIT     1      /* BUTTON */
#define SW_RF_CHECKED    1      /* CHECKBOX */
#define SW_RF_RADIO      2
#define SW_RF_MULTILINE  1      /* TEXT_INPUT */
#define SW_RF_PASSWORD   2
#define SW_RF_TRUNCATED  4
#define SW_RF_LOSSY      8
#define SW_REGION_TEXT_MAX   1024
#define SW_REGION_VALUES_MAX 16384UL
#define SW_DOC_SAME_PAGE 4      /* BEGIN_DOCUMENT flag (9.1) */

typedef struct sw_msg_region {
    sw_obj_header h;
    sw_rect bounds;
    sw_u8 kind, action;
    sw_u16 flags;
    sw_u32 target_node;
    sw_str text;           /* LINK: the URL (ascii); TEXT_INPUT: the value */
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
    sw_u8 codec;          /* SW_CODEC_* (4.4) */
    sw_u32 decoded_size;
    sw_u32 encoded_size;
    sw_u8 invalid;        /* set by the decoder: a 9.4.2 step 1 check failed, so
                             the registration is a violation, never refused */
} sw_msg_register_image;

typedef struct sw_msg_placeholder {
    sw_obj_header h;
    sw_rect dest;
    sw_u8 reason;         /* SW_PH_* (9.10.1) */
} sw_msg_placeholder;

typedef struct sw_msg_image_data {
    sw_u32 image_id;
    sw_u32 offset;
    sw_u32 data_len;    /* bytes that follow as SW_EV_IMAGE_CHUNK events */
} sw_msg_image_data;

/* Downloads (10.8). 64-bit fields are sw_wide. */
#define SW_DL_SIZE_KNOWN 1
#define SW_DL_COMPLETE   0
#define SW_DL_CANCELLED  1
#define SW_DL_FAILED     2
#define SW_DL_TOO_LARGE  3
#define SW_DL_REJECTED     1   /* DOWNLOAD_CANCEL reasons */
#define SW_DL_USER         2
#define SW_DL_WRITE_FAILED 3
#define SW_DL_REASON_TOO_LARGE 4
#define SW_DL_OTHER        5
#define SW_DL_FILENAME_MAX 255
#define SW_DL_URL_MAX      1024
#define SW_DL_MESSAGE_MAX  256

typedef struct sw_msg_download_offer {
    sw_u32 download_id;
    sw_u8 flags;
    sw_wide size;
    sw_str filename;     /* session charset; untrusted */
    sw_str url;          /* ascii */
} sw_msg_download_offer;

typedef struct sw_msg_download_data {
    sw_u32 download_id;
    sw_wide offset;
    sw_u32 data_len;     /* bytes that follow as SW_EV_DOWNLOAD_CHUNK events */
} sw_msg_download_data;

typedef struct sw_msg_download_end {
    sw_u32 download_id;
    sw_u8 status;        /* SW_DL_COMPLETE..; others are handled as FAILED */
    sw_wide total;
    sw_str message;
    sw_u8 state;         /* the client's state of the download before it: SW_DLS_* */
} sw_msg_download_end;

/* SCROLL_TO (10.9). disposition, set by the decoder: */
#define SW_SCROLL_INVALID 0     /* a violation in this frame: not applied         */
#define SW_SCROLL_AT_END  1     /* INITIAL: applies at END_DOCUMENT of revision   */
#define SW_SCROLL_NOW     2     /* FRAGMENT for the last completed document       */
#define SW_SCROLL_IGNORED 3     /* FRAGMENT for another revision                 */
#define SW_SCROLL_KEEP    4     /* RESTORE: keep the position at END_DOCUMENT    */
#define SW_SCROLL_INITIAL  0
#define SW_SCROLL_FRAGMENT 1
#define SW_SCROLL_RESTORE  2    /* feature 13 */
#define SW_SCROLL_URL_ONLY 1    /* flags */
#define SW_SCROLL_URL_MAX  1024
typedef struct sw_msg_scroll_to {
    sw_u32 revision;
    sw_i32 x, y;         /* fx, document coordinates; clamp before use */
    sw_u8 reason;        /* SW_SCROLL_INITIAL, _FRAGMENT, _RESTORE; others reserved */
    sw_u8 flags;
    sw_str url;          /* ascii; empty = unchanged */
    sw_u8 disposition;   /* SW_SCROLL_* above */
} sw_msg_scroll_to;

/* INTERACTION_RESULT (10.11). */
#define SW_OUT_NO_CHANGE  0
#define SW_OUT_REFRESHED  1
#define SW_OUT_NAVIGATED  2
#define SW_OUT_STALE      3
#define SW_OUT_REFUSED    4
#define SW_OUT_SUPERSEDED 5
#define SW_OUT_FAILED     6
#define SW_RESULT_NOT_SUBMITTED 1
typedef struct sw_msg_result {
    sw_u32 seq;
    sw_u8 outcome;
    sw_u8 flags;
    sw_u32 revision;
} sw_msg_result;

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
        sw_msg_draw_mask draw_mask;
        sw_msg_placeholder placeholder;
        sw_msg_region region;
        sw_msg_layer layer;
        sw_msg_semantic semantic;
        sw_msg_define_font define_font;
        sw_msg_register_image register_image;
        sw_msg_image_data image_data;
        sw_u32 free_image_id;            /* FREE_IMAGE */
        sw_msg_download_offer download_offer;
        sw_msg_download_data download_data;
        sw_msg_download_end download_end;
        sw_msg_scroll_to scroll_to;
        sw_msg_result result;            /* INTERACTION_RESULT */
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
#define SW_EV_SKIPPED     5 /* an unknown platform or experimental frame was skipped */
#define SW_EV_FATAL       6 /* terminal: d->fatal says why                  */
#define SW_EV_DOWNLOAD_CHUNK 7 /* d->chunk: DOWNLOAD_DATA bytes (in the input) */
#define SW_EV_DOWNLOAD_END   8 /* the current DOWNLOAD_DATA frame is complete */
#define SW_EV_BUSY        9 /* sw_session_feed only: a paint is active; the
                               call was refused, *used = 0, nothing changed */

/* Why the decoder stopped (d->fatal.reason). */
#define SW_STOP_NONE        0
#define SW_STOP_PROTOCOL    1 /* the server broke a rule                     */
#define SW_STOP_TOO_LARGE   2 /* frame above max_message                     */
#define SW_STOP_UNSUPPORTED 3 /* message not defined in this version         */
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
    sw_u16 features;         /* enabled features: SW_FEATURE_BIT(id), ids 1-13 */
    sw_u16 offered;          /* features the client offered in HELLO, as
                                SW_FEATURE_BIT; SW_OFFERED_ANY = not checked */
    sw_u16 offered_formats;  /* pixel formats the client offered in HELLO
                                (PIXEL_FORMATS), as SW_FORMAT_BIT; HELLO_ACK
                                must choose one of them; SW_OFFERED_ANY = not
                                checked (checker tools) */
    sw_u32 document_budget;  /* the client's LIMITS document_budget, 0 = none */
    sw_u32 max_encoded;      /* the client's LIMITS max_encoded                */
    sw_u32 max_decoded;      /* the client's LIMITS max_decoded                */
    sw_u8 image_limits;      /* 1 (default): check max_encoded and max_decoded;
                                0: not declared (checker tools)               */
    sw_u16 viewport_width;   /* the client's VIEWPORT width, 0 = unknown      */
    sw_u32 reserve;          /* frame buffer bytes to allocate at init, 0 = on
                                demand                                       */
    sw_problem_fn on_problem;  /* optional */
    void *problem_user;
} sw_params;

#define SW_OFFERED_ANY 0xFFFFU
/* A pixel format (SW_PF_PAL8 .. SW_PF_RGB888) in offered_formats. */
#define SW_FORMAT_BIT(f) ((sw_u16)(1U << ((f) - 1)))

void sw_params_default(sw_params *p);

/* The client's state of the open download (10.8.4). */
#define SW_DLS_IDLE       0
#define SW_DLS_OFFERED    1
#define SW_DLS_ACTIVE     2
#define SW_DLS_CANCELLING 3

/* The download state, constant in size. G = granted, R = received. */
typedef struct sw_download {
    sw_u8 state;             /* SW_DLS_* */
    sw_u8 size_known;
    sw_u32 id;               /* the open download (state != IDLE) */
    sw_u32 last_id;          /* highest download_id offered */
    sw_wide size;            /* if size_known */
    sw_wide max_size;        /* from DOWNLOAD_ACCEPT; all ones before it */
    sw_wide granted;         /* G */
    sw_wide received;        /* R */
} sw_download;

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
    sw_u8 hdr[12];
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
    sw_u8 doc_initials;      /* INITIAL and RESTORE frames in the open document (10.9) */
    sw_u8 doc_same_page;     /* the open document has SAME_PAGE (9.1) */
    sw_u8 completed_same_page;
    sw_u8 docs_begun;        /* saturating: SAME_PAGE is not allowed on the first */
    sw_u32 doc_values;       /* TEXT_INPUT value bytes in the open document (9.5) */
    /* 10.11: the last valid result's seq, and what completed since it */
    sw_u8 have_seq;
    sw_u32 last_seq;
    sw_u8 docs_since_result; /* saturating at 255 */
    sw_u8 fragment_since_result;
    sw_u8 have_completed;
    sw_u32 completed_revision; /* the last completed document */
    sw_u32 image_highest;    /* highest image id registered so far (9.4.5) */
    sw_download dl;

    /* per-frame */
    sw_u8 frame_violation;
    sw_u16 first_violation;
    sw_u32 frame_problems;   /* problems reported so far (wraps; differences only) */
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

typedef struct sw_writer sw_writer;   /* encoders, below */

/* The client's side of the open download (10.8). Each checks the state and
 * the arithmetic of 10.8.3, updates the download and, if w is not NULL,
 * appends the message to w. They return SW_OK, SW_E_PARAM (wrong state or a
 * value out of range; nothing changes) or the writer's error. */
int sw_dl_accept(sw_decoder *d, sw_writer *w, sw_u32 credit, sw_wide max_size);
/* Grants credit for bytes stored; the outstanding credit G - R may not exceed
 * 2^32 - 1. */
int sw_dl_credit(sw_decoder *d, sw_writer *w, sw_u32 credit);
/* Declines (OFFERED) or cancels (ACTIVE) the open download: CANCELLING. */
int sw_dl_cancel(sw_decoder *d, sw_writer *w, sw_u8 reason);
/* G - R, the credit the server may still use (0 if none is open). */
sw_wide sw_dl_outstanding(const sw_decoder *d);

/* Ends the stream: reports truncation and an unfinished document through the
 * problem callback. Returns 1 if the stream ended cleanly, 0 otherwise. */
int sw_finish(sw_decoder *d);

/* Frees the frame buffer. The decoder may be initialized again afterwards. */
void sw_release(sw_decoder *d);

/* ---------------------------------------------------------------- helpers */

sw_u16 sw_get_u16(const sw_u8 *b);
sw_u32 sw_get_u32(const sw_u8 *b);
sw_wide sw_get_u64(const sw_u8 *b);   /* u64 as two halves */
sw_i32 sw_get_i32(const sw_u8 *b);

/* Advance i of a TEXT run (fx). The run must not be IMPLICIT. */
sw_i32 sw_text_advance(const sw_msg_text *t, sw_u16 i);

/* Document cost of an object message (9.8). */
sw_u32 sw_object_cost(const sw_message *m);

/* Bits per pixel of a defined pixel format (8, 16 or 24), else 0. */
int sw_format_bpp(sw_u8 format);
/* Bits per pixel of a resource format: a pixel format or a coverage format
   (MASK1 1, MASK2 2), else 0. */
int sw_resource_bpp(sw_u8 format);
/* 1 if the format is a coverage format (9.9.1). */
int sw_format_is_mask(sw_u8 format);
/* Coverage value of pixel x of one row of a mask (9.9.1): 0-1 for MASK1, 0-3
   for MASK2. row points at the row's first byte; x < width. */
sw_u8 sw_mask_value(const sw_u8 *row, sw_u8 format, sw_u32 x);
/* Reference value R of one 8-bit channel for MASK2 coverage v (0-3), mask
   colour channel c and destination channel d (9.9.5):
   floor((v * c + (3 - v) * d + 1) / 3). v = 0 gives d, v = 3 gives c. */
sw_u8 sw_mask_mix(sw_u8 v, sw_u8 c, sw_u8 d);
/* stride * height for a resource format, as a wide value. */
sw_wide sw_image_data_size(sw_u16 width, sw_u16 height, sw_u8 format);

/* Structural checks at completion (9.4.2 step 3), without decoding. The data
 * is read through rd: it returns a pointer to the bytes at offset (< size)
 * and sets *n to how many are contiguous there (>= 1), or NULL if it cannot.
 * Each problem goes to pf with a SW_ZH_* or SW_JS_* code and up to four
 * values; the checks continue after a problem where the reference does. */
typedef const sw_u8 *(*sw_read_fn)(void *user, sw_u32 offset, sw_u32 *n);
typedef void (*sw_check_fn)(void *user, sw_u16 what, sw_u32 a, sw_u32 b, sw_u32 c, sw_u32 d);

/* zlib header (4.5): returns 1 if it is valid. */
#define SW_ZH_MISSING 1   /* fewer than 2 bytes                       */
#define SW_ZH_CM      2   /* a: CM                                    */
#define SW_ZH_CINFO   3   /* a: CINFO                                 */
#define SW_ZH_FCHECK  4
#define SW_ZH_FDICT   5
int sw_zlib_header(const sw_u8 *p, sw_u32 n, sw_check_fn pf, void *pu);

/* JPEG structure (4.6.1). Returns 1 if valid; then info has the frame. */
typedef struct sw_jpeg_info {
    sw_u8 nf;             /* 1 (grey) or 3 (YCbCr) */
    sw_u8 h, v;           /* luma sampling factors */
} sw_jpeg_info;
enum sw_jpeg_problem {
    SW_JS_NO_SOI = 1, SW_JS_ENDS_BEFORE_SOS, SW_JS_NO_MARKER /* a offset */,
    SW_JS_MARKER_BEFORE_SOS /* a marker */, SW_JS_SEG_TRUNC /* a marker */,
    SW_JS_SEG_LENGTH /* a marker, b length */, SW_JS_SEG_PAST_END /* a marker, b length */,
    SW_JS_DQT_PRECISION /* a Pq */, SW_JS_DQT_ID /* a Tq */, SW_JS_DQT_SHORT,
    SW_JS_DQT_ZERO /* a Tq */, SW_JS_DHT_CLASS /* a Tc, b Th */, SW_JS_DHT_COUNTS_TRUNC,
    SW_JS_DHT_TOTAL /* a Tc, b Th, c codes */, SW_JS_DHT_SYMS_TRUNC,
    SW_JS_DHT_PREFIX /* a Tc, b Th, c 1 over-subscribed / 0 all-ones code */,
    SW_JS_DHT_DC_SYMBOL /* a Th */, SW_JS_SOF_SECOND, SW_JS_SOF_TRUNC,
    SW_JS_SOF_PRECISION /* a P */, SW_JS_SOF_SIZE /* a X, b Y, c width, d height */,
    SW_JS_SOF_NF /* a Nf */, SW_JS_SOF_LENGTH, SW_JS_SOF_IDS, SW_JS_SOF_GREY_SAMPLING,
    SW_JS_SOF_LUMA /* a H, b V */, SW_JS_SOF_CHROMA, SW_JS_SOF_QT /* a component, b Tq */,
    SW_JS_SOS_BEFORE_SOF, SW_JS_SOS_LENGTH, SW_JS_SOS_COMPONENTS,
    SW_JS_SOS_SELECTORS /* a Td, b Ta */, SW_JS_SOS_NO_DC /* a Td */, SW_JS_SOS_NO_AC /* a Ta */,
    SW_JS_SOS_PARAMS /* a Ss, b Se, c Ah/Al */, SW_JS_NO_EOI, SW_JS_AFTER_EOI,
    SW_JS_RST /* a n */, SW_JS_FILL, SW_JS_MARKER_AFTER_SOS /* a marker */,
    SW_JS_NOT_ALLOWED /* a marker */, SW_JS_UNREADABLE /* the data could not be read */
};
int sw_jpeg_structure(sw_read_fn rd, void *ru, sw_u32 size, sw_u16 width, sw_u16 height,
                      sw_check_fn pf, void *pu, sw_jpeg_info *info);

/* Wide arithmetic. */
sw_wide sw_wide_from(sw_u32 v);
sw_wide sw_wide_add(sw_wide a, sw_u32 b);
sw_wide sw_wide_mul(sw_u32 a, sw_u32 b);
int sw_wide_cmp(sw_wide a, sw_wide b);   /* -1, 0, 1 */
/* a + b, a - b (a >= b): return 0 on overflow or underflow, *out unchanged. */
int sw_wide_add_ok(sw_wide a, sw_wide b, sw_wide *out);
int sw_wide_sub_ok(sw_wide a, sw_wide b, sw_wide *out);
sw_wide sw_wide_max(void);               /* 2^64 - 1 */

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
    sw_u32 extra;        /* bytes after the defined fields (a violation, 5.1) */
    union {
        struct { sw_u16 width, height; } viewport;
        struct { sw_u8 count; const sw_u8 *formats; } pixel_formats;
        struct { sw_u16 count; const sw_u8 *rgb; } palette;
        struct { sw_u8 count; const sw_u8 *raw; } charsets;     /* u16 LE each */
        struct {
            sw_u32 max_message, document_budget, max_images, image_budget,
                   decode_reserve, max_encoded, max_decoded;
        } limits;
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

/* ================================================================ session */

/* Milestone 2.5b. The session owns one decoder, feeds it, and keeps the
 * tables a client needs: fonts, images and the display tree of the current
 * document (docs/DECISIONS.md D-065 to D-073). */

/* Memory accounting (D-068). Every heap allocation of the decoder and the
 * session goes through it. A block of n bytes is charged
 * round_up(n, granule) + overhead; limits are checked before allocating. */
typedef struct sw_mem {
    sw_allocator base;        /* the caller's allocator */
    sw_u32 limit;             /* most charged bytes live at once; 0 = none */
    sw_u32 granule;           /* >= 1 */
    sw_u32 overhead;          /* per block */
    sw_u32 live, peak;        /* charged bytes */
    sw_u32 blocks;            /* live blocks */
    sw_u32 allocations;       /* successful allocations */
    sw_u32 failures;          /* allocations that failed (limit or allocator) */
} sw_mem;

/* Charge of an n-byte block; 0 if it does not fit 32 bits. */
sw_u32 sw_mem_charge(const sw_mem *m, sw_size n);
/* An account over base: limit 0 means none; granule 0 counts as 1. */
void sw_mem_init(sw_mem *m, const sw_allocator *base, sw_u32 limit, sw_u32 granule,
                 sw_u32 overhead);
/* The counted allocator of m: charges before allocating, refuses above the limit. */
void sw_mem_allocator(sw_mem *m, sw_allocator *out);

/* Images (9.4, protocol 0.4). A sink stores an image's encoded bytes (D-067,
 * D-131): encoded_size bytes, which for RAW are the pixels themselves (stride x
 * height, top-down). create() is called once, at registration, before anything
 * of the image is stored; it must reserve everything the image needs (the
 * registration is atomic: a NULL return refuses it with OUT_OF_MEMORY).
 * write() gets n bytes at offset, in order and contiguous, never beyond
 * encoded_size. read() returns the stored bytes from offset (offset <
 * encoded_size) and sets *n to the number of contiguous bytes there (>= 1), or
 * returns NULL if the sink keeps no bytes; it is called only on complete
 * images. mem is the session's accounting allocator. */
typedef struct sw_image_info {
    sw_u32 image_id;
    sw_u16 width, height;
    sw_u8 format;
    sw_u8 codec;              /* SW_CODEC_* */
    sw_u32 stride;            /* of the decoded form */
    sw_u32 decoded_size;
    sw_u32 encoded_size;
} sw_image_info;

typedef struct sw_image_sink {
    void *(*create)(void *user, const sw_allocator *mem, const sw_image_info *info);
    void (*write)(void *user, void *image, const sw_image_info *info,
                  sw_u32 offset, const sw_u8 *p, sw_u32 n);
    const sw_u8 *(*read)(void *user, void *image, const sw_image_info *info,
                         sw_u32 offset, sw_u32 *n);
    void (*destroy)(void *user, const sw_allocator *mem, void *image,
                    const sw_image_info *info);
    void *user;
} sw_image_sink;

/* Decoded copies of DEFLATE and JPEG images (C2e, D-134 E2): the L1 cache.
 * The platform holds the bytes (a DIB on Win32); libsplitweb decides what is
 * resident and accounts for it. create() returns a copy of decoded_size bytes
 * in rows of info->stride, or NULL (a memory failure); row() returns row y
 * (0 = top) of a live copy and never fails; destroy() frees it. decoding(),
 * optional, is called once before each decode (a wait cursor, a status
 * line). mem is the session's accounting allocator. */
typedef struct sw_copy_ops {
    void *(*create)(void *user, const sw_allocator *mem, const sw_image_info *info);
    sw_u8 *(*row)(void *user, void *copy, const sw_image_info *info, sw_u16 y);
    void (*destroy)(void *user, const sw_allocator *mem, void *copy,
                    const sw_image_info *info);
    void (*decoding)(void *user, const sw_image_info *info);
    void *user;
} sw_copy_ops;

/* The default sink: one block of encoded_size bytes, allocated by create (the
 * handle is a pointer to it; for RAW it is the top-down pixel block). The null
 * sink stores nothing (checker tools): with it, the completion checks of
 * DEFLATE and JPEG images cannot run and such images end FAILED. */
void sw_sink_default(sw_image_sink *s);
void sw_sink_null(sw_image_sink *s);

/* Decoding (9.4.2 step 4; D-133). One synchronous decode of one complete
 * DEFLATE or JPEG image into storage the caller allocated beforehand.
 * - The encoded bytes are read in place through read (the sink's spans).
 * - row(y) returns the stride writable bytes of row y (0 = top) of the
 *   decoded form; it is never NULL. Nothing is written outside the rows.
 *   DEFLATE writes exactly decoded_size bytes, row after row (the last row
 *   may be shorter when decoded_size is not stride x height, which only a
 *   checker keeping an invalid registration asks for); JPEG needs the
 *   registration's layout and writes the pixels of PROTOCOL.md 4.7 and
 *   zero padding.
 * - Every allocation is charged to ws (the workspace account W) before it
 *   is made; on return ws->live is what it was on entry.
 * - JPEG to PAL8 needs the session palette (r, g, b x palette_n).
 * - check_pal8 (DEFLATE, PAL8): an index >= palette_n fails the decode
 *   (D-133, I1); the checker leaves it 0 and reports pixels itself.
 * The function keeps no state; it is reentrant. */
#define SW_DEC_OK          0  /* decoded */
#define SW_DEC_FAILED      1  /* the data is bad: the image becomes FAILED */
#define SW_DEC_NOMEM       2  /* the workspace was short: the image stays AVAILABLE */
#define SW_DEC_UNSUPPORTED 3  /* not DEFLATE or JPEG, or a build without codecs */
#define SW_DEC_PARAM       4  /* an invalid request (a caller error) */

/* Why a decode failed (diagnostic; the outcome is the status). */
#define SW_DR_NONE       0
#define SW_DR_INVALID    1    /* DEFLATE: the data is invalid */
#define SW_DR_ADLER      2    /* DEFLATE: the Adler-32 does not match */
#define SW_DR_OVERRUN    3    /* DEFLATE: the output would exceed decoded_size */
#define SW_DR_TRUNCATED  4    /* DEFLATE: the input ends before the stream does */
#define SW_DR_TRAILING   5    /* DEFLATE: bytes follow the end of the stream */
#define SW_DR_SHORT      6    /* DEFLATE: the stream ends before decoded_size */
#define SW_DR_JPEG_ERROR 7    /* JPEG: the decoder raised an error (detail) */
#define SW_DR_JPEG_WARNING 8  /* JPEG: the decoder reported a warning (detail) */
#define SW_DR_GEOMETRY   9    /* JPEG: the frame does not match the registration */
#define SW_DR_UNREADABLE 10   /* the sink returned no data */
#define SW_DR_PAL8_INDEX 11   /* DEFLATE PAL8: an index >= palette_n (x, y) */
#define SW_DR_MEMORY     12   /* NOMEM */

typedef sw_u8 *(*sw_row_fn)(void *user, sw_u16 y);

/* Persistent PAL8 colour map (D2, D5.4): eliminates repeated nearest-colour
 * searches across JPEG decodes for a fixed session palette (PROTOCOL.md 4.7, 6.5).
 * - SW_PAL8_MAP_AUTO (0): uses the build-time 32 KiB stand-in LUT when the
 *   palette matches it byte-for-byte (0 B heap, 0 ms init), else allocates a
 *   persistent 32 KiB complete LUT populated eagerly on first JPEG decode via
 *   the box-pruned inverse-colormap builder.
 * - SW_PAL8_MAP_LAZY (1): always persistent lazy table (36 KiB: 32 KiB table
 *   + 4 KiB bitset), no static LUT.
 * - SW_PAL8_MAP_COMPLETE (2): static stand-in LUT if matching, else allocates a
 *   32 KiB complete table on first use.
 * - SW_PAL8_MAP_COMPLETE_FORCE (3): always allocates and fills a 32 KiB complete
 *   table on first use. */
#define SW_PAL8_MAP_BYTES_COMPLETE 32768UL
#define SW_PAL8_MAP_BYTES_LAZY     36864UL  /* 32 768 table + 4 096 bitset */

#define SW_PAL8_MAP_AUTO           0
#define SW_PAL8_MAP_LAZY           1
#define SW_PAL8_MAP_COMPLETE       2
#define SW_PAL8_MAP_COMPLETE_FORCE 3

#define SW_PAL8_KIND_NONE     0
#define SW_PAL8_KIND_STATIC   1
#define SW_PAL8_KIND_LAZY     2
#define SW_PAL8_KIND_COMPLETE 3

typedef struct sw_pal8_map {
    const sw_u8 *lut;         /* 32 768 bytes when ready (static or owned), else NULL */
    sw_u8 *owned;             /* heap block of owned_bytes, or NULL */
    sw_u32 owned_bytes;       /* 0, 32 768 or 36 864 */
    sw_u8 *filled;            /* 4 096-byte bitset inside owned when lazy, else NULL */
    sw_u8 kind;               /* SW_PAL8_KIND_* */
} sw_pal8_map;

void sw_pal8_map_init(sw_pal8_map *m);
/* Prepares m for palette[0..palette_n*3) if not already prepared. Returns 1 on
 * success, 0 on invalid parameters or allocation failure (m stays uninitialized). */
int sw_pal8_map_prepare(sw_pal8_map *m, const sw_allocator *mem, const sw_u8 *palette,
                        sw_u16 palette_n, int mode);
void sw_pal8_map_free(sw_pal8_map *m, const sw_allocator *mem);
/* 1 if palette_n == 256 and palette matches the built-in stand-in palette byte-for-byte. */
int sw_pal8_is_standin(const sw_u8 *palette, sw_u16 palette_n);

/* JPEG SIMD dispatch (D4). Only the libjpeg-turbo MMX configuration (SW_JPEG_MMX) has
 * SIMD routines: libjpeg-turbo 3.2.1's original-MMX decoder routines (integer IDCTs,
 * upsampling, YCbCr to RGB), chosen per decode by CPUID with the scalar code as the
 * fallback. Every other configuration decodes with scalar code whatever the mode.
 * - SW_SIMD_AUTO (0, the default): the MMX routines when the CPU reports MMX.
 * - SW_SIMD_OFF (1): scalar code only (tests, benchmarks, comparison runs).
 * The output of both modes is identical (D4 equivalence tests). */
#define SW_SIMD_AUTO 0
#define SW_SIMD_OFF  1

/* JPEG decoder settings (sw_decode_req.jpeg_opts; D5 decoder evaluation). 0 is the default:
 * the accurate integer IDCT (JDCT_ISLOW) and fancy chroma upsampling. These settings change
 * JPEG pixels (they are approximations), never geometry or the other codecs.
 * - SW_JPEG_FAST_IDCT: the fast integer IDCT (JDCT_IFAST);
 * - SW_JPEG_NO_FANCY: no fancy upsampling (do_fancy_upsampling FALSE): replicated chroma, and
 *   for 4:2:0 and 4:2:2 the library's merged upsampling and colour conversion where it has one.
 * Other bits are a parameter error. */
#define SW_JPEG_FAST_IDCT 1U
#define SW_JPEG_NO_FANCY  2U
#define SW_JPEG_OPTS_ALL  3U

/* sw_simd_caps(): SW_SIMD_CAP_BUILD when the library has the MMX routines, and
 * SW_SIMD_CAP_MMX when, in such a build, the CPU reports MMX (CPUID leaf 1 EDX bit 23,
 * CPUID used only after the EFLAGS ID test). Computed at each call: no state is kept. */
#define SW_SIMD_CAP_BUILD 1U
#define SW_SIMD_CAP_MMX   2U
/* SW_SIMD_CAP_COUNT: a diagnostic build that counts calls into the MMX routines
 * (sw_decode_result.simd_calls); absent in a performance build (SW_SIMD_NOCOUNT). */
#define SW_SIMD_CAP_COUNT 4U
unsigned sw_simd_caps(void);

typedef sw_u32 (*sw_clock_fn)(void *user);

/* Phase-level timing and PAL8 miss instrumentation (D5.3; diagnostic only).
 * All durations are raw clock ticks from sw_clock_fn (0 when no clock is set). */
typedef struct sw_decode_phase {
    sw_u32 t_copy;            /* copy.create (allocation) */
    sw_u32 t_lut;             /* sw_pal8_map_prepare */
    sw_u32 t_codec;           /* sw_image_decode */
    sw_u32 t_setup;           /* JPEG header, start_decompress, finish_decompress */
    sw_u32 t_scan;            /* JPEG scanlines (IDCT, upsampling, YCbCr->RGB) */
    sw_u32 t_conv;            /* JPEG sw_conv_row (RGB->PAL8/RGB555 + row writes) */
    sw_u32 t_scan_max;        /* slowest single scanline */
    sw_u32 t_conv_max;        /* slowest single row conversion */
    sw_u16 scan_max_y;
    sw_u16 conv_max_y;
    sw_u32 pal8_new;          /* new PAL8 LUT entries filled during this decode */
    sw_u32 simd_calls;        /* MMX routine calls during this decode */
    sw_u32 clock_calls;       /* clock callbacks taken across decode_one */
    sw_u8 status;             /* SW_DEC_* */
    sw_u8 ok;                 /* 1 iff decoded copy was produced */
    sw_u8 pal8_kind;          /* SW_PAL8_KIND_* active for this decode (0 if none) */
} sw_decode_phase;

typedef struct sw_decode_req {
    const sw_image_info *info;
    sw_read_fn read;
    void *read_user;
    sw_row_fn row;
    void *row_user;
    sw_mem *ws;
    const sw_u8 *palette;
    sw_u16 palette_n;
    sw_u8 check_pal8;
    sw_pal8_map *pal8_map;    /* optional prepared persistent PAL8 map (D2); NULL: workspace */
    sw_u8 simd;               /* SW_SIMD_AUTO (0) or SW_SIMD_OFF */
    sw_u8 jpeg_opts;          /* JPEG decoder settings, SW_JPEG_* bits (D5); 0: the default */
    sw_clock_fn clock;        /* optional phase clock (D5.3); NULL: zero clock calls */
    void *clock_user;
} sw_decode_req;

typedef struct sw_decode_result {
    sw_u8 status;             /* SW_DEC_* (also the return value) */
    sw_u8 reason;             /* SW_DR_* */
    sw_u16 detail;            /* JPEG: the libjpeg message code */
    sw_u32 produced;          /* DEFLATE: output bytes written */
    sw_u16 x, y;              /* PAL8_INDEX: the first bad pixel */
    sw_u8 simd;               /* JPEG: 1 when the MMX routines were enabled for the decode */
    sw_u32 simd_calls;        /* JPEG: calls into the MMX routines during the decode (0: none ran) */
    sw_u16 simd_routines;     /* JPEG: SW_SIMD_R_* bits of the MMX routines that ran (diagnostic) */
    sw_u32 pal8_new;          /* JPEG PAL8: new lazy LUT entries filled during this decode */
    sw_u32 t_setup;           /* JPEG: raw clock ticks outside scanline loop */
    sw_u32 t_scan;            /* JPEG: raw clock ticks in jpeg_read_scanlines */
    sw_u32 t_conv;            /* JPEG: raw clock ticks in sw_conv_row */
    sw_u32 t_scan_max;        /* JPEG: slowest single scanline (ticks) */
    sw_u32 t_conv_max;        /* JPEG: slowest single row conversion (ticks) */
    sw_u16 scan_max_y;
    sw_u16 conv_max_y;
    sw_u32 clock_calls;       /* clock callbacks taken inside decoder */
} sw_decode_result;

/* The MMX routines (sw_decode_result.simd_routines, diagnostic builds only; D5): which of
 * upstream's original-MMX decoder routines ran during a decode. */
#define SW_SIMD_R_YCC_RGB      0x001U
#define SW_SIMD_R_H2V1_UP      0x002U
#define SW_SIMD_R_H2V2_UP      0x004U
#define SW_SIMD_R_H2V1_FANCY   0x008U
#define SW_SIMD_R_H2V2_FANCY   0x010U
#define SW_SIMD_R_H2V1_MERGED  0x020U
#define SW_SIMD_R_H2V2_MERGED  0x040U
#define SW_SIMD_R_IDCT_ISLOW   0x080U
#define SW_SIMD_R_IDCT_IFAST   0x100U
#define SW_SIMD_R_IDCT_2X2     0x200U
#define SW_SIMD_R_IDCT_4X4     0x400U

int sw_image_decode(const sw_decode_req *req, sw_decode_result *res);

/* Slot states of the image table. */
#define SW_IMG_FREE    0
#define SW_IMG_LIVE    1      /* registered: see sw_image.status */
#define SW_IMG_REFUSED 2      /* a refusal record (10.5), bounded */

/* States of a registered image (9.4.1). */
#define SW_IS_RECEIVING 0
#define SW_IS_AVAILABLE 1
#define SW_IS_FAILED    2

typedef struct sw_image {
    sw_u32 id;
    sw_u16 width, height;
    sw_u32 filled;            /* encoded bytes received */
    sw_u32 decoded_size;      /* as registered */
    sw_u32 encoded_size;      /* as registered */
    sw_wide encoded_cost;     /* 64 + encoded_size, counted in U (10.5) */
    void *handle;             /* the sink's storage */
    sw_u32 seq;               /* refusal order */
    sw_u16 pad_row;           /* checker: first row with non-zero padding */
    sw_u16 bad_x, bad_y;      /* checker: first invalid pixel */
    sw_u8 bad_value;
    sw_u8 format;             /* as registered (SW_PF_*); MASK1/MASK2: a mask */
    sw_u8 codec;              /* as registered (SW_CODEC_*) */
    sw_u8 state;              /* SW_IMG_* */
    sw_u8 status;             /* SW_IS_*, for SW_IMG_LIVE */
    sw_u8 flags;              /* internal */
    /* image store (C2e, D-134); internal */
    void *copy;               /* the decoded copy (L1), or NULL */
    sw_wide mf_released;      /* released-bytes counter at the memory failure */
    sw_u32 mf_docs;           /* ended-documents counter at the memory failure */
    sw_u32 mf_soft_gen;       /* l1_soft_gen at a soft-limit memory failure (D5.2) */
    sw_u32 nomem_rev;         /* revision of the last DECODE_NO_MEMORY */
    sw_u16 lru_prev, lru_next;/* least-recently-used list (slot indices) */
    sw_u16 paint_next;        /* paint list (slot index) */
    sw_u16 sflags;            /* store flags */
    sw_u8 fail_reason;        /* SW_DR_* of a FAILED image */
} sw_image;

/* Fonts defined by the server (session scope, ids 1-64). */
typedef struct sw_font {
    sw_i32 size;              /* fx */
    sw_i32 ascent, descent;   /* fx, of the matched strike; 0 if unknown */
    const sw_u8 *table;       /* matched strike's advance table, in the
                                 client's FONT capability bytes, or NULL */
    sw_u16 face_id, strike;
    sw_u16 entries;           /* table 2: number of pairs */
    sw_u8 table_type;         /* 0 none, 1 single-byte, 2 sparse */
    sw_u8 decoration;
    sw_u8 defined;
} sw_font;

/* Display tree records (D-066). Records follow each other in blocks; every
 * record starts with sw_rec, then a clip rectangle if SW_RF_CLIP, then the
 * body of its type. No pointers: the layout is the same on every 32- and
 * 64-bit platform. Read them with the accessors below. */
#define SW_REC_RECT     1
#define SW_REC_TEXT     2
#define SW_REC_IMAGE    3
#define SW_REC_REGION   4
#define SW_REC_LAYER    5
#define SW_REC_SEMANTIC 6
#define SW_REC_MASK     7
#define SW_REC_PLACEHOLDER 8

#define SW_RF_CLIP    0x01
#define SW_RF_BORDERS 0x02    /* RECT: borders follow the body */
#define SW_RF_FILL    0x04    /* RECT: has a fill */

typedef struct sw_rec {
    sw_u8 type;
    sw_u8 flags;
    sw_u16 layer;             /* 0: document; else 1-based layer index */
    sw_u32 size;              /* bytes of the record, a multiple of 4 */
} sw_rec;

typedef struct sw_rec_border {
    sw_u16 width;             /* ufx16 */
    sw_u8 style;
    sw_u8 r, g, b;
    sw_u8 pad[2];
} sw_rec_border;

typedef struct sw_rec_rect {
    sw_rect bounds;
    sw_u8 r, g, b, pad;       /* fill, if SW_RF_FILL */
    /* then 4 x sw_rec_border if SW_RF_BORDERS */
} sw_rec_rect;

typedef struct sw_rec_text {
    sw_i32 x, baseline;       /* fx */
    sw_u16 font_id, char_count, byte_count;
    sw_u8 r, g, b;
    sw_u8 flags;              /* bit 0 IMPLICIT, bit 1 WIDE (as on the wire) */
    /* then byte_count text bytes, padded to 4, then the advances as on the
       wire (ufx16 or fx, little-endian) unless IMPLICIT */
} sw_rec_text;

typedef struct sw_rec_image {
    sw_u32 image_id;
    sw_rect dest;
} sw_rec_image;

typedef struct sw_rec_mask {
    sw_u32 image_id;
    sw_rect dest;
    sw_u8 r, g, b, pad;       /* the mask colour */
} sw_rec_mask;

typedef struct sw_rec_placeholder {
    sw_rect dest;
    sw_u8 reason;             /* SW_PH_* as received (1-4 when valid) */
    sw_u8 pad[3];
} sw_rec_placeholder;

typedef struct sw_rec_region {
    sw_rect bounds;
    sw_u32 target_node;       /* 0.5: the element's id within the page load */
    sw_u8 kind, action;
    sw_u16 flags;             /* 0.5: per kind (SW_RF_*) */
    sw_u16 text_len;
    /* then text_len bytes: LINK URL or TEXT_INPUT value */
} sw_rec_region;

typedef struct sw_rec_layer {
    sw_rect bounds;
    sw_u32 object_id;
    sw_i32 sticky_top, limit_bottom;
    sw_u8 mode, pad[3];
} sw_rec_layer;

typedef struct sw_rec_semantic {
    sw_rect bounds;
    sw_u32 visual_id;
    sw_u8 flags, pad;
    sw_u16 text_len;
    /* then text_len bytes */
} sw_rec_semantic;

const sw_rect *sw_rec_clip(const sw_rec *r);       /* NULL without a clip */
const void *sw_rec_body(const sw_rec *r);
const sw_rec_border *sw_rec_borders(const sw_rec *r);   /* NULL without */
const sw_u8 *sw_rec_bytes(const sw_rec *r);   /* text, region text or semantic text */

/* Hash set of 32-bit ids with optional 16-bit values (D-069). */
typedef struct sw_idmap {
    sw_u32 *keys;
    sw_u16 *vals;
    sw_u32 cap, n;
    sw_u8 with_vals;
    sw_u8 has_zero;
    sw_u16 zero_val;
} sw_idmap;

typedef struct sw_block {
    struct sw_block *next;
    sw_u32 used, cap;         /* bytes of records after the header */
} sw_block;

typedef struct sw_doc {
    sw_u32 revision;
    sw_i32 width, height;     /* fx */
    sw_color background;
    sw_u16 flags;
    sw_u32 cost;              /* as announced */
    sw_wide cost_seen;        /* cost of the objects received */
    const sw_u8 *url;         /* stored after this structure */
    const sw_u8 *title;
    sw_u16 url_len, title_len;
    sw_u8 complete;           /* END_DOCUMENT received */
    sw_u8 incomplete;         /* storage failed or overflow: objects dropped */
    sw_u8 dropping;           /* no more objects are stored */
    sw_u8 ids_lost;           /* id checks given up (allocation failed) */
    sw_u32 records;           /* records stored */
    sw_u32 charged;           /* bytes charged to this document */
    sw_block *first, *last;
    const sw_rec **layers;    /* layer records, by index - 1 */
    sw_u16 nlayers, layers_cap;
    sw_idmap ids, layer_map;  /* while receiving */
} sw_doc;

typedef struct sw_session_params {
    sw_params dec;            /* decoder parameters; on_problem also gets the
                                 session's problems (after the decoder's) */
    /* LIMITS image fields (5.6, 10.5). dec.max_encoded and dec.max_decoded hold
       the other two. */
    sw_u32 image_budget;      /* A */
    sw_u32 decode_reserve;    /* R (<= A) */
    sw_u16 max_images;        /* images registered at once (>= 1); also the
                                 size of the image table */
    sw_u8 budget_check;       /* 1 (default): refuse above A - R; 0: not
                                 declared (checker tools) */
    sw_u8 count_check;        /* 1 (default): refuse above max_images; 0: not
                                 declared (checker tools; the table still holds
                                 at most max_images, beyond which a
                                 registration is refused with OUT_OF_MEMORY) */
    sw_u16 palette;           /* PALETTE entries the client declared, 1-256 */
    sw_u32 doc_bytes_max;     /* bytes for one document; 0 = no limit */
    sw_u32 block_size;        /* document block size (>= 256) */
    sw_u32 mem_limit;         /* all live charged bytes; 0 = no limit */
    sw_u32 mem_granule, mem_overhead;
    sw_u8 keep_previous;      /* 1: keep the shown document until the next
                                 END_DOCUMENT (D-073) */
    const sw_u8 *fonts;       /* the client's HELLO TLV list, for its FONT
                                 entries (kept by the caller); NULL: unknown */
    sw_u32 fonts_len;
    sw_image_sink sink;       /* create == NULL: the default sink */
    /* Checker mode (D-133): decode each DEFLATE image at completion, as the
       reference checker does. decoded_open returns decoded_size bytes (or
       NULL), allocated with mem; decoded_close gets them back with the
       SW_DEC_* status, and frees them. The workspace is charged to the
       session's account, capped at decode_ws_cap (0: none). A client leaves
       this off and decodes when it paints (C2e). */
    sw_u8 decode_at_completion;
    sw_u32 decode_ws_cap;
    sw_u8 *(*decoded_open)(void *user, const sw_allocator *mem, const sw_image_info *info);
    void (*decoded_close)(void *user, const sw_allocator *mem, sw_u8 *buf,
                          const sw_image_info *info, int status);
    void *decoded_user;
    /* Client image store (C2e, D-134). Excludes decode_at_completion.
       copy: the decoded-copy operations: create, row and destroy as a set
       (decoding optional); required when DEFLATE or JPEG is enabled in
       dec.features or can be enabled by HELLO_ACK (in dec.offered, or
       dec.offered = SW_OFFERED_ANY); a RAW-only store leaves them all NULL
       and draws RAW images from the sink. ws_max: W_max, the cap
       of each decode's workspace (required; 384 KiB with JPEG, 48 KiB with
       DEFLATE only, IMAGES.md 4.1). palette_rgb: the PALETTE the client
       declared in HELLO (palette x r,g,b), copied at init and fixed for the
       session (PROTOCOL.md 6.5); required when the session can be PAL8 (the
       initial format, in dec.offered_formats, or that set = SW_OFFERED_ANY)
       and JPEG can be enabled. It is the protocol palette, not the
       display's realized one.
       report_nomem: 1 (default) sends DECODE_NO_MEMORY (10.5 MAY). */
    sw_u8 store;
    sw_copy_ops copy;
    sw_u32 ws_max;
    const sw_u8 *palette_rgb;
    sw_u8 report_nomem;
    sw_u8 pal8_mode;          /* SW_PAL8_MAP_* (default 0: SW_PAL8_MAP_AUTO) */
    sw_u8 simd;               /* JPEG decodes: SW_SIMD_AUTO (default 0) or SW_SIMD_OFF */
    sw_u8 jpeg_opts;          /* JPEG decodes: SW_JPEG_* bitmask (default 0: accurate IDCT, fancy upsampling) */
    sw_clock_fn decode_clock; /* optional phase clock for store decodes (D5.3) */
    void *decode_clock_user;
    void (*decode_done)(void *user, const sw_image_info *info, const sw_decode_phase *ph);
    void *decode_done_user;
} sw_session_params;

#define SW_REFUSED_SLOTS 16

void sw_session_params_default(sw_session_params *p);

typedef struct sw_response {
    sw_u16 code;              /* CLIENT_ERROR code to send (non-fatal) */
    sw_u32 subject;
} sw_response;

/* Host statistics of the image store (diagnostics, not protocol state). */
typedef struct sw_store_stats {
    sw_u32 paints;            /* sw_paint_begin calls */
    sw_u32 hits;              /* wanted images already resident (copies) */
    sw_u32 misses;            /* wanted images without a copy */
    sw_u32 decodes;           /* decode attempts */
    sw_u32 evictions;         /* copies evicted */
    sw_u32 pressure;          /* pin-blocked: "Image cache full" for one paint */
    sw_u32 memfail;           /* memory failures (budget, copy, workspace) */
    sw_u32 failed;            /* data failures (FAILED) */
    sw_u32 skipped;           /* memory-failed images not retried */
    sw_u32 ws_peak;           /* largest workspace of one decode (charged) */
    sw_u32 simd_decodes;      /* decodes in which MMX routines ran (D4) */
    sw_u32 simd_calls;        /* calls into the MMX routines, all decodes */
    sw_u32 last_simd_calls;   /* calls into the MMX routines in the latest decode */
    sw_u32 soft_refusals;     /* temporary L1 soft-limit refusals (D5.2) */
    sw_u32 soft_evictions;    /* unpinned copies evicted by soft-cap trim (D5.2) */
} sw_store_stats;

typedef struct sw_session {
    sw_session_params prm;
    sw_mem mem;
    sw_allocator alloc;       /* the accounting allocator (for sinks) */
    sw_decoder dec;
    sw_font fonts[SW_MAX_FONT_IDS];
    sw_image *images;         /* max_images + SW_REFUSED_SLOTS entries */
    sw_u16 nslots, live, refused;
    sw_u16 last;              /* last image found */
    sw_u32 refusal_seq;
    sw_wide image_used;       /* U: encoded_cost of the registered images */
    sw_doc *shown;            /* last complete document */
    sw_doc *building;         /* document being received, or NULL */
    sw_u8 in_doc;             /* inside BEGIN/END (even if building is NULL) */
    sw_u32 doc_revision;
    sw_u8 doc_nomem_sent;
    sw_u8 changed;            /* set when a document changes; the caller clears it */
    /* IMAGE_DATA frame in progress */
    sw_u16 cur;               /* image slot + 1, or 0 */
    sw_u8 cur_mode;           /* internal */
    sw_u32 cur_offset, cur_expected, cur_len, cur_pos;
    /* answers for the last event */
    sw_u8 nresp;
    sw_response resp[2];
    /* terminal state of the session's own checks (strict mode) */
    sw_u8 stopped;
    sw_fatal fatal;
    sw_wide after_stop;
    /* image store (C2e, D-134) */
    sw_u32 l1_used;           /* L: decoded_cost of the resident copies */
    sw_u32 l1_soft_cap;       /* adaptive local L1 soft ceiling (0xFFFFFFFFUL = unconstrained) */
    sw_u32 l1_soft_gen;       /* increments when l1_soft_cap increases (soft-refusal retry) */
    sw_u8 l1_trim_pending;    /* deferred L1 trim requested during an active paint */
    sw_u32 l1_trim_target;    /* lowest one-shot trim target deferred to sw_paint_end
                                 (0xFFFFFFFFUL: none; D7.1) */
    sw_wide released;         /* cost released by frees and evictions */
    sw_u32 docs_ended;        /* END_DOCUMENT count (retry rule) */
    sw_u16 lru_head, lru_tail;      /* most recent first; SW_NIL when empty */
    sw_u16 paint_head, paint_tail;  /* the paint list (reports after the paint) */
    sw_u16 report_at;         /* next paint-list entry to report */
    sw_u8 painting;           /* between sw_paint_begin and sw_paint_end */
    sw_u8 prepared;
    sw_u32 paint_rev;         /* revision of the painted document */
    sw_u8 *palette_rgb;       /* the session's copy (palette x 3), or NULL */
    sw_pal8_map pal8_map;     /* persistent PAL8 JPEG colour map (D2), freed on release */
    sw_u32 misuse;            /* contract breaks by the caller (tests expect 0) */
    sw_store_stats stats;
} sw_session;

int sw_session_init(sw_session *s, const sw_allocator *mem, const sw_session_params *p);
/* As sw_feed. After each event, s->resp[0..nresp) are the CLIENT_ERROR
 * answers to send, in order. SW_EV_FATAL: s->fatal says why (the decoder's
 * or the session's stop). SW_EV_BUSY: a paint of the image store is active
 * (between sw_paint_begin and sw_paint_end); the call consumed nothing
 * (*used = 0) and changed nothing but s->misuse: the paint, its pins, the
 * pixel pointers it handed out, its pending reports, the parser and
 * s->resp stay as they were. End the paint, then feed the same input again. */
int sw_session_feed(sw_session *s, const sw_u8 *in, sw_size len, sw_size *used);
int sw_session_finish(sw_session *s);
void sw_session_release(sw_session *s);

/* The document to draw: the one being received when keep_previous is 0 and
 * a document is in progress, else the last complete one (may be NULL). */
const sw_doc *sw_session_document(const sw_session *s);
/* A live image, or NULL (not registered, refused or freed). */
const sw_image *sw_session_image(const sw_session *s, sw_u32 image_id);

/* Adaptive local L1 decoded-cache ceiling (D5.2 Strategy E): client-local,
 * never alters negotiated LIMITS or L2 (U). Enforces L <= min(cap, A - U).
 * Outside a paint, evicts unpinned LRU copies down to cap immediately; during
 * a paint, defers trimming safely to sw_paint_end(). Raising cap increments
 * l1_soft_gen so soft-refused images become eligible for retry without
 * fabricating released-byte counts. */
void sw_store_set_l1_cap(sw_session *s, sw_u32 cap);
/* Evicts unpinned LRU copies until s->l1_used <= target_l1 (returns copies
 * evicted). During a paint, defers the trim to sw_paint_end(), which trims
 * to the lowest target requested (and the soft cap), and returns 0 without
 * touching pinned images. One-shot: the target is not a limit (D7.1). */
sw_u32 sw_store_trim_l1(sw_session *s, sw_u32 target_l1);
/* 1 if an image refused under the soft cap (SF_SOFTFAIL) is now eligible for
 * a retry because the cap was raised and fits it (read-only; D7.1). */
int sw_store_soft_retry_due(const sw_session *s);

/* Painting with the image store (C2e, IMAGES.md 5, D-134). One paint:
 *   sw_paint_begin;
 *   sw_paint_want for each DRAW_IMAGE and DRAW_MASK in the paint rectangle,
 *     in paint order;
 *   sw_paint_prepare (pins resident images, then decodes what fits);
 *   sw_paint_get while drawing (never decodes);
 *   sw_paint_end on every exit path;
 *   then sw_paint_report until it returns 0, and send the reports, before
 *   the next sw_session_feed. No message is handled during a paint:
 *   sw_session_feed refuses with SW_EV_BUSY and leaves the paint intact. */
#define SW_NIL 0xFFFFU

#define SW_DRAW_PIXELS      1
#define SW_DRAW_PLACEHOLDER 2

typedef struct sw_draw {
    sw_u8 kind;               /* SW_DRAW_* */
    sw_u8 placeholder;        /* SW_DRAW_PLACEHOLDER: SW_PH_CACHE_FULL, SW_PH_UNAVAILABLE or
                                 SW_PH_DECODING_FAILED (the texts of 9.10) */
    const sw_image *img;      /* SW_DRAW_PIXELS: the image */
    void *pixels;             /* SW_DRAW_PIXELS: the sink handle (RAW) or the copy */
} sw_draw;

int sw_paint_begin(sw_session *s);   /* SW_E_PARAM without a store, or in a paint */
void sw_paint_want(sw_session *s, sw_u32 image_id);
void sw_paint_prepare(sw_session *s);
void sw_paint_get(sw_session *s, sw_u32 image_id, sw_draw *out);
void sw_paint_end(sw_session *s);
/* The next CLIENT_ERROR (DECODE_FAILED, DECODE_NO_MEMORY) of the last paint:
   1 and *out, or 0 when none is left. */
int sw_paint_report(sw_session *s, sw_response *out);
/* Checks the store's invariants (C2e plan 5.2): 0, or the number of the
   first that fails. Host diagnostics. */
int sw_store_check(const sw_session *s);

/* Records of a document, in paint order. */
typedef struct sw_iter {
    const sw_block *b;
    sw_u32 off;
} sw_iter;

const sw_rec *sw_doc_first(const sw_doc *d, sw_iter *it);
const sw_rec *sw_doc_next(sw_iter *it);

/* ============================================================ rendering
 * Backend-independent helpers for drawing and input (PROTOCOL.md 2.3, 2.4,
 * 9.6, 10.3; D-071, D-075). Integer only, no allocation. Device values are
 * whole pixels; arithmetic saturates at the sw_i32 range instead of
 * wrapping, which only hostile values reach. */

/* Device rectangle: columns [x0, x1), rows [y0, y1). Empty when x0 >= x1 or
 * y0 >= y1. */
typedef struct sw_drect {
    sw_i32 x0, y0, x1, y1;
} sw_drect;

/* Rounded edges of an fx rectangle (2.3): round(x) to round(x + w), exact
 * for every x and w (no overflow). */
void sw_rect_device(const sw_rect *r, sw_drect *out);
int sw_drect_empty(const sw_drect *r);
/* *out = a intersected with b; returns 0, and an empty *out, if empty. */
int sw_drect_intersect(const sw_drect *a, const sw_drect *b, sw_drect *out);
/* Moves a device rectangle down by dy rows (saturating). */
void sw_drect_offset(sw_drect *r, sw_i32 dy);
/* Device width of a border of ufx16 width b: 0, or max(1, round(b)). */
sw_i32 sw_border_px(sw_u16 b);

/* Saturating sw_i32 arithmetic. */
sw_i32 sw_sat_add(sw_i32 a, sw_i32 b);
sw_i32 sw_sat_sub(sw_i32 a, sw_i32 b);

/* Rows a record's document y maps to on screen, with a scroll position of sy
 * device rows (9.6): device y = round(p) + offset. Layer index 0 (document)
 * gives -sy; FIXED 0; STICKY -sy + shift. A layer of an undefined mode
 * scrolls like the document. */
sw_i32 sw_layer_offset(const sw_doc *d, sw_u16 layer, sw_i32 sy);

/* Device x positions of a TEXT record's characters (2.4): *x0 = round(o[0])
 * and dx[i] = round(o[i+1]) - round(o[i]) for each of its char_count
 * characters; dx must have room for char_count values. Origins accumulate
 * exactly in fx. An IMPLICIT run takes its advances from the font's table
 * (5.7), keyed by byte or, for table 2, by the code point of the UTF-8 text.
 * Returns 0, or a combination of the flags below. */
#define SW_TEXT_NO_TABLE   1  /* IMPLICIT without an advance table: dx all 0 */
#define SW_TEXT_NO_GLYPH   2  /* IMPLICIT character with no entry: advance 0 */
#define SW_TEXT_SATURATED  4  /* an origin left the sw_i32 pixel range */
int sw_text_dx(const sw_rec *r, const sw_font *font, sw_i32 *x0, sw_i32 *dx);

/* The same positions in pieces, with no array of char_count values (D-077).
 * sw_text_begin sets c->x = round(o[0]). Each sw_text_next writes the device
 * advances of up to max following characters into dx and returns how many
 * (0 at the end); before the call c->x is the device x of the first of them,
 * after it the device x of the next character. c->flags gathers the flags
 * above. The pieces together equal sw_text_dx exactly. */
typedef struct sw_text_cursor {
    const sw_rec_text *t;
    const sw_font *font;
    const sw_u8 *text, *adv;
    sw_i32 x;                 /* device x of the next character */
    sw_i32 q, rem;            /* its exact origin: 64 * q + rem */
    sw_u16 i, at;             /* next character; its byte (IMPLICIT) */
    sw_u8 flags;
    sw_u8 implicit;
} sw_text_cursor;

void sw_text_begin(sw_text_cursor *c, const sw_rec *r, const sw_font *font);
sw_u16 sw_text_next(sw_text_cursor *c, sw_i32 *dx, sw_u16 max);

/* Device rows [*top, *bottom) of a record in document space (before
 * sw_layer_offset), within its clip; returns 0 if it covers no row. A record
 * outside the viewport by these rows can be skipped. For TEXT the protocol
 * bounds no glyph, so its rows are unbounded unless it has a clip: text is
 * never culled on an estimate (D-075). */
int sw_rec_rows(const sw_rec *r, sw_i32 *top, sw_i32 *bottom);
/* Rows of a TEXT record from the backend's own font metrics: above and below
 * are the device rows its glyphs can reach above and below the baseline
 * (for example the platform font's ascent plus any overhang, and its
 * descent), within the clip. */
int sw_text_rows(const sw_rec *r, sw_i32 above, sw_i32 below, sw_i32 *top, sw_i32 *bottom);

/* Hit test (9.6, D-071, D-075) at device pixel (c, r) of the viewport,
 * scrolled by sy rows. A layer takes the pixel where its screen bounds
 * contain it and one of its regions or opaque records (filled RECT,
 * DRAW_IMAGE) covers it; the topmost such layer wins, else the document.
 * Within it, the last region sent whose screen bounds and clip contain the
 * pixel is the hit. Returns 1 and fills *hit, or 0 if no region is hit
 * (nothing there, or an opaque layer area without a region). */
typedef struct sw_hit {
    const sw_rec *region;     /* the INTERACTIVE_REGION record */
    sw_u32 layer_id;          /* CLICK layer_id: 0 or the LAYER's object_id */
    sw_i32 x, y;              /* CLICK point: the pixel centre in document
                                 space, fx, clamped to the fx range */
} sw_hit;

int sw_hit_test(const sw_doc *d, sw_i32 sy, sw_i32 c, sw_i32 r, sw_hit *hit);

/* ============================================================= encoders
 * Client messages (D-070): the preamble (6.3), HELLO and its capability
 * TLVs (5, 6.4), NAVIGATE, CLICK, RESIZE, BACK, CLIENT_ERROR, PING and PONG
 * (10). A writer appends to a caller buffer; it never allocates.
 *
 * Every function checks its arguments against the protocol's ranges. On the
 * first error the writer records it and ignores later calls. When the
 * buffer is too small, nothing past its end is written but w->len keeps
 * counting, so after the calls it holds the size needed (SW_W_SPACE). Use
 * the bytes only when sw_w_status returns SW_OK. */

#define SW_W_SPACE    3   /* the buffer is too small: w->len bytes needed */
#define SW_W_RANGE    4   /* an argument is outside its protocol range */
#define SW_W_TOO_BIG  5   /* a frame larger than the peer's max_message, or a
                             field longer than its length type */
#define SW_W_STATE    6   /* frame or TLV calls out of order */

struct sw_writer {
    sw_u8 *p;
    sw_u32 cap;               /* bytes available at p */
    sw_u32 len;               /* bytes appended (or needed) so far */
    sw_u32 max_message;       /* the peer's limit for one frame, header
                                 included; 8192 until HELLO_ACK (6.4, 5.6) */
    sw_u32 frame, tlv;        /* offsets of the open frame and TLV */
    sw_u16 font_charset;      /* open FONT: its charset, strikes still due */
    sw_u16 strikes_left;
    sw_u8 in_frame, in_tlv, in_font;
    sw_u8 err;                /* 0 or SW_W_* */
};

void sw_w_init(sw_writer *w, sw_u8 *buf, sw_u32 cap, sw_u32 max_message);
int sw_w_status(const sw_writer *w);      /* SW_OK or SW_W_* */

/* Primitives (little-endian), for TLVs the helpers below do not cover. */
void sw_w_u8(sw_writer *w, sw_u8 v);
void sw_w_u16(sw_writer *w, sw_u16 v);
void sw_w_u32(sw_writer *w, sw_u32 v);
void sw_w_bytes(sw_writer *w, const sw_u8 *p, sw_u32 n);
/* A frame: header, payload written in between, length set at the end. */
void sw_w_frame_begin(sw_writer *w, sw_u16 opcode);
void sw_w_frame_end(sw_writer *w);
/* A TLV entry inside a frame (5.1). */
void sw_w_tlv_begin(sw_writer *w, sw_u16 type);
void sw_w_tlv_end(sw_writer *w);

/* The client preamble (6.3). */
void sw_enc_preamble(sw_writer *w, sw_u8 major, sw_u8 minor);

/* HELLO: sw_w_frame_begin(w, SW_OP_HELLO), the TLVs, sw_w_frame_end(w). */
void sw_tlv_viewport(sw_writer *w, sw_u16 width, sw_u16 height);
void sw_tlv_pixel_formats(sw_writer *w, const sw_u8 *formats, sw_u16 count);
void sw_tlv_palette(sw_writer *w, const sw_u8 *rgb, sw_u16 count);   /* count x r,g,b */
void sw_tlv_charsets(sw_writer *w, const sw_u16 *charsets, sw_u16 count);
/* LIMITS (5.6): the seven fields in wire order. */
typedef struct sw_limits {
    sw_u32 max_message, document_budget, max_images, image_budget,
           decode_reserve, max_encoded, max_decoded;
} sw_limits;
void sw_tlv_limits(sw_writer *w, const sw_limits *l);
/* 1 if the relations of 5.6 hold (max_images >= 1, R <= A, max_encoded <= A - R,
   max_decoded <= A, max_message >= 8192). */
int sw_limits_valid(const sw_limits *l);
/* FONT (5.7): begin, then strike_count strikes, then sw_w_tlv_end. A strike
 * table is given as on the wire: table 1, 256 ufx16 (512 bytes); table 2,
 * entries x (u32 code point, ufx16), ascending. */
void sw_tlv_font_begin(sw_writer *w, sw_u16 face_id, sw_u8 style, sw_u8 flags,
                       sw_u16 charset, const char *family, sw_u16 strike_count);
void sw_tlv_font_strike(sw_writer *w, sw_u16 size, sw_i32 ascent, sw_i32 descent,
                        sw_u8 table, const sw_u8 *data, sw_u16 entries);
void sw_tlv_peer_info(sw_writer *w, const char *name, const char *platform);
void sw_tlv_features(sw_writer *w, const sw_u16 *ids, sw_u16 count);
/* Already encoded TLV entries, such as the client's FONT list kept for the
 * session (sw_session_params.fonts): checked as a TLV list, then copied. */
void sw_tlv_list(sw_writer *w, const sw_u8 *tlvs, sw_u32 len);

/* Session messages (10). NAVIGATE checks the URL against the session
 * charset (3.1) when the charset is defined. */
void sw_enc_navigate(sw_writer *w, sw_u16 charset, const sw_u8 *url, sw_u32 len);
/* CLICK (10.3, 0.5 layout): with INTERACTION, seq is the interaction's
 * number and target_node the region's (both non-zero); without it, both 0.
 * The scroll position is the client's, in fx, >= 0. sw_enc_click takes the
 * target from the hit region when seq is not 0. */
void sw_enc_click(sw_writer *w, sw_u32 revision, const sw_hit *hit, sw_u32 seq,
                  sw_i32 scroll_x, sw_i32 scroll_y);
void sw_enc_click_at(sw_writer *w, sw_u32 revision, sw_u32 layer_id, sw_i32 x, sw_i32 y,
                     sw_u8 button, sw_u32 seq, sw_u32 target_node, sw_i32 scroll_x,
                     sw_i32 scroll_y);
/* INPUT_TEXT (10.10, feature 13): the text is checked as sw_input_text_valid
 * says, with line breaks allowed (the server checks the field's kind). */
void sw_enc_input_text(sw_writer *w, sw_u16 charset, sw_u32 revision, sw_u32 seq,
                       sw_u32 target_node, sw_u8 flags, const sw_u8 *text, sw_u32 len);
#define SW_INPUT_SUBMIT   1
#define SW_INPUT_TEXT_MAX 1024
/* 1 if the bytes are a valid INPUT_TEXT text in the charset (10.10, 3.1): at
 * most SW_INPUT_TEXT_MAX bytes, no control character, no undefined byte,
 * well-formed utf-8, and line breaks only as CR LF pairs, and only when
 * line_breaks is set. */
int sw_input_text_valid(sw_u16 charset, const sw_u8 *p, sw_u32 n, int line_breaks);
void sw_enc_resize(sw_writer *w, sw_u16 width, sw_u16 height);
void sw_enc_back(sw_writer *w);
/* Navigation controls (10.7), always; downloads (10.8), only when enabled. */
void sw_enc_forward(sw_writer *w);
void sw_enc_reload(sw_writer *w);
void sw_enc_stop(sw_writer *w);
void sw_enc_download_accept(sw_writer *w, sw_u32 id, sw_u32 credit, sw_wide max_size);
void sw_enc_download_credit(sw_writer *w, sw_u32 id, sw_u32 credit);
void sw_enc_download_cancel(sw_writer *w, sw_u32 id, sw_u8 reason);
void sw_w_u64(sw_writer *w, sw_wide v);
void sw_enc_ping(sw_writer *w, sw_u32 token);
void sw_enc_pong(sw_writer *w, sw_u32 token);
/* CLIENT_ERROR (10.6): only the codes a client sends (1, 2, 8, 9, 10, 11);
 * the fatal flag follows the code. message is ascii, NULL for none. */
void sw_enc_client_error(sw_writer *w, sw_u16 code, sw_u32 subject, const char *message);

#endif /* SPLITWEB_H */
