/* wl_bind_helpers.h — typed wrappers for libwayland's registry binding ABI.
 *
 * libwayland's generated registry wrapper returns void*; calling
 * wl_proxy_marshal_flags directly returns the typed wl_proxy pointer, and the
 * opaque pointerless protocol definitions in wl_opaque.h make the conversion
 * between proxy handles a checked pointer cast. */
#ifndef MW_WL_BIND_HELPERS_H
#define MW_WL_BIND_HELPERS_H

#include <stdint.h>
#include <wayland-client.h>
#include "wl_protos.h"
#include "wl_opaque.h"

static inline struct wl_compositor *__single _Nullable wl_bind_compositor(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wl_compositor_interface, version, 0,
        name, wl_compositor_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wl_compositor *)id;
}

static inline struct wl_shm *__single _Nullable wl_bind_shm(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wl_shm_interface, version, 0,
        name, wl_shm_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wl_shm *)id;
}

static inline struct xdg_wm_base *__single _Nullable wl_bind_wm_base(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &xdg_wm_base_interface, version, 0,
        name, xdg_wm_base_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct xdg_wm_base *)id;
}

static inline struct wl_seat *__single _Nullable wl_bind_seat(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wl_seat_interface, version, 0,
        name, wl_seat_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wl_seat *)id;
}

static inline struct wl_output *__single _Nullable wl_bind_output(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wl_output_interface, version, 0,
        name, wl_output_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wl_output *)id;
}

static inline struct zxdg_decoration_manager_v1 *__single _Nullable wl_bind_deco(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &zxdg_decoration_manager_v1_interface, version, 0,
        name, zxdg_decoration_manager_v1_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct zxdg_decoration_manager_v1 *)id;
}

static inline struct wp_viewporter *__single _Nullable wl_bind_viewporter(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wp_viewporter_interface, version, 0,
        name, wp_viewporter_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wp_viewporter *)id;
}

static inline struct wl_data_device_manager *__single _Nullable wl_bind_dnd_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &wl_data_device_manager_interface, version, 0,
        name, wl_data_device_manager_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct wl_data_device_manager *)id;
}

static inline struct zwp_text_input_manager_v3 *__single _Nullable wl_bind_text_input_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &zwp_text_input_manager_v3_interface, version, 0,
        name, zwp_text_input_manager_v3_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct zwp_text_input_manager_v3 *)id;
}

static inline struct zwp_primary_selection_device_manager_v1 *__single _Nullable wl_bind_primary_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &zwp_primary_selection_device_manager_v1_interface, version, 0,
        name, zwp_primary_selection_device_manager_v1_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct zwp_primary_selection_device_manager_v1 *)id;
}

static inline struct ext_input_observation_manager_v1 *__single _Nullable wl_bind_input_obs_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    struct wl_proxy *id = wl_proxy_marshal_flags((struct wl_proxy *)reg,
        WL_REGISTRY_BIND, &ext_input_observation_manager_v1_interface, version, 0,
        name, ext_input_observation_manager_v1_interface.name, version, NULL);
    if (!id) return NULL;
    return (struct ext_input_observation_manager_v1 *)id;
}



#endif /* MW_WL_BIND_HELPERS_H */
