/* DEFLATE adapter (PROTOCOL.md 4.5; D-133): zlib 1.3.2 inflate, built with
 * Z_SOLO, so every allocation goes through the hooks below and is charged
 * to the decode workspace. Input is read in place from the sink's spans;
 * output goes straight into the destination rows. The decompressor never
 * has more output space than the rest of the decoded form: an overrun is
 * detected with a one-byte probe that is not part of the decoded copy. */
#ifndef SW_NO_CODECS

#include <string.h>
#include "sw_codec.h"
#include "zlib.h"

/* inflate allocates its state and its window: two blocks. */
#define ZBLOCKS 4

typedef struct zctx {
    sw_ws *ws;
    void *blk[ZBLOCKS];
    sw_u32 size[ZBLOCKS];
} zctx;

static voidpf z_alloc(voidpf opaque, uInt items, uInt size)
{
    zctx *c = (zctx *)opaque;
    sw_u32 n;
    void *p;
    int i;
    if ((uInt)(sw_u32)items != items || (uInt)(sw_u32)size != size
        || !sw_mul_u32((sw_u32)items, (sw_u32)size, &n)) {
        c->ws->nomem = 1;
        return Z_NULL;
    }
    for (i = 0; i < ZBLOCKS && c->blk[i]; i++)
        ;
    if (i == ZBLOCKS) {
        c->ws->nomem = 1;      /* not reached: inflate makes two allocations */
        return Z_NULL;
    }
    p = sw_ws_alloc(c->ws, n);
    if (!p)
        return Z_NULL;
    c->blk[i] = p;
    c->size[i] = n;
    return (voidpf)p;
}

static void z_free(voidpf opaque, voidpf p)
{
    zctx *c = (zctx *)opaque;
    int i;
    for (i = 0; i < ZBLOCKS; i++) {
        if (c->blk[i] == p) {
            sw_ws_free(c->ws, p, c->size[i]);
            c->blk[i] = 0;
            c->size[i] = 0;
            return;
        }
    }
}

static void fail(sw_decode_result *r, sw_u8 status, sw_u8 reason)
{
    r->status = status;
    r->reason = reason;
}

void sw_inflate_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r)
{
    const sw_image_info *in = q->info;
    const uInt umax = (uInt)~(uInt)0;
    zctx c;
    z_stream z;
    sw_u8 probe = 0;
    sw_u32 off = 0, pos = 0;
    int zr;
    memset(&c, 0, sizeof(c));
    memset(&z, 0, sizeof(z));
    c.ws = ws;
    z.zalloc = z_alloc;
    z.zfree = z_free;
    z.opaque = (voidpf)&c;
    zr = inflateInit2(&z, 15);
    if (zr != Z_OK) {
        fail(r, SW_DEC_NOMEM, SW_DR_MEMORY);   /* Z_MEM_ERROR: the state */
        return;
    }
    r->status = SW_DEC_OK;
    for (;;) {
        if (z.avail_in == 0 && off < in->encoded_size) {
            sw_u32 n = 0;
            const sw_u8 *p = q->read(q->read_user, off, &n);
            if (!p || n == 0) {
                fail(r, SW_DEC_FAILED, SW_DR_UNREADABLE);
                break;
            }
            if (n > in->encoded_size - off)
                n = in->encoded_size - off;
            if (n > (sw_u32)umax)
                n = (sw_u32)umax;
            z.next_in = (z_const Bytef *)p;
            z.avail_in = (uInt)n;
            off += n;
        }
        if (z.avail_out == 0) {
            if (pos < in->decoded_size) {
                /* the rest of the current row, in pieces of at most umax */
                sw_u32 y = pos / in->stride, at = pos % in->stride, n = in->stride - at;
                if (n > in->decoded_size - pos)
                    n = in->decoded_size - pos;   /* a shorter last row */
                if (n > (sw_u32)umax)
                    n = (sw_u32)umax;
                z.next_out = q->row(q->row_user, (sw_u16)y) + at;
                z.avail_out = (uInt)n;
            } else {
                z.next_out = &probe;   /* outside the copy: proves an overrun */
                z.avail_out = 1;
            }
        }
        {
            uInt before = z.avail_out;
            int overran = 0;
            zr = inflate(&z, Z_NO_FLUSH);
            if (pos < in->decoded_size)
                pos += (sw_u32)(before - z.avail_out);
            else if (z.avail_out == 0)
                overran = 1;        /* the probe byte was written */
            /* the reference's order (D-133, F4): an error reported by this
               call, then the overrun */
            if (zr != Z_OK && zr != Z_BUF_ERROR && zr != Z_STREAM_END)
                ;
            else if (overran) {
                fail(r, SW_DEC_FAILED, SW_DR_OVERRUN);
                break;
            }
        }
        if (zr == Z_OK)
            continue;
        if (zr == Z_BUF_ERROR) {
            if (z.avail_in == 0 && off >= in->encoded_size) {
                fail(r, SW_DEC_FAILED, SW_DR_TRUNCATED);
                break;
            }
            if (z.avail_in > 0 && z.avail_out > 0) {
                fail(r, SW_DEC_FAILED, SW_DR_INVALID);   /* no progress: not reached */
                break;
            }
            continue;           /* more input or output space comes next */
        }
        if (zr == Z_STREAM_END) {
            if (z.avail_in > 0 || off < in->encoded_size)
                fail(r, SW_DEC_FAILED, SW_DR_TRAILING);
            else if (pos < in->decoded_size)
                fail(r, SW_DEC_FAILED, SW_DR_SHORT);
            break;
        }
        if (zr == Z_MEM_ERROR || ws->nomem) {
            fail(r, SW_DEC_NOMEM, SW_DR_MEMORY);
            break;
        }
        if (zr == Z_DATA_ERROR && z.msg && strcmp(z.msg, "incorrect data check") == 0)
            fail(r, SW_DEC_FAILED, SW_DR_ADLER);
        else
            fail(r, SW_DEC_FAILED, SW_DR_INVALID);   /* data, dictionary or state */
        break;
    }
    r->produced = pos;
    inflateEnd(&z);
    if (ws->nomem && r->status == SW_DEC_FAILED && r->reason != SW_DR_UNREADABLE)
        fail(r, SW_DEC_NOMEM, SW_DR_MEMORY);   /* memory first (D-133) */
}

#else
const int sw_inflate_absent = 0;  /* a translation unit needs one external definition */
#endif
