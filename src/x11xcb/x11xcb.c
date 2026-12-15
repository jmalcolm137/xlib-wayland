/* x11xcb.c — the libX11-xcb ABI on the shim.  There is no XCB transport, but
 * toolkits reach for XGetXCBConnection to drive MIT-SHM through XCB (Firefox's
 * nsShmImage does).  Hand back a connection in libxcb's error state: XCB
 * capability probes then report the extension as absent and the caller falls
 * back to the core XPutImage path.  XCB requests must not be issued against it.
 * The connection is made on an invalid fd, so no display name is parsed and no
 * socket (local or TCP) is ever opened. */
#pragma GCC visibility push(default)
#include <X11/Xlib-xcb.h>
#pragma GCC visibility pop

#include "mw_safe.h"

#include <pthread.h>
#include <xcb/xcb.h>

__unsafe static struct _Private { xcb_connection_t *_Unchecked _Nullable p; } conn;
__unsafe static pthread_once_t conn_once = PTHREAD_ONCE_INIT;

__unsafe static void conn_init(void)
{__unsafe { 
    conn.p = xcb_connect_to_fd(-1, NULL);
 }}

__unsafe xcb_connection_t *XGetXCBConnection(Display *dpy)
{__unsafe { 
    (void)dpy;
    pthread_once(&conn_once, conn_init);
    return conn.p;
 }}

/* Events always arrive through Xlib here: there is no XCB stream to hand over
 * (Qt's and GStreamer's xcb code ask for XCBOwnsEventQueue, then find the
 * connection above in its error state). */
void XSetEventQueueOwner(Display *dpy, enum XEventQueueOwner owner)
{__unsafe { 
    (void)dpy; (void)owner;
 }}
