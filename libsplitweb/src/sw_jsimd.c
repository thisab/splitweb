/* Splitweb's SIMD dispatcher for libjpeg-turbo 3.2.1 (D4), in place of upstream's
 * simd/jsimd.c.
 *
 * The libjpeg-turbo MMX configuration (JPEG=turbo-mmx, SW_JPEG_MMX) compiles the library's
 * 8-bit decoder with WITH_SIMD. Its modules then ask this file, through the jsimd_set_*
 * functions declared in simd/jsimd.h and simd/jsimddct.h, whether a SIMD routine replaces
 * the C one, and call the jsimd_* wrappers below when it does. Upstream's dispatcher also
 * selects AVX2, SSE2, SSE and 3DNow! routines and probes for them with XGETBV; this one
 * knows only the original-MMX decoder routines of simd/i386 (upsampling, merged upsampling,
 * YCbCr to RGB, the integer IDCTs), so no later instruction set can be reached.
 *
 * The decision is per decompressor: master->simd_support, which jpeg_create_decompress sets
 * to JSIMD_UNDEFINED, is set by sw_jsimd_select (the JPEG adapter calls it at once) to
 * JSIMD_MMX or JSIMD_NONE. A decompressor that skipped it gets the automatic choice on
 * first use. Nothing is kept between decodes (the library has no static mutable state).
 *
 * The assembly routines exist only in the OpenWatcom 32-bit build. They follow the cdecl
 * convention (arguments on the stack, caller pops, EBX ESI EDI EBP preserved, leading
 * underscore); OpenWatcom's default is its register convention, so they are declared
 * __cdecl here, one by one, and called directly by the wrappers. Nothing else changes
 * calling convention, and no function pointer of either convention is converted. Every
 * routine ends with EMMS before it returns (tests/audit_mmx.py, check_exe.py), so the x87
 * state is clean whenever C code runs, including on a libjpeg error (longjmp is only ever
 * taken from C code). Host builds of this configuration compile the same C with no SIMD
 * backend: every jsimd_set_* answers JSIMD_NONE.
 *
 * The colour converter and the merged upsampler are used only for the RGB layout the
 * routines were assembled for (simd/nasm/jsimdcfg.inc: R, G, B, 3 bytes), the only output
 * the adapter requests; other output spaces keep the C code (upstream selects one of seven
 * assembled variants; only this one is reachable here). */
#include "sw_codec.h"

#if defined(SW_JPEG_MMX) && !defined(SW_NO_CODECS)

#define JPEG_INTERNALS
#include "jinclude.h"
#include "jpeglib.h"
#include "jerror.h"
#include "jdct.h"
/* found through the libjpeg-turbo config directory, as from the library's own modules */
#include "../simd/jsimd.h"
#include "../simd/jsimddct.h"

#if defined(__WATCOMC__) && defined(__386__)
#define SW_JSIMD_ASM 1

#define ASMCALL __cdecl
extern void ASMCALL jsimd_ycc_rgb_convert_mmx(JDIMENSION out_width, JSAMPIMAGE input_buf,
                                              JDIMENSION input_row, JSAMPARRAY output_buf,
                                              int num_rows);
extern void ASMCALL jsimd_h2v1_upsample_mmx(int max_v_samp_factor, JDIMENSION output_width,
                                            JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr);
extern void ASMCALL jsimd_h2v2_upsample_mmx(int max_v_samp_factor, JDIMENSION output_width,
                                            JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr);
extern void ASMCALL jsimd_h2v1_fancy_upsample_mmx(int max_v_samp_factor,
                                                  JDIMENSION downsampled_width,
                                                  JSAMPARRAY input_data,
                                                  JSAMPARRAY *output_data_ptr);
extern void ASMCALL jsimd_h2v2_fancy_upsample_mmx(int max_v_samp_factor,
                                                  JDIMENSION downsampled_width,
                                                  JSAMPARRAY input_data,
                                                  JSAMPARRAY *output_data_ptr);
extern void ASMCALL jsimd_h2v1_merged_upsample_mmx(JDIMENSION output_width,
                                                   JSAMPIMAGE input_buf,
                                                   JDIMENSION in_row_group_ctr,
                                                   JSAMPARRAY output_buf);
extern void ASMCALL jsimd_h2v2_merged_upsample_mmx(JDIMENSION output_width,
                                                   JSAMPIMAGE input_buf,
                                                   JDIMENSION in_row_group_ctr,
                                                   JSAMPARRAY output_buf);
extern void ASMCALL jsimd_idct_islow_mmx(void *dct_table, JCOEFPTR coef_block,
                                         JSAMPARRAY output_buf, JDIMENSION output_col);
extern void ASMCALL jsimd_idct_ifast_mmx(void *dct_table, JCOEFPTR coef_block,
                                         JSAMPARRAY output_buf, JDIMENSION output_col);
extern void ASMCALL jsimd_idct_2x2_mmx(void *dct_table, JCOEFPTR coef_block,
                                       JSAMPARRAY output_buf, JDIMENSION output_col);
extern void ASMCALL jsimd_idct_4x4_mmx(void *dct_table, JCOEFPTR coef_block,
                                       JSAMPARRAY output_buf, JDIMENSION output_col);
#else
#define SW_JSIMD_ASM 0
#endif

/* JSIMD_MMX when the routines are built in and the CPU reports MMX, else JSIMD_NONE. */
static unsigned int automatic(void)
{
    return SW_JSIMD_ASM && sw_cpu_mmx() ? JSIMD_MMX : JSIMD_NONE;
}

int sw_jsimd_select(void *cinfo, sw_u8 mode)
{
    j_decompress_ptr ci = (j_decompress_ptr)cinfo;
    ci->master->simd_support = mode == SW_SIMD_AUTO ? automatic() : JSIMD_NONE;
    return ci->master->simd_support == JSIMD_MMX;
}

unsigned sw_simd_caps(void)
{
#ifdef SW_SIMD_NOCOUNT
#define CAP_COUNT 0U
#else
#define CAP_COUNT SW_SIMD_CAP_COUNT
#endif
    return SW_JSIMD_ASM ? SW_SIMD_CAP_BUILD | CAP_COUNT | (sw_cpu_mmx() ? SW_SIMD_CAP_MMX : 0U) : 0U;
}

/* The common conditions of upstream's 8-bit decoder routines, and the decision. */
static int mmx(j_decompress_ptr cinfo)
{
    if (cinfo->master->simd_support == JSIMD_UNDEFINED)
        cinfo->master->simd_support = automatic();
    return SW_JSIMD_ASM && BITS_IN_JSAMPLE == 8 && sizeof(JDIMENSION) == 4
           && (cinfo->master->simd_support & JSIMD_MMX) != 0;
}

/* Whether the output space has the layout jsimd_ycc_rgb_convert_mmx and
 * jsimd_h2vN_merged_upsample_mmx write: R, G, B in 3 bytes (jsimdcfg.inc), by the
 * library's own tables (jmorecfg.h). With the default RGB order: JCS_RGB, JCS_EXT_RGB. */
static int rgb_out(j_decompress_ptr cinfo)
{
    int cs = (int)cinfo->out_color_space;
    return cs >= 0 && cs < JPEG_NUMCS && rgb_red[cs] == 0 && rgb_green[cs] == 1
           && rgb_blue[cs] == 2 && rgb_pixelsize[cs] == 3;
}

/* For a wrapper the library calls only after its jsimd_set_* answered JSIMD_MMX. */
static void unreachable(j_decompress_ptr cinfo)
{
    ERREXIT(cinfo, JERR_NOT_COMPILED);
}

/* Colour deconversion */

unsigned int jsimd_set_ycc_rgb(j_decompress_ptr cinfo)
{
    return mmx(cinfo) && cinfo->cconvert && rgb_out(cinfo) ? JSIMD_MMX : JSIMD_NONE;
}

unsigned int jsimd_set_ycc_rgb565(j_decompress_ptr cinfo)
{
    (void)cinfo;
    return JSIMD_NONE;
}

void jsimd_color_deconvert(j_decompress_ptr cinfo, JSAMPIMAGE input_buf, JDIMENSION input_row,
                           JSAMPARRAY output_buf, int num_rows)
{
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_YCC_RGB);

    jsimd_ycc_rgb_convert_mmx(cinfo->output_width, input_buf, input_row, output_buf, num_rows);
#else
    (void)input_buf; (void)input_row; (void)output_buf; (void)num_rows;
    unreachable(cinfo);
#endif
}

/* Plain and fancy upsampling */

static unsigned int upsample(j_decompress_ptr cinfo)
{
    return mmx(cinfo) && cinfo->upsample ? JSIMD_MMX : JSIMD_NONE;
}

unsigned int jsimd_set_h2v1_upsample(j_decompress_ptr cinfo) { return upsample(cinfo); }
unsigned int jsimd_set_h2v2_upsample(j_decompress_ptr cinfo) { return upsample(cinfo); }
unsigned int jsimd_set_h2v1_fancy_upsample(j_decompress_ptr cinfo) { return upsample(cinfo); }
unsigned int jsimd_set_h2v2_fancy_upsample(j_decompress_ptr cinfo) { return upsample(cinfo); }

void jsimd_h2v1_upsample(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                         JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr)
{
    (void)compptr;
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V1_UP);

    jsimd_h2v1_upsample_mmx(cinfo->max_v_samp_factor, cinfo->output_width, input_data,
                            output_data_ptr);
#else
    (void)input_data; (void)output_data_ptr;
    unreachable(cinfo);
#endif
}

void jsimd_h2v2_upsample(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                         JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr)
{
    (void)compptr;
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V2_UP);

    jsimd_h2v2_upsample_mmx(cinfo->max_v_samp_factor, cinfo->output_width, input_data,
                            output_data_ptr);
#else
    (void)input_data; (void)output_data_ptr;
    unreachable(cinfo);
#endif
}

void jsimd_h2v1_fancy_upsample(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                               JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr)
{
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V1_FANCY);

    jsimd_h2v1_fancy_upsample_mmx(cinfo->max_v_samp_factor, compptr->downsampled_width,
                                  input_data, output_data_ptr);
#else
    (void)compptr; (void)input_data; (void)output_data_ptr;
    unreachable(cinfo);
#endif
}

void jsimd_h2v2_fancy_upsample(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                               JSAMPARRAY input_data, JSAMPARRAY *output_data_ptr)
{
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V2_FANCY);

    jsimd_h2v2_fancy_upsample_mmx(cinfo->max_v_samp_factor, compptr->downsampled_width,
                                  input_data, output_data_ptr);
#else
    (void)compptr; (void)input_data; (void)output_data_ptr;
    unreachable(cinfo);
#endif
}

/* Merged upsampling and colour conversion (used only without fancy upsampling) */

static unsigned int merged(j_decompress_ptr cinfo)
{
    return mmx(cinfo) && cinfo->upsample && rgb_out(cinfo) ? JSIMD_MMX : JSIMD_NONE;
}

unsigned int jsimd_set_h2v1_merged_upsample(j_decompress_ptr cinfo) { return merged(cinfo); }
unsigned int jsimd_set_h2v2_merged_upsample(j_decompress_ptr cinfo) { return merged(cinfo); }

void jsimd_h2v1_merged_upsample(j_decompress_ptr cinfo, JSAMPIMAGE input_buf,
                                JDIMENSION in_row_group_ctr, JSAMPARRAY output_buf)
{
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V1_MERGED);

    jsimd_h2v1_merged_upsample_mmx(cinfo->output_width, input_buf, in_row_group_ctr,
                                   output_buf);
#else
    (void)input_buf; (void)in_row_group_ctr; (void)output_buf;
    unreachable(cinfo);
#endif
}

void jsimd_h2v2_merged_upsample(j_decompress_ptr cinfo, JSAMPIMAGE input_buf,
                                JDIMENSION in_row_group_ctr, JSAMPARRAY output_buf)
{
#if SW_JSIMD_ASM
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_H2V2_MERGED);

    jsimd_h2v2_merged_upsample_mmx(cinfo->output_width, input_buf, in_row_group_ctr,
                                   output_buf);
#else
    (void)input_buf; (void)in_row_group_ctr; (void)output_buf;
    unreachable(cinfo);
#endif
}

/* Inverse DCTs. The float IDCT has no original-MMX routine (upstream: SSE, SSE2, 3DNow!). */

static unsigned int idct_islow(j_decompress_ptr cinfo)
{
    return mmx(cinfo) && cinfo->idct && sizeof(JCOEF) == 2 && sizeof(ISLOW_MULT_TYPE) == 2
           ? JSIMD_MMX : JSIMD_NONE;
}

unsigned int jsimd_set_idct_islow(j_decompress_ptr cinfo) { return idct_islow(cinfo); }
unsigned int jsimd_set_idct_2x2(j_decompress_ptr cinfo) { return idct_islow(cinfo); }
unsigned int jsimd_set_idct_4x4(j_decompress_ptr cinfo) { return idct_islow(cinfo); }

unsigned int jsimd_set_idct_ifast(j_decompress_ptr cinfo)
{
    return mmx(cinfo) && cinfo->idct && sizeof(JCOEF) == 2 && sizeof(IFAST_MULT_TYPE) == 2
           && IFAST_SCALE_BITS == 2 ? JSIMD_MMX : JSIMD_NONE;
}

unsigned int jsimd_set_idct_float(j_decompress_ptr cinfo)
{
    (void)cinfo;
    return JSIMD_NONE;
}

void jsimd_idct_islow(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                      JCOEFPTR coef_block, JSAMPARRAY output_buf, JDIMENSION output_col)
{
#if SW_JSIMD_ASM
    (void)cinfo;
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_IDCT_ISLOW);

    jsimd_idct_islow_mmx(compptr->dct_table, coef_block, output_buf, output_col);
#else
    (void)compptr; (void)coef_block; (void)output_buf; (void)output_col;
    unreachable(cinfo);
#endif
}

void jsimd_idct_ifast(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                      JCOEFPTR coef_block, JSAMPARRAY output_buf, JDIMENSION output_col)
{
#if SW_JSIMD_ASM
    (void)cinfo;
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_IDCT_IFAST);

    jsimd_idct_ifast_mmx(compptr->dct_table, coef_block, output_buf, output_col);
#else
    (void)compptr; (void)coef_block; (void)output_buf; (void)output_col;
    unreachable(cinfo);
#endif
}

void jsimd_idct_2x2(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                    JCOEFPTR coef_block, JSAMPARRAY output_buf, JDIMENSION output_col)
{
#if SW_JSIMD_ASM
    (void)cinfo;
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_IDCT_2X2);

    jsimd_idct_2x2_mmx(compptr->dct_table, coef_block, output_buf, output_col);
#else
    (void)compptr; (void)coef_block; (void)output_buf; (void)output_col;
    unreachable(cinfo);
#endif
}

void jsimd_idct_4x4(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                    JCOEFPTR coef_block, JSAMPARRAY output_buf, JDIMENSION output_col)
{
#if SW_JSIMD_ASM
    (void)cinfo;
    SW_JSIMD_COUNT(cinfo, SW_SIMD_R_IDCT_4X4);

    jsimd_idct_4x4_mmx(compptr->dct_table, coef_block, output_buf, output_col);
#else
    (void)compptr; (void)coef_block; (void)output_buf; (void)output_col;
    unreachable(cinfo);
#endif
}

void jsimd_idct_float(j_decompress_ptr cinfo, jpeg_component_info *compptr,
                      JCOEFPTR coef_block, JSAMPARRAY output_buf, JDIMENSION output_col)
{
    (void)compptr; (void)coef_block; (void)output_buf; (void)output_col;
    unreachable(cinfo);
}

#else

/* Every other configuration: scalar decoding only. */
int sw_jsimd_select(void *cinfo, sw_u8 mode)
{
    (void)cinfo;
    (void)mode;
    return 0;
}

unsigned sw_simd_caps(void)
{
    return 0U;
}

#endif
