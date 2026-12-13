/* Splitweb Win32 client: memory profiles and the image budget (C2f, D-135).
 *
 * Portable (no windows.h): pure functions of the machine's memory, the
 * profile and the settings, so the host tests check them as they are. The
 * rules are IMAGES.md 4.1-4.6; the constants are the approved ones. */
#ifndef CAPS_H
#define CAPS_H

#include "splitweb.h"

#define CAPS_KIB 1024UL
#define CAPS_MIB (1024UL * 1024UL)

/* A memory profile (IMAGES.md 4.5): the document budget, max_message,
 * draw_cap and max_images of 2.5b. lib_kib is the library allotment without
 * the former image cache (the O of 4.5 is built from it). */
typedef struct caps_profile {
    unsigned mib;
    unsigned long max_message, doc_kib, lib_kib;
    unsigned max_images;
    unsigned char keep_previous;
    unsigned long draw_cap;
} caps_profile;

/* The profile for mib (2, 4 or 8), or, when mib is 0, the one P selects:
 * P < 12 MiB gives 2, P < 24 MiB gives 4, otherwise 8. NULL: no such profile. */
const caps_profile *caps_profile_for(unsigned mib, sw_u32 phys);

#define CAPS_UNSET 0xFFFFFFFFUL
#define CAPS_DEFLATE 1
#define CAPS_JPEG    2

/* Settings (IMAGES.md 4.6): each only lowers the computed value. */
typedef struct caps_over {
    sw_u32 budget_kib, reserve_kib, max_enc_kib, max_dec_kib;   /* CAPS_UNSET: not set */
    int codecs;               /* CAPS_DEFLATE | CAPS_JPEG allowed; -1: not set (both) */
} caps_over;

void caps_over_none(caps_over *o);
/* The Codecs setting: CAPS_DEFLATE | CAPS_JPEG named in s. */
int caps_parse_codecs(const char *s);
/* The Codecs setting from two reads of the key that differ only in their
   default, CAPS_CODECS_DEFAULT_A and _B: a missing key (or section) gives
   back each default, so the reads differ, and the setting is not set (-1:
   the automatic choice); a key that is present gives its value twice, which
   caps_parse_codecs reads (an empty value: RAW only). Nothing depends on
   how a default made of control characters is returned. */
#define CAPS_CODECS_DEFAULT_A "a"
#define CAPS_CODECS_DEFAULT_B "b"
int caps_codecs_setting(const char *read_a, const char *read_b);

/* Client JPEG decoder settings ([images] JpegIdct, JpegUpsampling, JpegMmx; D5/D5.1).
   Default is s2: accurate integer IDCT and non-fancy/merged upsampling, with automatic
   MMX dispatch (scalar fallback on non-MMX CPUs or non-MMX builds).
   Empty or whitespace-only input uses the default (*valid = 1). Unrecognised values fall
   back predictably to the default with *valid = 0 so the caller can log a warning. */
#define CAPS_JPEG_OPTS_DEFAULT SW_JPEG_NO_FANCY
sw_u8 caps_parse_jpeg_idct(const char *s, int *valid);
sw_u8 caps_parse_jpeg_upsampling(const char *s, int *valid);
sw_u8 caps_parse_jpeg_mmx(const char *s, int *valid);
/* PAL8 inverse-colormap mode ([images] Pal8Map; D5.4): "" / "auto" -> SW_PAL8_MAP_AUTO,
   "lazy" -> SW_PAL8_MAP_LAZY, "complete" -> SW_PAL8_MAP_COMPLETE. Invalid falls back to auto (*valid = 0). */
sw_u8 caps_parse_pal8_map(const char *s, int *valid);
/* Pixel format of a direct-colour network session ([images] PixelFormat; D6.1): "" / "auto" /
   "default" -> CAPS_PIXFMT_AUTO (the display's own 16-bit layout when it is verified), "rgb555" ->
   CAPS_PIXFMT_RGB555 (the canonical format on every display). Invalid falls back to auto (*valid = 0). */
#define CAPS_PIXFMT_AUTO   0
#define CAPS_PIXFMT_RGB555 1
sw_u8 caps_parse_pixel_format(const char *s, int *valid);
/* The pixel format a network session asks for: PAL8 on a palette display or a 2 MiB profile; else
   RGB565 when the display's band is a verified native 5-6-5 layout (native565) and the setting is
   auto, else RGB555. Images then decode into the layout the display draws, with no conversion. */
sw_u8 caps_choose_format(int pal8, int native565, sw_u8 setting);

typedef struct caps_budget {
    /* inputs, as used */
    sw_u32 phys, avail;       /* P, V */
    sw_u32 other;             /* O */
    sw_u32 headroom;          /* H = max(2 MiB, P/16) */
    sw_u32 cap30;             /* 0.30 P */
    /* results */
    sw_u32 safe;              /* A_safe of the tier chosen */
    int codecs;               /* CAPS_DEFLATE | CAPS_JPEG listed */
    int tier;                 /* 1 both, 2 DEFLATE only, 3 RAW only by setting, 0 A = 0 */
    sw_u32 ws_max;            /* W_max of the codecs listed (48 KiB when none) */
    sw_u32 budget, reserve, max_encoded, max_decoded;   /* A, R, LIMITS */
    int lowered;              /* a setting lowered a value */
    int ignored;              /* a setting above the computed value was ignored */
} caps_budget;

#define CAPS_A_MIN      (128UL * CAPS_KIB)
#define CAPS_WS_JPEG    (384UL * CAPS_KIB)
#define CAPS_WS_DEFLATE (48UL * CAPS_KIB)
#define CAPS_MAX_DEC    (16UL * CAPS_MIB)
/* An explicit additional safety margin in the library's allocator limit
   (D-136 c). The limit's categories (image table and refusal records,
   palette copy, one frame buffer, the documents within doc_bytes_max, A and
   W_max) already bound every library allocation; no current allocation
   needs this margin. It is not a model of the Windows heap's own overhead,
   which is unmeasured (IMAGES.md 8.3). */
#define CAPS_SLACK      (16UL * CAPS_KIB)
/* the swap guard (IMAGES.md 4.8): copies of this size or more */
#define CAPS_GUARD_MIN  (1UL * CAPS_MIB)
/* the decoding status above this decoded size (C2F 5.3) */
#define CAPS_DECODING_NOTE (256UL * CAPS_KIB)

/* O of IMAGES.md 4.5: the allotment without the former cache, plus draw_cap,
 * two frames and 256 KiB. */
sw_u32 caps_other(const caps_profile *pf, sw_u32 draw_cap);

/* IMAGES.md 4.1-4.2 and 4.6. */
void caps_budget_compute(caps_budget *b, sw_u32 phys, sw_u32 avail, sw_u32 other, const caps_over *o);

/* The library's allocator limit (D-135 F8; plan 4.3; D2): the session metadata
 * (image table, palette copy, persistent PAL8 map when pal8_jpeg is set, frame
 * buffer, as charged blocks, plus CAPS_SLACK), the documents (doc_bytes_max
 * counts charged bytes), A (image blocks charge less than their cost) and
 * W_max. image_entry is sizeof(sw_image). */
sw_u32 caps_meta_bytes(sw_u32 max_images, sw_u32 max_message, sw_u32 image_entry, int pal8_jpeg);
sw_u32 caps_mem_limit(const caps_profile *pf, sw_u32 max_message, const caps_budget *b,
                      sw_u32 image_entry, int pal8);

void caps_limits(sw_limits *l, const caps_profile *pf, const caps_budget *b);
/* The session parameters of the client apart from the platform's parts
 * (sink, copy operations, fonts, viewport), from the values HELLO declares. */
void caps_session_params(sw_session_params *p, const caps_profile *pf, const caps_budget *b,
                         const sw_limits *l, sw_u16 features, sw_u8 format, sw_u16 formats,
                         const sw_u8 *palette_rgb);

/* HELLO (5.1-5.10) from the same values as the session: viewport, the one
   pixel format, the palette when given (PAL8), Windows-1252, LIMITS, the
   FONT list (encoded TLVs), PEER_INFO and the offered features. */
void caps_hello(sw_writer *w, sw_u16 vw, sw_u16 vh, sw_u8 format, const sw_u8 *palette_rgb,
                const sw_limits *l, const sw_u8 *fonts, sw_u32 fonts_len, const char *peer,
                const char *platform, sw_u16 offer);

/* The codec features (5.10) the budget's tier allows. */
sw_u16 caps_codec_features(const caps_budget *b);

/* The swap guard: whether a copy of size bytes may be allocated when avail
   bytes of physical memory are free and headroom must remain. */
int caps_guard_ok(sw_u32 avail, sw_u32 size, sw_u32 headroom);

/* The drawing band (D-079, D-174). caps_band_bytes: bytes per pixel charged
 * for a display of BITS bits per pixel (BITSPIXEL x PLANES), at least 1, so a
 * mode below 8 bits or a driver that reports 0 is charged one byte per pixel
 * (never less than the bitmap holds). caps_band_size: the screen's width, as
 * many rows as DRAW_CAP holds up to the screen's height; below 16 rows, 16
 * rows of at least 64 pixels, a multiple of 8 (draw_paint tiles them). Screen
 * sizes are taken within 1..32767. */
int caps_band_bytes(int bits);
void caps_band_size(unsigned long draw_cap, int screen_w, int screen_h, int bits, int *w, int *h);

#endif
