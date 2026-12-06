/* Splitweb Win32 client: the default file name offered in the Save dialog
 * for a download (docs/clients/win32.md, "Downloads"; PROTOCOL.md 10.8.6).
 *
 * The server's suggested name is untrusted: it is only the dialog's
 * default, cleaned here. Portable C89 without Windows calls, so that it is
 * tested on the host (tests/test_dlname.c). */
#include "dlname.h"

#define TMP_MAX_NAME 255   /* SW_DL_FILENAME_MAX */

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

/* s[0..n): the part of the name before its first dot, trailing spaces
   removed. CON, PRN, AUX, NUL, CLOCK$, COM1-COM9, LPT1-LPT9 in any case. */
static int device_name(const char *s, unsigned n)
{
    static const char *const fixed[5] = { "CON", "PRN", "AUX", "NUL", "CLOCK$" };
    unsigned i, k;
    while (n && s[n - 1] == ' ')
        n--;
    for (i = 0; i < 5; i++) {
        for (k = 0; k < n && fixed[i][k] && up((unsigned char)s[k]) == fixed[i][k]; k++)
            ;
        if (k == n && !fixed[i][k])
            return 1;
    }
    if (n == 4 && s[3] >= '1' && s[3] <= '9'
        && ((up(s[0]) == 'C' && up(s[1]) == 'O' && up(s[2]) == 'M')
            || (up(s[0]) == 'L' && up(s[1]) == 'P' && up(s[2]) == 'T')))
        return 1;
    return 0;
}

static unsigned trim_end(char *t, unsigned len)
{
    while (len && (t[len - 1] == '.' || t[len - 1] == ' '))
        len--;
    return len;
}

static unsigned fallback(char *out)
{
    static const char def[] = DL_NAME_DEFAULT;
    unsigned i;
    for (i = 0; def[i]; i++)
        out[i] = def[i];
    out[i] = 0;
    return i;
}

unsigned dl_clean_name(const unsigned char *in, unsigned long n, int high_ok, char *out)
{
    char t[TMP_MAX_NAME + 1];
    unsigned long i, start = 0;
    unsigned len = 0, lead = 0, k, dot;
    if (n > TMP_MAX_NAME)
        n = TMP_MAX_NAME;
    /* 1. no path components */
    for (i = 0; i < n; i++)
        if (in[i] == '\\' || in[i] == '/' || in[i] == ':')
            start = i + 1;
    /* 2. characters Windows does not allow in a name, and controls */
    for (i = start; i < n; i++) {
        unsigned char c = in[i];
        if (c < 0x20 || c == 0x7F || c == '"' || c == '*' || c == '<' || c == '>' || c == '?'
            || c == '|' || (c >= 0x80 && !high_ok))
            c = '_';
        t[len++] = (char)c;
    }
    /* 3. leading spaces, trailing dots and spaces */
    while (lead < len && t[lead] == ' ')
        lead++;
    len = trim_end(t, len);
    if (lead >= len)
        return fallback(out);
    len -= lead;
    for (k = 0; k < len; k++)
        t[k] = t[lead + k];
    /* 4. reserved device names, alone or with an extension */
    for (dot = 0; dot < len && t[dot] != '.'; dot++)
        ;
    if (device_name(t, dot))
        return fallback(out);
    /* 5. at most DL_NAME_MAX bytes, the extension kept */
    if (len > DL_NAME_MAX) {
        unsigned ext = len;
        for (k = len; k > 0; k--)
            if (t[k - 1] == '.') {
                ext = k - 1;
                break;
            }
        if (ext > 0 && ext < len && len - ext < DL_NAME_MAX) {
            unsigned keep = DL_NAME_MAX - (len - ext);
            for (k = 0; k < len - ext; k++)
                t[keep + k] = t[ext + k];
        }
        len = trim_end(t, DL_NAME_MAX);
        if (!len)
            return fallback(out);
    }
    for (k = 0; k < len; k++)
        out[k] = t[k];
    out[len] = 0;
    return len;
}
