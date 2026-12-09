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
sw_wide sw_rd_u64(sw_rd *r);
sw_u32 sw_rd_left(const sw_rd *r);

/* Splits a TLV list (5.1). Returns 1, or 0 with *err set to
 * SW_P_TLV_HEADER_TRUNC or SW_P_TLV_OVERRUN. */
int sw_tlv_validate_list(const sw_u8 *p, sw_u32 len, sw_problem *err);

/* Single-byte charsets: 0 allowed, 1 undefined, 2 forbidden (control). */
int sw_sb_byte_class(sw_u16 charset, sw_u8 b);

/* ------------------------------------------------- session (2.5b) */

/* Round up to a multiple of 4 (n small enough not to wrap). */
#define SW_ALIGN4(n) (((n) + 3U) & ~(sw_u32)3U)
/* Bytes before the records of a block. */
#define SW_BLOCK_HDR ((sw_u32)SW_ALIGN4(sizeof(sw_block)))

/* Allocation charged to a document: checks doc_bytes_max and the session
 * limit before allocating. NULL on failure. */
void *sw_doc_mem(sw_session *s, sw_doc *d, sw_u32 n);
void sw_doc_mem_free(sw_session *s, sw_doc *d, void *p, sw_u32 n);

/* Id maps (D-069). put returns 1, or 0 if the map could not grow. */
int sw_idmap_find(const sw_idmap *m, sw_u32 key, sw_u16 *val);
int sw_idmap_put(sw_session *s, sw_doc *d, sw_idmap *m, sw_u32 key, sw_u16 val);
void sw_idmap_free(sw_session *s, sw_doc *d, sw_idmap *m);

/* Documents. */
sw_doc *sw_doc_new(sw_session *s, const sw_msg_begin *b);
void sw_doc_free(sw_session *s, sw_doc *d);
void sw_doc_build_done(sw_session *s, sw_doc *d);
/* Stores an object message as a record. layer: 0 or the 1-based index of
 * its parent layer. Returns 1, or 0 if it could not be stored. */
int sw_doc_store(sw_session *s, sw_doc *d, const sw_message *m, sw_u16 layer);

/* Images and the client store (C2e, D-134). */
void sw_img_info(const sw_image *im, sw_image_info *info);
sw_image *sw_img_find(sw_session *s, sw_u32 id);
void sw_store_room(sw_session *s, sw_wide need);
void sw_store_drop(sw_session *s, sw_image *im);
void sw_store_quiesce(sw_session *s);
void sw_store_release(sw_session *s);

#endif
