/* Host test of uitext.c: make hosttest (any C89 compiler). */
#include <stdio.h>
#include <string.h>
#include "splitweb.h"       /* SW_FEATURE_BIT, SW_FEAT_* */
#include "uitext.h"

static int fails, runs;

static void check(int ok, const char *what)
{
    runs++;
    if (!ok) {
        fails++;
        printf("FAIL: %s\n", what);
    }
}

static void name_is(const char *title, const char *url, const char *fallback, const char *want,
                    const char *what)
{
    char out[UI_NAME_MAX + 1];
    ui_page_name(out, title, title ? (unsigned)strlen(title) : 0, url, url ? (unsigned)strlen(url) : 0,
                 fallback);
    if (strcmp(out, want))
        printf("  got \"%s\", want \"%s\"\n", out, want);
    check(!strcmp(out, want), what);
}

static void title_is(int mode, const char *name, const char *want, const char *what)
{
    char out[UI_TITLE_MAX];
    ui_title(out, mode, name, "Splitweb", "0.3-B");
    if (strcmp(out, want))
        printf("  got \"%s\", want \"%s\"\n", out, want);
    check(!strcmp(out, want), what);
    check(!strstr(out, "PLAINTEXT") && !strstr(out, "plaintext"), "no transport words in the title");
}

static void features_are(unsigned cap, unsigned long bits, const char *want)
{
    char out[200];
    memset(out, 'x', sizeof(out));
    ui_features(out, cap, bits);
    if (strcmp(out, want))
        printf("  got \"%s\", want \"%s\" (cap %u, bits 0x%lx)\n", out, want, cap, bits);
    check(!strcmp(out, want), "feature list");
    check(strlen(out) < cap && out[cap] == 'x', "feature list stays within its buffer");
}

static void display_is(int bits, int w, int h, int flags, const char *want)
{
    char out[UI_DISP_MSG_MAX];
    int got = ui_display_class(bits, w, h);
    if (got != flags)
        printf("  %d bits %dx%d: class %d, want %d\n", bits, w, h, got, flags);
    check(got == flags, "display class");
    ui_display_message(out, sizeof(out), got, bits, w, h);
    if (strcmp(out, want))
        printf("  got \"%s\", want \"%s\"\n", out, want);
    check(!strcmp(out, want), "display message");
}

int main(void)
{
    char big[400], out[UI_NAME_MAX + 1];

    /* P5: the shown document decides, never the address left from before */
    name_is("Example", "http://b.example/", "http://a.example/", "Example", "the title first");
    name_is("", "http://b.example/after", "http://a.example/before", "http://b.example/after",
            "an empty title: the document's own URL, not the previous address");
    name_is(0, "http://b.example/redirected", "http://a.example/typed", "http://b.example/redirected",
            "no title: the effective URL after a redirect");
    name_is(0, 0, "http://a.example/typed", "http://a.example/typed", "no document yet: the request");
    name_is(0, 0, 0, "", "nothing at all");
    memset(big, 'u', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    ui_page_name(out, 0, 0, big, (unsigned)strlen(big), "f");
    check(strlen(out) == UI_NAME_MAX, "a long URL is cut to UI_NAME_MAX");
    ui_page_name(out, big, (unsigned)strlen(big), 0, 0, "f");
    check(strlen(out) == UI_NAME_MAX, "a long title is cut to UI_NAME_MAX");

    /* the title carries the page, the indicator the transport */
    title_is(UI_NET_PAGE, "Example", "Example - Splitweb", "a page in network mode");
    title_is(UI_NET_IDLE, "x", "Splitweb 0.3-B", "network mode without a page");
    title_is(UI_REFUSED, "x", "Splitweb 0.3-B (no connection: see Settings, Connection)", "no transport");
    title_is(UI_FIXTURE_PAGE, "scene", "[LOCAL FIXTURE] scene - Splitweb", "a fixture");
    title_is(UI_FIXTURE_IDLE, "x", "Splitweb 0.3-B (local fixture mode)", "fixture mode, nothing open");
    memset(big, 'n', UI_NAME_MAX);
    big[UI_NAME_MAX] = 0;
    {
        char t[UI_TITLE_MAX];
        ui_title(t, UI_FIXTURE_PAGE, big, "Splitweb", "0.3-B");
        check(strlen(t) < UI_TITLE_MAX && !strcmp(t + strlen(t) - 11, " - Splitweb"),
              "the longest name fits with the prefix and the application");
    }
    check(!strcmp(ui_indicator(1), "Unencrypted connection"), "indicator in plaintext network mode");
    check(!strcmp(ui_indicator(0), ""), "no indicator otherwise");

    /* P9: feature lists. The masks are the library's (SW_FEATURE_BIT: feature
       N at bit N - 1); each feature alone, then the combinations logged on
       the P233 (0x3c6 RAW only, 0xfc6 with both codecs; D-138) */
    {
        static const char *const want[] = {
            0, "SEMANTIC_TEXT", "STICKY_LAYERS", "IMAGE_STRETCH", "IMPLICIT_ADVANCES", "DEGRADED_TEXT",
            "6", "DOWNLOADS", "SCROLL_POSITION", "MASKS", "MASKS_2BPP", "IMAGE_DEFLATE", "IMAGE_JPEG"
        };
        unsigned id;
        for (id = 1; id <= SW_FEAT_LAST; id++)
            features_are(160, SW_FEATURE_BIT(id), want[id]);
    }
    check(SW_FEATURE_BIT(SW_FEAT_SEMANTIC_TEXT) == 0x1 && SW_FEATURE_BIT(SW_FEAT_MASKS) == 0x100
          && SW_FEATURE_BIT(SW_FEAT_IMAGE_JPEG) == 0x800, "feature N is bit N - 1");
    features_are(160, 0, "none");
    features_are(160, 0x3c6, "STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, MASKS, MASKS_2BPP");
    features_are(160, 0xfc6, "STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION, MASKS, MASKS_2BPP, "
                             "IMAGE_DEFLATE, IMAGE_JPEG");
    features_are(160, (1UL << 12) | (1UL << 15) | (1UL << 31), "13, 16, 32");
    features_are(24, 0x6, "STICKY_LAYERS, ...");
    features_are(16, SW_FEATURE_BIT(SW_FEAT_IMPLICIT_ADVANCES), "...");

    /* P10: display modes outside the intended scope (D-168, D-174). BITS is
       BITSPIXEL x PLANES: Standard VGA reports 1 x 4, other 16-colour drivers
       4 x 1, monochrome 1 x 1; 8 is the 256-colour palette display */
    {
        static const char few[] = "This display mode is not supported. It shows fewer than 256 colours (4 bits per "
            "pixel), so pages may display incorrect colours. In Control Panel, Display, Settings, choose 256 colours or more.";
        static const char small[] = "This display mode is not supported. The screen is 320x200, smaller than 640x480, "
            "so parts of the window may not fit. In Control Panel, Display, Settings, choose a screen size of 640 "
            "by 480 pixels or more.";
        static const char both[] = "This display mode is not supported. It shows fewer than 256 colours (1 bits per "
            "pixel), so pages may display incorrect colours. The screen is 640x400, smaller than 640x480, so parts of the "
            "window may not fit. In Control Panel, Display, Settings, choose 256 colours or more and a screen size "
            "of 640 by 480 pixels or more.";
        char out[UI_DISP_MSG_MAX], tiny[40];
        unsigned i;
        static const int ok_bits[] = { 8, 15, 16, 24, 32 };
        for (i = 0; i < sizeof(ok_bits) / sizeof(ok_bits[0]); i++) {
            display_is(ok_bits[i], 640, 480, 0, "");
            display_is(ok_bits[i], 800, 600, 0, "");
            display_is(ok_bits[i], 1024, 768, 0, "");
        }
        display_is(4, 640, 480, UI_DISP_FEW_COLOURS, few);
        display_is(4, 800, 600, UI_DISP_FEW_COLOURS, few);
        display_is(7, 1024, 768, UI_DISP_FEW_COLOURS, "This display mode is not supported. It shows fewer "
            "than 256 colours (7 bits per pixel), so pages may display incorrect colours. In Control Panel, Display, "
            "Settings, choose 256 colours or more.");
        display_is(8, 320, 200, UI_DISP_SMALL, small);
        check(ui_display_class(16, 639, 480) == UI_DISP_SMALL && ui_display_class(16, 640, 479) == UI_DISP_SMALL,
              "one pixel below 640x480 in either direction is small");
        display_is(1, 640, 400, UI_DISP_FEW_COLOURS | UI_DISP_SMALL, both);
        /* the permanent indicator (D-174): the connection's, then the display's */
        {
            char ind[UI_IND_MAX], t2[12];
            ui_indicator_text(ind, sizeof(ind), 0, 0);
            check(!strcmp(ind, ""), "indicator: neither");
            ui_indicator_text(ind, sizeof(ind), 1, 0);
            check(!strcmp(ind, "Unencrypted connection"), "indicator: connection only, as before");
            ui_indicator_text(ind, sizeof(ind), 0, UI_DISP_FEW_COLOURS);
            check(!strcmp(ind, "Unsupported display"), "indicator: display only");
            ui_indicator_text(ind, sizeof(ind), 0, UI_DISP_SMALL);
            check(!strcmp(ind, "Unsupported display"), "indicator: small screen");
            ui_indicator_text(ind, sizeof(ind), 1, UI_DISP_FEW_COLOURS | UI_DISP_SMALL);
            check(!strcmp(ind, "Unencrypted connection, unsupported display"), "indicator: both");
            check(strlen(ind) < UI_IND_MAX - 1, "indicator: the longest fits");
            memset(t2, 'x', sizeof(t2));
            ui_indicator_text(t2, 8, 1, 1);
            check(strlen(t2) == 7 && t2[8] == 'x', "indicator: truncated and terminated");
            t2[0] = 'y';
            ui_indicator_text(t2, 0, 1, 1);
            check(t2[0] == 'y', "indicator: a zero-byte buffer is not written");
        }
        /* a driver that reports nothing: 0 bits and 0x0 count as outside the scope */
        check(ui_display_class(0, 0, 0) == (UI_DISP_FEW_COLOURS | UI_DISP_SMALL), "nothing reported");
        check(ui_display_class(-1, -1, 1024) == (UI_DISP_FEW_COLOURS | UI_DISP_SMALL), "negative values");
        /* the longest message, with the widest numbers, fits UI_DISP_MSG_MAX untruncated */
        ui_display_message(out, sizeof(out), UI_DISP_FEW_COLOURS | UI_DISP_SMALL, -2147483647 - 1,
                           -2147483647 - 1, -2147483647 - 1);
        check(strlen(out) < sizeof(out) - 1 && out[strlen(out) - 1] == '.', "the longest message fits");
        check(strstr(out, "(-2147483648 bits") != 0, "the most negative value is written exactly");
        /* a short buffer is truncated, terminated, and never overrun */
        memset(tiny, 'x', sizeof(tiny));
        ui_display_message(tiny, 20, UI_DISP_FEW_COLOURS, 4, 640, 480);
        check(strlen(tiny) == 19 && tiny[20] == 'x', "a short buffer is truncated and terminated");
        ui_display_message(tiny, 1, UI_DISP_SMALL, 8, 1, 1);
        check(tiny[0] == 0 && tiny[1] != 0, "a one-byte buffer holds the terminator only");
        tiny[0] = 'y';
        ui_display_message(tiny, 0, UI_DISP_SMALL, 8, 1, 1);
        check(tiny[0] == 'y', "a zero-byte buffer is not written");
    }

    printf("uitext: %d checks, %d failures\n", runs, fails);
    return fails != 0;
}
