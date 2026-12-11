/* The memory system of the vendored libjpeg (jmemsys.h), in place of
 * jmemnobs.c (D-133). Every block is charged to the decode's workspace
 * account; there is no backing store, so nothing is ever written to disk.
 * The workspace is reached through cinfo->client_data, which the JPEG
 * adapter sets to its sw_ws before anything is allocated. */
#ifndef SW_NO_CODECS

#include "sw_codec.h"

#include "jinclude.h"
#include "jpeglib.h"
#include "jerror.h"
#include "jmemsys.h"

static sw_ws *ws_of(j_common_ptr cinfo)
{
    return (sw_ws *)cinfo->client_data;
}

/* Sizes come from jmemmgr as size_t; a size that does not fit 32 bits is a
 * refusal like any other. */
static void *get(j_common_ptr cinfo, size_t n)
{
    sw_ws *w = ws_of(cinfo);
    if ((size_t)(sw_u32)n != n) {
        w->nomem = 1;
        return NULL;
    }
    return sw_ws_alloc(w, (sw_u32)n);
}

GLOBAL(void *)
jpeg_get_small(j_common_ptr cinfo, size_t sizeofobject)
{
    return get(cinfo, sizeofobject);
}

GLOBAL(void)
jpeg_free_small(j_common_ptr cinfo, void *object, size_t sizeofobject)
{
    sw_ws_free(ws_of(cinfo), object, (sw_u32)sizeofobject);
}

GLOBAL(void *)
jpeg_get_large(j_common_ptr cinfo, size_t sizeofobject)
{
    return get(cinfo, sizeofobject);
}

GLOBAL(void)
jpeg_free_large(j_common_ptr cinfo, void *object, size_t sizeofobject)
{
    sw_ws_free(ws_of(cinfo), object, (sw_u32)sizeofobject);
}

#ifdef LIBJPEG_TURBO_VERSION_NUMBER
GLOBAL(size_t)
jpeg_mem_available(j_common_ptr cinfo, size_t min_bytes_needed,
                   size_t max_bytes_needed, size_t already_allocated)
{
    size_t left = (size_t)sw_ws_left(ws_of(cinfo));
    (void)min_bytes_needed;
    (void)already_allocated;
    return max_bytes_needed < left ? max_bytes_needed : left;
}
#else
GLOBAL(long)
jpeg_mem_available(j_common_ptr cinfo, long min_bytes_needed,
                   long max_bytes_needed, long already_allocated)
{
    sw_u32 left = sw_ws_left(ws_of(cinfo));
    (void)min_bytes_needed;
    (void)already_allocated;
    if (max_bytes_needed < 0)
        return 0;
    if ((unsigned long)max_bytes_needed <= (unsigned long)left)
        return max_bytes_needed;
    return left > 0x7FFFFFFFUL ? 0x7FFFFFFFL : (long)left;
}
#endif

/* No backing store (IMAGES.md 8.2): a request is a memory failure. */
GLOBAL(void)
jpeg_open_backing_store(j_common_ptr cinfo, backing_store_ptr info,
                        long total_bytes_needed)
{
    (void)info;
    (void)total_bytes_needed;
    ws_of(cinfo)->nomem = 1;
    ERREXIT(cinfo, JERR_NO_BACKING_STORE);
}

GLOBAL(long)
jpeg_mem_init(j_common_ptr cinfo)
{
    sw_u32 left = sw_ws_left(ws_of(cinfo));
    return left > 0x7FFFFFFFUL ? 0x7FFFFFFFL : (long)left;
}

GLOBAL(void)
jpeg_mem_term(j_common_ptr cinfo)
{
    (void)cinfo;
}

#else
const int sw_jmem_absent = 0;  /* a translation unit needs one external definition */
#endif
