/* Splitweb Win32 client: one slice of network input (D-086, D7 E1). */
#include "rxloop.h"

int rx_slice(const rx_ops *o, long cap, unsigned long limit, int mode, rx_stats *st)
{
    int short_seen = 0;
    st->bytes = 0;
    st->reads = st->empty = 0;
    st->first = -1;
    for (;;) {
        int more;
        if (st->bytes >= limit)
            return RX_LIMIT;
        if (!o->alive(o->u))
            return RX_STOPPED;
        if (!o->room(o->u))
            return RX_WAIT_ROOM;
        if (!o->buffered(o->u)) {
            long n;
            /* A short read re-enabled FD_READ; while the peer is open, the
               message brings what arrives. After FD_CLOSE no further FD_READ
               is posted, so reading goes on until a read reports the end. */
            if (mode == RX_SHORT_STOP && short_seen && !o->eof(o->u))
                return RX_SHORT;
            n = o->read(o->u);
            st->reads++;
            if (st->first < 0)
                st->first = n > 0 ? 1 : n == 0 ? 0 : 2;
            if (n == 0) {
                st->empty++;
                return RX_EMPTY;
            }
            if (n < 0)
                return RX_END;
            st->bytes += (unsigned long)n;
            short_seen = n < cap;
        }
        more = o->decode(o->u);
        if (more == 0)
            return RX_STOPPED;
        if (more != 1)
            return RX_WAIT_DECODE;
    }
}
