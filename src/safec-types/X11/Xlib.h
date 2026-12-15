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

int XSetClipRectangles(Display *dpy, GC gc, int clip_x_origin,
                       int clip_y_origin, XRectangle *_Nullable rectangles,
                       int n, int ordering);
int XSetClipMask(Display *dpy, GC gc, Pixmap pixmap);
Status XGetGeometry(Display *dpy, Drawable d, Window *root_return,
                    int *x_return, int *y_return,
                    unsigned int *width_return, unsigned int *height_return,
                    unsigned int *border_width_return,
                    unsigned int *depth_return);
XImage *XGetImage(Display *dpy, Drawable d, int x, int y,
                  unsigned int width, unsigned int height,
                  unsigned long plane_mask, int format);
int XQueryPointer(Display *dpy, Window w, Window *root_return,
                  Window *child_return, int *root_x_return,
                  int *root_y_return, int *win_x_return, int *win_y_return,
                  unsigned int *mask_return);
Bool XQueryExtension(Display *dpy, const char *__null_terminated name,
                     int *major_opcode_return,
                     int *first_event_return,
                     int *first_error_return);
XImage *_Nullable XCreateImage(Display *dpy, Visual *visual,
                               unsigned int depth, int format, int offset,
                               char *_Nullable data, unsigned int width,
                               unsigned int height, int bitmap_pad,
                               int bytes_per_line);
int XPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
              int src_x, int src_y, int dest_x, int dest_y,
              unsigned int width, unsigned int height);
char *_Nullable XDisplayString(Display *dpy);
Window XCreateSimpleWindow(Display *dpy, Window parent, int x, int y,
                            unsigned int width, unsigned int height,
                            unsigned int border_width, unsigned long border,
                            unsigned long background);
Window XDefaultRootWindow(Display *dpy);
int XFlush(Display *dpy);
int XCloseDisplay(Display *dpy);
int XBell(Display *dpy, int percent);
Status XGetWindowAttributes(Display *dpy, Window w,
                           XWindowAttributes *window_attributes_return);
#endif
