#ifndef HC_H
#define HC_H

/*
 * headless-compositor.c — a minimal, wlroots-free Wayland compositor for the
 * test suite.
 *
 * The tests need to exercise the shim without a desktop session.  This is a
 * single-file compositor on libwayland-server that implements enough for a
 * client to map toplevels and popups, receive scripted input, exchange
 * clipboard and drag-and-drop data, and be captured to a PNG.  It can also
 * imitate other compositors' quirks (see the options in usage()).
 *
 * Globals
 * -------
 *   wl_compositor v5, wl_shm v2, wl_seat v7 (pointer, keyboard with a real
 *   xkb keymap, touch), wl_output v3, wl_data_device_manager v3,
 *   xdg_wm_base v6, zxdg_decoration_manager_v1, wp_viewporter,
 *   zwp_primary_selection_device_manager_v1, zwp_text_input_manager_v3 (a
 *   canned input method), wp_pointer_warp_v1, xdg_activation_v1, and
 *   ext_input_observation_manager_v1 (protocols/, a draft).
 *
 * Behaviour
 * ---------
 *   * Prints "READY <socket>" on stdout once the socket is listening.
 *   * After --timeout seconds, or at a "screenshot" step, or when a line
 *     arrives on stdin, it writes the largest (or, with --capture-smallest,
 *     the smallest) mapped toplevel to --output as a PNG, with any open
 *     popups drawn over it, and exits.
 *   * --input FILE replays a line-based input script; steps can wait for
 *     the client instead of sleeping.  See usage() for the commands and the
 *     exit statuses.
 *
 * Built by meson (meson.build, "tools"), which generates the protocol
 * headers with wayland-scanner.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <png.h>
#include "wl_server_legacy.h"
#include <xkbcommon/xkbcommon.h>

#include "xdg-shell-server.h"

#if defined(__has_include)
#  if __has_include("xdg-decoration-server.h")
#    include "xdg-decoration-server.h"
#  elif __has_include(<xdg-decoration-server.h>)
#    include <xdg-decoration-server.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("viewporter-server.h")
#    include "viewporter-server.h"
#  elif __has_include(<viewporter-server.h>)
#    include <viewporter-server.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("text-input-unstable-v3-server-protocol.h")
#    include "text-input-unstable-v3-server-protocol.h"
#  elif __has_include(<text-input-unstable-v3-server-protocol.h>)
#    include <text-input-unstable-v3-server-protocol.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("primary-selection-unstable-v1-server-protocol.h")
#    include "primary-selection-unstable-v1-server-protocol.h"
#  elif __has_include(<primary-selection-unstable-v1-server-protocol.h>)
#    include <primary-selection-unstable-v1-server-protocol.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("pointer-warp-v1-server.h")
#    include "pointer-warp-v1-server.h"
#  elif __has_include(<pointer-warp-v1-server.h>)
#    include <pointer-warp-v1-server.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("xdg-activation-v1-server-protocol.h")
#    include "xdg-activation-v1-server-protocol.h"
#  elif __has_include(<xdg-activation-v1-server-protocol.h>)
#    include <xdg-activation-v1-server-protocol.h>
#  endif
#endif

#if defined(__has_include)
#  if __has_include("ext-input-observation-v1-server-protocol.h")
#    include "ext-input-observation-v1-server-protocol.h"
#  elif __has_include(<ext-input-observation-v1-server-protocol.h>)
#    include <ext-input-observation-v1-server-protocol.h>
#  endif
#endif

#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && \
    (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#  define MW_LITTLE_ENDIAN 1
#else
#  define MW_LITTLE_ENDIAN 0
#endif

#define DEFAULT_SOCKET   "wayland-mwtest"
#define DEFAULT_WIDTH    800
#define DEFAULT_HEIGHT   600
#define DEFAULT_TIMEOUT  2
#define DEFAULT_OUTPUT   "frame.png"
#define FRAME_INTERVAL_MS 16
#define SCRIPT_START_MS  400
#define SCRIPT_STEP_MS   60
/* How long to keep waiting for the client to map a window before delivering the
 * script anyway, and how often to re-check while waiting. */
#define SCRIPT_BACKSTOP_MS 3000
#define SCRIPT_GATE_POLL_MS 50

#ifndef MIN
#  define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

struct mw_compositor;
struct mw_surface;
struct mw_xdg_surface;
struct mw_xdg_toplevel;
struct mw_buffer;
struct mw_pool;
struct mw_frame_cb;
struct mw_device;
struct mw_positioner;
struct mw_popup;
struct hc_input_observer;
struct hc_data_source;
struct hc_data_offer;
struct hc_data_device;
struct hc_text_input;

#include "mw_safe.h"

/* libwayland-server passes type-erased void* user data and callback values.
 * hc_refs.c records each raw pointer value alongside its concrete project
 * type; lookups compare raw addresses and return the stored typed pointer,
 * so no pointer cast is needed at these ABI boundaries. */
void hc_bind_surface(struct mw_surface *p);
void hc_bind_compositor(struct mw_compositor *p);
void hc_bind_buffer(struct mw_buffer *p);
void hc_bind_pool(struct mw_pool *p);
void hc_bind_frame_cb(struct mw_frame_cb *p);
void hc_bind_mw_device(struct mw_device *p);
void hc_bind_positioner(struct mw_positioner *p);
void hc_bind_xdg_surface(struct mw_xdg_surface *p);
void hc_bind_xdg_toplevel(struct mw_xdg_toplevel *p);
void hc_bind_popup(struct mw_popup *p);
void hc_bind_input_observer(struct hc_input_observer *p);
void hc_bind_data_source(struct hc_data_source *p);
void hc_bind_data_offer(struct hc_data_offer *p);
void hc_bind_data_device(struct hc_data_device *p);
void hc_bind_text_input(struct hc_text_input *p);

struct mw_surface *_Nullable hc_lookup_surface(const void *key);
struct mw_compositor *_Nullable hc_lookup_compositor(const void *key);
struct mw_buffer *_Nullable hc_lookup_buffer(const void *key);
struct mw_pool *_Nullable hc_lookup_pool(const void *key);
struct mw_frame_cb *_Nullable hc_lookup_frame_cb(const void *key);
struct mw_device *_Nullable hc_lookup_mw_device(const void *key);
struct mw_positioner *_Nullable hc_lookup_positioner(const void *key);
struct mw_xdg_surface *_Nullable hc_lookup_xdg_surface(const void *key);
struct mw_xdg_toplevel *_Nullable hc_lookup_xdg_toplevel(const void *key);
struct mw_popup *_Nullable hc_lookup_popup(const void *key);
struct hc_input_observer *_Nullable hc_lookup_input_observer(const void *key);
struct hc_data_source *_Nullable hc_lookup_data_source(const void *key);
struct hc_data_offer *_Nullable hc_lookup_data_offer(const void *key);
struct hc_data_device *_Nullable hc_lookup_data_device(const void *key);
struct hc_text_input *_Nullable hc_lookup_text_input(const void *key);

struct mw_surface *_Nullable hc_lookup_surface_link(const void *key);
struct mw_device *_Nullable hc_lookup_mw_device_link(const void *key);
struct mw_frame_cb *_Nullable hc_lookup_frame_cb_link(const void *key);
struct hc_input_observer *_Nullable hc_lookup_input_observer_link(const void *key);
struct hc_data_offer *_Nullable hc_lookup_data_offer_link(const void *key);
struct hc_data_device *_Nullable hc_lookup_data_device_link(const void *key);

static inline void *__single _Nullable hc_user_data(struct wl_resource *r)
{
    void *__single _Nullable p = wl_resource_get_user_data(r);
    return p;
}
static inline struct mw_surface *_Nullable hc_get_surface(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_surface(p) : NULL;
}
static inline struct mw_surface *_Nullable hc_get_surface_const(struct wl_resource *r)
{
    return hc_get_surface(r);
}
static inline struct mw_compositor *_Nullable hc_get_compositor(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_compositor(p) : NULL;
}
static inline struct mw_buffer *_Nullable hc_get_buffer(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_buffer(p) : NULL;
}
static inline struct mw_pool *_Nullable hc_get_pool(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_pool(p) : NULL;
}
static inline struct mw_frame_cb *_Nullable hc_get_frame_cb(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_frame_cb(p) : NULL;
}
static inline struct mw_device *_Nullable hc_get_mw_device(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_mw_device(p) : NULL;
}
static inline struct mw_positioner *_Nullable hc_get_positioner(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_positioner(p) : NULL;
}
static inline struct mw_xdg_surface *_Nullable hc_get_xdg_surface(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_xdg_surface(p) : NULL;
}
static inline const struct mw_xdg_surface *_Nullable
hc_get_xdg_surface_const(struct wl_resource *r)
{
    return hc_get_xdg_surface(r);
}
static inline struct mw_xdg_toplevel *_Nullable hc_get_xdg_toplevel(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_xdg_toplevel(p) : NULL;
}
static inline struct mw_popup *_Nullable hc_get_popup(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_popup(p) : NULL;
}
static inline struct hc_input_observer *_Nullable
hc_get_input_observer(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_input_observer(p) : NULL;
}
static inline struct hc_data_source *_Nullable hc_get_data_source(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_data_source(p) : NULL;
}
static inline struct hc_data_offer *_Nullable hc_get_data_offer(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_data_offer(p) : NULL;
}
static inline struct hc_data_device *_Nullable hc_get_data_device(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_data_device(p) : NULL;
}
static inline struct hc_text_input *_Nullable hc_get_text_input(struct wl_resource *r)
{
    void *__single _Nullable p = hc_user_data(r);
    return p ? hc_lookup_text_input(p) : NULL;
}

/* Register an object pointer with its concrete type, then erase the pointer
 * type for libwayland-server's void* data slots. */
static inline void *__single hc_wl_void_surface(struct mw_surface *p)
{
    hc_bind_surface(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_compositor(struct mw_compositor *p)
{
    hc_bind_compositor(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_buffer(struct mw_buffer *p)
{
    hc_bind_buffer(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_pool(struct mw_pool *p)
{
    hc_bind_pool(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_frame_cb(struct mw_frame_cb *p)
{
    hc_bind_frame_cb(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_mw_device(struct mw_device *p)
{
    hc_bind_mw_device(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_positioner(struct mw_positioner *p)
{
    hc_bind_positioner(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_xdg_surface(struct mw_xdg_surface *p)
{
    hc_bind_xdg_surface(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_xdg_toplevel(struct mw_xdg_toplevel *p)
{
    hc_bind_xdg_toplevel(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_popup(struct mw_popup *p)
{
    hc_bind_popup(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_input_observer(struct hc_input_observer *p)
{
    hc_bind_input_observer(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_data_source(struct hc_data_source *p)
{
    hc_bind_data_source(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_data_offer(struct hc_data_offer *p)
{
    hc_bind_data_offer(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_data_device(struct hc_data_device *p)
{
    hc_bind_data_device(p);
    return (void *)p;
}
static inline void *__single hc_wl_void_text_input(struct hc_text_input *p)
{
    hc_bind_text_input(p);
    return (void *)p;
}


/* Wayland event-loop callback data pointers are passed back as void*. */
static inline struct mw_compositor *__single
hc_compositor_from_void(void *data)
{
    struct mw_compositor *p = hc_lookup_compositor(data);
    if (!p) abort();
    return p;
}
static inline struct hc_text_input *__single
hc_text_input_from_void(void *data)
{
    struct hc_text_input *p = hc_lookup_text_input(data);
    if (!p) abort();
    return p;
}

/* Recover an enclosing object from its intrusive wl_list node through the
 * address-to-object registry instead of container-of pointer arithmetic. */
static inline struct mw_surface *__single
hc_surface_from_link(struct wl_list *l)
{
    struct mw_surface *p = hc_lookup_surface_link(l);
    if (!p) abort();
    return p;
}
static inline struct mw_device *__single
hc_mw_device_from_link(struct wl_list *l)
{
    struct mw_device *p = hc_lookup_mw_device_link(l);
    if (!p) abort();
    return p;
}
static inline struct mw_frame_cb *__single
hc_frame_cb_from_link(struct wl_list *l)
{
    struct mw_frame_cb *p = hc_lookup_frame_cb_link(l);
    if (!p) abort();
    return p;
}
static inline struct hc_input_observer *__single
hc_input_observer_from_link(struct wl_list *l)
{
    struct hc_input_observer *p = hc_lookup_input_observer_link(l);
    if (!p) abort();
    return p;
}
static inline struct hc_data_offer *__single
hc_data_offer_from_link(struct wl_list *l)
{
    struct hc_data_offer *p = hc_lookup_data_offer_link(l);
    if (!p) abort();
    return p;
}
static inline struct hc_data_device *__single
hc_data_device_from_link(struct wl_list *l)
{
    struct hc_data_device *p = hc_lookup_data_device_link(l);
    if (!p) abort();
    return p;
}

/* ------------------------------------------------------------------ */
/* Data model                                                          */
/* ------------------------------------------------------------------ */

struct mw_buffer {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	int fd;              /* dup() of the pool fd (the client's fd is closed) */
	int32_t offset;
	int32_t width;
	int32_t height;
	int32_t stride;
	uint32_t format;
};

struct mw_pool {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	int fd;              /* dup() of the received fd */
	int32_t size;
};

struct mw_frame_cb {
	struct wl_resource *_Unchecked _Nullable resource;
	struct wl_list link;
};

struct mw_surface {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	struct wl_list link;              /* comp->surfaces */

	struct wl_resource *_Unchecked _Nullable pending_buffer;
	int pending_attach;
	struct wl_resource *_Unchecked _Nullable buffer;       /* committed buffer */
	int32_t buf_w, buf_h;
	int32_t buffer_scale;             /* wl_surface.set_buffer_scale, >= 1 */

	int32_t geom_x, geom_y, geom_w, geom_h;

	/* wp_viewport: the client may attach a larger buffer and crop it. */
	struct wl_resource *_Unchecked _Nullable viewport;
	int32_t vp_sx, vp_sy, vp_sw, vp_sh;   /* source rect, buffer coords */
	int32_t vp_dw, vp_dh;                 /* destination size */
	int has_vp_source;

	int is_toplevel;
	int is_popup;
	int mapped;
	int enter_sent;
	uint64_t map_seq;

	struct mw_xdg_surface *_Unchecked _Nullable xdg_surface;
	struct wl_list frame_callbacks;   /* mw_frame_cb */
};

/* A client observing the pointer position relative to one of its surfaces. */
struct hc_input_observer {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	struct mw_surface *_Unchecked _Nullable surface;
	struct wl_list link;              /* comp->input_observers */
};

struct mw_xdg_surface {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	struct mw_surface *_Unchecked _Nullable surface;
	struct mw_xdg_toplevel *_Unchecked _Nullable toplevel;
	struct mw_popup *_Unchecked _Nullable popup;
	/* xdg-shell configure bookkeeping.  A client may only attach a buffer
	 * after it has acked a configure, and committing a NULL buffer puts the
	 * surface back into the "newly unmapped" state, which requires a fresh
	 * commit + configure + ack before the next buffer.  Real compositors
	 * (KWin, wlroots) enforce this and kill the client, so the test
	 * compositor does too -- otherwise these bugs hide until someone runs the
	 * app on a real session. */
	int configured;   /* a configure has been sent */
	int acked;        /* the client acked the latest configure */
};

struct mw_xdg_toplevel {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	struct mw_xdg_surface *_Unchecked _Nullable xdg_surface;
	char *__null_terminated _Nullable title;
	char *__null_terminated _Nullable app_id;
	int configured;
	struct wl_resource *_Unchecked _Nullable deco;
};

struct mw_popup {
	struct wl_resource *_Unchecked _Nullable resource;
	struct mw_compositor *_Unchecked _Nullable comp;
	struct mw_xdg_surface *_Unchecked _Nullable xdg_surface;
	int32_t w, h;            /* size taken from the positioner */
	int32_t x, y;            /* placement, relative to the parent's window
				  * geometry (xdg_popup.configure) */
	/* The parent, only ever compared against live surfaces' xdg_surface
	 * (never dereferenced): it may have been destroyed since. */
	const struct mw_xdg_surface *_Unchecked _Nullable parent;
};

struct mw_positioner {
	int32_t width;
	int32_t height;
	int32_t ax, ay, aw, ah;  /* anchor rectangle */
	uint32_t anchor, gravity;
	int32_t off_x, off_y;
};

/* Generic wrapper for the objects we keep in per-type lists. */
struct mw_device {
	struct wl_resource *_Unchecked _Nullable resource;
	struct wl_list link;
	int entered;
	struct mw_surface *_Unchecked _Nullable entered_surface;
	uint32_t enter_serial;   /* serial of the latest wl_pointer.enter */
};

enum mw_action_kind {
	ACT_MOTION,
	ACT_OUTSIDE,
	ACT_BUTTON,
	ACT_KEY,
	ACT_FRAME,
	ACT_SLEEP,
	ACT_SCREENSHOT,
	ACT_POPUPDONE,
	ACT_RESIZE,
	ACT_AXIS,
	ACT_TOUCH,
	ACT_WAIT,
	ACT_MARK,
};

/* What an ACT_WAIT step waits for: an event the client causes after the
 * previous step, so a script follows the client instead of a fixed clock. */
enum mw_wait_kind {
	WAIT_MAPPED,     /* a surface becomes visible (a window or a popup) */
	WAIT_UNMAPPED,   /* a surface is unmapped (a menu taken down, say) */
	WAIT_CONFIGURE,  /* the client acks an xdg_surface.configure */
	WAIT_COMMIT,     /* the client commits any surface */
	WAIT_POPUP,      /* state: a popup is mapped (a menu is up) */
	WAIT_NOPOPUP,    /* state: no popup is mapped */
};

/* Exit statuses, so a test can tell a bad script or an unmet wait from a
 * client that merely failed its own checks. */
#define HC_EXIT_SCRIPT   2   /* the --input script could not be read or parsed */
#define HC_EXIT_WAIT     3   /* a "wait" step timed out */
#define HC_EXIT_NOWINDOW 4   /* scripted input, but nothing was ever mapped */
#define WAIT_DEFAULT_MS  3000
#define WAIT_POLL_MS     10

struct mw_action {
	enum mw_action_kind kind;
	int x, y;
	uint32_t state;   /* pressed/released */
	uint32_t code;    /* button or evdev keycode */
	int value;        /* ACT_AXIS: signed wheel detents */
	int delay_ms;
	int has_xy;       /* motion only: the coordinates are meaningful */
	int resizing;     /* ACT_RESIZE: carry XDG_TOPLEVEL_STATE_RESIZING */
	int timeout_ms;   /* ACT_WAIT */
	char mark[64];    /* ACT_MARK */
};

struct mw_compositor {
	struct wl_display *_Unchecked _Nullable display;
	struct wl_event_loop *_Unchecked _Nullable loop;

	char *__null_terminated _Nullable socket_name;
	int width;
	int height;
	int scale;                 /* wl_output scale advertised to clients */
	int timeout;
	const char *_Unchecked _Nullable output_path;
	const char *_Unchecked _Nullable input_path;

	/* Optional periodic capture: with --capture-prefix P --capture-every MS,
	 * write P0001.png, P0002.png, ... every MS while the run continues, so a
	 * long-lived session can be turned into a frame sequence / animation
	 * instead of a single screenshot. */
	const char *_Unchecked _Nullable capture_prefix;
	int capture_every_ms;
	int capture_count;
	struct wl_event_source *_Unchecked _Nullable capture_timer;

	struct wl_list surfaces;          /* mw_surface */
	struct wl_list pointers;          /* mw_device */
	struct wl_list keyboards;         /* mw_device */
	struct wl_list touches;           /* mw_device */
	struct wl_list outputs;           /* mw_device */
	struct wl_list data_devices;      /* hc_data_device */
	struct hc_data_source *_Unchecked _Nullable data_selection; /* compositor clipboard owner */
	struct wl_list primary_devices;   /* hc_data_device (primary) */
	struct wl_list input_observers;   /* hc_input_observer */
	struct hc_data_source *_Unchecked _Nullable primary_selection; /* primary selection owner */

	/* Minimal drag-and-drop: the source sets a data source, the pointer
	 * entering a surface gets a drag offer, and a button release drops. */
	struct hc_data_source *_Unchecked _Nullable drag_source;
	struct mw_surface     *_Unchecked _Nullable drag_surface;
	struct wl_resource    *_Unchecked _Nullable drag_device;
	struct wl_resource    *_Unchecked _Nullable drag_offer;
	int                    drag_active;

	struct mw_surface *_Unchecked _Nullable last_toplevel; /* last mapped toplevel */
	struct mw_surface *_Unchecked _Nullable input_surface; /* input focus target */
	struct mw_surface *_Unchecked _Nullable popup_surface; /* currently mapped xdg_popup, if any */
	int ptr_x, ptr_y;                 /* last motion, for coordinate-less buttons */
	uint64_t map_seq;

	struct xkb_context *_Unchecked _Nullable xkb_context;
	struct xkb_keymap *_Unchecked _Nullable xkb_keymap;
	char *_Unchecked _Nullable xkb_keymap_string;
	size_t xkb_keymap_size;

	struct wl_list pending_frame_cbs; /* mw_frame_cb awaiting done */
	struct wl_event_source *_Unchecked _Nullable frame_timer;

	struct wl_event_source *_Unchecked _Nullable timeout_timer;
	int captured;

	struct wl_event_source *_Unchecked _Nullable stdin_source;

	struct mw_action *__bidi_indexable _Nullable actions;
	int action_count;
	int action_index;
	struct wl_event_source *_Unchecked _Nullable script_timer;   /* drives the actions */
	struct wl_event_source *_Unchecked _Nullable script_gate;    /* waits for a surface to exist */
	int script_started;
	uint64_t script_gate_start_ms;

	/* Event counters for ACT_WAIT, and their values when the previous
	 * step ran: a wait is met once its counter has moved past that. */
	uint64_t n_mapped, n_unmapped, n_configured, n_commits;
	uint64_t snap_mapped, snap_unmapped, snap_configured, snap_commits;
	uint64_t wait_start_ms;      /* 0 when no wait is in progress */
	int exit_status;

	/* Behaviour switches (command-line options; see usage()). */
	int opt_capture_smallest;    /* screenshot the smallest toplevel */
	int opt_hold_buffers;        /* never release a replaced buffer (KWin-like) */
	int opt_kwin_remap;          /* no fresh configure for a re-mapped popup */
	const char *_Unchecked _Nullable ime_preedit;     /* text-input: the canned preedit */
	const char *_Unchecked _Nullable ime_commit;      /* text-input: the canned commit ("" = none) */
};


/* Wayland data-device and text-input objects owned by the test compositor. */
struct hc_mime {
	char *__null_terminated mime;
	struct hc_mime *_Nullable next;
};

struct hc_data_source {
	struct wl_resource    *_Unchecked _Nullable resource;
	struct hc_mime        *_Nullable mimes;      /* MIME strings owned by us */
	struct mw_compositor  *_Unchecked _Nullable comp;
	struct wl_list         offers;     /* hc_data_offer referencing us */
	int                    primary;    /* a zwp_primary_selection_source_v1 */
	uint32_t               dnd_actions; /* from set_actions (0: copy, v<3) */
};

struct hc_data_device {
	struct wl_resource   *_Unchecked _Nullable resource;
	struct wl_list        link;
	struct mw_compositor *_Unchecked _Nullable comp;
	int                   primary;
};

struct hc_data_offer {
	struct hc_data_source *_Unchecked _Nullable source;     /* NULL once the source is gone */
	struct wl_list         link;
	int                    primary;
	/* Drag-and-drop negotiation, enforced as wlroots does: a drop is only
	 * sent when the target accepted a type, and finish needs an accepted
	 * type and a chosen action. */
	int                    accepted;
	uint32_t               action;
	int                    dropped;    /* dropped, waiting for finish */
	struct mw_compositor  *_Unchecked _Nullable comp;       /* set for drag offers */
	struct wl_resource    *_Unchecked _Nullable resource;
};

struct hc_text_input {
	struct wl_resource     *_Unchecked _Nullable resource;
	struct mw_compositor   *_Unchecked _Nullable comp;
	int                     enabled;
	int                     entered;
	int                     sent;
	struct wl_event_source *_Unchecked _Nullable commit_timer;
};

extern int hc_trace;

/* Core helpers (headless-compositor.c) */
uint32_t now_ms(void);
struct mw_device *_Nullable device_for_client(struct wl_list *list, struct wl_client *client);
struct mw_device *_Nullable first_device(struct wl_list *list);
struct mw_surface *_Nullable fallback_toplevel(struct mw_compositor *comp,
                                     struct mw_surface *_Nullable exclude);
void pointer_leave(struct mw_device *dev, struct mw_surface *surface);

/* PNG capture (hc_capture.c) */
void save_screenshot_path(struct mw_compositor *comp, const char *path _Noescape);
void capture_and_exit(struct mw_compositor *comp);

/* Extra protocols (hc_extras.c) */
void bind_viewporter(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bind_activation(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bind_input_observation(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bind_pointer_warp(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bind_text_input_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void notify_input_observers(struct mw_compositor *comp);

/* Data device / clipboard / primary selection / DnD (hc_data_device.c) */
void bind_data_device_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void bind_primary_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id);
void drag_enter(struct mw_compositor *comp, struct mw_surface *surf, int x, int y);
void drag_motion(struct mw_compositor *comp, int x, int y);
void drag_leave(struct mw_compositor *comp);
void drag_drop(struct mw_compositor *comp);

/* Scripted input & waits (hc_script.c) */
int parse_script(struct mw_compositor *comp, const char *path);
void execute_action(struct mw_compositor *comp, struct mw_action *a);
int script_timer_func(void *data);
int script_gate_func(struct mw_compositor *comp);
int script_gate_cb(void *data);
void script_gate_kick(struct mw_compositor *comp);

#endif /* HC_H */
