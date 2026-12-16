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

/* What the indicator shows (UI_IND_MAX bytes, terminator included): the
   connection's indicator, then "unsupported display" while DISP_FLAGS (from
   ui_display_class) is set, so that navigation messages never hide that the
   display mode is unsupported (D-174), then "page shortened" while DOC_SHORT is
   set: the document shown was shortened by the server to fit this client
   (TRUNCATED) or is incomplete here (D-191 C4); "" when none applies. */
#define UI_IND_MAX 80
void ui_indicator_text(char *out, unsigned cap, int net_plaintext, int disp_flags, int doc_short);

/* The names of the features set in BITS, a feature mask as the library keeps
   it (SW_FEATURE_BIT: bit N - 1 = feature N), separated by ", ", or "none";
   reserved and unknown feature numbers as numbers. OUT holds CAP bytes
   (>= 16); a list that does not fit ends in "...". */
void ui_features(char *out, unsigned cap, unsigned long bits);

/* Display modes outside the intended scope (D-168, D-174): fewer than 256
   colours, or a screen smaller than UI_DISP_MIN_W x UI_DISP_MIN_H. BITS is
   GetDeviceCaps BITSPIXEL x PLANES (0 when the driver reports nothing, which
   counts as fewer than 256 colours). */
#define UI_DISP_MIN_W        640
#define UI_DISP_MIN_H        480
#define UI_DISP_FEW_COLOURS  1
#define UI_DISP_SMALL        2
#define UI_DISP_MSG_MAX      400   /* the longest message, its terminator included */

int ui_display_class(int bits, int width, int height);

/* The start-up message for FLAGS from ui_display_class; "" when FLAGS is 0.
   OUT holds CAP bytes (UI_DISP_MSG_MAX fits every message). */
void ui_display_message(char *out, unsigned cap, int flags, int bits, int width, int height);

/* "bit" for 1, else "bits" (messages and logs: "1 bit per pixel"). */
const char *ui_bits_unit(int bits);

/* The initial frame within the work area (D8.3): the preferred size where the
   work area holds it, else the work area's size, never below the minimum
   tracking size; moved only as far as needed to lie inside the work area,
   and placed at its top-left corner when even the minimum does not fit (the
   caption and menu stay reachable). WA is left, top, right, bottom (the
   taskbar may be on any edge); X, Y the position Windows chose. OUT: x, y,
   width, height. */
void ui_fit_window(const long wa[4], long x, long y, long pref_w, long pref_h, long min_w, long min_h, long out[4]);

/* A log line without the query or fragment of any URL (PROTOCOL.md 10.14,
   D-194): a '?' or '#' that follows a character other than white space,
   a quote, '<', '>', '(' or '[', and the run of characters after it up to
   the next white space, quote, '<' or '>', become the mark and the run's
   length, as "?<12>" (the server's rule). Writes at most CAP - 1 bytes
   and a terminator into OUT; a line that does not fit is cut. */
void ui_redact(char *out, unsigned cap, const char *in);

#endif
