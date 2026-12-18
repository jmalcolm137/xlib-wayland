/* Safe C contracts for the PanoramiX compatibility calls used by checked code. */
#include_next <X11/extensions/panoramiXext.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XPanoramiXInfo *_Nullable XPanoramiXAllocInfo(void);
Status XPanoramiXGetState(Display *dpy, Drawable drawable,
                          XPanoramiXInfo *_Nullable info);
Status XPanoramiXGetScreenCount(Display *dpy, Drawable drawable,
                                XPanoramiXInfo *_Nullable info);
Status XPanoramiXGetScreenSize(Display *dpy, Drawable drawable, int screen,
                               XPanoramiXInfo *_Nullable info);
#endif
