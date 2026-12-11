/* Splitweb Win32 client: texts of the window title, the connection indicator
 * and the feature lists of the log (uitext.c, portable, host-tested). */
#ifndef UITEXT_H
#define UITEXT_H

#define UI_NAME_MAX  200   /* bytes of the page name in the window title */
#define UI_TITLE_MAX 300   /* the composed title, its terminator included */

/* What the window shows (ui_title). */
#define UI_NET_PAGE      1   /* network mode, a document is shown */
#define UI_NET_IDLE      2   /* network mode, no document yet */
#define UI_REFUSED       3   /* no transport is usable */
#define UI_FIXTURE_PAGE  4   /* local fixture mode, a fixture is open */
#define UI_FIXTURE_IDLE  5   /* local fixture mode, nothing open */

/* The page's name: the document's title if it has one, else its effective
   URL, else FALLBACK (the address requested). Never the name of another
   document: an empty title with an empty URL falls back to FALLBACK only.
   Writes at most UI_NAME_MAX bytes and a terminator into OUT. */
void ui_page_name(char *out, const char *title, unsigned title_len,
                  const char *url, unsigned url_len, const char *fallback);

/* The window title for MODE; NAME is used by the *_PAGE modes. OUT holds
   UI_TITLE_MAX bytes. The title never carries the connection's security:
   that is the indicator's (ui_indicator). */
void ui_title(char *out, int mode, const char *name, const char *app, const char *version);

/* The permanent indicator of the status strip for the Splitweb connection
   (not the website's): "" when nothing is to be shown. NET_PLAINTEXT is set
   in network mode with the development plaintext transport. */
const char *ui_indicator(int net_plaintext);

/* The names of the features set in BITS, a feature mask as the library keeps
   it (SW_FEATURE_BIT: bit N - 1 = feature N), separated by ", ", or "none";
   reserved and unknown feature numbers as numbers. OUT holds CAP bytes
   (>= 16); a list that does not fit ends in "...". */
void ui_features(char *out, unsigned cap, unsigned long bits);

#endif
