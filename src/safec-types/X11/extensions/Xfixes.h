/* Safe C contracts for the XFixes region calls used by checked code. */
#ifdef __SAFE_C__
#ifndef MW_SAFEC_XFIXES_TYPEDEF_DONE
#define MW_SAFEC_XFIXES_TYPEDEF_DONE
/* Hide the stock anonymous XFixesCursorImage typedef and its getter while
 * pulling in the system header, then restate the exact same public layout
 * with the NUL-terminated name contract.  The symbol and layout are unchanged. */
#define XFixesCursorImage __mw_safe_system_XFixesCursorImage
#define XFixesGetCursorImage __mw_safe_system_XFixesGetCursorImage
#include_next <X11/extensions/Xfixes.h>
#undef XFixesGetCursorImage
#undef XFixesCursorImage
#else
#include_next <X11/extensions/Xfixes.h>
#endif
#else
#include_next <X11/extensions/Xfixes.h>
#endif
#ifdef __SAFE_C__
#pragma clang safe_c types
#ifndef MW_SAFEC_XFIXES_CURSOR_DECL
#define MW_SAFEC_XFIXES_CURSOR_DECL
typedef struct {
    short x, y;
    unsigned short width, height, xhot, yhot;
    unsigned long cursor_serial;
    unsigned long *pixels;
    Atom atom;
    const char *__null_terminated name;
} XFixesCursorImage;
XFixesCursorImage *_Nullable XFixesGetCursorImage(Display *dpy);
#endif
XserverRegion XFixesCreateRegion(
    Display *dpy,
    XRectangle *__counted_by_or_null(nrectangles) _Nullable rectangles,
    int nrectangles);
void XFixesSetRegion(Display *dpy, XserverRegion region,
                     XRectangle *__counted_by(nrectangles) _Nullable rectangles,
                     int nrectangles);
void XFixesInvertRegion(Display *dpy, XserverRegion dst, XRectangle *rect,
                        XserverRegion src);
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
