/* Let the system Wayland header provide wl_array (its plain void* data is
 * bounded at the few checked use sites through mw_xlib_text_bytes). */
#ifndef MW_SAFEC_WAYLAND_UTIL_H
#define MW_SAFEC_WAYLAND_UTIL_H
#include_next <wayland-util.h>
#endif
