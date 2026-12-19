/* Safe C contracts for the XI2 selection calls used by checked code. */
#include_next <X11/extensions/XInput2.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Status XIQueryVersion(Display *dpy, int *major_version_inout,
                     int *minor_version_inout);
int XISelectEvents(Display *dpy, Window win,
                   XIEventMask *__counted_by(num_masks) masks, int num_masks);
XIEventMask *__counted_by(*num_masks_return) _Nullable
XIGetSelectedEvents(Display *dpy, Window win, int *num_masks_return);
XIDeviceInfo *__counted_by(*ndevices_return) _Nullable
XIQueryDevice(Display *dpy, int deviceid, int *ndevices_return);
#endif
