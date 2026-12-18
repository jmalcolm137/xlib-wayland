/* Safe C contracts for the XKB geometry allocation calls used by checked code. */
#include_next <X11/extensions/XKBgeom.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Status XkbAllocGeometry(XkbDescPtr xkb, XkbGeometrySizesPtr sizes);
Status XkbGetGeometry(Display *dpy, XkbDescPtr xkb);
#endif
