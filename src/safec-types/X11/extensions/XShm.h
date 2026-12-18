/* Safe C contracts for the MIT-SHM calls used by checked code. */
#include_next <X11/extensions/XShm.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Bool XShmGetImage(Display *dpy, Drawable d, XImage *_Nullable image,
                  int x, int y, unsigned long plane_mask);
#endif
