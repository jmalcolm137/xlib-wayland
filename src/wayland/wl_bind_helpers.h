/* wl_bind_helpers.h — typed wrappers for libwayland's registry binding ABI.
 *
 * wl_registry_bind returns a type-erased proxy pointer; each wrapper below is
 * the single audited typed cast boundary for one generated protocol type. */
#ifndef MW_WL_BIND_HELPERS_H
#define MW_WL_BIND_HELPERS_H

#include <stdint.h>
#include <wayland-client.h>
#include "wl_protos.h"

/* Wayland's generated registry wrapper returns a type-erased proxy pointer;
 * these typed per-interface helpers restore the concrete protocol type at
 * that ABI boundary without relaxing checks on the returned object. */
static inline struct wl_compositor *__single _Nullable wl_bind_compositor(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wl_compositor_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wl_compositor*. */
    __unsafe {
        return __unsafe_forge_single(struct wl_compositor *,
            (void *)(uintptr_t)p);
    }
}
static inline struct wl_shm *__single _Nullable wl_bind_shm(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wl_shm_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wl_shm*. */
    __unsafe {
        return __unsafe_forge_single(struct wl_shm *,
            (void *)(uintptr_t)p);
    }
}
static inline struct xdg_wm_base *__single _Nullable wl_bind_wm_base(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &xdg_wm_base_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct xdg_wm_base*. */
    __unsafe {
        return __unsafe_forge_single(struct xdg_wm_base *,
            (void *)(uintptr_t)p);
    }
}
static inline struct wl_seat *__single _Nullable wl_bind_seat(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wl_seat_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wl_seat*. */
    __unsafe {
        return __unsafe_forge_single(struct wl_seat *,
            (void *)(uintptr_t)p);
    }
}
static inline struct wl_output *__single _Nullable wl_bind_output(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wl_output_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wl_output*. */
    __unsafe {
        return __unsafe_forge_single(struct wl_output *,
            (void *)(uintptr_t)p);
    }
}
static inline struct zxdg_decoration_manager_v1 *__single _Nullable wl_bind_deco(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &zxdg_decoration_manager_v1_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct zxdg_decoration_manager_v1*. */
    __unsafe {
        return __unsafe_forge_single(struct zxdg_decoration_manager_v1 *,
            (void *)(uintptr_t)p);
    }
}
static inline struct wp_viewporter *__single _Nullable wl_bind_viewporter(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wp_viewporter_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wp_viewporter*. */
    __unsafe {
        return __unsafe_forge_single(struct wp_viewporter *,
            (void *)(uintptr_t)p);
    }
}
static inline struct wl_data_device_manager *__single _Nullable wl_bind_dnd_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &wl_data_device_manager_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct wl_data_device_manager*. */
    __unsafe {
        return __unsafe_forge_single(struct wl_data_device_manager *,
            (void *)(uintptr_t)p);
    }
}
static inline struct zwp_text_input_manager_v3 *__single _Nullable wl_bind_text_input_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &zwp_text_input_manager_v3_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct zwp_text_input_manager_v3*. */
    __unsafe {
        return __unsafe_forge_single(struct zwp_text_input_manager_v3 *,
            (void *)(uintptr_t)p);
    }
}
static inline struct zwp_primary_selection_device_manager_v1 *__single _Nullable wl_bind_primary_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &zwp_primary_selection_device_manager_v1_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct zwp_primary_selection_device_manager_v1*. */
    __unsafe {
        return __unsafe_forge_single(struct zwp_primary_selection_device_manager_v1 *,
            (void *)(uintptr_t)p);
    }
}
static inline struct ext_input_observation_manager_v1 *__single _Nullable wl_bind_input_obs_mgr(
    struct wl_registry *reg, uint32_t name, uint32_t version)
{
    void *__single p = wl_registry_bind(reg, name, &ext_input_observation_manager_v1_interface, version);
    if (!p) return NULL;
    /* Required Wayland client ABI boundary: wl_registry_bind returns void*
     * though this interface's generated proxy is struct ext_input_observation_manager_v1*. */
    __unsafe {
        return __unsafe_forge_single(struct ext_input_observation_manager_v1 *,
            (void *)(uintptr_t)p);
    }
}


#endif /* MW_WL_BIND_HELPERS_H */
