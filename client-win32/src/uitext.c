/* Splitweb Win32 client: window title, connection indicator and feature
 * lists (portable C89, no Win32: tests/test_uitext.c). */
#include <string.h>
#include "uitext.h"

static unsigned put(char *out, unsigned at, unsigned cap, const char *s)
{
    while (*s && at + 1 < cap)
        out[at++] = *s++;
    out[at] = 0;
    return at;
}

static void copy_name(char *out, const char *s, unsigned n)
{
    if (n > UI_NAME_MAX)
        n = UI_NAME_MAX;
    memcpy(out, s, n);
    out[n] = 0;
}

void ui_page_name(char *out, const char *title, unsigned title_len,
                  const char *url, unsigned url_len, const char *fallback)
{
    if (title && title_len)
        copy_name(out, title, title_len);
    else if (url && url_len)
        copy_name(out, url, url_len);
    else
        copy_name(out, fallback ? fallback : "", fallback ? (unsigned)strlen(fallback) : 0);
}

void ui_title(char *out, int mode, const char *name, const char *app, const char *version)
{
    unsigned at = 0;
    out[0] = 0;
    switch (mode) {
    case UI_FIXTURE_PAGE:
        at = put(out, at, UI_TITLE_MAX, "[LOCAL FIXTURE] ");
        /* fall through */
    case UI_NET_PAGE:
        at = put(out, at, UI_TITLE_MAX, name);
        at = put(out, at, UI_TITLE_MAX, " - ");
        put(out, at, UI_TITLE_MAX, app);
        return;
    default:
        break;
    }
    at = put(out, at, UI_TITLE_MAX, app);
    at = put(out, at, UI_TITLE_MAX, " ");
    at = put(out, at, UI_TITLE_MAX, version);
    put(out, at, UI_TITLE_MAX, mode == UI_REFUSED ? " (no connection: see Settings, Connection)" :
                               mode == UI_FIXTURE_IDLE ? " (local fixture mode)" : "");
}

const char *ui_indicator(int net_plaintext)
{
    return net_plaintext ? "Unencrypted connection" : "";
}

void ui_indicator_text(char *out, unsigned cap, int net_plaintext, int disp_flags, int doc_short)
{
    unsigned at;
    if (!cap)
        return;
    out[0] = 0;
    at = put(out, 0, cap, ui_indicator(net_plaintext));
    if (disp_flags)
        at = put(out, at, cap, at ? ", unsupported display" : "Unsupported display");
    if (doc_short)
        put(out, at, cap, at ? ", page shortened" : "Page shortened");
}

/* by feature number (PROTOCOL.md 5.4; 6 is reserved) */
static const char *const feat_name[] = {
    0, "SEMANTIC_TEXT", "STICKY_LAYERS", "IMAGE_STRETCH", "IMPLICIT_ADVANCES", "DEGRADED_TEXT",
    0, "DOWNLOADS", "SCROLL_POSITION", "MASKS", "MASKS_2BPP", "IMAGE_DEFLATE", "IMAGE_JPEG",
    "INTERACTION"
};

void ui_features(char *out, unsigned cap, unsigned long bits)
{
    unsigned at = 0, i;
    char num[8];
    out[0] = 0;
    for (i = 0; i < 32; i++) {
        const char *n;
        unsigned need, id = i + 1;     /* bit i is feature i + 1 (SW_FEATURE_BIT) */
        if (!(bits & (1UL << i)))
            continue;
        n = id < sizeof(feat_name) / sizeof(feat_name[0]) ? feat_name[id] : 0;
        if (!n) {
            num[0] = (char)('0' + id / 10);
            num[1] = (char)('0' + id % 10);
            num[2] = 0;
            n = id < 10 ? num + 1 : num;
        }
        need = (at ? 2u : 0u) + (unsigned)strlen(n);
        if (at + need + 4 >= cap) {     /* room for "..." */
            put(out, at, cap, at ? ", ..." : "...");
            return;
        }
        if (at)
            at = put(out, at, cap, ", ");
        at = put(out, at, cap, n);
    }
    if (!at)
        put(out, 0, cap, "none");
}

int ui_display_class(int bits, int width, int height)
{
    int flags = 0;
    if (bits < 8)
        flags |= UI_DISP_FEW_COLOURS;
    if (width < UI_DISP_MIN_W || height < UI_DISP_MIN_H)
        flags |= UI_DISP_SMALL;
    return flags;
}

static unsigned put_int(char *out, unsigned at, unsigned cap, int v)
{
    char d[12];
    unsigned n = 0;
    unsigned long u = v < 0 ? 0UL - (unsigned long)v : (unsigned long)v;
    if (v < 0)
        at = put(out, at, cap, "-");
    do {
        d[n++] = (char)('0' + (int)(u % 10));
        u /= 10;
    } while (u);
    while (n && at + 1 < cap)
        out[at++] = d[--n];
    out[at] = 0;
    return at;
}

void ui_display_message(char *out, unsigned cap, int flags, int bits, int width, int height)
{
    unsigned at = 0;
    if (!cap)
        return;
    out[0] = 0;
    if (!flags)
        return;
    at = put(out, at, cap, "This display mode is not supported.");
    if (flags & UI_DISP_FEW_COLOURS) {
        at = put(out, at, cap, " It shows fewer than 256 colours (");
        at = put_int(out, at, cap, bits);
        at = put(out, at, cap, " ");
        at = put(out, at, cap, ui_bits_unit(bits));
        at = put(out, at, cap, " per pixel), so pages may display incorrect colours.");
    }
    if (flags & UI_DISP_SMALL) {
        at = put(out, at, cap, " The screen is ");
        at = put_int(out, at, cap, width);
        at = put(out, at, cap, "x");
        at = put_int(out, at, cap, height);
        at = put(out, at, cap, ", smaller than 640x480, so parts of the window may not fit.");
    }
    at = put(out, at, cap, " In Control Panel, Display, Settings, choose");
    if (flags & UI_DISP_FEW_COLOURS)
        at = put(out, at, cap, " 256 colours or more");
    if (flags == (UI_DISP_FEW_COLOURS | UI_DISP_SMALL))
        at = put(out, at, cap, " and");
    if (flags & UI_DISP_SMALL)
        at = put(out, at, cap, " a screen size of 640 by 480 pixels or more");
    put(out, at, cap, ".");
}

const char *ui_bits_unit(int bits)
{
    return bits == 1 ? "bit" : "bits";
}

static void fit_axis(long lo, long hi, long pos, long pref, long min, long *at, long *size)
{
    long room = hi - lo;
    *size = pref < room ? pref : room;
    if (*size < min)
        *size = min;
    if (*size > room) {
        *at = lo;                      /* larger than the work area: its caption edge stays inside */
        return;
    }
    if (pos > hi - *size)
        pos = hi - *size;
    if (pos < lo)
        pos = lo;
    *at = pos;
}

void ui_fit_window(const long wa[4], long x, long y, long pref_w, long pref_h, long min_w, long min_h, long out[4])
{
    fit_axis(wa[0], wa[2], x, pref_w, min_w, &out[0], &out[2]);
    fit_axis(wa[1], wa[3], y, pref_h, min_h, &out[1], &out[3]);
}

static int ends_run(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v' || c == '"'
           || c == '\'' || c == '<' || c == '>';
}

void ui_redact(char *out, unsigned cap, const char *in)
{
    unsigned at = 0;
    const char *p = in;
    if (!cap)
        return;
    while (*p && at + 1 < cap) {
        if ((*p == '?' || *p == '#') && p > in && !ends_run(p[-1]) && p[-1] != '(' && p[-1] != '['
            && p[1] && !ends_run(p[1])) {
            unsigned long n = 0;
            char num[16];
            int k = 0;
            out[at++] = *p++;
            while (*p && !ends_run(*p)) {
                n++;
                p++;
            }
            do
                num[k++] = (char)('0' + n % 10);
            while ((n /= 10) != 0 && k < 15);
            if (at + 1 < cap)
                out[at++] = '<';
            while (k > 0 && at + 1 < cap)
                out[at++] = num[--k];
            if (at + 1 < cap)
                out[at++] = '>';
            continue;
        }
        out[at++] = *p++;
    }
    out[at] = 0;
}
