/* Safe C contracts for the RandR functions called from checked code. */
#include_next <X11/extensions/Xrandr.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XRRFreeScreenResources(XRRScreenResources *r);
void XRRFreeOutputInfo(XRROutputInfo *o);
void XRRFreeGamma(XRRCrtcGamma *gamma);
#endif
