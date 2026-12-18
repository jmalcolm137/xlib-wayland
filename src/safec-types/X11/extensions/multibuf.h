/* Safe C contracts for the Multibuffer calls used by checked code. */
#include_next <X11/extensions/multibuf.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
int XmbufCreateBuffers(Display *dpy, Window w, int count, int update_action,
                       int update_hint,
                       Multibuffer *__counted_by(count) buffers);
#endif
