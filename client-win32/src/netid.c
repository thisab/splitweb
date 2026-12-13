/* Splitweb Win32 client: which connection an asynchronous Winsock message
 * belongs to (D8.2, D-171). */
#include "netid.h"

void netid_init(netid *c)
{
    c->gen = 0;
    c->sock = 0;
    c->has_sock = 0;
    c->lookup = 0;
}

void netid_begin(netid *c)
{
    c->gen++;
    c->sock = 0;
    c->has_sock = 0;
    c->lookup = 0;
}

unsigned netid_slot(const netid *c)
{
    return c->gen % NETID_SLOTS;
}

void netid_set_socket(netid *c, unsigned long h)
{
    c->sock = h;
    c->has_sock = 1;
}

void netid_drop_socket(netid *c)
{
    c->sock = 0;
    c->has_sock = 0;
}

void netid_set_lookup(netid *c, unsigned long task)
{
    c->lookup = task;
}

int netid_socket_msg(const netid *c, unsigned slot, unsigned long h)
{
    return c->has_sock && slot == netid_slot(c) && h == c->sock;
}

int netid_lookup_msg(const netid *c, unsigned slot, unsigned long task)
{
    return c->lookup != 0 && slot == netid_slot(c) && task == c->lookup;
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
