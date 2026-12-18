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
XFixesCursorImage *_Nullable XFixesGetCursorImage(Display *dpy);
const char *__null_terminated _Nullable XFixesGetCursorName(
    Display *dpy, Cursor cursor, Atom *_Nullable atom);
PointerBarrier XFixesCreatePointerBarrier(
    Display *dpy, Window w, int x1, int y1, int x2, int y2,
    int directions, int num_devices,
    int *__counted_by_or_null(num_devices) _Nullable devices);
void XFixesDestroyRegion(Display *dpy, XserverRegion region);
void XFixesSetPictureClipRegion(Display *dpy, XID picture,
                                int clip_x_origin, int clip_y_origin,
                                XserverRegion region);
#endif
