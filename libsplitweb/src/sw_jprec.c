/* The 8-bit-only libjpeg-turbo 3.2.1 link (D7 E4, D-166).
 *
 * libjpeg-turbo 3 builds every data precision unconditionally: jdmaster.c's
 * master_selection() calls the 12-bit, 16-bit and lossless module initialisers
 * whenever cinfo->data_precision or cinfo->master->lossless asks for them, and
 * upstream offers no build option to leave them out. The turbo and turbo-mmx
 * object lists (../../third_party/codecs.mk) do not link those modules, and the
 * 19 initialisers that master_selection() still names are defined here. Each
 * one raises JERR_NOT_COMPILED ("Requested feature was omitted at compile
 * time"), the error upstream's own jdmaster.c raises for a feature compiled
 * out, through the decompressor's error manager. None returns: the adapter's
 * error_exit leaves through longjmp (sw_jpeg.c), and the adapter then destroys
 * the decompressor, which frees every pool allocated so far. Nothing is
 * initialised, allocated or written to the decompressor here.
 *
 * Reachability (docs/d/D7-INVESTIGATION.md 6.1): none of these is reached by a
 * stream the client decodes. The structure walk (PROTOCOL.md 4.6.1) admits
 * only SOF0 with P = 8 and stops a strict session otherwise; the adapter's
 * header check requires data_precision 8 before jpeg_start_decompress(); and a
 * lossless 8-bit frame fails in jinit_color_deconverter() (no colour
 * conversion in lossless mode), which master_selection() calls first. Only a
 * direct libjpeg caller that skips those checks reaches them.
 *
 * Maintenance: the names and signatures are libjpeg-turbo internals
 * (src/jpegint.h, which this file includes, so the compiler checks every
 * definition against upstream's prototype). Any change of the vendored
 * libjpeg-turbo version requires the revalidation listed in
 * ../../third_party/libjpeg-turbo/PROVENANCE; a clean link alone is not proof.
 * The host tests in ../tests/test_codec.c (test_jpeg_precision) check every
 * definition fails closed. Splitweb's own code (MIT); it holds no upstream code
 * beyond the interface names and the error call. */

#if defined(SW_JPEG_TURBO) && !defined(SW_NO_CODECS)

#define JPEG_INTERNALS
#include "jinclude.h"
#include "jpeglib.h"
#include "jerror.h"

#define SW_OMITTED(name) \
    GLOBAL(void) name(j_decompress_ptr cinfo) { ERREXIT(cinfo, JERR_NOT_COMPILED); }
#define SW_OMITTED_B(name) \
    GLOBAL(void) name(j_decompress_ptr cinfo, boolean b) { (void)b; ERREXIT(cinfo, JERR_NOT_COMPILED); }

/* 12-bit lossy and lossless (jd*-12.c, jidct*-12.c, jquant*-12.c) */
SW_OMITTED_B(j12init_d_main_controller)
SW_OMITTED_B(j12init_d_coef_controller)
SW_OMITTED_B(j12init_d_post_controller)
SW_OMITTED(j12init_inverse_dct)
SW_OMITTED(j12init_upsampler)
SW_OMITTED(j12init_color_deconverter)
SW_OMITTED(j12init_1pass_quantizer)
SW_OMITTED(j12init_2pass_quantizer)
SW_OMITTED(j12init_merged_upsampler)
SW_OMITTED_B(j12init_d_diff_controller)
SW_OMITTED(j12init_lossless_decompressor)
/* 16-bit lossless (jd*-16.c) */
SW_OMITTED_B(j16init_d_main_controller)
SW_OMITTED_B(j16init_d_post_controller)
SW_OMITTED(j16init_upsampler)
SW_OMITTED(j16init_color_deconverter)
SW_OMITTED_B(j16init_d_diff_controller)
SW_OMITTED(j16init_lossless_decompressor)
/* 2- to 8-bit lossless (jddiffct-8.c, jdlossls-8.c) */
SW_OMITTED_B(jinit_d_diff_controller)
SW_OMITTED(jinit_lossless_decompressor)

#else
const int sw_jprec_absent = 0;  /* a translation unit needs one external definition */
#endif
