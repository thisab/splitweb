/* jconfig.h for Splitweb (C89; OpenWatcom 32-bit flat and 16-bit compact/large, GCC/Clang
 * on hosts). Derived from jconfig.txt and jconfig.wat of IJG libjpeg 9f; the only local
 * file of the vendored subset (third_party/libjpeg/PROVENANCE). */
#define HAVE_PROTOTYPES
#define HAVE_UNSIGNED_CHAR
#define HAVE_UNSIGNED_SHORT
#define HAVE_STDDEF_H
#define HAVE_STDLIB_H
#undef NEED_BSD_STRINGS
#undef NEED_SYS_TYPES_H
#undef NEED_FAR_POINTERS	/* flat 32-bit, or 16-bit models with far data */
#undef NEED_SHORT_EXTERNAL_NAMES
#undef INCOMPLETE_TYPES_BROKEN
#define NO_GETENV		/* no JPEGMEM environment override (D-133) */

#ifdef JPEG_INTERNALS
#undef RIGHT_SHIFT_IS_UNSIGNED
#endif /* JPEG_INTERNALS */
