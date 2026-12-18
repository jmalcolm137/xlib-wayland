/* Safe C contracts for Xext extension helpers used by checked code. */
#include_next <X11/extensions/extutil.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XExtDisplayInfo *_Nullable XextAddDisplay(XExtensionInfo *extinfo, Display *dpy,
                                          _Xconst char *__null_terminated ext_name,
                                          XExtensionHooks *hooks, int nevents,
                                          XPointer _Nullable data);
#endif
