#ifndef SPLITWEB_TURBO_JCONFIGINT_H
#define SPLITWEB_TURBO_JCONFIGINT_H

/* Internal counterparts to src/jconfigint.h.in, for the decoder. */
#define BUILD "splitweb"
#define HIDDEN
#define PACKAGE_NAME "libjpeg-turbo"
#define VERSION "3.2.1"

#if defined(__WATCOMC__) && defined(__386__)
#define INLINE
#define SIZEOF_SIZE_T 4
#elif defined(__SIZEOF_SIZE_T__)
#define INLINE __inline__
#define SIZEOF_SIZE_T __SIZEOF_SIZE_T__
#else
#error Unknown decoder toolchain or size_t width
#endif

#define FALLTHROUGH
#define NO_GETENV
#define NO_PUTENV

/* The MMX configuration (JPEG=turbo-mmx, SW_JPEG_MMX; Splitweb D4). As in upstream's
 * jconfigint.h.in, SIMD applies only to the 8-bit sample translation units: the 12-bit and
 * 16-bit precision wrappers stay scalar. The i386 original-MMX routines are reached only
 * through Splitweb's own dispatcher (libsplitweb/src/sw_jsimd.c), never upstream's. */
#undef WITH_SIMD
#if defined(SW_JPEG_MMX) && (!defined(BITS_IN_JSAMPLE) || BITS_IN_JSAMPLE == 8)
#define WITH_SIMD 1
#define SIMD_ARCHITECTURE I386
#endif

#endif
