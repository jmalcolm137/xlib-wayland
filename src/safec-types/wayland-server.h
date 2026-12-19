/* Safe C contracts for libwayland-server entry points used by the test tools. */
#ifndef MW_SAFE_WAYLAND_SERVER_H
#define MW_SAFE_WAYLAND_SERVER_H
#include_next <wayland-server.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
struct wl_display *wl_display_create(void);
void wl_display_destroy(struct wl_display *display _Noescape);
void wl_display_terminate(struct wl_display *display _Noescape);
void wl_display_run(struct wl_display *display _Noescape);
void wl_display_destroy_clients(struct wl_display *display _Noescape);
uint32_t wl_display_next_serial(struct wl_display *display _Noescape);
struct wl_event_loop *wl_display_get_event_loop(struct wl_display *display _Noescape);
struct wl_event_source *wl_event_loop_add_timer(
    struct wl_event_loop *loop _Noescape,
    wl_event_loop_timer_func_t func, void *_Unchecked _Nullable data);
struct wl_event_source *wl_event_loop_add_signal(
    struct wl_event_loop *loop _Noescape, int signal_number,
    wl_event_loop_signal_func_t func, void *_Unchecked _Nullable data);
struct wl_event_source *wl_event_loop_add_fd(
    struct wl_event_loop *loop _Noescape, int fd, uint32_t mask,
    wl_event_loop_fd_func_t func, void *_Unchecked _Nullable data);
int wl_event_source_timer_update(struct wl_event_source *source _Noescape,
                                 int ms_delay);
int wl_event_source_remove(struct wl_event_source *source _Noescape);
struct wl_global *wl_global_create(struct wl_display *display _Noescape,
    const struct wl_interface *interface _Noescape, int version,
    void *_Unchecked _Nullable data, wl_global_bind_func_t bind);
struct wl_resource *wl_resource_create(struct wl_client *client _Noescape,
    const struct wl_interface *interface _Noescape, int version, uint32_t id);
void wl_resource_set_implementation(struct wl_resource *resource _Noescape,
    const void *_Unchecked implementation,
    void *_Unchecked _Nullable data, wl_resource_destroy_func_t destroy);
void wl_resource_destroy(struct wl_resource *resource _Noescape);
struct wl_client *wl_resource_get_client(struct wl_resource *resource _Noescape);
void wl_resource_set_user_data(struct wl_resource *resource _Noescape,
                               void *_Unchecked _Nullable data);
void *_Nullable wl_resource_get_user_data(struct wl_resource *resource _Noescape);
int wl_resource_get_version(const struct wl_resource *resource _Noescape);
void wl_resource_post_error(struct wl_resource *resource _Noescape,
    uint32_t code, const char *msg, ...);
#endif
#endif
