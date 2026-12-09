/* SHA-256 from FIPS 180-4 (sections 4.1.2, 4.2.2, 5.1.1, 5.3.3, 6.2), for
 * the test tools only (sha256.h). Byte-oriented: independent of the host's
 * byte order. */
#include <string.h>
#include "sha256.h"

static const sw_u32 K[64] = {
    0x428a2f98UL, 0x71374491UL, 0xb5c0fbcfUL, 0xe9b5dba5UL, 0x3956c25bUL, 0x59f111f1UL,
    0x923f82a4UL, 0xab1c5ed5UL, 0xd807aa98UL, 0x12835b01UL, 0x243185beUL, 0x550c7dc3UL,
    0x72be5d74UL, 0x80deb1feUL, 0x9bdc06a7UL, 0xc19bf174UL, 0xe49b69c1UL, 0xefbe4786UL,
    0x0fc19dc6UL, 0x240ca1ccUL, 0x2de92c6fUL, 0x4a7484aaUL, 0x5cb0a9dcUL, 0x76f988daUL,
    0x983e5152UL, 0xa831c66dUL, 0xb00327c8UL, 0xbf597fc7UL, 0xc6e00bf3UL, 0xd5a79147UL,
    0x06ca6351UL, 0x14292967UL, 0x27b70a85UL, 0x2e1b2138UL, 0x4d2c6dfcUL, 0x53380d13UL,
    0x650a7354UL, 0x766a0abbUL, 0x81c2c92eUL, 0x92722c85UL, 0xa2bfe8a1UL, 0xa81a664bUL,
    0xc24b8b70UL, 0xc76c51a3UL, 0xd192e819UL, 0xd6990624UL, 0xf40e3585UL, 0x106aa070UL,
    0x19a4c116UL, 0x1e376c08UL, 0x2748774cUL, 0x34b0bcb5UL, 0x391c0cb3UL, 0x4ed8aa4aUL,
    0x5b9cca4fUL, 0x682e6ff3UL, 0x748f82eeUL, 0x78a5636fUL, 0x84c87814UL, 0x8cc70208UL,
    0x90befffaUL, 0xa4506cebUL, 0xbef9a3f7UL, 0xc67178f2UL
};

#define ROTR(x, n) ((((x) >> (n)) | ((x) << (32 - (n)))) & 0xFFFFFFFFUL)

static void block(sha256_ctx *c, const sw_u8 *p)
{
    sw_u32 w[64], a, b, cc, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = ((sw_u32)p[4 * i] << 24) | ((sw_u32)p[4 * i + 1] << 16)
             | ((sw_u32)p[4 * i + 2] << 8) | (sw_u32)p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        sw_u32 s0 = ROTR(w[i - 15], 7) ^ ROTR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        sw_u32 s1 = ROTR(w[i - 2], 17) ^ ROTR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = (w[i - 16] + s0 + w[i - 7] + s1) & 0xFFFFFFFFUL;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3];
    e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (i = 0; i < 64; i++) {
        t1 = (h + (ROTR(e, 6) ^ ROTR(e, 11) ^ ROTR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i])
           & 0xFFFFFFFFUL;
        t2 = ((ROTR(a, 2) ^ ROTR(a, 13) ^ ROTR(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc)))
           & 0xFFFFFFFFUL;
        h = g; g = f; f = e;
        e = (d + t1) & 0xFFFFFFFFUL;
        d = cc; cc = b; b = a;
        a = (t1 + t2) & 0xFFFFFFFFUL;
    }
    c->h[0] = (c->h[0] + a) & 0xFFFFFFFFUL;
    c->h[1] = (c->h[1] + b) & 0xFFFFFFFFUL;
    c->h[2] = (c->h[2] + cc) & 0xFFFFFFFFUL;
    c->h[3] = (c->h[3] + d) & 0xFFFFFFFFUL;
    c->h[4] = (c->h[4] + e) & 0xFFFFFFFFUL;
    c->h[5] = (c->h[5] + f) & 0xFFFFFFFFUL;
    c->h[6] = (c->h[6] + g) & 0xFFFFFFFFUL;
    c->h[7] = (c->h[7] + h) & 0xFFFFFFFFUL;
}

void sha256_init(sha256_ctx *c)
{
    static const sw_u32 h0[8] = {
        0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
        0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL
    };
    memcpy(c->h, h0, sizeof(h0));
    c->len_hi = c->len_lo = 0;
    c->used = 0;
}

void sha256_update(sha256_ctx *c, const sw_u8 *p, sw_u32 n)
{
    sw_u32 lo = (c->len_lo + n) & 0xFFFFFFFFUL;
    if (lo < c->len_lo)
        c->len_hi++;
    c->len_lo = lo;
    while (n) {
        sw_u32 k = 64 - c->used;
        if (k > n)
            k = n;
        memcpy(c->buf + c->used, p, (size_t)k);
        c->used += k;
        p += k;
        n -= k;
        if (c->used == 64) {
            block(c, c->buf);
            c->used = 0;
        }
    }
}

void sha256_final(sha256_ctx *c, sw_u8 out[32])
{
    /* bit length = byte length x 8, big-endian, after 0x80 and zero padding */
    sw_u32 bhi = ((c->len_hi << 3) | (c->len_lo >> 29)) & 0xFFFFFFFFUL;
    sw_u32 blo = (c->len_lo << 3) & 0xFFFFFFFFUL;
    int i;
    c->buf[c->used++] = 0x80;
    if (c->used > 56) {
        memset(c->buf + c->used, 0, (size_t)(64 - c->used));
        block(c, c->buf);
        c->used = 0;
    }
    memset(c->buf + c->used, 0, (size_t)(56 - c->used));
    for (i = 0; i < 4; i++) {
        c->buf[56 + i] = (sw_u8)(bhi >> (24 - 8 * i));
        c->buf[60 + i] = (sw_u8)(blo >> (24 - 8 * i));
    }
    block(c, c->buf);
    for (i = 0; i < 32; i++)
        out[i] = (sw_u8)(c->h[i / 4] >> (24 - 8 * (i % 4)));
}

void sha256_hex(const sw_u8 *p, sw_u32 n, char out[65])
{
    static const char hx[] = "0123456789abcdef";
    sha256_ctx c;
    sw_u8 d[32];
    int i;
    sha256_init(&c);
    sha256_update(&c, p, n);
    sha256_final(&c, d);
    for (i = 0; i < 32; i++) {
        out[2 * i] = hx[d[i] >> 4];
        out[2 * i + 1] = hx[d[i] & 15];
    }
    out[64] = 0;
}
