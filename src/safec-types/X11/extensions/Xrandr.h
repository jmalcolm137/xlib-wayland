/* Safe C contracts for the RandR functions called from checked code. */
#include_next <X11/extensions/Xrandr.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XRRFreeScreenResources(XRRScreenResources *r);
void XRRFreeProviderResources(XRRProviderResources *r);
void XRRFreeProviderInfo(XRRProviderInfo *info);
int XRRGetOutputProperty(Display *dpy, RROutput output, Atom property,
                         long offset, long length, Bool delete, Bool pending,
                         Atom req_type, Atom *actual_type, int *actual_format,
                         unsigned long *nitems, unsigned long *bytes_after,
                         unsigned char *_Nullable *prop);
void XRRFreeOutputInfo(XRROutputInfo *o);
void XRRFreeGamma(XRRCrtcGamma *gamma);
#endif
