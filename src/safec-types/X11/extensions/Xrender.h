/* Safe C contracts for the Render APIs called from checked code. */
#include_next <X11/extensions/Xrender.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XRenderPictFormat *_Nullable XRenderFindVisualFormat(Display *dpy,
                                                     _Xconst Visual *visual);
Picture XRenderCreatePicture(Display *dpy, Drawable drawable,
                             _Xconst XRenderPictFormat *format,
                             unsigned long valuemask,
                             _Xconst XRenderPictureAttributes *attributes);
void XRenderFreePicture(Display *dpy, Picture picture);
void XRenderChangePicture(Display *dpy, Picture picture,
                          unsigned long valuemask,
                          _Xconst XRenderPictureAttributes *attributes);
Picture XRenderCreateSolidFill(Display *dpy,
                               const XRenderColor *color);
#endif
