/* Safe C contracts for the MIT-SHM calls used by checked code. */
#include_next <X11/extensions/XShm.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Bool XShmGetImage(Display *dpy, Drawable d, XImage *_Nullable image,
                  int x, int y, unsigned long plane_mask);
XImage *_Nullable XShmCreateImage(Display *dpy, Visual *visual,
                                  unsigned int depth, int format, char *data,
                                  XShmSegmentInfo *shminfo,
                                  unsigned int width, unsigned int height);
Bool XShmAttach(Display *dpy, XShmSegmentInfo *shminfo);
Bool XShmDetach(Display *dpy, XShmSegmentInfo *shminfo);
Bool XShmPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
                  int src_x, int src_y, int dest_x, int dest_y,
                  unsigned int width, unsigned int height, Bool send_event);
#endif
