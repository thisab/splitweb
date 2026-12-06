/* Splitweb Win32 client: the default file name of a download (dlname.c). */
#ifndef DLNAME_H
#define DLNAME_H

#define DL_NAME_MAX     200            /* bytes, the extension kept */
#define DL_NAME_DEFAULT "download.bin"

/* Cleans the suggested name in[0..n) (session charset windows-1252) into
 * out, which has room for DL_NAME_MAX + 1 bytes; high_ok: bytes 0x80-0xFF
 * are kept (the system's ANSI code page is 1252), else replaced. Returns the
 * length of out, never 0. */
unsigned dl_clean_name(const unsigned char *in, unsigned long n, int high_ok, char *out);

#endif
