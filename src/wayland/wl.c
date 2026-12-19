/* wl.c — Wayland connection, registry and global binding. */
#include "mw_safe.h"
#include "mw_poll.h"
#include "internal.h"
#include "wl_protos.h"
#include "wl_bind_helpers.h"

#include <wayland-client.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>

/* libwayland listener/user-data void* tokens are recorded as pointerless
 * allocation addresses so callbacks can recover concrete project objects by
 * comparing raw token values, without void* back-casts. */
enum mw_wl_cb_kind {
    MW_WL_CB_DISPLAY,
    MW_WL_CB_TOPLEVEL,
    MW_WL_CB_BUF,
    MW_WL_CB_WINDOW,
    MW_WL_CB_OFFER,
    MW_WL_CB_PRIM_OFFER
};

struct mw_wl_cb_token { int unused; };

struct mw_wl_cb_ref {
    void *__single token;
    enum mw_wl_cb_kind kind;
    Display *_Nullable display;
    MwToplevel *_Nullable toplevel;
    MwBuf *_Nullable buf;
    MwWindow *_Nullable window;
    MwWlOffer *_Nullable offer;
    MwPrimOffer *_Nullable prim_offer;
    struct mw_wl_cb_ref *_Nullable next;
};

static struct mw_wl_cb_ref *_Nullable wl_cb_refs;

static struct mw_wl_cb_ref *__single
wl_cb_new(enum mw_wl_cb_kind kind)
{
    struct mw_wl_cb_ref *r = calloc(1, sizeof *r);
    struct mw_wl_cb_token *tok = calloc(1, sizeof *tok);
    if (!r || !tok) {
        free(r);
        free(tok);
        abort();
    }
    r->token = (void *)tok;
    r->kind = kind;
    r->next = wl_cb_refs;
    wl_cb_refs = r;
    return r;
}

void *mw_wl_cb_data_display(Display *d)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_DISPLAY && it->display == d) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_DISPLAY);
        r->display = d;
    }
    return r->token;
}
Display *mw_wl_cb_display(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_DISPLAY && r->token == data) {
            Display *p = r->display;
            if (p) return p;
        }
    abort();
}
void *mw_wl_cb_data_toplevel(MwToplevel *tl)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_TOPLEVEL && it->toplevel == tl) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_TOPLEVEL);
        r->toplevel = tl;
    }
    return r->token;
}
MwToplevel *mw_wl_cb_toplevel(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_TOPLEVEL && r->token == data) {
            MwToplevel *p = r->toplevel;
            if (p) return p;
        }
    abort();
}
void *mw_wl_cb_data_buf(MwBuf *b)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_BUF && it->buf == b) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_BUF);
        r->buf = b;
    }
    return r->token;
}
MwBuf *mw_wl_cb_buf(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_BUF && r->token == data) {
            MwBuf *p = r->buf;
            if (p) return p;
        }
    abort();
}
void *mw_wl_cb_data_window(MwWindow *w)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_WINDOW && it->window == w) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_WINDOW);
        r->window = w;
    }
    return r->token;
}
MwWindow *mw_wl_cb_window(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_WINDOW && r->token == data) {
            MwWindow *p = r->window;
            if (p) return p;
        }
    abort();
}
void *mw_wl_cb_data_offer(MwWlOffer *o)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_OFFER && it->offer == o) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_OFFER);
        r->offer = o;
    }
    return r->token;
}
MwWlOffer *mw_wl_cb_offer(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_OFFER && r->token == data) {
            MwWlOffer *p = r->offer;
            if (p) return p;
        }
    abort();
}
void *mw_wl_cb_data_prim_offer(MwPrimOffer *o)
{
    struct mw_wl_cb_ref *r = NULL;
    for (struct mw_wl_cb_ref *it = wl_cb_refs; it; it = it->next)
        if (it->kind == MW_WL_CB_PRIM_OFFER && it->prim_offer == o) { r = it; break; }
    if (!r) {
        r = wl_cb_new(MW_WL_CB_PRIM_OFFER);
        r->prim_offer = o;
    }
    return r->token;
}
MwPrimOffer *mw_wl_cb_prim_offer(void *data)
{
    for (struct mw_wl_cb_ref *r = wl_cb_refs; r; r = r->next)
        if (r->kind == MW_WL_CB_PRIM_OFFER && r->token == data) {
            MwPrimOffer *p = r->prim_offer;
            if (p) return p;
        }
    abort();
}

static void registry_global(void *data, struct wl_registry *reg, uint32_t name,
                            const char *interface, uint32_t version)
{
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    if (strcmp(interface, wl_compositor_interface.name) == 0 &&
               dp->wl_compositor == NULL) {
        uint32_t v = version < 5 ? version : 5;
        dp->wl_compositor = wl_bind_compositor(reg, name, v);
        dp->wl_compositor_version = v;
    } else if (strcmp(interface, wl_shm_interface.name) == 0 &&
               dp->wl_shm == NULL) {
        dp->wl_shm = wl_bind_shm(reg, name, 1);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0 &&
               dp->wm_base == NULL) {
        uint32_t v = version < 6 ? version : 6;
        dp->wm_base = wl_bind_wm_base(reg, name, v);
        dp->wm_base_version = v;
    } else if (strcmp(interface, wl_seat_interface.name) == 0 &&
               dp->wl_seat == NULL) {
        uint32_t v = version < 7 ? version : 7;
        struct wl_seat *__single _Nullable seat =
            wl_bind_seat(reg, name, v);
        if (seat) {
            dp->wl_seat = seat;
            mw_input_init(d, seat);
        }
    } else if (strcmp(interface, wl_output_interface.name) == 0 &&
               dp->wl_output == NULL) {
        uint32_t v = version < 3 ? version : 3;
        dp->wl_output = wl_bind_output(reg, name, v);
        dp->wl_output_name = name;
    } else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0 &&
               dp->deco_mgr == NULL) {
        dp->deco_mgr = wl_bind_deco(reg, name, 1);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0 &&
               dp->viewporter == NULL) {
        dp->viewporter = wl_bind_viewporter(reg, name,
                                            version < 1 ? version : 1);
    } else if (strcmp(interface, wl_data_device_manager_interface.name) == 0 &&
               dp->dnd_mgr == NULL) {
        dp->dnd_mgr = wl_bind_dnd_mgr(reg, name,
                                      version < 3 ? version : 3);
    } else if (strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0 &&
               dp->text_input_mgr == NULL) {
        dp->text_input_mgr = wl_bind_text_input_mgr(reg, name, 1);
    } else if (strcmp(interface, zwp_primary_selection_device_manager_v1_interface.name) == 0 &&
               dp->primary_mgr == NULL) {
        dp->primary_mgr = wl_bind_primary_mgr(reg, name, 1);
    } else if (strcmp(interface, ext_input_observation_manager_v1_interface.name) == 0 &&
               dp->input_observation_mgr == NULL) {
        dp->input_observation_mgr = wl_bind_input_obs_mgr(reg, name, 1);
        dp->input_obs_name = name;
    }
 }

static void registry_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{
    (void)reg;
    Display *__single d = mw_wl_cb_display(data);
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
 }

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static void wm_base_ping(void *data, struct xdg_wm_base *base, uint32_t serial)
{
    (void)data;
    xdg_wm_base_pong(base, serial);
 }

static const struct xdg_wm_base_listener wm_base_listener = {
    .ping = wm_base_ping,
};

/* ---------------------------------------------------------------- output */

static void output_geometry(void *data, struct wl_output *o, int32_t x, int32_t y,
                            int32_t pw, int32_t ph, int32_t subpixel,
                            const char *make, const char *model, int32_t transform)
{
    (void)o; (void)x; (void)y; (void)subpixel;
    (void)make; (void)model; (void)transform;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->output_pw = pw;
    MWD(d)->output_ph = ph;
 }

static void output_mode(void *data, struct wl_output *o, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh)
{
    (void)o;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if ((flags & WL_OUTPUT_MODE_CURRENT) && width > 0 && height > 0 &&
        width <= 65535 && height <= 65535) {
        dp->output_mode_w = width;
        dp->output_mode_h = height;
        if (refresh > 0) dp->output_refresh_mhz = refresh;
        dp->output_w = width;
        dp->output_h = height;
        if (dp->screens) {
            dp->screens[0].width = width;
            dp->screens[0].height = height;
        }
    }
 }

static void output_scale(void *data, struct wl_output *o, int32_t f)
{
    (void)o;
    const char *__null_terminated _Nullable force =
        mw_secure_getenv("MW_FORCE_SCALE");
    if (force && mw_parse_int(force) > 0) f = mw_parse_int(force);
    if (f > 0) MWD(mw_wl_cb_display(data))->output_scale = f;
 }

static void output_done(void *data, struct wl_output *o)
{
    (void)o;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int scale = dp->output_scale > 0 ? dp->output_scale : 1;
    int w = dp->output_mode_w > 0 ? dp->output_mode_w / scale : dp->output_w;
    int h = dp->output_mode_h > 0 ? dp->output_mode_h / scale : dp->output_h;
    if (w <= 0) w = dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W;
    if (h <= 0) h = dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H;
    dp->output_w = w;
    dp->output_h = h;
    if (dp->screens) {
        dp->screens[0].width = w;
        dp->screens[0].height = h;
    }
 }
static void output_name(void *data, struct wl_output *o, const char *n)
{  (void)data; (void)o; (void)n;  }
static void output_description(void *data, struct wl_output *o, const char *n)
{  (void)data; (void)o; (void)n;  }

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
    .done = output_done,
    .scale = output_scale,
    .name = output_name,
    .description = output_description,
};

int mw_wl_connect(XDisplayImpl *dp, const char *_Nullable name)
{
    struct wl_display *disp = wl_display_connect(name);
    if (!disp) return -1;
    dp->wl_display = disp;
    dp->wl_fd = wl_display_get_fd(disp);
    dp->fd = dp->wl_fd;

    dp->wl_registry = wl_display_get_registry(disp);
    wl_registry_add_listener(dp->wl_registry, &registry_listener, mw_wl_cb_data_display(dp));
    wl_display_roundtrip(disp);

    if (dp->wl_output)
        wl_output_add_listener(dp->wl_output, &output_listener, mw_wl_cb_data_display(dp));
    wl_display_roundtrip(disp);

    if (!dp->wl_compositor || !dp->wl_shm || !dp->wm_base) {
        mw_wl_disconnect(dp);
        return -1;
    }
    xdg_wm_base_add_listener(dp->wm_base, &wm_base_listener, mw_wl_cb_data_display(dp));
    mw_wakeup_start(dp);
    return 0;
 }

void mw_wl_disconnect(XDisplayImpl *dp)
{
    if (!dp->wl_display) return;
    mw_wakeup_stop(dp);
    mw_broker_fini(dp);
    mw_clipboard_fini(dp);
    if (dp->wl_seat) mw_input_fini(dp);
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
 }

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

static int collect_poll_fds(Display *d,
                            struct pollfd *__counted_by(3 + MW_EVENT_SOURCE_COUNT) pfd,
                            bool *_Nullable has_extra)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int np = 0;
    bool extra = false;
    pfd[np].fd = dp->wl_fd; pfd[np].events = POLLIN; pfd[np].revents = 0; np++;
    for (int i = 0; i < MW_EVENT_SOURCE_COUNT; i++) {
        int fd = mw_event_sources[i].poll_fd(d);
        if (fd >= 0) {
            pfd[np].fd = fd; pfd[np].events = POLLIN; pfd[np].revents = 0; np++;
            extra = true;
        }
    }
    if (dp->clip_serve.fd >= 0) {
        pfd[np].fd = dp->clip_serve.fd; pfd[np].events = POLLOUT;
        pfd[np].revents = 0; np++;
        extra = true;
    }
    int bout = mw_broker_out_fd(d);
    if (bout >= 0) {
        pfd[np].fd = bout; pfd[np].events = POLLOUT;
        pfd[np].revents = 0; np++;
        extra = true;
    }
    if (has_extra) *has_extra = extra;
    return np;
 }

static int compute_poll_timeout(Display *d)
{ 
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
 }

static void dispatch_event_sources(Display *d)
{
    for (int i = 0; i < MW_EVENT_SOURCE_COUNT; i++)
        mw_event_sources[i].on_ready(d);
 }

static void pump_timers(Display *d)
{
    mw_kbd_repeat_pump(d);
    mw_dnd_pump(d);
    mw_xsettings_pump(d);
 }

void mw_block_for_events(Display *d)
{ 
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
        pfd[0].events |= POLLOUT;

    int r = mw_poll(pfd, (nfds_t)np, timeout);
    if (r > 0 && (pfd[0].revents & (POLLIN | POLLHUP | POLLERR))) {
        if (wl_display_read_events(dp->wl_display) < 0) {
            mw_io_error(d, "Wayland connection closed");
            return;
        }
    } else {
        wl_display_cancel_read(dp->wl_display);
    }
    if (r > 0 && (pfd[0].revents & POLLOUT))
        wl_display_flush(dp->wl_display);
    if (wl_display_dispatch_pending(dp->wl_display) < 0 && !dp->closed)
        mw_io_error(d, "Wayland connection error");
    mw_input_settle(d);
    dispatch_event_sources(d);
    pump_timers(d);
 }

void mw_process_events(Display *d, bool block)
{ 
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
        int r = mw_poll(pfd, (nfds_t)n, 0);
        if (r > 0 && pfd[0].revents) {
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
 }
