/* Safe C contracts for the XShape calls used by checked code. */
#include_next <X11/extensions/shape.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XShapeCombineRectangles(Display *dpy, Window dest, int kind, int x_off,
                             int y_off,
                             XRectangle *__counted_by(n_rects) _Nullable rects,
                             int n_rects, int op, int ordering);
XRectangle *__counted_by(*count) _Nullable
XShapeGetRectangles(Display *dpy, Window w, int kind, int *count, int *ordering);
#endif
