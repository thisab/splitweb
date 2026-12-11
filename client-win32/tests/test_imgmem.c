/* Host test of imgmem.c (C2f): the image sink and the decoded-copy operations
 * in bottom-up DIB layout, with a counting allocator.
 * - RAW: spans of any size and alignment land in their bottom-up rows; read()
 *   returns the bytes of one row at a time; padding is kept as written.
 * - DEFLATE and JPEG blocks: linear, read() to the end.
 * - Copies: row(y) is the bottom-up row; the swap guard refuses before the
 *   allocation; allocation failures return NULL and count; everything freed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "imgmem.h"

static int checks, failures;
#define CHECK(c, what) do { checks++; if (!(c)) { failures++; printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)

static unsigned long live, blocks, fail_next;

static void *t_alloc(void *user, sw_size n)
{
    void *p;
    (void)user;
    if (fail_next) {
        fail_next = 0;
        return 0;
    }
    p = malloc(n ? n : 1);
    if (p) {
        live += (unsigned long)n;
        blocks++;
    }
    return p;
}

static void t_free(void *user, void *p, sw_size n)
{
    (void)user;
    if (!p)
        return;
    free(p);
    live -= (unsigned long)n;
    blocks--;
}

static const sw_allocator A = { t_alloc, t_free, 0 };

static void info_of(sw_image_info *in, sw_u16 w, sw_u16 h, sw_u8 fmt, sw_u8 codec, sw_u32 enc)
{
    unsigned bits = fmt == SW_PF_PAL8 ? 8 : fmt == SW_PF_RGB888 ? 24 : fmt == SW_PF_MASK1 ? 1
                  : fmt == SW_PF_MASK2 ? 2 : 16;
    memset(in, 0, sizeof(*in));
    in->image_id = 7;
    in->width = w;
    in->height = h;
    in->format = fmt;
    in->codec = codec;
    in->stride = ((sw_u32)w * bits + 31) / 32 * 4;
    in->decoded_size = in->stride * h;
    in->encoded_size = codec == SW_CODEC_RAW ? in->decoded_size : enc;
}

static sw_u8 val(sw_u32 i)
{
    return (sw_u8)(i * 7 + (i >> 8) * 3 + 1);
}

/* A RAW image written in pieces of size piece (varying), then compared. */
static void raw_case(sw_u16 w, sw_u16 h, sw_u8 fmt, sw_u32 piece)
{
    im_env e;
    sw_image_sink k;
    sw_image_info in;
    sw_u8 *src, *blk;
    sw_u32 off = 0, y, x, step = 0, n;
    int ok = 1;
    memset(&e, 0, sizeof(e));
    im_sink(&e, &k);
    info_of(&in, w, h, fmt, SW_CODEC_RAW, 0);
    src = (sw_u8 *)malloc(in.decoded_size);
    if (!src)
        exit(3);
    for (x = 0; x < in.decoded_size; x++)
        src[x] = val(x);
    blk = (sw_u8 *)k.create(k.user, &A, &in);
    CHECK(blk && e.blocks == 1 && live == in.decoded_size, "RAW block of decoded_size");
    while (blk && off < in.decoded_size) {
        n = piece + (step++ % 5);           /* pieces cross row ends at varying points */
        if (n > in.decoded_size - off)
            n = in.decoded_size - off;
        k.write(k.user, blk, &in, off, src + off, n);
        off += n;
    }
    for (y = 0; blk && y < h; y++)
        if (memcmp(blk + (h - 1 - y) * in.stride, src + y * in.stride, in.stride))
            ok = 0;
    CHECK(ok, "RAW rows bottom-up");
    for (off = 0, ok = 1; blk && off < in.decoded_size; off += n) {
        const sw_u8 *p = k.read(k.user, blk, &in, off, &n);
        if (!p || n == 0 || n > in.stride - off % in.stride || memcmp(p, src + off, n))
            ok = 0;
        if (!n)
            break;
    }
    CHECK(ok, "RAW read row by row");
    CHECK(im_row(blk, &in, h) == 0 && im_row(blk, &in, 0) == blk + (h - 1) * in.stride, "im_row bounds");
    k.write(k.user, blk, &in, in.decoded_size - 1, src, 2);
    CHECK(e.bad_spans == 1, "a span past the block is refused");
    k.destroy(k.user, &A, blk, &in);
    CHECK(live == 0 && blocks == 0 && e.blocks == 0, "RAW block freed");
    free(src);
}

static void encoded_case(void)
{
    im_env e;
    sw_image_sink k;
    sw_image_info in;
    sw_u8 src[1000], *blk;
    const sw_u8 *p;
    sw_u32 i, n;
    memset(&e, 0, sizeof(e));
    im_sink(&e, &k);
    info_of(&in, 300, 200, SW_PF_RGB555, SW_CODEC_JPEG, sizeof(src));
    for (i = 0; i < sizeof(src); i++)
        src[i] = val(i);
    blk = (sw_u8 *)k.create(k.user, &A, &in);
    CHECK(blk && live == sizeof(src), "encoded block of encoded_size");
    k.write(k.user, blk, &in, 0, src, 333);
    k.write(k.user, blk, &in, 333, src + 333, sizeof(src) - 333);
    p = k.read(k.user, blk, &in, 100, &n);
    CHECK(p == blk + 100 && n == sizeof(src) - 100 && !memcmp(blk, src, sizeof(src)), "encoded linear");
    p = k.read(k.user, blk, &in, sizeof(src), &n);
    CHECK(!p && n == 0, "read at the end");
    k.destroy(k.user, &A, blk, &in);
    CHECK(live == 0 && blocks == 0, "encoded freed");
    /* a refused allocation: NULL, nothing counted */
    fail_next = 1;
    CHECK(k.create(k.user, &A, &in) == 0 && e.blocks == 0 && live == 0, "refused block");
    /* RAW with an inconsistent layout is never allocated */
    in.codec = SW_CODEC_RAW;
    in.decoded_size = in.encoded_size = in.stride * in.height - 1;
    CHECK(k.create(k.user, &A, &in) == 0 && live == 0, "RAW layout checked");
}

static int guard_calls;
static sw_u32 guard_size;
static int guard_answer;

static int guard(void *user, sw_u32 size)
{
    (void)user;
    guard_calls++;
    guard_size = size;
    return guard_answer;
}

static int decoding_calls;
static const im_env *seen_last;     /* whose last copy the feedback records */
static void *last_at_decoding;

static void decoding(void *user, const sw_image_info *info)
{
    (void)user;
    (void)info;
    decoding_calls++;
    last_at_decoding = seen_last ? seen_last->last : 0;
}

static void copy_case(void)
{
    im_env e;
    sw_copy_ops o;
    sw_image_info in;
    sw_u8 *c;
    sw_u16 y;
    int ok = 1;
    memset(&e, 0, sizeof(e));
    e.guard = guard;
    e.guard_min = 1024UL * 1024;
    e.decoding = decoding;
    im_copy_ops(&e, &o);
    info_of(&in, 33, 17, SW_PF_RGB888, SW_CODEC_JPEG, 500);
    guard_answer = 0;
    c = (sw_u8 *)o.create(o.user, &A, &in);
    CHECK(c && guard_calls == 0 && live == in.decoded_size && e.copies == 1, "small copy: no guard");
    for (y = 0; c && y < in.height; y++)
        if (o.row(o.user, c, &in, y) != c + (sw_u32)(in.height - 1 - y) * in.stride)
            ok = 0;
    CHECK(ok, "copy rows bottom-up");
    CHECK(o.row(o.user, c, &in, in.height) == 0, "row past the end");
    CHECK(e.last == c, "the copy just made is the last");
    seen_last = &e;
    o.decoding(o.user, &in);
    CHECK(last_at_decoding == c, "the decoding feedback still sees the previous copy");
    CHECK(decoding_calls == 1, "decoding feedback forwarded");
    CHECK(e.last == 0, "a new decode clears the last copy");
    e.last = c;
    o.destroy(o.user, &A, c, &in);
    CHECK(live == 0 && e.copies == 0, "copy freed");
    CHECK(e.last == 0, "freeing the last copy clears it");
    /* the swap guard: 1 MiB or more, refused before any allocation */
    info_of(&in, 1024, 342, SW_PF_RGB888, SW_CODEC_JPEG, 500);   /* 1 050 624 bytes */
    guard_answer = 0;
    c = (sw_u8 *)o.create(o.user, &A, &in);
    CHECK(!c && guard_calls == 1 && guard_size == in.decoded_size && e.guard_refusals == 1 && blocks == 0,
          "guard refuses a large copy");
    guard_answer = 1;
    c = (sw_u8 *)o.create(o.user, &A, &in);
    CHECK(c && guard_calls == 2 && e.copies == 1, "guard allows it");
    o.destroy(o.user, &A, c, &in);
    /* heap refusal */
    info_of(&in, 40, 40, SW_PF_PAL8, SW_CODEC_DEFLATE, 50);
    fail_next = 1;
    c = (sw_u8 *)o.create(o.user, &A, &in);
    CHECK(!c && e.copy_refusals == 1 && e.copies == 0, "refused copy counted");
    /* a compressed mask: MASK2, 4-byte rows */
    info_of(&in, 45, 6, SW_PF_MASK2, SW_CODEC_DEFLATE, 30);
    c = (sw_u8 *)o.create(o.user, &A, &in);
    CHECK(c && in.stride == 12 && o.row(o.user, c, &in, 5) == c, "mask copy layout");
    o.destroy(o.user, &A, c, &in);
    CHECK(live == 0 && blocks == 0 && e.copies == 0 && e.copies_made == 3, "all freed");
}

int main(void)
{
    static const sw_u8 fmts[5] = { SW_PF_PAL8, SW_PF_RGB555, SW_PF_RGB888, SW_PF_MASK1, SW_PF_MASK2 };
    static const sw_u16 ws[6] = { 1, 3, 4, 13, 45, 257 };
    int f, i;
    for (f = 0; f < 5; f++)
        for (i = 0; i < 6; i++) {
            raw_case(ws[i], 7, fmts[f], 1);
            raw_case(ws[i], 5, fmts[f], 5);
            raw_case(ws[i], 3, fmts[f], 1000);
        }
    encoded_case();
    copy_case();
    printf("imgmem: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
