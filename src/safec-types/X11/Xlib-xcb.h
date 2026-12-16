/* Safe C contracts for the Xlib/XCB glue used by checked code. */
#include_next <X11/Xlib-xcb.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
xcb_connection_t *_Nullable XGetXCBConnection(Display *dpy);
void XSetEventQueueOwner(Display *dpy, enum XEventQueueOwner owner);
#endif
