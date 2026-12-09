/* Host test of uitext.c: make hosttest (any C89 compiler). */
#include <stdio.h>
#include <string.h>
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

    /* P9: feature lists */
    features_are(160, 0, "none");
    features_are(160, (1UL << 2) | (1UL << 3) | (1UL << 7) | (1UL << 8),
                 "STICKY_LAYERS, IMAGE_STRETCH, DOWNLOADS, SCROLL_POSITION");
    features_are(160, (1UL << 9) | (1UL << 10), "MASKS, MASKS_2BPP");
    features_are(160, (1UL << 6) | (1UL << 11) | (1UL << 31), "6, 11, 31");
    features_are(24, (1UL << 2) | (1UL << 3), "STICKY_LAYERS, ...");
    features_are(16, 1UL << 4, "...");

    printf("uitext: %d checks, %d failures\n", runs, fails);
    return fails != 0;
}
