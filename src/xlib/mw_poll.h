/* mw_poll.h — checked-count poll(2) helper.
 *
 * Kept out of mw_safe.h so projects that do not use poll descriptors do not
 * gain the <poll.h> declarations (some test sources have their own poll
 * callbacks). */
#ifndef MW_POLL_H
#define MW_POLL_H

#include "mw_safe.h"
#include <poll.h>

/* poll(2) has no Safe C pollfd-array access contract; keep the syscall in
 * this one boundary with a checked descriptor count. */
static inline int mw_poll(struct pollfd *__counted_by(nfds) fds,
                          nfds_t nfds, int timeout)
{
    return MW_UNSAFE_EXPR(int, poll(fds, nfds, timeout));
}

#endif /* MW_POLL_H */
