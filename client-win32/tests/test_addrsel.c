/* Host test of the address bar's select-all decisions (src/addrsel.c, D-191 C4). */
#include <stdio.h>
#include "addrsel.h"

static int failures, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

int main(void)
{
    addrsel s = {0};
    /* a click that gives the focus, without dragging: the whole address, at the release */
    addrsel_down(&s, 0);
    check(addrsel_setfocus(&s) == ADDRSEL_KEEP, "focusing click: nothing decided while the button is down");
    check(addrsel_up(&s, 1) == ADDRSEL_ALL, "focusing click: whole address at the release");
    /* the next click, the bar having the focus: the caret goes where it was clicked (editing) */
    addrsel_down(&s, 1);
    check(addrsel_up(&s, 1) == ADDRSEL_KEEP, "click while focused: caret placed as usual");
    /* a drag while focused: that selection stays */
    addrsel_down(&s, 1);
    check(addrsel_up(&s, 0) == ADDRSEL_KEEP, "drag while focused: the dragged selection stays");
    /* the focus goes, then a focusing click that drags: the dragged selection stays */
    addrsel_killfocus(&s);
    addrsel_down(&s, 0);
    check(addrsel_setfocus(&s) == ADDRSEL_KEEP, "focusing drag: nothing at the focus");
    check(addrsel_up(&s, 0) == ADDRSEL_KEEP, "focusing drag: the dragged selection stays");
    /* focus from the keyboard or the program: the whole address at once */
    addrsel_killfocus(&s);
    check(addrsel_setfocus(&s) == ADDRSEL_ALL, "keyboard or program focus: whole address");
    /* a release without its press (the press was elsewhere): nothing */
    check(addrsel_up(&s, 1) == ADDRSEL_KEEP, "stray release: nothing");
    /* a press that gives the focus, then the focus is lost before the release (another window took it) */
    addrsel_down(&s, 0);
    addrsel_killfocus(&s);
    check(addrsel_up(&s, 1) == ADDRSEL_KEEP, "focus lost before the release: nothing");
    /* a double click while focused (the edit control selects a word): kept */
    addrsel_down(&s, 1);
    check(addrsel_up(&s, 0) == ADDRSEL_KEEP, "double click while focused: word selection stays");
    printf("test_addrsel: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
