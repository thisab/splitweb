/* Splitweb Win32 client: which connection an asynchronous Winsock message
 * belongs to (D8.2, D-171). */
#include "netid.h"

void netid_init(netid *c)
{
    unsigned i;
    c->attempts = 0;
    c->slot = NETID_SLOTS - 1;  /* the first attempt takes slot 0 */
    c->active = 0;
    c->sock = 0;
    c->has_sock = 0;
    c->lookup = 0;
    c->marks = 0;
    c->refused = 0;
    for (i = 0; i < NETID_SLOTS; i++)
        c->state[i] = NETID_FREE;
}

int netid_begin(netid *c)
{
    unsigned i, s;
    for (i = 1; i <= NETID_SLOTS; i++) {
        s = (c->slot + i) % NETID_SLOTS;
        if (c->state[s] == NETID_FREE) {
            c->state[s] = NETID_ACTIVE;
            c->slot = s;
            c->active = 1;
            c->attempts++;
            c->sock = 0;
            c->has_sock = 0;
            c->lookup = 0;
            c->marks = 0;
            return 1;
        }
    }
    c->refused++;
    return 0;
}

unsigned netid_slot(const netid *c)
{
    return c->slot;
}

void netid_set_socket(netid *c, unsigned long h, int registered)
{
    c->sock = h;
    c->has_sock = 1;
    if (registered)
        c->marks |= NETID_MARK_SOCKET;
}

void netid_drop_socket(netid *c)
{
    c->sock = 0;
    c->has_sock = 0;
}

void netid_set_lookup(netid *c, unsigned long task)
{
    c->lookup = task;
    if (task)
        c->marks |= NETID_MARK_LOOKUP;
}

unsigned netid_retire(netid *c)
{
    unsigned m = c->marks, n;
    if (!c->active)
        return 0;
    n = (m & NETID_MARK_SOCKET ? 1U : 0U) + (m & NETID_MARK_LOOKUP ? 1U : 0U);
    c->state[c->slot] = (unsigned char)n;      /* 0: NETID_FREE */
    c->active = 0;
    c->sock = 0;
    c->has_sock = 0;
    c->lookup = 0;
    c->marks = 0;
    return m;
}

void netid_marker(netid *c, unsigned slot)
{
    /* only a slot waiting for markers counts down; anything else is not a marker of ours */
    if (slot < NETID_SLOTS && c->state[slot] != NETID_FREE && c->state[slot] != NETID_ACTIVE)
        c->state[slot]--;
}

int netid_socket_msg(const netid *c, unsigned slot, unsigned long h)
{
    return c->active && c->has_sock && slot == c->slot && h == c->sock;
}

int netid_lookup_msg(const netid *c, unsigned slot, unsigned long task)
{
    return c->active && c->lookup != 0 && slot == c->slot && task == c->lookup;
}

int netid_action(unsigned event, int err, int connecting)
{
    switch (event) {
    case NETID_FD_CONNECT:
        if (!connecting)
            return NE_IGNORE;
        return err ? NE_CONNECT_FAILED : NE_CONNECTED;
    case NETID_FD_READ:
        return NE_READ;
    case NETID_FD_WRITE:
        return NE_WRITE;
    case NETID_FD_CLOSE:
        /* 0: graceful (what arrived before is still read); otherwise reset or aborted */
        return err ? NE_FAILED : NE_PEER_CLOSED;
    }
    return NE_IGNORE;
}
