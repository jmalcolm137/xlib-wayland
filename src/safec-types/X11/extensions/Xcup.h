/* Safe C contracts for the colormap-utilisation calls used by checked code. */
#include_next <X11/extensions/Xcup.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
Status XcupGetReservedColormapEntries(Display *dpy, int screen,
                                      XColor *_Nullable *colors,
                                      int *ncolors);
#endif
