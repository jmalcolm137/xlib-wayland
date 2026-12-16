/* Safe C contracts for the parts of Xlib's Xutil called from checked code. */
#include_next <X11/Xutil.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Status XGetWMSizeHints(Display *dpy, Window w, XSizeHints *hints_return,
                       long *_Nullable supplied_return, Atom property);
XImage *_Nullable XGetSubImage(Display *dpy, Drawable d, int x, int y,
                               unsigned int width, unsigned int height,
                               unsigned long plane_mask, int format,
                               XImage *dest_image, int dest_x, int dest_y);
Status XGetTextProperty(Display *dpy, Window window,
                        XTextProperty *text_prop_return, Atom property);
void XSetTextProperty(Display *dpy, Window w, XTextProperty *text_prop,
                      Atom property);
Status XGetWMName(Display *dpy, Window w, XTextProperty *text_prop_return);
Status XGetWMIconName(Display *dpy, Window w, XTextProperty *text_prop_return);
Status XGetWMClientMachine(Display *dpy, Window w, XTextProperty *text_prop_return);
void XSetWMClientMachine(Display *dpy, Window w, XTextProperty *text_prop);
XClassHint *_Nullable XAllocClassHint(void);
XSizeHints *_Nullable XAllocSizeHints(void);
XWMHints *_Nullable XAllocWMHints(void);
Status XGetNormalHints(Display *dpy, Window w, XSizeHints *hints_return);
Status XGetWMNormalHints(Display *dpy, Window w, XSizeHints *hints_return,
                         long *_Nullable supplied_return);
Status XGetClassHint(Display *dpy, Window w, XClassHint *class_hints_return);
int XSetClassHint(Display *dpy, Window w, XClassHint *class_hints);
int XSetWMHints(Display *dpy, Window w, XWMHints *wm_hints);
XWMHints *_Nullable XGetWMHints(Display *dpy, Window w);
void XSetWMSizeHints(Display *dpy, Window w, XSizeHints *hints, Atom property);
Region _Nullable XCreateRegion(void);
int XDestroyRegion(Region _Nullable r);
Bool XEmptyRegion(Region r);
int XClipBox(Region r, XRectangle *rect_return);
int XRectInRegion(Region r, int x, int y, unsigned int width,
                  unsigned int height);
int XUnionRectWithRegion(XRectangle *rectangle, Region src, Region dest);
int XSubtractRegion(Region sra, Region srb, Region dr);
int XUnionRegion(Region srca, Region srcb, Region dr);
int XIntersectRegion(Region srca, Region srcb, Region dr);
int XOffsetRegion(Region r, int dx, int dy);
void XSetWMNormalHints(Display *dpy, Window w, XSizeHints *hints);
void XSetWMName(Display *dpy, Window w, XTextProperty *text_prop);
void XSetWMIconName(Display *dpy, Window w, XTextProperty *text_prop);
void XSetWMProperties(Display *dpy, Window w, XTextProperty *_Nullable window_name,
                      XTextProperty *_Nullable icon_name,
                      char **argv, int argc, XSizeHints *_Nullable normal_hints,
                      XWMHints *_Nullable wm_hints,
                      XClassHint *_Nullable class_hints);
XIconSize *_Nullable XAllocIconSize(void);
XVisualInfo *_Nullable XGetVisualInfo(Display *d, long vinfo_mask,
                                      XVisualInfo *vinfo, int *nitems);
#endif
