/* test_xext.c — exercise the libXext facade: SHM, Sync and XShape.
 *
 * The shim installs its own libXext.so.6; this links it and checks MIT-SHM
 * works end to end (create/attach/put), and that Sync and SHAPE report
 * present.  tests/test_xext_compat.c covers the rest of libXext.
 */
#include "mw_safe.h"
#include "mw_event.h"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/shape.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>

int main(void)
{

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) { fprintf(stderr, "test_xext: no display\n"); return 77;  /* skipped: no display */ }
    int scr = XDefaultScreen(d);

    int smaj = 0, smin = 0;
    Bool pixmaps = True;
    Bool shm = XShmQueryExtension(d);
    if (shm) XShmQueryVersion(d, &smaj, &smin, &pixmaps);

    int eb = 0, erb = 0;
    Bool sync = XSyncQueryExtension(d, &eb, &erb);
    int ymaj = 0, ymin = 0;
    if (sync) XSyncInitialize(d, &ymaj, &ymin);

    Bool shaped = XShapeQueryExtension(d, &eb, &erb);

    Window w = XCreateSimpleWindow(d, XRootWindow(d, scr), 0, 0, 64, 64, 0, 0, 0);
    XMapWindow(d, w);
    GC gc = XCreateGC(d, w, 0, NULL);
    XSetForeground(d, gc, 0x00ff0000);
    XFillRectangle(d, w, gc, 0, 0, 64, 64);

    int put_ok = 0;
    if (shm) {
        XShmSegmentInfo info;
        memset(&info, 0, sizeof info);
        XImage *__single img = ((XImage *__single)(XShmCreateImage(d, XDefaultVisual(d, scr), 24, ZPixmap,
                                      NULL, &info, 16, 16)));
        if (img) {
            info.shmid = shmget(IPC_PRIVATE,
                                (size_t)img->bytes_per_line * img->height,
                                IPC_CREAT | 0600);
            info.shmaddr = info.shmid >= 0
                ? (char *)mw_xlib_bytes_mut(shmat(info.shmid, NULL, 0),
                    (size_t)img->bytes_per_line * (size_t)img->height)
                : NULL;
            if (info.shmaddr && (uintptr_t)info.shmaddr != (uintptr_t)-1) {
                info.readOnly = False;
                img->data = info.shmaddr;
                memset(img->data, 0x7f, (size_t)img->bytes_per_line * img->height);
                XShmAttach(d, &info);
                /* send_event: a ShmCompletion must follow (clients wait for
                 * it before reusing the segment). */
                XShmPutImage(d, w, gc, img, 0, 0, 0, 0, 16, 16, True);
                XFlush(d);
                XEvent ce;
                put_ok = XCheckTypedEvent(d, XShmGetEventBase(d) + ShmCompletion, &ce) &&
                         mw_event_shm_completion(&ce)->drawable == w;
                XShmDetach(d, &info);
                shmdt(info.shmaddr);
                shmctl(info.shmid, IPC_RMID, NULL);
            }
            XDestroyImage(img);
        }
    }

    printf("XEXT:shm=%d ver=%d.%d pixmaps=%d put=%d sync=%d sver=%d.%d shape=%d\n",
           shm, smaj, smin, pixmaps, put_ok, sync, ymaj, ymin, shaped);

    XFreeGC(d, gc);
    XCloseDisplay(d);
    return (shm && put_ok && sync && shaped) ? 0 : 1;
}
