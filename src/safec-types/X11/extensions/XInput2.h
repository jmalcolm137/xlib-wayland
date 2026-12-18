/* Safe C contracts for the XI2 selection calls used by checked code. */
#include_next <X11/extensions/XInput2.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int XISelectEvents(Display *dpy, Window win,
                   XIEventMask *__counted_by(num_masks) masks, int num_masks);
XIEventMask *_Nullable XIGetSelectedEvents(Display *dpy, Window win,
                                           int *_Nullable num_masks_return);
#endif
