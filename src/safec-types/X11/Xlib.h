/* Safe C contracts for the parts of Xlib called from checked project code. */
#include_next <X11/Xlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int XScreenCount(Display *dpy);
Screen *_Nullable XScreenOfDisplay(Display *dpy, int screen);
#endif
