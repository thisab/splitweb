/* Internal declarations shared by the library's source files. */
#ifndef SW_INTERNAL_H
#define SW_INTERNAL_H

#include "splitweb.h"

/* A bounds-checked reader over a complete payload or TLV value. The first
 * read that runs past the end records need/at/have and sets bad; later reads
 * return zeros and change nothing, so a sequence of reads can be checked once
 * at the end. Python reference: Reader in refclient/splitweb/protocol.py. */
typedef struct sw_rd {
    const sw_u8 *p;
    sw_u32 len;
    sw_u32 pos;
    sw_u8 bad;
    sw_u32 need, at, have;
} sw_rd;

void sw_rd_init(sw_rd *r, const sw_u8 *p, sw_u32 len);
const sw_u8 *sw_rd_take(sw_rd *r, sw_u32 n);
sw_u8 sw_rd_u8(sw_rd *r);
sw_u16 sw_rd_u16(sw_rd *r);
sw_u32 sw_rd_u32(sw_rd *r);
sw_i32 sw_rd_i32(sw_rd *r);
sw_u32 sw_rd_left(const sw_rd *r);

/* Splits a TLV list (5.1). Returns 1, or 0 with *err set to
 * SW_P_TLV_HEADER_TRUNC or SW_P_TLV_OVERRUN. */
int sw_tlv_validate_list(const sw_u8 *p, sw_u32 len, sw_problem *err);

/* Single-byte charsets: 0 allowed, 1 undefined, 2 forbidden (control). */
int sw_sb_byte_class(sw_u16 charset, sw_u8 b);

#endif
