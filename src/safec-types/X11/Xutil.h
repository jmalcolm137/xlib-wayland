/* Safe C contracts for the parts of Xlib's Xutil called from checked code. */
#include_next <X11/Xutil.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Status XGetWMSizeHints(Display *dpy, Window w, XSizeHints *hints_return,
                       long *_Nullable supplied_return, Atom property);
void XSetWMSizeHints(Display *dpy, Window w, XSizeHints *hints, Atom property);
#endif
