/* Splitweb Win32 client: when the address bar selects all of its text (addrsel.h, D-191 C4). */
#include "addrsel.h"

void addrsel_down(addrsel *s, int focused)
{
    s->armed = !focused;
}

int addrsel_setfocus(addrsel *s)
{
    return s->armed ? ADDRSEL_KEEP : ADDRSEL_ALL;   /* a click decides at its release */
}

int addrsel_up(addrsel *s, int sel_empty)
{
    int focusing = s->armed;
    s->armed = 0;
    return focusing && sel_empty ? ADDRSEL_ALL : ADDRSEL_KEEP;
}

void addrsel_killfocus(addrsel *s)
{
    s->armed = 0;
}
