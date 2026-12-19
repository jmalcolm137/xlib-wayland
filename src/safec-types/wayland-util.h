/* Safe C contract for Wayland's growable byte array.
 *
 * wl_array.data points to array.size bytes (the core Wayland headers leave it
 * as an unannotated void *, so checked callers cannot safely read callbacks
 * such as xdg_toplevel.configure's state list). */
#include_next <wayland-util.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
struct wl_array {
    size_t size;
    size_t alloc;
    void *__sized_by(size) data;
};
#endif
