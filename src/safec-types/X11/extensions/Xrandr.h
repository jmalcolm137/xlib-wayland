/* Safe C contracts for the RandR functions called from checked code. */
#include_next <X11/extensions/Xrandr.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
#ifndef MW_SAFEC_XRRCrtcGamma
#define MW_SAFEC_XRRCrtcGamma
struct _XRRCrtcGamma {
    int size;
    unsigned short *__counted_by_or_null(size) _Nullable red;
    unsigned short *__counted_by_or_null(size) _Nullable green;
    unsigned short *__counted_by_or_null(size) _Nullable blue;
};
#endif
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
XRROutputInfo *_Nullable XRRGetOutputInfo(Display *dpy,
                                          XRRScreenResources *res,
                                          RROutput out);
XRRCrtcInfo *_Nullable XRRGetCrtcInfo(Display *dpy,
                                      XRRScreenResources *res,
                                      RRCrtc crtc);
void XRRFreeCrtcInfo(XRRCrtcInfo *crtcInfo);
void XRRFreeMonitors(XRRMonitorInfo *monitors);
RRMode XRRCreateMode(Display *dpy, Window window, XRRModeInfo *modeInfo);
void XRRFreeModeInfo(XRRModeInfo *modeInfo);
Status XRRGetCrtcTransform(Display *dpy, RRCrtc crtc,
                           XRRCrtcTransformAttributes *_Nullable *attributes);
XRRPanning *_Nullable XRRGetPanning(Display *dpy,
                                    XRRScreenResources *resources,
                                    RRCrtc crtc);
void XRRFreePanning(XRRPanning *panning);
Status XRRSetPanning(Display *dpy, XRRScreenResources *resources,
                     RRCrtc crtc, XRRPanning *panning);
Atom *_Nullable XRRListOutputProperties(Display *dpy, RROutput output,
                                        int *nprop);
#endif
