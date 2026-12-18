/* Safe C contracts for the XFixes region calls used by checked code. */
#include_next <X11/extensions/Xfixes.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XserverRegion XFixesCreateRegion(
    Display *dpy,
    XRectangle *__counted_by_or_null(nrectangles) _Nullable rectangles,
    int nrectangles);
void XFixesSetRegion(Display *dpy, XserverRegion region,
                     XRectangle *__counted_by(nrectangles) _Nullable rectangles,
                     int nrectangles);
void XFixesInvertRegion(Display *dpy, XserverRegion dst, XRectangle *rect,
                        XserverRegion src);
#endif
