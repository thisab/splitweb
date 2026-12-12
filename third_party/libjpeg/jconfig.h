/*
 * jconfig.h for Splitweb (C89; OpenWatcom 32-bit flat and 16-bit compact/large, GCC/Clang
 * on hosts).
 *
 * SPDX-License-Identifier: IJG
 *
 * Derived from jconfig.txt and jconfig.wat of IJG libjpeg 9f. Upstream notice of
 * jconfig.txt:
 * Copyright (C) 1991-1994, Thomas G. Lane.
 * Modified 2009-2013 by Guido Vollbeding.
 * This file is part of the Independent JPEG Group's software.
 * For conditions of distribution and use, see the accompanying README file.
 * (jconfig.wat carries no notice of its own and refers to jconfig.txt.)
 *
 * Local file, not an upstream file: written for Splitweb from those two templates, as
 * every libjpeg build supplies its own jconfig.h, and distributed under the same IJG terms
 * (README in this directory). Local adaptations: the symbol set below for C89 compilers
 * with prototypes, unsigned char and short, stddef.h and stdlib.h; CHAR_IS_UNSIGNED not
 * defined (jconfig.wat defines it), so the code is correct for signed and unsigned char;
 * NO_GETENV added (D-133). Upstream files of this directory are unchanged and listed in
 * UPSTREAM.sha256; this file is listed separately in CONFIG.sha256 (PROVENANCE).
 */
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
