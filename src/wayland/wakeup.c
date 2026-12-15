/* wakeup.c — epoll + timerfd multiplexer exposed as XConnectionNumber(dpy).
 *
 * libXt (and any client that waits on the display itself) blocks in select()/
 * poll() on ConnectionNumber(dpy).  Exposing an epoll fd directly (instead of
 * spawning background polling threads) lets the kernel multiplex the Wayland
 * socket, a CLOCK_MONOTONIC timerfd (for key-repeat and clipboard/broker
 * deadlines), session_fd, clipboard fetch/serve fds, and selection-broker fds
 * with zero background threads, zero fork() hazards, and zero fd-close races
 * (the kernel automatically removes closed fds from epoll).
 *
 * MW_NO_WAKEUP=1 disables the multiplexer and falls back to returning wl_fd.
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>

static void ep_sync_fd(int epfd, int *slot, int new_fd, uint32_t events)
{__unsafe { 
    if (*slot == new_fd) return;
    if (*slot >= 0) {
        /* If the fd was already closed, the kernel auto-removed it. */
        epoll_ctl(epfd, EPOLL_CTL_DEL, *slot, NULL);
        *slot = -1;
    }
    if (new_fd >= 0) {
        struct epoll_event ev;
        mw_memset(&ev, 0, sizeof ev);
        ev.events = events;
        ev.data.fd = new_fd;
        if (epoll_ctl(epfd, EPOLL_CTL_ADD, new_fd, &ev) == 0 ||
            (errno == EEXIST && epoll_ctl(epfd, EPOLL_CTL_MOD, new_fd, &ev) == 0)) {
            *slot = new_fd;
        }
    }
 }}

static void timer_rearm(XDisplayImpl *dp)
{__unsafe { 
    if (!dp->wake.running || dp->wake.timerfd < 0) return;
    uint64_t dl = 0;
    if (dp->wake.active && dp->wake.deadline > 0)
        dl = dp->wake.deadline;
    if (dp->wake.timer > 0 && (dl == 0 || dp->wake.timer < dl))
        dl = dp->wake.timer;

    struct itimerspec its;
    mw_memset(&its, 0, sizeof its);
    if (dl > 0) {
        uint64_t now = mw_now();
        if (dl <= now) {
            its.it_value.tv_nsec = 1; /* fire immediately */
        } else {
            uint64_t diff = dl - now;
            its.it_value.tv_sec = (time_t)(diff / 1000);
            its.it_value.tv_nsec = (long)((diff % 1000) * 1000000ULL);
        }
    }
    timerfd_settime(dp->wake.timerfd, 0, &its, NULL);
 }}

int mw_wakeup_start(XDisplayImpl *dp)
{__unsafe { 
    dp->wake.epfd = -1;
    dp->wake.timerfd = -1;
    dp->wake.extra_fd = -1;
    dp->wake.out_fd = -1;
    dp->wake.session_fd = -1;
    dp->wake.b_listen = -1;
    dp->wake.b_xfer = -1;
    dp->wake.b_accept = -1;
    dp->wake.b_send = -1;
    dp->wake.active = 0;
    dp->wake.deadline = 0;
    dp->wake.timer = 0;
    dp->wake.running = false;

    if (mw_getenv("MW_NO_WAKEUP"))
        return -1;

    int ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0) return -1;
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (tfd < 0) { close(ep); return -1; }

    struct epoll_event ev;
    mw_memset(&ev, 0, sizeof ev);
    ev.events = EPOLLIN;
    ev.data.fd = dp->wl_fd;
    if (epoll_ctl(ep, EPOLL_CTL_ADD, dp->wl_fd, &ev) < 0) {
        close(tfd); close(ep);
        return -1;
    }
    ev.events = EPOLLIN;
    ev.data.fd = tfd;
    if (epoll_ctl(ep, EPOLL_CTL_ADD, tfd, &ev) < 0) {
        close(tfd); close(ep);
        return -1;
    }

    dp->wake.epfd = ep;
    dp->wake.timerfd = tfd;
    dp->fd = ep;
    dp->wake.running = true;
    return 0;
 }}

void mw_wakeup_stop(XDisplayImpl *dp)
{__unsafe { 
    if (!dp->wake.running)
        return;
    dp->wake.running = false;
    dp->fd = dp->wl_fd;
    if (dp->wake.timerfd >= 0) { close(dp->wake.timerfd); dp->wake.timerfd = -1; }
    if (dp->wake.epfd >= 0) { close(dp->wake.epfd); dp->wake.epfd = -1; }
    dp->wake.extra_fd = dp->wake.out_fd = dp->wake.session_fd = -1;
    dp->wake.b_listen = dp->wake.b_xfer = dp->wake.b_accept = dp->wake.b_send = -1;
 }}

void mw_wakeup_set(XDisplayImpl *dp, int active, uint64_t deadline_ms)
{__unsafe { 
    if (!dp->wake.running) return;
    dp->wake.active = active;
    dp->wake.deadline = deadline_ms;
    timer_rearm(dp);
 }}

void mw_wakeup_drain(XDisplayImpl *dp)
{__unsafe { 
    if (!dp->wake.running) return;
    if (dp->wake.timerfd >= 0) {
        uint64_t exp;
        while (read(dp->wake.timerfd, &exp, sizeof exp) > 0)
            ;
    }
    ep_sync_fd(dp->wake.epfd, &dp->wake.session_fd, dp->session_fd, EPOLLIN);
    timer_rearm(dp);
 }}

void mw_wakeup_watch(XDisplayImpl *dp, int fd, int out_fd, uint64_t timer_ms)
{__unsafe { 
    if (!dp->wake.running) return;
    ep_sync_fd(dp->wake.epfd, &dp->wake.extra_fd, fd, EPOLLIN);
    ep_sync_fd(dp->wake.epfd, &dp->wake.out_fd, out_fd, EPOLLOUT);
    dp->wake.timer = timer_ms;
    timer_rearm(dp);
 }}

void mw_wakeup_watch_broker(XDisplayImpl *dp, int listen_fd, int xfer_fd,
                            int accept_fd, int send_fd)
{__unsafe { 
    if (!dp->wake.running) return;
    ep_sync_fd(dp->wake.epfd, &dp->wake.b_listen, listen_fd, EPOLLIN);
    ep_sync_fd(dp->wake.epfd, &dp->wake.b_xfer, xfer_fd, EPOLLIN);
    if (accept_fd >= 0 && accept_fd == send_fd) {
        ep_sync_fd(dp->wake.epfd, &dp->wake.b_send, -1, EPOLLOUT);
        ep_sync_fd(dp->wake.epfd, &dp->wake.b_accept, accept_fd, EPOLLIN | EPOLLOUT);
    } else {
        ep_sync_fd(dp->wake.epfd, &dp->wake.b_accept, accept_fd, EPOLLIN);
        ep_sync_fd(dp->wake.epfd, &dp->wake.b_send, send_fd, EPOLLOUT);
    }
 }}
