/* Safe C contracts for the libwayland-cursor calls used by libX11. */
#include_next <wayland-cursor.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
struct wl_cursor_theme *_Nullable wl_cursor_theme_load(
    const char *__null_terminated _Nullable name, int size,
    struct wl_shm *shm);
void wl_cursor_theme_destroy(struct wl_cursor_theme *theme);
struct wl_cursor *_Nullable wl_cursor_theme_get_cursor(
    struct wl_cursor_theme *theme, const char *__null_terminated name);
struct wl_buffer *_Nullable wl_cursor_image_get_buffer(
    struct wl_cursor_image *image);
#endif
