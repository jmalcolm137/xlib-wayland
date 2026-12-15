/* surface.c — X top-level windows as xdg_toplevel + wl_shm, and the
 * window-tree compositor that paints them into a Wayland buffer.
 *
 * When the compositor offers no server-side decorations we draw a minimal
 * client-side titlebar (drag to move, close button) and inset the X window's
 * content below it.
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>
#include "wl_protos.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <errno.h>

static uint32_t proxy_version(void *p) {__unsafe { 
    return p ? wl_proxy_get_version((struct wl_proxy *)p) : 0;
 }}

static int buffer_create(MwToplevel *tl, int w, int h);

/* ------------------------------------------------------------- listeners */

static void tl_configure(void *data, struct xdg_toplevel *t, int32_t w, int32_t h,
                         struct wl_array *states);
static void tl_close(void *data, struct xdg_toplevel *t);
static void tl_configure_bounds(void *data, struct xdg_toplevel *t, int32_t w, int32_t h);
static void tl_wm_capabilities(void *data, struct xdg_toplevel *t, struct wl_array *c);

static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = tl_configure,
    .close = tl_close,
    .configure_bounds = tl_configure_bounds,
    .wm_capabilities = tl_wm_capabilities,
};

static void xs_configure(void *data, struct xdg_surface *xs, uint32_t serial)
{__unsafe { 
    MwToplevel *__single tl = ((MwToplevel *__single)(data));
    Display *__single d = tl->win->d;
    /* xdg-shell wants the ack in the commit that applies the configure, and
     * only the newest pending configure is acked (so a burst of configures
     * that arrives before we repaint is acked once).  Acking here -- in the
     * event handler, possibly several times with no commit between -- made
     * wlroots reject a repeated serial ("wrong configure serial").  Popups
     * are the exception: their reposition must follow the ack, so they ack
     * here. */
    if (tl->is_popup)
        xdg_surface_ack_configure(xs, serial);
    else
        tl->ack_serial = serial;
    tl->configured = true;
    if (MW_TRACE())
        fprintf(stderr, "MW: xdg configure serial=%u suggested=%dx%d keep=%dx%d%s\n",
                serial, tl->req_w, tl->req_h, tl->win->w, tl->win->h,
                tl->csd ? " (csd)" : "");

    /* With server-side decorations the compositor owns interactive resize:
     * a configure carrying a size is a resize request the window has to
     * adopt, which is the xdg-shell equivalent of the window manager resizing
     * the X window.  A configure of 0 means "no preference" -- keep the
     * client's own size, the normal case for a floating window. */
    if (!tl->is_popup && tl->req_w > 0 && tl->req_h > 0) {
        int want_w = tl->req_w;
        int want_h = tl->req_h - tl->tb_h;
        if (want_h < 1) want_h = 1;
        if (want_w != tl->win->w || want_h != tl->win->h)
            mw_window_wm_resize(tl->win, want_w, want_h);
    }

    tl->req_w = tl->win->w;
    tl->req_h = tl->win->h + tl->tb_h;
    if (tl->width != tl->req_w || tl->height != tl->req_h)
        buffer_create(tl, tl->req_w, tl->req_h);
    /* Now that the configure is acked, the popup is allowed to reposition. */
    if (tl->is_popup && !tl->repositioned) {
        tl->repositioned = true;
        mw_toplevel_reposition(tl);
    }

    /* Acknowledge the configure by committing a frame: without a commit the
     * surface stays unmapped.  Resizing already sent Expose to the window and
     * its children (mw_window_move_resize), so the client repaints and the
     * next damage flush presents the real contents; this frame is just the
     * empty/background one that satisfies the configure handshake. */
    mw_toplevel_damage(tl);
    mw_toplevel_render(tl);
    (void)d;
 }}

static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = xs_configure,
};

static void buf_release(void *data, struct wl_buffer *b)
{__unsafe { 
    (void)b;
    MwBuf *__single buf = ((MwBuf *__single)(data));
    buf->busy = false;
    if (MW_TRACE()) fprintf(stderr, "MW: buffer release idx=%d\n", buf->idx);
    /* Paint pending damage through the capped path.  Rendering here directly
     * defeated the frame pacing: the compositor releases buffers as fast as we
     * commit them, so a repaint that keeps marking damage turned into a
     * composite per release (~180/s) and the window stayed busy for a second
     * or two after a resize ended. */
    if (buf->tl && buf->tl->dirty && buf->tl->win->d)
        mw_flush_damage_deferred(buf->tl->win->d);
 }}

static const struct wl_buffer_listener buffer_listener = {
    .release = buf_release,
};

/* Request one frame callback per toplevel: after a commit, and when damage has
 * to wait for the next display refresh.  Requesting it without committing is
 * valid Wayland and does not tear. */
static void mw_toplevel_request_frame(MwToplevel *tl);

/* wl_surface.frame: the compositor tells us when a new frame can be presented.
 * Without it the only thing pacing us is the client happening to block, and a
 * big repaint (which a resize triggers) made the client composite and upload a
 * whole window hundreds of times a second. */
static void frame_done(void *data, struct wl_callback *cb, uint32_t t)
{__unsafe { 
    (void)t;
    MwToplevel *__single tl = ((MwToplevel *__single)(data));
    wl_callback_destroy(cb);
    tl->frame_cb = NULL;
    /* The compositor calls this at most once per refresh, so it is already the
     * natural pace: flush even when the 16ms limiter would defer us.  Letting
     * the limiter drop this one stranded the final frame -- xterm's scroll
     * ended a frame short on a real compositor, while the headless test passed
     * purely because its buffer-release timing did not hit the window. */
    if (tl->dirty && tl->win && tl->win->d) mw_toplevel_render(tl);
 }}

static const struct wl_callback_listener frame_listener = {
    .done = frame_done,
};

static void mw_toplevel_request_frame(MwToplevel *tl)
{__unsafe { 
    if (!tl || tl->frame_cb || !tl->surface) return;
    tl->frame_cb = wl_surface_frame(tl->surface);
    if (tl->frame_cb)
        wl_callback_add_listener(tl->frame_cb, &frame_listener, tl);
 }}

/* --------------------------------------------------------------- buffers */

static void buf_free(MwBuf *b)
{__unsafe { 
    if (b->buffer) { wl_buffer_destroy(b->buffer); b->buffer = NULL; }
    if (b->pool)   { wl_shm_pool_destroy(b->pool);   b->pool = NULL; }
    if (b->frame)  { mw_surface_destroy(b->frame);   b->frame = NULL; }
    if (b->data)   { munmap(b->data, b->size);       b->data = NULL; }
    b->size = 0;
    b->frame_w = b->frame_h = b->frame_scale = 0;
    b->busy = false;
 }}

static void buffer_destroy(MwToplevel *tl)
{__unsafe { 
    buf_free(((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[0])));
    buf_free(((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[1])));
 }}

static int buf_alloc(MwBuf *b, MwToplevel *tl, int idx,
                     int pw, int ph, int scale)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(tl->win->d)));
    if (pw <= 0 || ph <= 0 || pw > 32768 || ph > 32768) return -1;
    uint64_t size64 = (uint64_t)pw * 4u * (uint64_t)ph;
    if (size64 > (uint64_t)INT32_MAX) return -1;
    int stride = pw * 4;
    size_t size = (size_t)size64;

    int fd = memfd_create("motif-wl-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return -1; }
    void *__single data = ((void *__single)(mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)));
    if (data == MAP_FAILED) { close(fd); return -1; }
    struct wl_shm_pool *__single pool = ((struct wl_shm_pool *__single)(wl_shm_create_pool(dp->wl_shm, fd, (int32_t)size)));
    close(fd);
    if (!pool) { munmap(data, size); return -1; }
    struct wl_buffer *__single buf = ((struct wl_buffer *__single)(wl_shm_pool_create_buffer(pool, 0, pw, ph, stride,
                                                      WL_SHM_FORMAT_ARGB8888)));
    if (!buf) {
        wl_shm_pool_destroy(pool);
        munmap(data, size);
        return -1;
    }
    b->buffer = buf;
    b->pool = pool;
    b->data = data;
    b->size = size;
    b->stride = stride;
    b->frame = NULL;
    b->frame_w = b->frame_h = b->frame_scale = 0;
    b->idx = idx;
    b->tl = tl;
    b->busy = false;
    wl_buffer_add_listener(buf, &buffer_listener, b);
    (void)scale;
    return 0;
 }}

/* Buffer allocation granularity.  With wp_viewporter the buffers are allocated
 * at a rounded-up size and the used area is cropped per frame, so a resize
 * inside the padding needs no new buffer at all.  Shrink when used area drops
 * below 25% of capacity so a temporary maximize does not permanently pin RAM. */
#define MW_BUF_QUANTUM 128

static int buffer_create(MwToplevel *tl, int w, int h)
{__unsafe { 
    if (w <= 0 || h <= 0) return -1;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(tl->win->d)));
    if (!dp->wl_shm) return -1;

    int sc = mw_display_scale(tl->win->d);
    if (sc < 1) sc = 1;
    if (w > 32767 / sc || h > 32767 / sc) return -1;
    int pw = w * sc, ph = h * sc;

    bool want_crop = dp->viewporter && !mw_getenv("MW_NOVIEWPORT");
    if (!tl->viewport && want_crop && tl->surface)
        tl->viewport = wp_viewporter_get_viewport(dp->viewporter, tl->surface);
    bool crop = tl->viewport != NULL;

    bool keep = crop && ((MwBuf *__unsafe_indexable)(tl->bufs))[0].buffer && tl->buf_scale == sc &&
                tl->cap_w >= pw && tl->cap_h >= ph;
    if (keep && (tl->cap_w > MW_BUF_QUANTUM || tl->cap_h > MW_BUF_QUANTUM) &&
        (size_t)pw * (size_t)ph * 4 < (size_t)tl->cap_w * (size_t)tl->cap_h) {
        /* Shrink back down after e.g. un-maximizing from 4K. */
        keep = false;
    }
    if (!keep) {
        int cw = pw, ch = ph;
        if (crop) {
            cw = (pw + MW_BUF_QUANTUM - 1) / MW_BUF_QUANTUM * MW_BUF_QUANTUM;
            ch = (ph + MW_BUF_QUANTUM - 1) / MW_BUF_QUANTUM * MW_BUF_QUANTUM;
        }
        buffer_destroy(tl);
        if (buf_alloc(((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[0])), tl, 0, cw, ch, sc) != 0) return -1;
        if (buf_alloc(((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[1])), tl, 1, cw, ch, sc) != 0) {
            buf_free(((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[0])));
            return -1;
        }
        tl->cap_w = cw;
        tl->cap_h = ch;
        tl->buf_scale = sc;
        tl->damage_full = true;
    }
    tl->width = w;
    tl->height = h;

    if (crop) {
        wp_viewport_set_source(tl->viewport, wl_fixed_from_int(0),
                               wl_fixed_from_int(0),
                               wl_fixed_from_int(w), wl_fixed_from_int(h));
        wp_viewport_set_destination(tl->viewport, w, h);
    }
    return 0;
 }}

/* ------------------------------------------------------------- popups */

static void popup_configure(void *data, struct xdg_popup *p, int32_t x, int32_t y,
                            int32_t w, int32_t h)
{__unsafe { 
    (void)p;
    MwToplevel *__single tl = ((MwToplevel *__single)(data));
    if (MW_TRACE())
        fprintf(stderr, "MW: popup configure placed x=%d y=%d %dx%d\n", x, y, w, h);
    if (w > 0) tl->req_w = w > 32767 ? 32767 : w;
    if (h > 0) tl->req_h = h > 32767 ? 32767 : h;
    mw_toplevel_damage(tl);
 }}

static void popup_done(void *data, struct xdg_popup *p)
{__unsafe { 
    (void)p;
    MwToplevel *__single tl = ((MwToplevel *__single)(data));
    Display *__single d = tl->win->d;
    if (MW_TRACE())
        fprintf(stderr, "MW: popup_done 0x%lx (dismissed)\n", tl->win->id);

    /* A dismissed xdg_popup is inert and must not be re-used, so the Wayland
     * object set has to be rebuilt before the menu can be posted again.
     * Flags are not destroyed here, though: this runs from the Wayland event
     * dispatch, possibly while the application still holds the X window, and
     * Motif re-posts a dismissed menu by mapping the same X window again.
     * The teardown is deferred to mw_toplevel_map() so it happens at a
     * well-defined point, just before the re-post. */
    tl->popup_dismissed = true;
    if (d) mw_unmap_window(d, tl->win);   /* dismissed: hidden, like X */
    /* The compositor's popup grab is gone; a modeled XGrabPointer on this
     * popup would otherwise strand the next press on the hidden window. */
    if (d) mw_pointer_drop_grab(d, tl->win);
 }}

static void popup_repositioned(void *data, struct xdg_popup *p, uint32_t token)
{__unsafe {  (void)data; (void)p; (void)token;  }}

static const struct xdg_popup_listener popup_listener = {
    .configure = popup_configure,
    .popup_done = popup_done,
    .repositioned = popup_repositioned,
};

/* --------------------------------------------------------------- create */

/* A window can anchor a popup if it is a Wayland toplevel of its own -- i.e.
 * it has an xdg_surface and is not itself a popup.  A popup is skipped: a
 * Motif menu shell is an override-redirect toplevel, so anchoring the next menu
 * to it -- which the old code could do when the keyboard focus was an item
 * inside the menu -- produced a popup whose parent had already been dismissed,
 * and no menu after the first one would drop down.
 *
 * Note that override_redirect is deliberately *not* part of this test.  An
 * override-redirect window that is a non-popup toplevel is an application
 * window that the window manager simply does not decorate (see mw_map_window):
 * an XForms form shown with FL_NOBORDER, say.  A client whose only window is
 * borderless still needs its menus anchored to something. */
static bool mw_anchorable(MwWindow *w)
{__unsafe { 
    return w && w->tl && w->tl->xdg_surface && !w->tl->is_popup;
 }}

/* Resolve the toplevel that an override-redirect window (a Motif menu shell, say)
 * should be anchored to, or NULL if there is nothing to anchor to yet.  Tries, in
 * order:
 *
 *   1. the toplevel under the pointer,
 *   2. the toplevel owning the keyboard focus,
 *   3. the most recently mapped application toplevel,
 *   4. the X hierarchy (covers popups parented to their app shell).
 *
 * Popups are skipped and the search continues, see mw_anchorable(). */
MwWindow *mw_popup_anchor(MwWindow *win)
{__unsafe { 
    if (!win || !win->override_redirect) return NULL;
    Display *__single d = win->d;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* A menu mapped while another menu is already open is that menu's
     * submenu, and has to be a *child popup* of it.  Anchoring it to the
     * application toplevel instead makes it a sibling, and sibling popups do
     * not nest: moving the pointer into the submenu leaves the parent menu's
     * popup subtree, and the compositor dismisses the parent out from under
     * the selection. */
    MwWindow *__single open = ((MwWindow *__single)(dp->open_menu));
    if (open && open != win && open->mapped && open->tl &&
        open->tl->is_popup && open->tl->xdg_surface &&
        !open->tl->popup_dismissed)
        return open;

    MwWindow *__single cand = ((MwWindow *__single)(dp->ptr_toplevel));

    if (!mw_anchorable(cand)) cand = dp->kbd_focus;
    while (cand && !mw_anchorable(cand)) cand = cand->parent;
    if (!mw_anchorable(cand)) cand = dp->active_toplevel;
    if (cand && !mw_anchorable(cand)) cand = NULL;
    if (!cand) {
        cand = win->parent;
        while (cand && !mw_anchorable(cand)) cand = cand->parent;
    }
    if (!mw_anchorable(cand)) return NULL;
    return cand;
 }}

void mw_toplevel_create(MwWindow *win)
{__unsafe { 
    if (win->tl) return;
    Display *__single d = win->d;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwToplevel *__single tl = ((MwToplevel *__single)(calloc(1, sizeof *tl)));
    if (!tl) return;
    tl->win = win;
    win->tl = tl;
    pixman_region32_init(&tl->damage);
    pixman_region32_init(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[0])));
    pixman_region32_init(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[1])));
    tl->damage_full = true;

    int w = win->w > 0 ? win->w : 640;
    int h = win->h > 0 ? win->h : 480;

    /* An override-redirect window (Motif menus, tooltips) becomes an
     * xdg_popup anchored to the toplevel it belongs to, so the compositor
     * places it where the application asked and routes input to it.  With
     * nothing to anchor to it becomes an undecorated xdg_toplevel instead --
     * mw_map_window() only lets a visible window this far. */
    MwWindow *__single ptl = ((MwWindow *__single)(mw_popup_anchor(win)));
    if (win->override_redirect && !ptl && MW_TRACE())
        fprintf(stderr, "MW: 0x%lx is override-redirect with no toplevel to "
                "anchor to: undecorated toplevel\n", win->id);

    tl->surface = wl_compositor_create_surface(dp->wl_compositor);
    if (!tl->surface) {
        free(tl);
        win->tl = NULL;
        return;
    }
    wl_surface_set_user_data(tl->surface, win);
    tl->xdg_surface = xdg_wm_base_get_xdg_surface(dp->wm_base, tl->surface);
    if (!tl->xdg_surface) {
        wl_surface_destroy(tl->surface);
        free(tl);
        win->tl = NULL;
        return;
    }
    xdg_surface_add_listener(tl->xdg_surface, &xdg_surface_listener, tl);

    if (ptl) {
        tl->is_popup = true;
        tl->parent_tl = ptl;
        win->popup_parent = ptl;   /* the menu this (sub)menu nests under */
        int rx = 0, ry = 0, tx = 0, ty = 0;
        mw_window_origin(win, &rx, &ry);
        mw_window_origin(ptl, &tx, &ty);
        int relx = rx - tx, rely = ry - ty;
        if (rely < 0) rely = 0;
        tl->positioner = xdg_wm_base_create_positioner(dp->wm_base);
        if (!tl->positioner) {
            xdg_surface_destroy(tl->xdg_surface);
            wl_surface_set_user_data(tl->surface, NULL);
            wl_surface_destroy(tl->surface);
            free(tl); win->tl = NULL;
            return;
        }
        xdg_positioner_set_size(tl->positioner, w, h);
        xdg_positioner_set_anchor_rect(tl->positioner, relx, rely, 1, 1);
        xdg_positioner_set_anchor(tl->positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
        xdg_positioner_set_gravity(tl->positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
        xdg_positioner_set_constraint_adjustment(tl->positioner,
            XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
            XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y |
            XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y);
        tl->xdg_popup = xdg_surface_get_popup(tl->xdg_surface,
                                              ptl->tl->xdg_surface, tl->positioner);
        xdg_positioner_destroy(tl->positioner);
        tl->positioner = NULL;
        if (!tl->xdg_popup) {
            xdg_surface_destroy(tl->xdg_surface);
            wl_surface_set_user_data(tl->surface, NULL);
            wl_surface_destroy(tl->surface);
            free(tl); win->tl = NULL;
            return;
        }
        xdg_popup_add_listener(tl->xdg_popup, &popup_listener, tl);
        if (MW_TRACE())
            fprintf(stderr, "MW: popup for 0x%lx rel=(%d,%d) %dx%d anchored to 0x%lx\n",
                    win->id, relx, rely, w, h, ptl->id);
        buffer_create(tl, w, h);
        return;
    }

    tl->xdg_toplevel = xdg_surface_get_toplevel(tl->xdg_surface);
    if (!tl->xdg_toplevel) {
        xdg_surface_destroy(tl->xdg_surface);
        wl_surface_set_user_data(tl->surface, NULL);
        wl_surface_destroy(tl->surface);
        free(tl); win->tl = NULL;
        return;
    }
    xdg_toplevel_add_listener(tl->xdg_toplevel, &toplevel_listener, tl);

    /* Report the application's identity to the compositor.  The WM_CLASS
     * instance (falling back to the class) becomes the Wayland app_id, and
     * WM_NAME the title.  Without this every window was "org.motif.wayland",
     * so a window manager such as CoW could not tell one application from
     * another -- nor dtwm's front panel from its workspace window. */
    {
        XClassHint ch = { NULL, NULL };
        char sub_id[160];
        const char *__single app_id = mw_cstr("org.motif.wayland");
        if (XGetClassHint(d, win->id, &ch) && ch.res_name) {
            if (((char *__unsafe_indexable)(ch.res_name))[0])
                app_id = ch.res_name;
            else if (ch.res_class && ((char *__unsafe_indexable)(ch.res_class))[0])
                app_id = ch.res_class;
        }
        if (ch.res_class && strcmp(ch.res_class, "Dtwm") == 0) {
            if (ch.res_name && strcmp(ch.res_name, "FrontPanel") == 0) {
                app_id = "FrontPanel";
            } else {
                snprintf(sub_id, sizeof sub_id, "FrontPanelSubpanel-%s",
                         (ch.res_name && ((char *__unsafe_indexable)(ch.res_name))[0]) ? ch.res_name : "sub");
                for (char *__single p = mw_cstr(sub_id); *p; ({ char * __mw_old = (p); (p) = ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (1)))); __mw_old; }))
                    if (*p == ' ' || *p == '\t')
                        *p = '-';
                app_id = sub_id;
            }
        }
        char wl_str[MW_WL_STRING_MAX];
        mw_wl_string(wl_str, sizeof wl_str, app_id, false);
        xdg_toplevel_set_app_id(tl->xdg_toplevel, wl_str);
        free(tl->app_id);
        tl->app_id = mw_strdup(wl_str);
        XFree(ch.res_name);
        XFree(ch.res_class);

        char *__single name = mw_cstr(NULL);
        const char *__single tname = mw_cstr("Motif");
        if (XFetchName(d, win->id, &name) && name && ((char *__unsafe_indexable)(name))[0])
            tname = name;
        mw_wl_string(wl_str, sizeof wl_str, tname, false);
        xdg_toplevel_set_title(tl->xdg_toplevel, wl_str);
        free(tl->title);
        tl->title = mw_strdup(wl_str);
        XFree(name);
    }

    /* Ask for server-side decorations.  That is what an X client expects:
     * the window manager owns the frame, the titlebar and interactive
     * resizing, and the application just fills the content area.  The
     * decoration listener still runs, so if the compositor answers that it
     * only does client-side decorations we fall back to drawing one
     * ourselves. */
    /* Tell the compositor the dialog's parent (WM_TRANSIENT_FOR), so the window
     * manager can keep a dialog above its parent and place it there, as
     * CDE/MWM does.  Only same-process toplevels have a Wayland parent here;
     * the transient target may be a child, so walk up to its toplevel. */
    {
        Window tf = None;
        if (XGetTransientForHint(d, win->id, &tf) && tf != None) {
            MwWindow *__single pw = ((MwWindow *__single)(mw_window(d, tf)));
            while (pw && !pw->tl && pw->parent) pw = pw->parent;
            if (pw && pw->tl && pw->tl->xdg_toplevel)
                xdg_toplevel_set_parent(tl->xdg_toplevel, pw->tl->xdg_toplevel);
        }
    }

    /* Forward the ICCCM size constraints (WM_NORMAL_HINTS) so the compositor
     * enforces the same limits the client asked for -- fixed-size CDE dialogs,
     * a terminal's min/max rows, and so on.  Without this every window could be
     * resized to anything the user dragged. */
    {
        XSizeHints sh;
        mw_memset(&sh, 0, sizeof sh);
        long supplied = 0;
        if (XGetWMNormalHints(d, win->id, &sh, &supplied)) {
            if (sh.flags & PMinSize)
                xdg_toplevel_set_min_size(tl->xdg_toplevel, sh.min_width,
                                          sh.min_height);
            if (sh.flags & PMaxSize)
                xdg_toplevel_set_max_size(tl->xdg_toplevel, sh.max_width,
                                          sh.max_height);
        }
    }

    /* A window whose _MOTIF_WM_HINTS functions drop RESIZE is fixed-size even
     * if it supplied no size hints; pin min == max to its current size. */
    if (mw_motif_no_resize(d, win->id)) {
        xdg_toplevel_set_min_size(tl->xdg_toplevel, w, h);
        xdg_toplevel_set_max_size(tl->xdg_toplevel, w, h);
    }

    /* A Motif client that set _MOTIF_WM_HINTS decorations=0 wants no chrome at
     * all; ask for client-side decorations so the compositor keeps its hands
     * off, and mark the toplevel so the fallback titlebar is suppressed too. */
    tl->undecorated = win->override_redirect || mw_motif_undecorated(d, win->id);
    if (MW_TRACE())
        fprintf(stderr, "MW: toplevel 0x%lx undecorated=%d deco_mgr=%p\n",
                win->id, tl->undecorated, (void *)dp->deco_mgr);
    if (dp->deco_mgr) {
        tl->deco = zxdg_decoration_manager_v1_get_toplevel_decoration(dp->deco_mgr,
                                                                      tl->xdg_toplevel);
        if (tl->deco) {
            zxdg_toplevel_decoration_v1_add_listener(tl->deco, &mw_deco_listener, tl);
            zxdg_toplevel_decoration_v1_set_mode(tl->deco,
                tl->undecorated ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
        }
    }
    /* Assume the compositor will decorate us whenever it can; deco_configure()
     * corrects this if it turns out to be a client-side-decoration
     * compositor.  Override-redirect windows are never decorated: window
     * managers do not manage them, and drawing chrome on one (Motif's 10x10
     * helper, say) put a spurious little window on screen beside the real
     * one. */
    tl->csd = tl->undecorated ? false : (dp->deco_mgr == NULL);
    tl->tb_h = tl->csd ? MW_TITLEBAR_H : 0;

    tl->req_w = w;
    tl->req_h = h + tl->tb_h;
    buffer_create(tl, w, h + tl->tb_h);
    if (dp->global_ptr_observe)
        mw_input_observe_toplevel(d, tl);
    if (MW_TRACE())
        fprintf(stderr, "MW: toplevel created for 0x%lx %dx%d%s\n", win->id, w, h,
                tl->csd ? " (csd)" : "");
 }}

void mw_toplevel_destroy(MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    if (tl->win && tl->win->d) {
        mw_input_unobserve_toplevel(tl->win->d, tl);
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(tl->win->d)));
        MwToplevel **__single pp = ((MwToplevel **__single)(&dp->dirty_toplevels));
        while (*pp) {
            if (*pp == tl) { *pp = tl->dirty_next; tl->in_dirty_list = false; break; }
            pp = &(*pp)->dirty_next;
        }
    }
    tl->frame = NULL;
    if (tl->frame_cb) { wl_callback_destroy(tl->frame_cb); tl->frame_cb = NULL; }
    buffer_destroy(tl);
    pixman_region32_fini(&tl->damage);
    pixman_region32_fini(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[0])));
    pixman_region32_fini(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[1])));
    if (tl->viewport) wp_viewport_destroy(tl->viewport);
    if (tl->deco) zxdg_toplevel_decoration_v1_destroy(tl->deco);
    if (tl->xdg_popup) xdg_popup_destroy(tl->xdg_popup);
    if (tl->xdg_toplevel) xdg_toplevel_destroy(tl->xdg_toplevel);
    if (tl->xdg_surface) xdg_surface_destroy(tl->xdg_surface);
    if (tl->surface) {
        wl_surface_set_user_data(tl->surface, NULL);
        wl_surface_destroy(tl->surface);
    }
    free(tl->title);
    free(tl->app_id);
    free(tl);
 }}

void mw_toplevel_set_size(MwToplevel *tl, int w, int h)
{__unsafe { 
    if (!tl) return;
    tl->req_w = w;
    tl->req_h = h + tl->tb_h;
    if (w != tl->width || (h + tl->tb_h) != tl->height) {
        buffer_create(tl, w, h + tl->tb_h);
        mw_toplevel_damage(tl);
    }
 }}

/* ---- EWMH _NET_WM_STATE (we are the window manager) ----
 *
 * A client asking to go fullscreen sends a ClientMessage to the root window
 * (see gdk_window_fullscreen).  We are the window manager, so we translate it
 * into the xdg-shell request the compositor understands; the compositor then
 * does the real work.  Only fullscreen is implemented -- the other states are
 * accepted and ignored. */

/* Mirror the state back onto the window: GDK reads _NET_WM_STATE to answer
 * gdk_window_get_state()/get_fullscreen() and to update the application's UI,
 * and it watches the property for changes. */
static void toplevel_sync_net_wm_state(Display *d, MwWindow *win)
{__unsafe { 
    Atom state = mw_intern_atom(d, "_NET_WM_STATE", True);
    if (!state || !win->tl) return;
    unsigned long atoms[3];
    int n = 0;
    if (win->tl->fullscreen)
        ((unsigned long *__unsafe_indexable)(atoms))[n++] = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", True);
    if (win->tl->maximized) {
        ((unsigned long *__unsafe_indexable)(atoms))[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", True);
        ((unsigned long *__unsafe_indexable)(atoms))[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", True);
    }
    XChangeProperty(d, win->id, state, XA_ATOM, 32, PropModeReplace,
                    n ? (unsigned char *)atoms : NULL, n);
 }}

void mw_toplevel_set_fullscreen(Display *d, MwWindow *win, bool on)
{__unsafe { 
    MwToplevel *__single tl = win ? win->tl : NULL;
    if (!tl || tl->is_popup || win->override_redirect) return;
    if (tl->fullscreen == on) return;

    tl->fullscreen = on;
    if (tl->xdg_toplevel) {
        if (on) xdg_toplevel_set_fullscreen(tl->xdg_toplevel, NULL);
        else    xdg_toplevel_unset_fullscreen(tl->xdg_toplevel);
    }

    /* Fullscreen covers the screen, so drop the client-side titlebar and fill
     * the screen; the compositor may adjust the geometry with its own
     * configure afterwards. */
    if (on) {
        tl->fs_w = win->w;
        tl->fs_h = win->h;
        tl->fs_csd = tl->csd;
        tl->csd = false;
        tl->tb_h = 0;
        mw_window_wm_resize(win, MWSCR(d)->width, MWSCR(d)->height);
    } else {
        bool csd = tl->fs_csd && !tl->undecorated;
        tl->csd = csd;
        tl->tb_h = csd ? MW_TITLEBAR_H : 0;
        mw_window_wm_resize(win, tl->fs_w, tl->fs_h);
    }

    if (tl->configured) {
        mw_toplevel_set_size(tl, win->w, win->h);
        mw_toplevel_damage(tl);
        mw_toplevel_render(tl);
    }
    toplevel_sync_net_wm_state(d, win);
    if (MW_TRACE())
        fprintf(stderr, "MW: fullscreen %d win=0x%lx %dx%d csd=%d\n",
                on, win->id, win->w, win->h, tl->csd);
 }}

void mw_wm_net_wm_state(Display *d, XClientMessageEvent *cm)
{__unsafe { 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, cm->window)));
    if (!win || !win->tl || win->tl->is_popup) return;
    Atom fs = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", True);
    Atom mv = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", True);
    Atom mh = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", True);
    long action = ((long *__unsafe_indexable)(cm->data.l))[0];              /* 0 remove, 1 add, 2 toggle */
    for (int i = 0; i < 2; i++) {
        Atom a = (Atom)((long *__unsafe_indexable)(cm->data.l))[1 + i];
        if (!a) continue;
        if (a == fs) {
            bool on = (action == 1) || (action == 2 && !win->tl->fullscreen);
            mw_toplevel_set_fullscreen(d, win, on);
        } else if (a == mv || a == mh) {
            /* xdg-shell only has a full maximize, and GDK sends both hints,
             * so either atom maximises (and a half-maximised request is
             * treated as a full one). */
            bool on = (action == 1) || (action == 2 && !win->tl->maximized);
            mw_toplevel_set_maximized(d, win, on);
        }
    }
 }}

/* EWMH _NET_WM_MOVERESIZE: the client asks the window manager to run an
 * interactive move or resize.  A client-side-decorated Firefox drags itself
 * this way (gdk_window_begin_move_drag); we are the window manager, so turn it
 * into an xdg-shell move/resize on the toplevel, with the serial of the press
 * that started the drag. */
void mw_wm_moveresize(Display *d, XClientMessageEvent *cm)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, cm->window)));
    if (!win || !win->tl) win = dp->active_toplevel;
    MwToplevel *__single tl = win ? win->tl : NULL;
    if (!tl || tl->is_popup || win->override_redirect ||
        !tl->xdg_toplevel || !dp->wl_seat)
        return;
    uint32_t serial = dp->last_press_serial ? dp->last_press_serial
                                            : dp->last_input_serial;
    if (!serial) return;
    long direction = ((long *__unsafe_indexable)(cm->data.l))[2];
    if (direction == 8) {                 /* _NET_WM_MOVERESIZE_MOVE */
        if (!mw_motif_no_move(d, win->id))
            xdg_toplevel_move(tl->xdg_toplevel, dp->wl_seat, serial);
    } else if (direction >= 0 && direction <= 7) {
        if (mw_motif_no_resize(d, win->id))
            return;
        static const uint32_t edges[8] = {
            XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT,
            XDG_TOPLEVEL_RESIZE_EDGE_TOP,
            XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT,
            XDG_TOPLEVEL_RESIZE_EDGE_RIGHT,
            XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT,
            XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM,
            XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT,
            XDG_TOPLEVEL_RESIZE_EDGE_LEFT,
        };
        xdg_toplevel_resize(tl->xdg_toplevel, dp->wl_seat, serial,
                            ((const uint32_t *__unsafe_indexable)(edges))[direction]);
    } else {
        return;
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: moveresize win=0x%lx dir=%ld serial=%u\n",
                win->id, direction, serial);
    if (dp->wl_display) wl_display_flush(dp->wl_display);
 }}

/* Maximize has no client-side geometry of its own: xdg_toplevel_set_maximized
 * lets the compositor size the window (keeping its decorations), and its
 * configure resizes the X window.  We only track the state and mirror it. */
void mw_toplevel_set_maximized(Display *d, MwWindow *win, bool on)
{__unsafe { 
    MwToplevel *__single tl = win ? win->tl : NULL;
    if (!tl || tl->is_popup || win->override_redirect) return;
    if (tl->maximized == on) return;
    tl->maximized = on;
    if (tl->xdg_toplevel) {
        if (on) xdg_toplevel_set_maximized(tl->xdg_toplevel);
        else    xdg_toplevel_unset_maximized(tl->xdg_toplevel);
    }
    toplevel_sync_net_wm_state(d, win);
    if (MW_TRACE())
        fprintf(stderr, "MW: maximize %d win=0x%lx\n", on, win->id);
 }}

void mw_toplevel_map(MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: map id=0x%lx %dx%d override=%d csd=%d\n",
                tl->win->id, tl->win->w, tl->win->h, tl->win->override_redirect, tl->csd);
    tl->mapped = true;
    if (tl->req_w != tl->width || tl->req_h != tl->height)
        buffer_create(tl, tl->req_w, tl->req_h);
    if (tl->is_popup) {
        /* xdg_popup.reposition is not legal until the popup has been
         * configured and acked, so it is sent from xs_configure() instead. */
        tl->repositioned = false;
        /* xdg_popup.grab gives the popup the implicit pointer grab so it
         * receives input and dismisses on outside clicks.  KWin enforces
         * this; without it the menu is inert. */
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(tl->win->d)));
        uint32_t serial = dp->last_press_serial ? dp->last_press_serial
                                                : dp->last_input_serial;
        if (tl->xdg_popup && dp->wl_seat && serial) {   /* grab: since v1 */
            xdg_popup_grab(tl->xdg_popup, dp->wl_seat, serial);
            if (MW_TRACE())
                fprintf(stderr, "MW: xdg_popup_grab 0x%lx serial=%u\n", tl->win->id, serial);
        }
    }
    mw_toplevel_damage(tl);
    /* The xdg-shell contract: commit with no buffer first, then ack the
     * resulting configure before attaching anything.  Attaching here would
     * raise "attached a buffer before configure event". */
    wl_surface_commit(tl->surface);
    if (tl->win->d) wl_display_flush(MWD(tl->win->d)->wl_display);
 }}

void mw_toplevel_unmap(MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    tl->mapped = false;
    /* A popup is rebuilt for the next posting rather than re-used.  A popup
     * that has been configured once stays configured as far as KWin is
     * concerned: it does not send a second xdg_popup.configure when the same
     * surface is mapped again.  Waiting for one (which is what clearing
     * tl->configured here asks for) meant the re-mapped menu was never
     * rendered -- the X window was there and clicks reached it, but nothing
     * was ever painted, so no menu appeared to drop down.  Building a fresh
     * xdg_popup per posting, as GTK and Qt do, always gets a configure. */
    /* River closes its river_window_v1 when a toplevel's surface is unmapped,
     * so the same wl_surface cannot simply be re-mapped: the compositor would
     * never announce a window again (this broke any X client that withdraws and
     * re-maps a toplevel, dtwm sub-panels among them).  Mark it for rebuild so
     * mw_toplevel_map() -- actually mw_map_window() -- makes a fresh
     * xdg_toplevel on the next map.  Popups already worked this way. */
    tl->popup_dismissed = true;
    tl->configured = false;
    tl->dirty = false;
    wl_surface_attach(tl->surface, NULL, 0, 0);
    wl_surface_commit(tl->surface);
    Display *__single d = tl->win->d;
    if (d) {
        MWD(d)->last_flush_ms = (uint64_t)mw_now();
        if (MWD(d)->wl_display) wl_display_flush(MWD(d)->wl_display);
    }
 }}

static void toplevel_mark_dirty_list(MwToplevel *tl)
{__unsafe { 
    tl->dirty = true;
    Display *__single d = tl->win->d;
    if (!d) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (tl->in_dirty_list) return;
    tl->in_dirty_list = true;
    tl->dirty_next = dp->dirty_toplevels;
    dp->dirty_toplevels = tl;
 }}

void mw_toplevel_damage(MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    tl->damage_full = true;
    toplevel_mark_dirty_list(tl);
 }}

void mw_toplevel_damage_rect(MwToplevel *tl, int x, int y, int w, int h)
{__unsafe { 
    if (!tl || w <= 0 || h <= 0) return;
    if (!tl->damage_full) {
        pixman_region32_union_rect(&tl->damage, &tl->damage, x, y,
                                   (unsigned)w, (unsigned)h);
        pixman_region32_union_rect(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[0])), ((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[0])), x, y,
                                   (unsigned)w, (unsigned)h);
        pixman_region32_union_rect(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[1])), ((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[1])), x, y,
                                   (unsigned)w, (unsigned)h);
        if (pixman_region32_n_rects(&tl->damage) > 16) {
            pixman_box32_t *__single e = ((pixman_box32_t *__single)(pixman_region32_extents(&tl->damage)));
            pixman_region32_reset(&tl->damage, e);
        }
        for (int i = 0; i < 2; i++) {
            if (pixman_region32_n_rects(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[i]))) > 16) {
                pixman_box32_t *e = pixman_region32_extents(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[i])));
                pixman_region32_reset(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[i])), e);
            }
        }
    }
    toplevel_mark_dirty_list(tl);
 }}

void mw_toplevel_reposition(MwToplevel *tl)
{__unsafe { 
    if (!tl || !tl->is_popup || !tl->xdg_popup || !tl->parent_tl) return;
    /* reposition is only legal on a configured, acked popup. */
    if (!tl->configured) return;
    MwToplevel *__single ptl = ((MwToplevel *__single)(tl->parent_tl->tl));
    if (!ptl) return;
    Display *__single d = tl->win->d;
    if (!d) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int rx = 0, ry = 0, tx = 0, ty = 0;
    mw_window_origin(tl->win, &rx, &ry);
    mw_window_origin(tl->parent_tl, &tx, &ty);
    int relx = rx - tx;
    int rely = ry - ty;
    if (rely < 0) rely = 0;
    struct xdg_positioner *__single pos = ((struct xdg_positioner *__single)(xdg_wm_base_create_positioner(dp->wm_base)));
    if (!pos) return;
    int pw = tl->win->w > 0 ? tl->win->w : 1;
    int ph = tl->win->h > 0 ? tl->win->h : 1;
    xdg_positioner_set_size(pos, pw, ph);
    xdg_positioner_set_anchor_rect(pos, relx, rely, 1, 1);
    xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
    xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(pos,
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y);
    if (proxy_version(tl->xdg_popup) >= 3)
        xdg_popup_reposition(tl->xdg_popup, pos, ++tl->reposition_token);
    xdg_positioner_destroy(pos);
    if (MW_TRACE())
        fprintf(stderr, "MW: popup reposition 0x%lx rel=(%d,%d)\n", tl->win->id, relx, rely);
 }}

int mw_toplevel_content_offset(MwToplevel *tl)
{__unsafe { 
    return (tl && tl->csd && !tl->is_popup) ? tl->tb_h : 0;
 }}

void mw_toplevel_close(MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    Display *__single d = tl->win->d;
    if (!d) return;
    Atom wmproto = mw_intern_atom(d, "WM_PROTOCOLS", True);
    Atom delwin = mw_intern_atom(d, "WM_DELETE_WINDOW", True);
    MwProp *__single p = ((MwProp *__single)(mw_get_prop(d, tl->win, wmproto)));
    bool supports = false;
    if (p && p->format == 32 && p->data) {
        /* mw_get_prop keeps format-32 values packed as 32-bit words, while
         * Atom is a 64-bit unsigned long, so read each item out explicitly. */
        for (unsigned long i = 0; i < p->nitems; i++) {
            uint32_t v;
            mw_memcpy(&v, ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(p->data)) + (i * 4)))), 4);
            if ((Atom)v == delwin) supports = true;
        }
    }
    if (supports)
        mw_send_client_message(d, tl->win, wmproto, (long)delwin,
                               (long)mw_now(), 0, 0, 0);
    else
        mw_unmap_window(d, tl->win);
 }}

/* ------------------------------------------------------------- compositor */

static void composite_rec(MwCanvas *c, MwToplevel *tl, MwWindow *win,
                          int ox, int oy, pixman_region32_t *dmg)
{__unsafe { 
    if (!win || !win->mapped) return;
    if (dmg) {
        pixman_box32_t box = { ox, oy, ox + win->w, oy + win->h };
        if (pixman_region32_contains_rectangle(dmg, &box) == PIXMAN_REGION_OUT)
            return;
    }

    mw_canvas_save(c);
    /* Clip to this window's content box so children cannot paint outside
     * their parent (e.g. XmScrolledWindow viewports or CSD titlebar). */
    mw_canvas_clip_rect(c, ox, oy, win->w, win->h);

    if (win->has_shape) {
        int n = 0;
        pixman_box32_t *__single b = ((pixman_box32_t *__single)(pixman_region32_rectangles(&win->shape, &n)));
        if (n == 0) {
            mw_canvas_restore(c);
            return;
        }
        XRectangle stack_r[16];
        XRectangle *__single r = ((XRectangle *__single)(n <= 16 ? stack_r : malloc((size_t)n * sizeof *r)));
        if (r) {
            for (int i = 0; i < n; i++) {
                ((XRectangle *__unsafe_indexable)(r))[i].x = (short)((pixman_box32_t *__unsafe_indexable)(b))[i].x1;
                ((XRectangle *__unsafe_indexable)(r))[i].y = (short)((pixman_box32_t *__unsafe_indexable)(b))[i].y1;
                ((XRectangle *__unsafe_indexable)(r))[i].width  = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(b))[i].x2 - ((pixman_box32_t *__unsafe_indexable)(b))[i].x1);
                ((XRectangle *__unsafe_indexable)(r))[i].height = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(b))[i].y2 - ((pixman_box32_t *__unsafe_indexable)(b))[i].y1);
            }
            mw_canvas_clip_rects_intersect(c, r, n, ox, oy);
            if (r != stack_r) free(r);
        }
    }

    if (!win->input_only) {
        if (win->surface && !win->surface_valid)
            mw_window_ensure_surface(win);
        if (win->surface) {
            if (win->depth >= 32) {
                mw_canvas_blit_over(c, win->surface, ox, oy, win->w, win->h);
            } else {
                mw_set_operator(c, GXcopy);
                mw_canvas_copy(c, win->surface, 0, 0, ox, oy, win->w, win->h);
            }
        } else if (win->background_pixmap != None &&
                   win->background_pixmap != ParentRelative) {
            mw_window_ensure_surface(win);
            if (win->surface) {
                if (win->depth >= 32)
                    mw_canvas_blit_over(c, win->surface, ox, oy, win->w, win->h);
                else {
                    mw_set_operator(c, GXcopy);
                    mw_canvas_copy(c, win->surface, 0, 0, ox, oy, win->w, win->h);
                }
            }
        } else if (win->background_pixmap == None && win->have_background) {
            /* Lazy backing store: solid-background containers paint directly
             * without allocating an offscreen MwSurface. */
            uint32_t argb = win->depth >= 32
                ? (uint32_t)win->background_pixel
                : (0xff000000u | (uint32_t)(win->background_pixel & 0xffffffu));
            mw_set_operator(c, GXcopy);
            mw_set_source_argb(c, argb);
            mw_rect(c, ox, oy, win->w, win->h);
            mw_fill_path(c);
        }
    }

    for (MwWindow *__single ch = ((MwWindow *__single)(win->children)); ch; ch = ch->next_sib) {
        /* A child promoted to its own Wayland surface (popup/toplevel) is
         * presented by the compositor, not composited onto the parent. */
        if (ch->tl) continue;
        if (ch->mapped && !ch->input_only && ch->border_width > 0) {
            int bw = ch->border_width;
            int bx = ox + ch->x, by = oy + ch->y;
            uint32_t bcol = 0xff000000u | (uint32_t)(ch->border_pixel & 0xffffffu);
            mw_set_operator(c, GXcopy);
            mw_set_source_argb(c, bcol);
            mw_rect(c, bx - bw, by - bw, ch->w + 2 * bw, bw);
            mw_rect(c, bx - bw, by + ch->h, ch->w + 2 * bw, bw);
            mw_rect(c, bx - bw, by, bw, ch->h);
            mw_rect(c, bx + ch->w, by, bw, ch->h);
            mw_fill_path(c);
        }
        composite_rec(c, tl, ch, ox + ch->x, oy + ch->y, dmg);
    }

    mw_canvas_restore(c);
 }}

static void toplevel_render_one(MwToplevel *tl)
{__unsafe { 
    if (!tl || !tl->mapped) return;
    if (!tl->configured) { tl->dirty = true; return; }

    /* The output scale can change at runtime (the window moved to another
     * monitor, or the compositor's scale changed): buffers made for the old
     * scale are too small to wrap at the new one. */
    if (((MwBuf *__unsafe_indexable)(tl->bufs))[0].buffer && tl->buf_scale != mw_display_scale(tl->win->d))
        if (buffer_create(tl, tl->width, tl->height) != 0) return;
    int w = tl->width, h = tl->height;
    int tb = tl->tb_h;

    /* Double buffering: draw into a buffer the compositor is not reading. */
    int idx = -1;
    for (int i = 0; i < 2; i++)
        if (!((MwBuf *__unsafe_indexable)(tl->bufs))[i].busy && ((MwBuf *__unsafe_indexable)(tl->bufs))[i].buffer) { idx = i; break; }
    if (idx < 0) {
        uint64_t now = (uint64_t)mw_now();
        if (tl->last_commit_ms && now - tl->last_commit_ms < 200) {
            toplevel_mark_dirty_list(tl);
            return;
        }
        idx = (tl->last_idx + 1) & 1;
        if (MW_TRACE()) fprintf(stderr, "MW: buffer REUSE (stalled) -> %d\n", idx);
        if (!((MwBuf *__unsafe_indexable)(tl->bufs))[idx].buffer) return;
    }

    /* Cache the MwSurface wrapper on MwBuf across frames of the same size/scale. */
    int sc = mw_display_scale(tl->win->d);
    MwBuf *buf = ((MwBuf *)mw_forge(&((MwBuf *__unsafe_indexable)(tl->bufs))[idx]));
    if (!buf->frame || buf->frame_w != w || buf->frame_h != h ||
        buf->frame_scale != sc) {
        if (buf->frame) mw_surface_destroy(buf->frame);
        buf->frame = mw_surface_create_for_data_scaled(buf->data, w, h,
                                                       buf->stride, sc);
        buf->frame_w = w;
        buf->frame_h = h;
        buf->frame_scale = sc;
        tl->damage_full = true;
    }
    tl->frame = buf->frame;
    if (!tl->frame) return;

    /* Compute the exact region to paint into this buffer (accounting for
     * double-buffering) and the region to report as damage to the compositor. */
    pixman_region32_t render_dmg, submit_dmg;
    pixman_region32_init(&render_dmg);
    pixman_region32_init(&submit_dmg);
    pixman_box32_t full_box = { 0, 0, w, h };

    bool full = tl->damage_full;
    if (full) {
        pixman_region32_reset(&render_dmg, &full_box);
        pixman_region32_reset(&submit_dmg, &full_box);
        /* The other buffer will also need a full repaint next time it is used. */
        pixman_region32_reset(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[1 - idx])), &full_box);
        tl->damage_full = false;
    } else {
        pixman_region32_copy(&render_dmg, ((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[idx])));
        pixman_region32_intersect_rect(&render_dmg, &render_dmg, 0, 0,
                                       (unsigned)w, (unsigned)h);
        pixman_region32_copy(&submit_dmg, &tl->damage);
        pixman_region32_intersect_rect(&submit_dmg, &submit_dmg, 0, 0,
                                       (unsigned)w, (unsigned)h);
    }
    pixman_region32_clear(((pixman_region32_t *)mw_forge(&((pixman_region32_t *__unsafe_indexable)(tl->buf_damage))[idx])));
    pixman_region32_clear(&tl->damage);

    uint32_t bg;
    if (tl->win->depth >= 32)
        bg = tl->win->have_background
                 ? (uint32_t)tl->win->background_pixel
                 : 0x00000000u;
    else
        bg = 0xff000000u | (uint32_t)(tl->win->background_pixel & 0xffffff);

    int nd = 0;
    pixman_box32_t *__single db = ((pixman_box32_t *__single)(pixman_region32_rectangles(&render_dmg, &nd)));
    if (full) {
        mw_surface_clear(tl->frame, bg);
        MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(tl->frame, NULL, 0, 0, 0)));
        if (c) {
            composite_rec(c, tl, tl->win, 0, tb, NULL);
            mw_canvas_end(c);
        }
    } else if (nd > 0) {
        XRectangle stack_r[16];
        XRectangle *__single r = ((XRectangle *__single)(nd <= 16 ? stack_r : malloc((size_t)nd * sizeof *r)));
        if (r) {
            for (int i = 0; i < nd; i++) {
                ((XRectangle *__unsafe_indexable)(r))[i].x = (short)((pixman_box32_t *__unsafe_indexable)(db))[i].x1;
                ((XRectangle *__unsafe_indexable)(r))[i].y = (short)((pixman_box32_t *__unsafe_indexable)(db))[i].y1;
                ((XRectangle *__unsafe_indexable)(r))[i].width  = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(db))[i].x2 - ((pixman_box32_t *__unsafe_indexable)(db))[i].x1);
                ((XRectangle *__unsafe_indexable)(r))[i].height = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(db))[i].y2 - ((pixman_box32_t *__unsafe_indexable)(db))[i].y1);
            }
            MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(tl->frame, r, nd, 0, 0)));
            if (c) {
                mw_set_operator(c, GXcopy);
                mw_set_source_argb(c, bg);
                mw_paint(c);
                composite_rec(c, tl, tl->win, 0, tb, &render_dmg);
                mw_canvas_end(c);
            }
            if (r != stack_r) free(r);
        }
    }

    /* An active over-the-spot XIM preedit is painted on top of the composited
     * client content, so it is redrawn on every repaint (xim.c). */
    mw_xim_overlay(tl->win->d, tl);
    if (tl->csd) {
        pixman_box32_t tb_box = { 0, 0, w, tb };
        if (full || pixman_region32_contains_rectangle(&render_dmg, &tb_box) != PIXMAN_REGION_OUT)
            mw_decor_draw_titlebar(tl);
        if (tl->xdg_surface)
            xdg_surface_set_window_geometry(tl->xdg_surface, 0, tb, w, h - tb);
    }

    static _Atomic int dump_n;
    if (MW_TRACE_DUMP() && !tl->is_popup) {
        char rdir[200];
        const char *__single dir = mw_cstr(mw_secure_getenv("MW_DUMP_DIR"));
        if (!dir || !*dir)
            dir = mw_runtime_dir(rdir, sizeof rdir) ? rdir : NULL;
        if (dir && *dir) {
            char p[256];
            int seq = atomic_fetch_add_explicit(&dump_n, 1, memory_order_relaxed);
            int wlen = snprintf(p, sizeof p, "%s/mwroll-%02d.png", dir, seq % 16);
            if (wlen > 0 && (size_t)wlen < sizeof p)
                mw_surface_write_png(tl->frame, p);
        }
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: render 0x%lx %dx%d buf=%d full=%d\n",
                tl->win->id, w, h, idx, full);

    mw_toplevel_request_frame(tl);
    if (tl->ack_serial && tl->xdg_surface) {
        if (MW_TRACE())
            fprintf(stderr, "MW: ack_configure xs=%p serial=%u win=0x%lx\n",
                    (void *)tl->xdg_surface, tl->ack_serial,
                    (unsigned long)tl->win->id);
        xdg_surface_ack_configure(tl->xdg_surface, tl->ack_serial);
        tl->ack_serial = 0;
    }

    uint32_t sv = proxy_version(tl->surface);
    if (sv >= 3) wl_surface_set_buffer_scale(tl->surface, sc);
    wl_surface_attach(tl->surface, ((MwBuf *__unsafe_indexable)(tl->bufs))[idx].buffer, 0, 0);
    int ns = 0;
    pixman_box32_t *__single sb = ((pixman_box32_t *__single)(pixman_region32_rectangles(&submit_dmg, &ns)));
    if (ns == 0) {
        if (sv >= 4) wl_surface_damage_buffer(tl->surface, 0, 0, w * sc, h * sc);
        else         wl_surface_damage(tl->surface, 0, 0, w, h);
    } else {
        for (int i = 0; i < ns; i++) {
            int dx = ((pixman_box32_t *__unsafe_indexable)(sb))[i].x1, dy = ((pixman_box32_t *__unsafe_indexable)(sb))[i].y1;
            int dw = ((pixman_box32_t *__unsafe_indexable)(sb))[i].x2 - ((pixman_box32_t *__unsafe_indexable)(sb))[i].x1, dh = ((pixman_box32_t *__unsafe_indexable)(sb))[i].y2 - ((pixman_box32_t *__unsafe_indexable)(sb))[i].y1;
            if (sv >= 4) wl_surface_damage_buffer(tl->surface, dx * sc, dy * sc,
                                                  dw * sc, dh * sc);
            else         wl_surface_damage(tl->surface, dx, dy, dw, dh);
        }
    }
    wl_surface_commit(tl->surface);

    pixman_region32_fini(&render_dmg);
    pixman_region32_fini(&submit_dmg);

    uint64_t now = (uint64_t)mw_now();
    ((MwBuf *__unsafe_indexable)(tl->bufs))[idx].busy = true;
    tl->last_idx = idx;
    tl->last_commit_ms = now;
    tl->last_flush_ms = now;
    tl->dirty = false;
    tl->frame = NULL;

    Display *__single d = tl->win->d;
    if (d) MWD(d)->last_flush_ms = now;
 }}

void mw_toplevel_render(MwToplevel *tl)
{__unsafe { 
    if (!tl || !tl->win) return;
    toplevel_render_one(tl);
    Display *__single d = tl->win->d;
    if (d && MWD(d)->wl_display) wl_display_flush(MWD(d)->wl_display);
 }}

void mw_flush_damage(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    bool flushed = false;
    for (MwToplevel *__single tl = ((MwToplevel *__single)(dp->dirty_toplevels)); tl; tl = tl->dirty_next) {
        if (tl->dirty) {
            toplevel_render_one(tl);
            flushed = true;
        }
    }
    if (flushed && dp->wl_display) wl_display_flush(dp->wl_display);
 }}

void mw_flush_damage_deferred(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table) return;
    uint64_t now = (uint64_t)mw_now();
    uint64_t frame_ms = (dp->output_refresh_mhz > 0)
        ? (uint64_t)MW_MAX(4, 1000000 / dp->output_refresh_mhz)
        : 16u;
    bool flushed = false;
    for (MwToplevel *__single tl = ((MwToplevel *__single)(dp->dirty_toplevels)); tl; tl = tl->dirty_next) {
        if (!tl->dirty) continue;
        if (tl->last_flush_ms && now - tl->last_flush_ms < frame_ms) {
            /* Too soon to composite this toplevel again.  If no frame callback
             * is already in flight, request one and commit so it takes effect. */
            if (!tl->frame_cb && tl->surface && tl->mapped && tl->configured) {
                mw_toplevel_request_frame(tl);
                wl_surface_commit(tl->surface);
                flushed = true;
            }
            continue;
        }
        toplevel_render_one(tl);
        flushed = true;
    }
    if (flushed && dp->wl_display) wl_display_flush(dp->wl_display);
 }}

/* ------------------------------------------------------------- listeners */

static void tl_configure(void *data, struct xdg_toplevel *t, int32_t w, int32_t h,
                         struct wl_array *states)
{__unsafe { 
    (void)t;
    MwToplevel *__single tl = ((MwToplevel *__single)(data));
    /* Track the states the compositor reports (a maximize from the window
     * chrome does not go through the client's X request) and mirror them into
     * the window's _NET_WM_STATE property, which is what GDK and the
     * application read. */
    bool maximized = false, fullscreen = false;
    const uint32_t *__unsafe_indexable sdata = (const uint32_t *__unsafe_indexable)(states)->data;
    for (size_t si = 0; si + sizeof(uint32_t) <= (states)->size; si += sizeof(uint32_t)) {
        uint32_t s = sdata[si / sizeof(uint32_t)];
        if (s == XDG_TOPLEVEL_STATE_MAXIMIZED)  maximized = true;
        else if (s == XDG_TOPLEVEL_STATE_FULLSCREEN) fullscreen = true;
    }
    if (w > 0) tl->req_w = w > 32767 ? 32767 : w;
    if (h > 0) tl->req_h = h > 32767 ? 32767 : h;
    if (!tl->is_popup && tl->win &&
        (maximized != tl->maximized || fullscreen != tl->fullscreen)) {
        tl->maximized = maximized;
        tl->fullscreen = fullscreen;
        toplevel_sync_net_wm_state(tl->win->d, tl->win);
    }
    /* The window is now managed, so relay _MOTIF_WM_HINTS.  The WM may not
     * have registered the window's title yet; the helper retries briefly. */
    if (!tl->motif_functions_sent && tl->win)
        mw_apply_motif_functions(tl->win->d, tl->win);
    mw_toplevel_damage(tl);
 }}

static void tl_close(void *data, struct xdg_toplevel *t)
{__unsafe { 
    (void)t;
    MwToplevel *__single tl = ((MwToplevel *__single)((MwToplevel *)data));
    if (tl && tl->win && mw_motif_no_close(tl->win->d, tl->win->id))
        return;   /* the client disabled the close function */
    mw_toplevel_close(tl);
 }}

static void tl_configure_bounds(void *data, struct xdg_toplevel *t,
                                int32_t w, int32_t h)
{__unsafe {  (void)data; (void)t; (void)w; (void)h;  }}
static void tl_wm_capabilities(void *data, struct xdg_toplevel *t, struct wl_array *c)
{__unsafe {  (void)data; (void)t; (void)c;  }}
