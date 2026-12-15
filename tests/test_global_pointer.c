/*
 * Integration test for global pointer tracking via ext-input-observation-v1:
 * models xeyes polling XQueryPointer() in a loop while the pointer moves
 * inside the window and then outside (after wl_pointer.leave) to both
 * positive out-of-bounds and negative coordinates.
 */
#define _POSIX_C_SOURCE 200809L
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <stdio.h>
#include <time.h>

static void sleep_ms(int ms)
{__unsafe { 
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
 }}

int main(void)
{__unsafe { 
    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) {
        fprintf(stderr, "cannot open display\n");
        return 1;
    }

    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 200, 200, 0, 0, 0x202020);
    XSelectInput(d, w, ExposureMask | StructureNotifyMask);
    XMapWindow(d, w);
    XFlush(d);

    /* Wait until the window is mapped & configured, then arm global pointer
     * observation with an initial XQueryPointer() call (just like xeyes). */
    int seen_inside = 0, seen_outside_pos = 0, seen_outside_neg = 0;
    for (int i = 0; i < 120; i++) {
        Window r = None, c = None;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned int mask = 0;
        XQueryPointer(d, w, &r, &c, &rx, &ry, &wx, &wy, &mask);
        if (wx >= 95 && wx <= 105 && wy >= 75 && wy <= 85)
            seen_inside = 1;
        if (wx >= 345 && wx <= 355 && wy >= 245 && wy <= 255)
            seen_outside_pos = 1;
        if (wx >= -45 && wx <= -35 && wy >= -25 && wy <= -15)
            seen_outside_neg = 1;
        if (seen_inside && seen_outside_pos && seen_outside_neg)
            break;
        sleep_ms(30);
    }

    printf("GLOBAL_PTR: inside=%d outside_pos=%d outside_neg=%d\n",
           seen_inside, seen_outside_pos, seen_outside_neg);
    fflush(stdout);

    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return (seen_inside && seen_outside_pos && seen_outside_neg) ? 0 : 1;
 }}
