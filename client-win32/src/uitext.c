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

/* by feature number (PROTOCOL.md 5.4; 6 is reserved) */
static const char *const feat_name[] = {
    0, "SEMANTIC_TEXT", "STICKY_LAYERS", "IMAGE_STRETCH", "IMPLICIT_ADVANCES", "DEGRADED_TEXT",
    0, "DOWNLOADS", "SCROLL_POSITION", "MASKS", "MASKS_2BPP", "IMAGE_DEFLATE", "IMAGE_JPEG"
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
