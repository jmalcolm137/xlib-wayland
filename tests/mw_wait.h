/* mw_wait.h — block until the display has something for the client, or `ms`
 * milliseconds pass, instead of sleeping a fixed time between polls.  A loop
 * bounded by a deadline then wakes as soon as its event arrives.
 *
 * ConnectionNumber() is the descriptor libXt selects on: the shim signals it
 * whenever Wayland traffic or a timer may have produced X events. */
#ifndef MW_TEST_WAIT_H
#define MW_TEST_WAIT_H

#include "mw_safe.h"
#include "mw_poll.h"
#include <X11/Xlib.h>
#include <poll.h>

static void mw_test_wait(Display *d, int ms)
{
    struct pollfd p;
    XFlush(d);
    if (XPending(d))
        return;
    p.fd = XConnectionNumber(d);
    p.events = POLLIN;
    p.revents = 0;
    (void)mw_poll(&p, 1, ms);
}

#endif
