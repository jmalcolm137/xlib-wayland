/* wl.c — Wayland connection, registry and global binding. */
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"

#include <wayland-client.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>

static void registry_global(void *data, struct wl_registry *reg, uint32_t name,
                            const char *interface, uint32_t version)
{__unsafe { 
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    if (strcmp(interface, wl_compositor_interface.name) == 0 &&
               dp->wl_compositor == NULL) {
        uint32_t v = version < 5 ? version : 5;
        dp->wl_compositor = wl_registry_bind(reg, name, &wl_compositor_interface, v);
    } else if (strcmp(interface, wl_shm_interface.name) == 0 &&
               dp->wl_shm == NULL) {
        dp->wl_shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0 &&
               dp->wm_base == NULL) {
        uint32_t v = version < 6 ? version : 6;
        dp->wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, v);
    } else if (strcmp(interface, wl_seat_interface.name) == 0 &&
               dp->wl_seat == NULL) {
        uint32_t v = version < 7 ? version : 7;
        dp->wl_seat = wl_registry_bind(reg, name, &wl_seat_interface, v);
        /* The compositor sends wl_seat.capabilities in response to the bind,
         * during the next roundtrip.  The listener must be installed *now* or
         * the capabilities event is missed and we never bind wl_pointer or
         * wl_keyboard (no input at all). */
        mw_input_init((Display *)d, dp->wl_seat);
    } else if (strcmp(interface, wl_output_interface.name) == 0 &&
               dp->wl_output == NULL) {
        uint32_t v = version < 3 ? version : 3;
        dp->wl_output = wl_registry_bind(reg, name, &wl_output_interface, v);
        dp->wl_output_name = name;
    } else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0 &&
               dp->deco_mgr == NULL) {
        dp->deco_mgr = wl_registry_bind(reg, name,
                          &zxdg_decoration_manager_v1_interface, 1);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0 &&
               dp->viewporter == NULL) {
        dp->viewporter = wl_registry_bind(reg, name,
                          &wp_viewporter_interface, version < 1 ? version : 1);
    } else if (strcmp(interface, wl_data_device_manager_interface.name) == 0 &&
               dp->dnd_mgr == NULL) {
        dp->dnd_mgr = wl_registry_bind(reg, name,
                          &wl_data_device_manager_interface, version < 3 ? version : 3);
    } else if (strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0 &&
               dp->text_input_mgr == NULL) {
        /* Client side of the input-method protocol: our XIM bridge uses this to
         * receive preedit/commit from a compositor-run IME (xim.c). */
        dp->text_input_mgr = wl_registry_bind(reg, name,
                          &zwp_text_input_manager_v3_interface, 1);
    } else if (strcmp(interface, zwp_primary_selection_device_manager_v1_interface.name) == 0 &&
               dp->primary_mgr == NULL) {
        /* PRIMARY selection (select-to-paste); bridged to the X PRIMARY
         * selection in clipboard.c. */
        dp->primary_mgr = wl_registry_bind(reg, name,
                          &zwp_primary_selection_device_manager_v1_interface, 1);
    } else if (strcmp(interface, ext_input_observation_manager_v1_interface.name) == 0 &&
               dp->input_observation_mgr == NULL) {
        dp->input_observation_mgr = wl_registry_bind(reg, name,
                          &ext_input_observation_manager_v1_interface, 1);
        dp->input_obs_name = name;
    }
 }}

static void registry_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{__unsafe { 
    (void)reg;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->wl_output && name == dp->wl_output_name) {
        wl_output_destroy(dp->wl_output);
        dp->wl_output = NULL;
        dp->wl_output_name = 0;
    } else if (dp->input_observation_mgr && name == dp->input_obs_name) {
        ext_input_observation_manager_v1_destroy(dp->input_observation_mgr);
        dp->input_observation_mgr = NULL;
        dp->input_obs_name = 0;
    }
 }}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static void wm_base_ping(void *data, struct xdg_wm_base *base, uint32_t serial)
{__unsafe { 
    (void)data;
    xdg_wm_base_pong(base, serial);
 }}

static const struct xdg_wm_base_listener wm_base_listener = {
    .ping = wm_base_ping,
};

/* ---------------------------------------------------------------- output */

static void output_geometry(void *data, struct wl_output *o, int32_t x, int32_t y,
                            int32_t pw, int32_t ph, int32_t subpixel,
                            const char *make, const char *model, int32_t transform)
{__unsafe { 
    (void)o; (void)x; (void)y; (void)subpixel;
    (void)make; (void)model; (void)transform;
    /* Physical size in millimetres; 0 means the compositor does not know it.
     * XRandR (and thus GDK) turns pixel size + mm into a real DPI, which GIMP
     * and others use to size their UI. */
    Display *__single d = ((Display *__single)(data));
    MWD(d)->output_pw = pw;
    MWD(d)->output_ph = ph;
 }}

static void output_mode(void *data, struct wl_output *o, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh)
{__unsafe { 
    (void)o;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Clients divide by DisplayWidth/Height; a zero or negative mode from the
     * compositor must not reach the screen. */
    if ((flags & WL_OUTPUT_MODE_CURRENT) && width > 0 && height > 0 &&
        width <= 65535 && height <= 65535) {
        dp->output_mode_w = width;
        dp->output_mode_h = height;
        if (refresh > 0) dp->output_refresh_mhz = refresh;
        dp->output_w = width;
        dp->output_h = height;
        if (dp->screens) {
            ((Screen *__unsafe_indexable)(dp->screens))[0].width = width;
            ((Screen *__unsafe_indexable)(dp->screens))[0].height = height;
        }
    }
 }}
static void output_scale(void *data, struct wl_output *o, int32_t f)
{__unsafe { 
    (void)o;
    /* MW_FORCE_SCALE overrides the compositor's scale, so the HiDPI path can
     * be exercised on an unscaled display (test aid; see docs). */
    const char *__single force = mw_cstr(mw_getenv("MW_FORCE_SCALE"));
    if (force && mw_parse_int(force) > 0) f = mw_parse_int(force);
    if (f > 0) MWD((Display *)data)->output_scale = f;
 }}

/* wl_output.done arrives after geometry/mode/scale, so this is where the
 * logical size is finalised.  GTK2 has no HiDPI support: 1 logical pixel is
 * presented as `scale` physical pixels, so the screen the application sees is
 * mode/scale, and GDK's DPI (logical pixels per millimetre) comes out as the
 * physical DPI divided by the scale -- which is exactly what a non-scaled
 * client should lay its UI out for. */
static void output_done(void *data, struct wl_output *o)
{__unsafe { 
    (void)o;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int scale = dp->output_scale > 0 ? dp->output_scale : 1;
    int w = dp->output_mode_w > 0 ? dp->output_mode_w / scale : dp->output_w;
    int h = dp->output_mode_h > 0 ? dp->output_mode_h / scale : dp->output_h;
    if (w <= 0) w = dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W;
    if (h <= 0) h = dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H;
    dp->output_w = w;
    dp->output_h = h;
    if (dp->screens) {
        ((Screen *__unsafe_indexable)(dp->screens))[0].width = w;
        ((Screen *__unsafe_indexable)(dp->screens))[0].height = h;
    }
 }}
static void output_name(void *data, struct wl_output *o, const char *n) {__unsafe {  (void)data;(void)o;(void)n;  }}
static void output_description(void *data, struct wl_output *o, const char *n) {__unsafe {  (void)data;(void)o;(void)n;  }}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
    .done = output_done,
    .scale = output_scale,
    .name = output_name,
    .description = output_description,
};

int mw_wl_connect(XDisplayImpl *dp, const char *name)
{__unsafe { 
    struct wl_display *__single disp = ((struct wl_display *__single)(wl_display_connect(name)));
    if (!disp) return -1;
    dp->wl_display = disp;
    dp->wl_fd = wl_display_get_fd(disp);
    dp->fd = dp->wl_fd;   /* replaced by the wakeup pipe once that starts */

    dp->wl_registry = wl_display_get_registry(disp);
    wl_registry_add_listener(dp->wl_registry, &registry_listener, (Display *)dp);
    wl_display_roundtrip(disp);   /* discover globals; queue the binds */

    /* Attach the output listener before the roundtrip that flushes the binds:
     * the compositor sends the geometry/mode events in response to the bind,
     * and adding the listener afterwards would miss them, leaving the screen
     * size at the default (so windows were sized for the wrong display). */
    if (dp->wl_output)
        wl_output_add_listener(dp->wl_output, &output_listener, (Display *)dp);
    wl_display_roundtrip(disp);   /* second pass for output modes etc. */

    if (!dp->wl_compositor || !dp->wl_shm || !dp->wm_base) {
        mw_wl_disconnect(dp);
        return -1;
    }
    xdg_wm_base_add_listener(dp->wm_base, &wm_base_listener, (Display *)dp);

    /* Start the fd-wakeup helper now that the connection is live (no-op if it
     * cannot be created; XConnectionNumber then falls back to the Wayland fd). */
    mw_wakeup_start(dp);

    return 0;
 }}

void mw_wl_disconnect(XDisplayImpl *dp)
{__unsafe { 
    if (!dp->wl_display) return;
    mw_wakeup_stop(dp);
    mw_broker_fini((Display *)dp);
    mw_clipboard_fini((Display *)dp);
    if (dp->wl_seat) mw_input_fini((Display *)dp);
    if (dp->input_observation_mgr)
        ext_input_observation_manager_v1_destroy(dp->input_observation_mgr);
    if (dp->text_input) zwp_text_input_v3_destroy(dp->text_input);
    if (dp->text_input_mgr) zwp_text_input_manager_v3_destroy(dp->text_input_mgr);
    if (dp->primary_device) zwp_primary_selection_device_v1_destroy(dp->primary_device);
    if (dp->primary_mgr) zwp_primary_selection_device_manager_v1_destroy(dp->primary_mgr);
    if (dp->data_device) wl_data_device_destroy(dp->data_device);
    if (dp->dnd_mgr) wl_data_device_manager_destroy(dp->dnd_mgr);
    if (dp->viewporter) wp_viewporter_destroy(dp->viewporter);
    if (dp->deco_mgr) zxdg_decoration_manager_v1_destroy(dp->deco_mgr);
    if (dp->wl_output) wl_output_destroy(dp->wl_output);
    if (dp->wm_base) xdg_wm_base_destroy(dp->wm_base);
    if (dp->wl_shm) wl_shm_destroy(dp->wl_shm);
    if (dp->wl_compositor) wl_compositor_destroy(dp->wl_compositor);
    if (dp->wl_registry) wl_registry_destroy(dp->wl_registry);
    wl_display_flush(dp->wl_display);
    wl_display_disconnect(dp->wl_display);
    dp->wl_display = NULL;
 }}

/* Non-blocking drain of the Wayland connection followed by event translation.
 * `block` waits for at least one event. */
/* Block until at least one more Wayland event has been read and dispatched,
 * even when events are already queued.  mw_process_events(d, true) only blocks
 * on an empty queue, which is not enough for the mask-based event selectors. */
/* Unified registry of auxiliary event-loop sources polled alongside wl_fd. */
typedef struct {
    int  (*poll_fd)(Display *d);
    void (*on_ready)(Display *d);
} MwEventSource;

static const MwEventSource mw_event_sources[] = {
    { mw_clipboard_poll_fd, mw_clipboard_handle_ready },
    { mw_broker_poll_fd,    mw_broker_handle_ready },
    { mw_session_poll_fd,   mw_session_handle_ready },
};

#define MW_EVENT_SOURCE_COUNT \
    ((int)(sizeof(mw_event_sources) / sizeof(mw_event_sources[0])))

static int collect_poll_fds(Display *d, struct pollfd *pfd, bool *has_extra)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int np = 0;
    bool extra = false;
    ((struct pollfd *__unsafe_indexable)(pfd))[np].fd = dp->wl_fd; ((struct pollfd *__unsafe_indexable)(pfd))[np].events = POLLIN; ((struct pollfd *__unsafe_indexable)(pfd))[np].revents = 0; np++;
    for (int i = 0; i < MW_EVENT_SOURCE_COUNT; i++) {
        int fd = ((const MwEventSource *__unsafe_indexable)(mw_event_sources))[i].poll_fd(d);
        if (fd >= 0) {
            ((struct pollfd *__unsafe_indexable)(pfd))[np].fd = fd; ((struct pollfd *__unsafe_indexable)(pfd))[np].events = POLLIN; ((struct pollfd *__unsafe_indexable)(pfd))[np].revents = 0; np++;
            extra = true;
        }
    }
    if (dp->clip_serve.fd >= 0) {
        ((struct pollfd *__unsafe_indexable)(pfd))[np].fd = dp->clip_serve.fd; ((struct pollfd *__unsafe_indexable)(pfd))[np].events = POLLOUT; ((struct pollfd *__unsafe_indexable)(pfd))[np].revents = 0; np++;
        extra = true;
    }
    int bout = mw_broker_out_fd(d);
    if (bout >= 0) {
        ((struct pollfd *__unsafe_indexable)(pfd))[np].fd = bout; ((struct pollfd *__unsafe_indexable)(pfd))[np].events = POLLOUT; ((struct pollfd *__unsafe_indexable)(pfd))[np].revents = 0; np++;
        extra = true;
    }
    if (has_extra) *has_extra = extra;
    return np;
 }}

static int compute_poll_timeout(Display *d)
{__unsafe { 
    int timeout = -1;
    int rtimeout = mw_kbd_repeat_timeout(d);
    if (rtimeout >= 0) timeout = rtimeout;
    int dtimeout = mw_dnd_timeout(d);
    if (dtimeout >= 0 && (timeout < 0 || dtimeout < timeout)) timeout = dtimeout;
    if (mw_clipboard_poll_fd(d) >= 0 && (timeout < 0 || timeout > 100))
        timeout = 100;
    uint64_t bdl = mw_broker_deadline(d);
    if (bdl > 0) {
        uint64_t now = mw_now_ms();
        int rem = bdl > now ? (int)(bdl - now) : 0;
        if (timeout < 0 || rem < timeout) timeout = rem;
    }
    return timeout;
 }}

static void dispatch_event_sources(Display *d)
{__unsafe { 
    for (int i = 0; i < MW_EVENT_SOURCE_COUNT; i++)
        ((const MwEventSource *__unsafe_indexable)(mw_event_sources))[i].on_ready(d);
 }}

static void pump_timers(Display *d)
{__unsafe { 
    mw_kbd_repeat_pump(d);
    mw_dnd_pump(d);
    mw_xsettings_pump(d);
 }}

void mw_block_for_events(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->wl_display || dp->closed) return;
    mw_wakeup_drain(dp);
    /* The client is about to go idle: paint accumulated damage first, but no
     * more than once per display refresh -- the compositor's frame callback
     * re-renders anything that was deferred, so nothing is lost. */
    mw_flush_damage_deferred(d);
    if (MW_TRACE()) fprintf(stderr, "MW: blocking for events\n");

    /* A held key repeats on its own schedule: deliver any that is due, then
     * wait at most until the next one so it fires even with nothing else
     * happening. */
    mw_kbd_repeat_pump(d);

    /* Normally block on the Wayland connection exactly as before.  Only when
     * an auxiliary source fd or timer is active is it worth polling them
     * alongside wl_fd. */
    struct pollfd pfd[3 + MW_EVENT_SOURCE_COUNT];
    bool has_extra = false;
    int np = collect_poll_fds(d, pfd, &has_extra);
    int timeout = compute_poll_timeout(d);
    if (!has_extra && timeout < 0) {
        if (wl_display_dispatch(dp->wl_display) < 0)
            mw_io_error(d, "Wayland connection closed");
        mw_input_settle(d);
        return;
    }

    while (wl_display_prepare_read(dp->wl_display) != 0) {
        if (wl_display_dispatch_pending(dp->wl_display) < 0) {
            if (!dp->closed) mw_io_error(d, "Wayland connection error");
            dispatch_event_sources(d);
            return;
        }
    }
    if (wl_display_flush(dp->wl_display) < 0 && errno == EAGAIN)
        ((struct pollfd *__unsafe_indexable)(pfd))[0].events |= POLLOUT;

    int r = poll(pfd, np, timeout);
    if (r > 0 && (((struct pollfd *__unsafe_indexable)(pfd))[0].revents & (POLLIN | POLLHUP | POLLERR))) {
        if (wl_display_read_events(dp->wl_display) < 0) {
            mw_io_error(d, "Wayland connection closed");
            return;
        }
    } else {
        wl_display_cancel_read(dp->wl_display);
    }
    if (r > 0 && (((struct pollfd *__unsafe_indexable)(pfd))[0].revents & POLLOUT))
        wl_display_flush(dp->wl_display);
    if (wl_display_dispatch_pending(dp->wl_display) < 0 && !dp->closed)
        mw_io_error(d, "Wayland connection error");
    mw_input_settle(d);
    dispatch_event_sources(d);
    pump_timers(d);
 }}

void mw_process_events(Display *d, bool block)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->wl_display || dp->closed) return;

    mw_wakeup_drain(dp);

    /* Paint accumulated drawing damage only when the client is about to go
     * idle.  Rendering on every poll (XPending, XEventsQueued, ...) showed
     * half-finished repaints: Motif clears a text field and then redraws it in
     * pieces, so painting in between flashed the field blank or with only part
     * of the line.  Waiting until the client blocks coalesces the whole
     * repaint into one frame, which is what a compositor presents anyway; the
     * deferred variant additionally caps an in-progress repaint to one frame
     * per refresh so a window resize does not composite per drawing step. */
    mw_flush_damage_deferred(d);
    pump_timers(d);

    if (block && dp->qcount == 0) {
        mw_block_for_events(d);
        return;
    }

    /* canonical non-blocking read */
    if (wl_display_prepare_read(dp->wl_display) == 0) {
        wl_display_flush(dp->wl_display);
        struct pollfd pfd[3 + MW_EVENT_SOURCE_COUNT];
        int n = collect_poll_fds(d, pfd, NULL);
        int r = poll(pfd, n, 0);
        if (r > 0 && ((struct pollfd *__unsafe_indexable)(pfd))[0].revents) {
            if (wl_display_read_events(dp->wl_display) < 0) {
                mw_io_error(d, "Wayland connection closed");
                return;
            }
        } else {
            wl_display_cancel_read(dp->wl_display);
        }
    }
    if (wl_display_dispatch_pending(dp->wl_display) < 0 && !dp->closed)
        mw_io_error(d, "Wayland connection error");
    mw_input_settle(d);
    dispatch_event_sources(d);
 }}
