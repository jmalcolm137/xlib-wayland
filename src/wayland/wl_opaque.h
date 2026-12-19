/* Opaque libwayland client handle definitions used by this shim.
 *
 * libwayland exposes these objects only as incomplete struct tags; the shim
 * never dereferences them, it only passes their pointers back to libwayland.
 * Completing them as pointerless opaque tokens lets Safe C check the
 * registry-bind conversions between wl_proxy and each protocol interface
 * without pointer-forging escapes. */
#ifndef MW_WL_OPAQUE_H
#define MW_WL_OPAQUE_H

#ifdef __SAFE_C__
#pragma clang safe_c types
struct wl_proxy *wl_proxy_marshal_flags(struct wl_proxy *proxy,
    uint32_t opcode, const struct wl_interface *interface,
    uint32_t version, uint32_t flags, ...);
#endif

struct wl_proxy { char opaque; };
struct wl_registry { char opaque; };
struct wl_compositor { char opaque; };
struct wl_shm { char opaque; };
struct xdg_wm_base { char opaque; };
struct wl_seat { char opaque; };
struct wl_output { char opaque; };
struct zxdg_decoration_manager_v1 { char opaque; };
struct wp_viewporter { char opaque; };
struct wl_data_device_manager { char opaque; };
struct zwp_text_input_manager_v3 { char opaque; };
struct zwp_primary_selection_device_manager_v1 { char opaque; };
struct ext_input_observation_manager_v1 { char opaque; };

#endif /* MW_WL_OPAQUE_H */
