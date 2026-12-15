/* Safe C contracts for the parts of Xlib called from checked project code. */
#include_next <X11/Xlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int XScreenCount(Display *dpy);
Screen *_Nullable XScreenOfDisplay(Display *dpy, int screen);
int XCirculateSubwindows(Display *dpy, Window w, int direction);
int XCirculateSubwindowsDown(Display *dpy, Window w);
int XCirculateSubwindowsUp(Display *dpy, Window w);
int XRaiseWindow(Display *dpy, Window w);
int XLowerWindow(Display *dpy, Window w);
int XConfigureWindow(Display *dpy, Window w, unsigned int value_mask,
                     XWindowChanges *values);
int XFreeFontNames(char **__null_terminated list);
int XFreeFontPath(char **__null_terminated list);
int XChangeProperty(Display *dpy, Window w, Atom property, Atom type,
                    int format, int mode, const unsigned char *data,
                    int nelements);
int XGetWindowProperty(Display *dpy, Window w, Atom property,
                       long long_offset, long long_length, Bool delete,
                       Atom req_type, Atom *actual_type_return,
                       int *actual_format_return,
                       unsigned long *nitems_return,
                       unsigned long *bytes_after_return,
                       unsigned char **_Nullable prop_return);
#endif
