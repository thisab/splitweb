/* SHA-256 (FIPS 180-4) for the TEST TOOLS ONLY (D-133, I4): it names decoded
 * images in descriptions, as the reference's "sha256=" lines do. It is never
 * built into the library or a client, and serves no security purpose; this
 * exception does not authorize any use for transport security. */
#ifndef SW_TEST_SHA256_H
#define SW_TEST_SHA256_H

#include "splitweb.h"

typedef struct sha256_ctx {
    sw_u32 h[8];
    sw_u32 len_hi, len_lo;    /* message length in bytes, 64 bits */
    sw_u8 buf[64];
    sw_u32 used;              /* bytes in buf */
} sha256_ctx;

void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const sw_u8 *p, sw_u32 n);
void sha256_final(sha256_ctx *c, sw_u8 out[32]);
/* 64 lowercase hex digits and a NUL. */
void sha256_hex(const sw_u8 *p, sw_u32 n, char out[65]);

#endif
