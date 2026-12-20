/* Safe C contracts for the XI2 selection calls used by checked code. */
#ifdef __SAFE_C__
#ifndef MW_SAFEC_XINPUT2_TYPEDEF_DONE
#define MW_SAFEC_XINPUT2_TYPEDEF_DONE
#define XIDeviceInfo __mw_safe_system_XIDeviceInfo
#define XIQueryDevice __mw_safe_system_XIQueryDevice
#define XIFreeDeviceInfo __mw_safe_system_XIFreeDeviceInfo
#include_next <X11/extensions/XInput2.h>
#undef XIDeviceInfo
#undef XIQueryDevice
#undef XIFreeDeviceInfo
#else
#include_next <X11/extensions/XInput2.h>
#endif
#else
#include_next <X11/extensions/XInput2.h>
#endif
#ifdef __SAFE_C__
#pragma clang safe_c types
#ifndef MW_SAFEC_XINPUT2_DEVICE_DECL
#define MW_SAFEC_XINPUT2_DEVICE_DECL
/* Hide the stock anonymous XIDeviceInfo typedef while pulling in the system
 * header, then restate the exact same public layout with classes bounded by
 * the sibling num_classes field.  The symbol and layout are unchanged. */
typedef struct {
    int                 deviceid;
    char                *name;
    int                 use;
    int                 attachment;
    Bool                enabled;
    int                 num_classes;
    XIAnyClassInfo *__single *__counted_by_or_null(num_classes) _Nullable classes;
} XIDeviceInfo;
#endif
Status XIQueryVersion(Display *dpy, int *major_version_inout,
                     int *minor_version_inout);
int XISelectEvents(Display *dpy, Window win,
                   XIEventMask *__counted_by(num_masks) masks, int num_masks);
XIEventMask *__counted_by(*num_masks_return) _Nullable
XIGetSelectedEvents(Display *dpy, Window win, int *num_masks_return);
XIDeviceInfo *__counted_by(*ndevices_return) _Nullable
XIQueryDevice(Display *dpy, int deviceid, int *ndevices_return);
void XIFreeDeviceInfo(XIDeviceInfo *info);
#endif
