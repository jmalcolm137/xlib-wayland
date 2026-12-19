/* mw_poll.h — checked-count poll(2) compatibility layer over epoll.
 *
 * Safe C blocks declarations for poll()/ppoll() in types files (the compiler
 * reports "no types file declares 'poll'"), while epoll_wait() can carry a
 * counted_by descriptor array.  This header implements the poll(2) contract
 * callers use on Linux with one cached epoll instance per calling thread and
 * a small persistent registration table.  Every pollfd array is still bounded
 * by nfds; no pointer rules are relaxed.
 *
 * Pollfd semantics preserved here:
 *   - fd < 0 is ignored (revents stays 0);
 *   - descriptors epoll rejects with EPERM (regular files, /dev/null, ...)
 *     are immediately ready for requested read/write bits, like poll();
 *   - invalid descriptors report POLLNVAL;
 *   - POLLERR/POLLHUP are reported even when not requested;
 *   - timeout is milliseconds, -1 waits forever, 0 returns immediately;
 *   - duplicate descriptors get their revents copied to every matching entry.
 */
#ifndef MW_POLL_H
#define MW_POLL_H

#include "mw_safe.h"
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <sys/epoll.h>

#define MW_POLL_MAX_FDS 64

struct MwPollReg {
    int      fd;
    uint32_t events;
};

static inline uint32_t mw_poll_events_to_epoll(short events)
{
    uint32_t e = 0;
    if (events & POLLIN)  e |= EPOLLIN;
    if (events & POLLOUT) e |= EPOLLOUT;
    if (events & POLLPRI) e |= EPOLLPRI;
#if defined(POLLRDNORM) && defined(EPOLLRDNORM)
    if (events & POLLRDNORM) e |= EPOLLRDNORM;
#endif
#if defined(POLLWRNORM) && defined(EPOLLWRNORM)
    if (events & POLLWRNORM) e |= EPOLLWRNORM;
#endif
#if defined(POLLRDHUP) && defined(EPOLLRDHUP)
    if (events & POLLRDHUP) e |= EPOLLRDHUP;
#endif
    return e;
}

static inline short mw_poll_events_from_epoll(uint32_t events)
{
    short p = 0;
    if (events & EPOLLIN)  p |= POLLIN;
    if (events & EPOLLOUT) p |= POLLOUT;
    if (events & EPOLLPRI) p |= POLLPRI;
#if defined(EPOLLRDNORM) && defined(POLLRDNORM)
    if (events & EPOLLRDNORM) p |= POLLRDNORM;
#endif
#if defined(EPOLLWRNORM) && defined(POLLWRNORM)
    if (events & EPOLLWRNORM) p |= POLLWRNORM;
#endif
#if defined(EPOLLRDHUP) && defined(POLLRDHUP)
    if (events & EPOLLRDHUP) p |= POLLRDHUP;
#endif
    return p;
}

static inline int mw_poll(struct pollfd *__counted_by(nfds) fds,
                          nfds_t nfds, int timeout)
{
    if (nfds > MW_POLL_MAX_FDS) {
        errno = EINVAL;
        return -1;
    }
    int saved_errno = errno;
    for (nfds_t i = 0; i < nfds; i++) {
        fds[i].revents = 0;
    }

    static _Thread_local int mw_epfd = -1;
    static _Thread_local struct MwPollReg mw_regs[MW_POLL_MAX_FDS];
    static _Thread_local int mw_nregs;

    if (mw_epfd < 0) {
        mw_epfd = epoll_create1(0);
        if (mw_epfd < 0) return -1;
    }

    bool seen_reg[MW_POLL_MAX_FDS];
    for (int i = 0; i < MW_POLL_MAX_FDS; i++) seen_reg[i] = false;

    int immediate = 0;
    int pollerr = 0;

    /* Register each unique non-negative descriptor and collect immediate
     * readiness (regular/unsupported files and invalid descriptors). */
    for (nfds_t i = 0; i < nfds; i++) {
        int fd = fds[i].fd;
        if (fd < 0) continue;
        bool duplicate = false;
        for (nfds_t j = 0; j < i; j++) {
            if (fds[j].fd == fd) { duplicate = true; break; }
        }
        if (duplicate) continue;

        uint32_t req = 0;
        short req_short = 0;
        for (nfds_t j = i; j < nfds; j++) {
            if (fds[j].fd == fd) {
                req_short |= fds[j].events;
            }
        }
        req = mw_poll_events_to_epoll(req_short);

        int ci = -1;
        for (int r = 0; r < mw_nregs; r++) {
            if (mw_regs[r].fd == fd) { ci = r; break; }
        }
        struct epoll_event ev;
        memset(&ev, 0, sizeof ev);
        ev.events = req;
        ev.data.fd = fd;

        int rc;
        if (ci >= 0) {
            /* MOD also refreshes registrations after close/reopen socket
             * reuse, which epoll silently drops when the old fd closes. */
            rc = epoll_ctl(mw_epfd, EPOLL_CTL_MOD, fd, &ev);
            if (rc < 0 && errno == ENOENT)
                rc = epoll_ctl(mw_epfd, EPOLL_CTL_ADD, fd, &ev);
            if (rc < 0 && errno == EEXIST)
                rc = epoll_ctl(mw_epfd, EPOLL_CTL_MOD, fd, &ev);
            if (rc == 0) {
                mw_regs[ci].events = req;
                seen_reg[ci] = true;
            } else if (errno == EPERM) {
                /* poll marks regular files and unsupported descriptors
                 * ready for requested read/write events. */
                for (nfds_t j = i; j < nfds; j++) {
                    if (fds[j].fd == fd) {
                        short readybits = (short)(fds[j].events &
                            (POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM));
                        fds[j].revents |= readybits;
                        if (readybits) immediate++;
                    }
                }
                /* Drop stale cache entry if any. */
                epoll_ctl(mw_epfd, EPOLL_CTL_DEL, fd, NULL);
                if (ci >= 0) {
                    mw_regs[ci] = mw_regs[mw_nregs - 1];
                    if (ci != mw_nregs - 1) {
                        /* cached_idx for this fd was not used; fix seen flag
                         * for moved entry if it was already seen. */
                        bool moved_seen = seen_reg[mw_nregs - 1];
                        seen_reg[ci] = moved_seen;
                    }
                    mw_nregs--;
                }
            } else if (errno == EBADF) {
                for (nfds_t j = i; j < nfds; j++) {
                    if (fds[j].fd == fd) {
                        fds[j].revents |= POLLNVAL;
                        pollerr++;
                    }
                }
                if (ci >= 0) {
                    epoll_ctl(mw_epfd, EPOLL_CTL_DEL, fd, NULL);
                    mw_regs[ci] = mw_regs[mw_nregs - 1];
                    if (ci != mw_nregs - 1) seen_reg[ci] = seen_reg[mw_nregs - 1];
                    mw_nregs--;
                }
            } else {
                return -1;
            }
        } else {
            rc = epoll_ctl(mw_epfd, EPOLL_CTL_ADD, fd, &ev);
            if (rc < 0 && errno == EEXIST)
                rc = epoll_ctl(mw_epfd, EPOLL_CTL_MOD, fd, &ev);
            if (rc == 0) {
                if (mw_nregs >= MW_POLL_MAX_FDS) {
                    epoll_ctl(mw_epfd, EPOLL_CTL_DEL, fd, NULL);
                    errno = EINVAL;
                    return -1;
                }
                mw_regs[mw_nregs].fd = fd;
                mw_regs[mw_nregs].events = req;
                seen_reg[mw_nregs] = true;
                mw_nregs++;
            } else if (errno == EPERM) {
                for (nfds_t j = i; j < nfds; j++) {
                    if (fds[j].fd == fd) {
                        short readybits = (short)(fds[j].events &
                            (POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM));
                        fds[j].revents |= readybits;
                        if (readybits) immediate++;
                    }
                }
            } else if (errno == EBADF) {
                for (nfds_t j = i; j < nfds; j++) {
                    if (fds[j].fd == fd) {
                        fds[j].revents |= POLLNVAL;
                        pollerr++;
                    }
                }
            } else {
                return -1;
            }
        }
    }

    /* Remove registrations for descriptors no longer in this poll set. */
    for (int r = 0; r < mw_nregs; ) {
        if (!seen_reg[r]) {
            (void)epoll_ctl(mw_epfd, EPOLL_CTL_DEL, mw_regs[r].fd, NULL);
            mw_regs[r] = mw_regs[mw_nregs - 1];
            seen_reg[r] = seen_reg[mw_nregs - 1];
            mw_nregs--;
        } else {
            r++;
        }
    }

    struct epoll_event events[MW_POLL_MAX_FDS];
    int wait_timeout = (immediate > 0 || pollerr > 0) ? 0 : timeout;
    int maxev = nfds > 0 ? (int)nfds : 1;
    int nready = epoll_wait(mw_epfd, events, maxev, wait_timeout);
    if (nready < 0) {
        return -1;
    }
    for (int k = 0; k < nready; k++) {
        int fd = events[k].data.fd;
        uint32_t evbits = events[k].events;
        short normal = mw_poll_events_from_epoll(evbits);
        short hard = 0;
        if (evbits & EPOLLERR) hard |= POLLERR;
        if (evbits & EPOLLHUP) hard |= POLLHUP;
        for (nfds_t i = 0; i < nfds; i++) {
            if (fds[i].fd == fd) {
                fds[i].revents |= (short)(normal & fds[i].events);
                fds[i].revents |= hard;
            }
        }
    }

    int count = 0;
    for (nfds_t i = 0; i < nfds; i++) {
        if (fds[i].revents != 0) count++;
    }
    errno = saved_errno;
    return count;
}

#endif /* MW_POLL_H */
