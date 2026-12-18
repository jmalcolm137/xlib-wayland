/* Safe C contracts for the Xext error-handler API used by checked code. */
#ifndef _XEXT_H_
#define _XEXT_H_

#include <X11/Xlib.h>
#include <X11/Xfuncproto.h>

_XFUNCPROTOBEGIN

#ifdef __SAFE_C__
#pragma clang safe_c types
typedef int (*XextErrorHandler)(
    Display *dpy,
    _Xconst char *__null_terminated ext_name,
    _Xconst char *__null_terminated reason);

extern XextErrorHandler XSetExtensionErrorHandler(
    XextErrorHandler _Nullable handler);

extern int XMissingExtension(Display *dpy,
                             _Xconst char *__null_terminated ext_name);
#else
typedef int (*XextErrorHandler)(
    Display *dpy,
    _Xconst char *ext_name,
    _Xconst char *reason);

extern XextErrorHandler XSetExtensionErrorHandler(
    XextErrorHandler _Nullable handler);

extern int XMissingExtension(Display *dpy, _Xconst char *ext_name);
#endif

_XFUNCPROTOEND

#define X_EXTENSION_UNKNOWN "unknown"
#define X_EXTENSION_MISSING "missing"

#endif /* _XEXT_H_ */
