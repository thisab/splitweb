/* Splitweb Win32 client: when the address bar selects all of its text (D-191 C4). Portable C89 (no
 * windows.h), so that it can be checked on the host; main.c feeds it the address bar's messages.
 *
 * As in common browsers: the click that gives the bar the focus selects the whole address, so that typing
 * replaces it, unless that click dragged a selection of its own; focus from the keyboard or the program (Alt+D,
 * F6, returning to the window) selects the whole address too. Clicks while the bar already has the focus place
 * the caret or select as usual, so editing is never disturbed. */
#ifndef ADDRSEL_H
#define ADDRSEL_H

#define ADDRSEL_KEEP 0      /* leave the selection as the edit control made it */
#define ADDRSEL_ALL  1      /* select the whole text */

typedef struct addrsel {
    int armed;              /* a primary button press that will give the bar the focus is in progress */
} addrsel;

/* primary button pressed in the bar; FOCUSED: the bar already had the focus */
void addrsel_down(addrsel *s, int focused);
/* the bar received the focus (during a press, or from the keyboard or the program) */
int addrsel_setfocus(addrsel *s);
/* primary button released; SEL_EMPTY: the edit control's selection is empty (a caret) */
int addrsel_up(addrsel *s, int sel_empty);
/* the bar lost the focus */
void addrsel_killfocus(addrsel *s);

#endif
