#ifndef SPLITWEB_TURBO_JCONFIG_H
#define SPLITWEB_TURBO_JCONFIG_H

/* Scalar libjpeg API configuration for 3.2.1 (src/jconfig.h.in). */
#define JPEG_LIB_VERSION 62
#define LIBJPEG_TURBO_VERSION 3.2.1
#define LIBJPEG_TURBO_VERSION_NUMBER 3002001

/* The public JSAMPLE API is 8-bit. The upstream internal controllers have
 * their own precision-specific translation units. */
#ifndef BITS_IN_JSAMPLE
#define BITS_IN_JSAMPLE 8
#endif

/* SIMD only in the MMX configuration, and only through jconfigint.h (D4). */
#if defined(WITH_SIMDE) || (defined(WITH_SIMD) && !defined(SW_JPEG_MMX))
#error Splitweb requires scalar libjpeg-turbo outside the MMX configuration
#endif

#ifdef _WIN32
#ifndef __RPCNDR_H__
typedef unsigned char boolean;
#endif
#define HAVE_BOOLEAN
#if !defined(_BASETSD_H_) && !defined(_BASETSD_H)
typedef short INT16;
typedef signed int INT32;
#endif
#define XMD_H
#endif

#endif
