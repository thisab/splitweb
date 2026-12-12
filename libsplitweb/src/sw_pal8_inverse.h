/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026, Thiago Silva.
 *
 * Internal declaration of sw_pal8_inverse_fill(), the eager 512-box PAL8
 * inverse-colormap builder. This header is Splitweb's own (MIT): it holds no
 * upstream code. The function it declares is implemented in sw_pal8_inverse.c,
 * which is derived from libjpeg-turbo 3.2.1 src/jquant2.c and is distributed
 * under the IJG License (see that file and THIRD_PARTY.md). */
#ifndef SW_PAL8_INVERSE_H
#define SW_PAL8_INVERSE_H

#include "splitweb.h"

/* Fills all 32,768 entries of lut[(r5 << 10) | (g5 << 5) | b5] with the
 * exact PROTOCOL.md 4.7 nearest palette index (equal RGB squared distance on
 * e(v) = (v << 3) | (v >> 2), lowest index winning ties) for
 * palette[0 .. palette_n * 3 - 1]. Caller must ensure palette != NULL,
 * 1 <= palette_n <= 256, and lut points to at least 32,768 writable bytes. */
void sw_pal8_inverse_fill(sw_u8 *lut, const sw_u8 *palette, sw_u16 palette_n);

#endif
