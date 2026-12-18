/* test_session.c — an X client that opts into the session protocol.
 *
 * Lists WM_SAVE_YOURSELF and WM_DELETE_WINDOW in WM_PROTOCOLS and reports the
 * ClientMessages the shim relays from a session manager in another process.
 */
#include "mw_safe.h"
#include <X11/Xlib.h>

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) { fprintf(stderr, "test_session: no display\n"); return 77;  /* skipped: no display */ }

    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 64, 64, 0, 0, 0);
    Atom wmproto = XInternAtom(d, "WM_PROTOCOLS", False);
    Atom del = XInternAtom(d, "WM_DELETE_WINDOW", False);
    Atom save = XInternAtom(d, "WM_SAVE_YOURSELF", False);
    Atom protos[2] = { del, save };
    XSetWMProtocols(d, w, protos, 2);
    XMapWindow(d, w);
    XFlush(d);
    printf("SESSION:READY\n");
    fflush(stdout);

    int save_got = 0, del_got = 0;
    for (int i = 0; i < 600 && !(save_got && del_got); i++) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type != ClientMessage) continue;
            XClientMessageEvent *ce = MW_FORGE_PTR(XClientMessageEvent *, &e);
            if (ce->message_type != wmproto) continue;
            long *cdata = MW_FORGE_PTR(long *, &ce->data);
            long first = *MW_AT(long, cdata, 0);
            if (first == (long)save) {
                save_got = 1;
                printf("SESSION:SAVE\n");
                fflush(stdout);
            } else if (first == (long)del) {
                del_got = 1;
                printf("SESSION:CLOSE\n");
                fflush(stdout);
            }
        }
        if (!(save_got && del_got)) usleep(20000);
    }
    printf("SESSION:RESULT save=%d close=%d\n", save_got, del_got);
    fflush(stdout);
    return (save_got && del_got) ? 0 : 1;
}
