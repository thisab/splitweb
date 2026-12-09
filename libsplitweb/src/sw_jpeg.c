/* JPEG adapter (PROTOCOL.md 4.6, 4.7; D-133). */
#ifndef SW_NO_CODECS

#include "sw_codec.h"

void sw_jpeg_decode(const sw_decode_req *q, sw_ws *ws, sw_decode_result *r)
{
    (void)q;
    (void)ws;
    r->status = SW_DEC_UNSUPPORTED;
}

#else
const int sw_jpeg_absent = 0;  /* a translation unit needs one external definition */
#endif
