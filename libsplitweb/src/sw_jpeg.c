/* JPEG adapter (PROTOCOL.md 4.6, 4.7): baseline through the libjpeg API.
 * - All libjpeg memory comes from the decode workspace (sw_jmem.c); there is
 *   no backing store.
 * - The error manager is the adapter's own (jerror.c is not built): errors
 *   and the first warning leave through longjmp, and either fails the
 *   decode (4.6.2). Nothing is printed and nothing exits.
 * - The source manager reads the sink's spans in place and raises an error
 *   instead of inventing an EOI past encoded_size.
 * - APP0-APP15 and COM are skipped uninterpreted, and the colour space is
 *   set explicitly, so no marker and no component id changes the colour
 *   (4.6.1 rule 2, 4.6.3).
 * - One RGB row from the workspace is converted by 4.7 straight into the
 *   destination row.
 * Every piece of state that must survive a longjmp lives in the caller's
 * jctx; setjmp is done in one helper (guarded) whose frame stays active
 * during the whole libjpeg call. */
#ifndef SW_NO_CODECS

#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "sw_codec.h"
#include "jpeglib.h"
#include "jerror.h"

typedef struct jctx {
    struct jpeg_decompress_struct ci;
    struct jpeg_error_mgr err;
    struct jpeg_source_mgr src;
    jmp_buf jb;
    const sw_decode_req *q;
    sw_ws *ws;
    sw_u32 off;               /* next encoded byte to hand to libjpeg */
    sw_u8 *rgb;               /* one decoded row, 3 x width */
    sw_conv conv;             /* 4.7 conversion (PAL8 table) */
    int code;                 /* libjpeg message code of the failure */
    sw_u8 warned;             /* the failure was a warning */
    sw_u8 unreadable;         /* the sink returned no data */
    sw_u8 outcome;            /* SW_DEC_* when no longjmp happened */
    sw_u8 simd;               /* the MMX routines were enabled (D4) */
    sw_u32 simd_calls;        /* calls into them (sw_jsimd_count) */
    sw_u16 simd_routines;     /* SW_SIMD_R_* bits of the routines that ran */
    sw_u8 reason;
    sw_u32 t_setup, t_scan, t_conv, t_scan_max, t_conv_max;
    sw_u16 scan_max_y, conv_max_y;
    sw_u32 clock_calls;
} jctx;

#define CTX(e) ((jctx *)((char *)(e) - offsetof(jctx, err)))

#ifdef SW_JPEG_MMX
void sw_jsimd_count(void *cinfo, unsigned routine)
{
    jctx *c = CTX(((j_decompress_ptr)cinfo)->err);
    c->simd_calls++;
    c->simd_routines = (sw_u16)(c->simd_routines | routine);
}
#endif

/* ------------------------------------------------------- error manager */

static void j_error_exit(j_common_ptr ci)
{
    jctx *c = CTX(ci->err);
    c->code = ci->err->msg_code;
    c->warned = 0;
    longjmp(c->jb, 1);
}

static void j_emit(j_common_ptr ci, int level)
{
    if (level < 0) {          /* a warning: corrupt data (4.6.2) */
        jctx *c = CTX(ci->err);
        c->code = ci->err->msg_code;
        c->warned = 1;
        longjmp(c->jb, 1);
    }
}

static void j_output(j_common_ptr ci)
{
    (void)ci;
}

static void j_format(j_common_ptr ci, char *buffer)
{
    (void)ci;
    buffer[0] = 0;
}

static void j_reset(j_common_ptr ci)
{
    ci->err->num_warnings = 0;
    ci->err->msg_code = 0;
}

/* ------------------------------------------------------ source manager */

static void s_init(j_decompress_ptr ci)
{
    (void)ci;
}

static boolean s_fill(j_decompress_ptr ci)
{
    jctx *c = CTX(ci->err);
    sw_u32 enc = c->q->info->encoded_size, n = 0;
    const sw_u8 *p;
    if (c->off >= enc)
        ERREXIT(ci, JERR_INPUT_EOF);      /* never a fake EOI (IMAGES.md 8.2) */
    p = c->q->read(c->q->read_user, c->off, &n);
    if (!p || n == 0) {
        c->unreadable = 1;
        ERREXIT(ci, JERR_INPUT_EOF);
    }
    if (n > enc - c->off)
        n = enc - c->off;
    if ((sw_u32)(size_t)n != n)
        n = (sw_u32)(size_t)~(size_t)0;
    ci->src->next_input_byte = (const JOCTET *)p;
    ci->src->bytes_in_buffer = (size_t)n;
    c->off += n;
    return TRUE;
}

static void s_skip(j_decompress_ptr ci, long num)
{
    while (num > 0) {
        if ((unsigned long)num <= (unsigned long)ci->src->bytes_in_buffer) {
            ci->src->next_input_byte += (size_t)num;
            ci->src->bytes_in_buffer -= (size_t)num;
            return;
        }
        num -= (long)ci->src->bytes_in_buffer;
        ci->src->bytes_in_buffer = 0;
        s_fill(ci);
    }
}

/* Restart markers never pass the structure walk (4.6.1 rule 5). */
static boolean s_resync(j_decompress_ptr ci, int desired)
{
    WARNMS2(ci, JWRN_MUST_RESYNC, ci->unread_marker, desired);
    return TRUE;              /* not reached: the warning fails the decode */
}

static void s_term(j_decompress_ptr ci)
{
    (void)ci;
}

static int s_byte(j_decompress_ptr ci)
{
    if (ci->src->bytes_in_buffer == 0)
        s_fill(ci);
    ci->src->bytes_in_buffer--;
    return *ci->src->next_input_byte++;
}

/* APPn and COM: skipped, never interpreted (4.6.1 rule 2). */
static boolean skip_segment(j_decompress_ptr ci)
{
    long len = (long)s_byte(ci) << 8;
    len |= (long)s_byte(ci);
    if (len < 2)
        ERREXIT(ci, JERR_BAD_LENGTH);
    s_skip(ci, len - 2);
    return TRUE;
}

/* ------------------------------------------------------------ decoding */

/* The frame of 4.6.1, checked again before anything is decoded (the
 * structure walk already did): size, precision, components, sampling. */
static int header_ok(const jctx *c)
{
    const struct jpeg_decompress_struct *ci = &c->ci;
    const sw_image_info *in = c->q->info;
    int k;
    if (ci->image_width != (JDIMENSION)in->width || ci->image_height != (JDIMENSION)in->height)
        return 0;
    if (ci->data_precision != 8 || ci->progressive_mode || ci->arith_code)
        return 0;
    /* Require the single baseline DCT scan before starting the backend.
       In particular, a lossless scan uses different predictor parameters. */
    if (ci->comps_in_scan != ci->num_components || ci->Ss != 0 || ci->Se != 63
        || ci->Ah != 0 || ci->Al != 0)
        return 0;
    if (ci->num_components == 1)
        return ci->comp_info[0].h_samp_factor == 1 && ci->comp_info[0].v_samp_factor == 1;
    if (ci->num_components != 3)
        return 0;
    {
        int h = ci->comp_info[0].h_samp_factor, v = ci->comp_info[0].v_samp_factor;
        if (!((h == 1 && v == 1) || (h == 2 && v == 1) || (h == 2 && v == 2)))
            return 0;
    }
    for (k = 1; k < 3; k++)
        if (ci->comp_info[k].h_samp_factor != 1 || ci->comp_info[k].v_samp_factor != 1)
            return 0;
    return 1;
}

static void stop(jctx *c, sw_u8 outcome, sw_u8 reason)
{
    c->outcome = outcome;
    c->reason = reason;
}

static sw_u32 j_clk(jctx *c)
{
    c->clock_calls++;
    return c->q->clock(c->q->clock_user);
}

/* Runs inside guarded(): may leave through longjmp at any libjpeg call. */
static void decode_all(jctx *c)
{
    struct jpeg_decompress_struct *ci = &c->ci;
    const sw_image_info *in = c->q->info;
    int m, timed = c->q->clock != 0;
    sw_u16 y;
    sw_u32 t0 = 0, t_prev = 0, t_s = 0;
    if (timed)
        t0 = j_clk(c);
    jpeg_create_decompress(ci);
    c->simd = (sw_u8)sw_jsimd_select(ci, c->q->simd);
    ci->src = &c->src;
    for (m = 0; m < 16; m++)
        jpeg_set_marker_processor(ci, JPEG_APP0 + m, skip_segment);
    jpeg_set_marker_processor(ci, JPEG_COM, skip_segment);
    if (jpeg_read_header(ci, TRUE) != JPEG_HEADER_OK || !header_ok(c)) {
        stop(c, SW_DEC_FAILED, SW_DR_GEOMETRY);
        return;
    }
    ci->jpeg_color_space = ci->num_components == 3 ? JCS_YCbCr : JCS_GRAYSCALE;
#ifndef LIBJPEG_TURBO_VERSION_NUMBER
    ci->color_transform = JCT_NONE;
#endif
    ci->out_color_space = JCS_RGB;
    ci->dct_method = (c->q->jpeg_opts & SW_JPEG_FAST_IDCT) ? JDCT_IFAST : JDCT_ISLOW;
    ci->do_fancy_upsampling = (c->q->jpeg_opts & SW_JPEG_NO_FANCY) ? FALSE : TRUE;
    ci->quantize_colors = FALSE;
    ci->buffered_image = FALSE;
    ci->raw_data_out = FALSE;
    jpeg_start_decompress(ci);
    if (ci->output_width != (JDIMENSION)in->width || ci->output_height != (JDIMENSION)in->height
        || ci->output_components != 3) {
        stop(c, SW_DEC_FAILED, SW_DR_GEOMETRY);
        return;
    }
    c->rgb = (sw_u8 *)sw_ws_alloc(c->ws, (sw_u32)in->width * 3);
    if (!c->rgb || !sw_conv_open(&c->conv, c->ws, in, c->q->palette, c->q->palette_n,
                                 c->q->pal8_map)) {
        stop(c, SW_DEC_NOMEM, SW_DR_MEMORY);
        return;
    }
    if (timed) {
        t_prev = j_clk(c);
        c->t_setup = t_prev - t0;
    }
    for (y = 0; y < in->height; y++) {
        JSAMPROW rp = (JSAMPROW)c->rgb;
        if (jpeg_read_scanlines(ci, &rp, 1) != 1) {
            stop(c, SW_DEC_FAILED, SW_DR_GEOMETRY);
            return;
        }
        if (timed) {
            sw_u32 ds;
            t_s = j_clk(c);
            ds = t_s - t_prev;
            c->t_scan += ds;
            if (ds > c->t_scan_max) {
                c->t_scan_max = ds;
                c->scan_max_y = y;
            }
        }
        sw_conv_row(&c->conv, c->rgb, c->q->row(c->q->row_user, y));
        if (timed) {
            sw_u32 dc;
            t_prev = j_clk(c);
            dc = t_prev - t_s;
            c->t_conv += dc;
            if (dc > c->t_conv_max) {
                c->t_conv_max = dc;
                c->conv_max_y = y;
            }
        }
    }
    jpeg_finish_decompress(ci);
    if (timed)
        c->t_setup += j_clk(c) - t_prev;
    stop(c, SW_DEC_OK, SW_DR_NONE);
}

/* The only setjmp: returns 0 when libjpeg raised an error or a warning.
 * The state is in *c, owned by the caller, never in this frame. */
static int guarded(jctx *c)
{
    if (setjmp(c->jb))
        return 0;
    decode_all(c);
    return 1;
}

void sw_jpeg_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r)
{
    jctx c;
    memset(&c, 0, sizeof(c));
    c.q = q;
    c.ws = ws;
    c.err.error_exit = j_error_exit;
    c.err.emit_message = j_emit;
    c.err.output_message = j_output;
    c.err.format_message = j_format;
    c.err.reset_error_mgr = j_reset;
    c.ci.err = &c.err;
    c.ci.client_data = (void *)ws;       /* for sw_jmem.c */
    c.src.init_source = s_init;
    c.src.fill_input_buffer = s_fill;
    c.src.skip_input_data = s_skip;
    c.src.resync_to_restart = s_resync;
    c.src.term_source = s_term;
    if (guarded(&c)) {
        r->status = c.outcome;
        r->reason = c.reason;
    } else if (ws->nomem) {
        r->status = SW_DEC_NOMEM;             /* memory first (D-133) */
        r->reason = SW_DR_MEMORY;
    } else if (c.unreadable) {
        r->status = SW_DEC_FAILED;
        r->reason = SW_DR_UNREADABLE;
    } else {
        r->status = SW_DEC_FAILED;
        r->reason = c.warned ? SW_DR_JPEG_WARNING : SW_DR_JPEG_ERROR;
        r->detail = (sw_u16)c.code;
    }
    if (r->status == SW_DEC_OK && ws->nomem) {
        r->status = SW_DEC_NOMEM;             /* not reached: a refusal raises */
        r->reason = SW_DR_MEMORY;
    }
    r->simd = c.simd;
    r->simd_calls = c.simd_calls;
    r->simd_routines = c.simd_routines;
    r->pal8_new = c.conv.pal8_new;
    r->t_setup = c.t_setup;
    r->t_scan = c.t_scan;
    r->t_conv = c.t_conv;
    r->t_scan_max = c.t_scan_max;
    r->t_conv_max = c.t_conv_max;
    r->scan_max_y = c.scan_max_y;
    r->conv_max_y = c.conv_max_y;
    r->clock_calls = c.clock_calls;
    /* every exit: libjpeg's pools, the row and the conversion table */
    jpeg_destroy_decompress(&c.ci);
    sw_ws_free(ws, c.rgb, (sw_u32)q->info->width * 3);
    sw_conv_close(&c.conv, ws);
}

#else
const int sw_jpeg_absent = 0;  /* a translation unit needs one external definition */
#endif
