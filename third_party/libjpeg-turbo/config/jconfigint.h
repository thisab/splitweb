#ifndef SPLITWEB_TURBO_JCONFIGINT_H
#define SPLITWEB_TURBO_JCONFIGINT_H

/* Internal counterparts to src/jconfigint.h.in, for the scalar decoder. */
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

#endif
