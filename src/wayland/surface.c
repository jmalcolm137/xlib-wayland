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

/* Wayland protocol listener registration takes type-erased callback data. */

static int buffer_create(MwToplevel *tl, int w, int h);

/* ------------------------------------------------------------- listeners */

/* Decodes raw wl_array state words and applies xdg_toplevel configure. */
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
{
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    if (!win) return;
    if (tl->is_popup)
        xdg_surface_ack_configure(xs, serial);
    else
        tl->ack_serial = serial;
    tl->configured = true;
    if (MW_TRACE())
        fprintf(stderr, "MW: xdg configure serial=%u suggested=%dx%d keep=%dx%d%s\n",
                serial, tl->req_w, tl->req_h, win->w, win->h,
                tl->csd ? " (csd)" : "");

    if (!tl->is_popup && tl->req_w > 0 && tl->req_h > 0) {
        int want_w = tl->req_w;
        int want_h = tl->req_h - tl->tb_h;
        if (want_h < 1) want_h = 1;
        if (want_w != win->w || want_h != win->h)
            mw_window_wm_resize(win, want_w, want_h);
    }

    tl->req_w = win->w;
    tl->req_h = win->h + tl->tb_h;
    if (tl->width != tl->req_w || tl->height != tl->req_h)
        buffer_create(tl, tl->req_w, tl->req_h);
    if (tl->is_popup && !tl->repositioned) {
        tl->repositioned = true;
        mw_toplevel_reposition(tl);
    }
    mw_toplevel_damage(tl);
    mw_toplevel_render(tl);
 }

static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = xs_configure,
};

static void buf_release(void *data, struct wl_buffer *b)
{
    (void)b;
    MwBuf *__single buf = mw_wl_cb_buf(data);
    buf->busy = false;
    if (MW_TRACE()) fprintf(stderr, "MW: buffer release idx=%d\n", buf->idx);
    MwToplevel *__single tl = ((MwToplevel *__single)(buf->tl));
    if (tl && tl->dirty) {
        MwWindow *__single win = ((MwWindow *__single)(tl->win));
        Display *__single d = win ? win->d : NULL;
        if (d) mw_flush_damage_deferred(d);
    }
 }

static const struct wl_buffer_listener buffer_listener = {
    .release = buf_release,
};

/* Request one frame callback per toplevel: after a commit, and when damage has
 * to wait for the next display refresh.  Requesting it without committing is
 * valid Wayland and does not tear. */
static void mw_toplevel_request_frame(MwToplevel *tl);

static void frame_done(void *data, struct wl_callback *cb, uint32_t t)
{
    (void)t;
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    wl_callback_destroy(cb);
    tl->frame_cb = NULL;
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    if (tl->dirty && win && win->d) mw_toplevel_render(tl);
 }

static const struct wl_callback_listener frame_listener = {
    .done = frame_done,
};

static void mw_toplevel_request_frame(MwToplevel *tl)
{
    if (!tl || tl->frame_cb || !tl->surface) return;
    tl->frame_cb = wl_surface_frame(tl->surface);
    if (tl->frame_cb)
        wl_callback_add_listener(tl->frame_cb, &frame_listener, mw_wl_cb_data_toplevel(tl));
 }

/* --------------------------------------------------------------- buffers */

/* Releases the shared-memory backing store and Wayland buffer/pool handles. */
static void buf_free(MwBuf *b)
{
    if (b->buffer) { wl_buffer_destroy(b->buffer); b->buffer = NULL; }
    if (b->pool)   { wl_shm_pool_destroy(b->pool);   b->pool = NULL; }
    if (b->frame)  { mw_surface_destroy(b->frame);   b->frame = NULL; }
    if (b->fd >= 0) { close(b->fd); b->fd = -1; }
    if (b->pixels) free(b->pixels);
    _Set(b->pixels, b->size, NULL, 0);
    _Set(b->px, b->words, NULL, 0);
    b->frame_w = b->frame_h = b->frame_scale = 0;
    b->busy = false;
}
/* Copies the heap-rendered frame into the shm file the compositor reads.
 * Safe C refuses types-file declarations for mmap/munmap, so the client
 * never maps the shm fd: rendering targets allocate memory and this explicit
 * pwrite sync publishes it before attach/commit. */
static int buf_sync(MwBuf *b)
{
    if (!b || b->fd < 0 || !b->pixels || b->size == 0) return -1;
    size_t off = 0;
    while (off < b->size) {
        ssize_t n = pwrite(b->fd, b->pixels + off, b->size - off, (off_t)off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        off += (size_t)n;
    }
    return 0;
}
static void buffer_destroy(MwToplevel *tl)
{
    buf_free(&tl->bufs[0]);
    buf_free(&tl->bufs[1]);
 }

/* Allocates raw mmap shm storage and creates the Wayland buffer/pool pair. */
static int buf_alloc(MwBuf *b, MwToplevel *tl, int idx,
                     int pw, int ph, int scale)
{

    MwWindow *__single _Nullable win = tl->win;
    if (!win || !win->d) return -1;
    Display *__single d = win->d;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (pw <= 0 || ph <= 0 || pw > 32768 || ph > 32768) return -1;
    uint64_t size64 = (uint64_t)pw * 4u * (uint64_t)ph;
    if (size64 > (uint64_t)INT32_MAX) return -1;
    int stride = pw * 4;
    size_t size = (size_t)size64;

    int fd = memfd_create("motif-wl-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return -1; }
    if ((size % 4) != 0) { close(fd); return -1; }
    uint32_t *pmem = aligned_alloc(4, size);
    if (!pmem) { close(fd); return -1; }
    _Set(b->px, b->words, pmem, size / 4);
    _Set(b->pixels, b->size, (unsigned char *)pmem, size);
    memset(b->pixels, 0, b->size);
    struct wl_shm_pool *__single pool = ((struct wl_shm_pool *__single)(wl_shm_create_pool(dp->wl_shm, fd, (int32_t)size)));
    if (!pool) {
        free(b->pixels);
        _Set(b->pixels, b->size, NULL, 0);
        _Set(b->px, b->words, NULL, 0);
        close(fd);
        return -1;
    }
    struct wl_buffer *__single buf = ((struct wl_buffer *__single)(wl_shm_pool_create_buffer(pool, 0, pw, ph, stride,
                                                      WL_SHM_FORMAT_ARGB8888)));
    if (!buf) {
        wl_shm_pool_destroy(pool);
        free(b->pixels);
        _Set(b->pixels, b->size, NULL, 0);
        _Set(b->px, b->words, NULL, 0);
        close(fd);
        return -1;
    }
    b->buffer = buf;
    b->pool = pool;
    b->fd = fd;
    b->stride = stride;
    b->frame = NULL;
    b->frame_w = b->frame_h = b->frame_scale = 0;
    b->idx = idx;
    b->tl = tl;
    b->busy = false;
    wl_buffer_add_listener(buf, &buffer_listener, mw_wl_cb_data_buf(b));
    (void)scale;
    return 0;
}

/* Buffer allocation granularity.  With wp_viewporter the buffers are allocated
 * at a rounded-up size and the used area is cropped per frame, so a resize
 * inside the padding needs no new buffer at all.  Shrink when used area drops
 * below 25% of capacity so a temporary maximize does not permanently pin RAM. */
#define MW_BUF_QUANTUM 128

/* Manages growable Wayland shm buffers through raw buffer-array indexing. */
static int buffer_create(MwToplevel *tl, int w, int h)
{

    if (w <= 0 || h <= 0) return -1;
    MwWindow *__single _Nullable win = tl->win;
    if (!win || !win->d) return -1;
    Display *__single d = win->d;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->wl_shm) return -1;

    int sc = mw_display_scale(d);
    if (sc < 1) sc = 1;
    if (w > 32767 / sc || h > 32767 / sc) return -1;
    int pw = w * sc, ph = h * sc;

    bool want_crop = dp->viewporter && !mw_getenv("MW_NOVIEWPORT");
    if (!tl->viewport && want_crop && tl->surface)
        tl->viewport = wp_viewporter_get_viewport(dp->viewporter, tl->surface);
    bool crop = tl->viewport != NULL;

    MwBuf *__single b0 = &tl->bufs[0];
    MwBuf *__single b1 = &tl->bufs[1];
    bool keep = crop && b0->buffer && tl->buf_scale == sc &&
                tl->cap_w >= pw && tl->cap_h >= ph;
    if (keep && (tl->cap_w > MW_BUF_QUANTUM || tl->cap_h > MW_BUF_QUANTUM) &&
        (size_t)pw * (size_t)ph * 4 < (size_t)tl->cap_w * (size_t)tl->cap_h) {
        keep = false;
    }
    if (!keep) {
        int cw = pw, ch = ph;
        if (crop) {
            cw = (pw + MW_BUF_QUANTUM - 1) / MW_BUF_QUANTUM * MW_BUF_QUANTUM;
            ch = (ph + MW_BUF_QUANTUM - 1) / MW_BUF_QUANTUM * MW_BUF_QUANTUM;
        }
        buffer_destroy(tl);
        if (buf_alloc(b0, tl, 0, cw, ch, sc) != 0) return -1;
        if (buf_alloc(b1, tl, 1, cw, ch, sc) != 0) {
            buf_free(b0);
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
}

/* ------------------------------------------------------------- popups */

static void popup_configure(void *data, struct xdg_popup *p, int32_t x, int32_t y,
                            int32_t w, int32_t h)
{
    (void)p;
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    if (MW_TRACE())
        fprintf(stderr, "MW: popup configure placed x=%d y=%d %dx%d\n", x, y, w, h);
    if (w > 0) tl->req_w = w > 32767 ? 32767 : w;
    if (h > 0) tl->req_h = h > 32767 ? 32767 : h;
    mw_toplevel_damage(tl);
 }

static void popup_done(void *data, struct xdg_popup *p)
{
    (void)p;
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    if (!win) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: popup_done 0x%lx (dismissed)\n", win->id);
    tl->popup_dismissed = true;
    Display *__single d = win->d;
    if (d) mw_unmap_window(d, win);
    if (d) mw_pointer_drop_grab(d, win);
 }

static void popup_repositioned(void *data, struct xdg_popup *p, uint32_t token)
{  (void)data; (void)p; (void)token;  }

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
{
    return w && w->tl && w->tl->xdg_surface && !w->tl->is_popup;
 }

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
/* Resolves popup anchors through raw focus/pointer/window-tree fields. */
MwWindow *_Nullable mw_popup_anchor(MwWindow *win)
{
    if (!win || !win->override_redirect) return NULL;
    Display *__single _Nullable d = win->d;
    if (!d) return NULL;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* A menu mapped while another menu is already open is that menu's
     * submenu, and has to be a *child popup* of it.  Anchoring it to the
     * application toplevel instead makes it a sibling, and sibling popups do
     * not nest: moving the pointer into the submenu leaves the parent menu's
     * popup subtree, and the compositor dismisses the parent out from under
     * the selection. */
    MwWindow *__single _Nullable open = dp->open_menu;
    if (open && open != win && open->mapped && open->tl &&
        open->tl->is_popup && open->tl->xdg_surface &&
        !open->tl->popup_dismissed)
        return open;

    MwWindow *__single _Nullable cand = dp->ptr_toplevel;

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
 }

/* Creates xdg-shell/Wayland objects and titlebar/CSD resources for a toplevel. */
void mw_toplevel_create(MwWindow *win)
{

    if (win->tl) return;
    Display *__single _Nullable d_raw = win->d;
    if (!d_raw) return;
    Display *__single d = d_raw;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwToplevel *__single tl = ((MwToplevel *__single)(calloc(1, sizeof *tl)));
    if (!tl) return;
    tl->bufs[0].fd = -1;
    tl->bufs[1].fd = -1;
    tl->win = win;
    win->tl = tl;
    pixman_region32_init(&tl->damage);
    pixman_region32_init(&tl->buf_damage[0]);
    pixman_region32_init(&tl->buf_damage[1]);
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
    wl_surface_set_user_data(tl->surface, mw_wl_cb_data_window(win));
    tl->xdg_surface = xdg_wm_base_get_xdg_surface(dp->wm_base, tl->surface);
    if (!tl->xdg_surface) {
        wl_surface_destroy(tl->surface);
        free(tl);
        win->tl = NULL;
        return;
    }
    xdg_surface_add_listener(tl->xdg_surface, &xdg_surface_listener,
                              mw_wl_cb_data_toplevel(tl));

    if (ptl) {
        tl->is_popup = true;
        tl->parent_tl = ptl;
        win->popup_parent = ptl;   /* the menu this (sub)menu nests under */
        MwToplevel *__single _Nullable ptl_tl = ptl->tl;
        if (!ptl_tl) {
            xdg_surface_destroy(tl->xdg_surface);
            wl_surface_set_user_data(tl->surface, NULL);
            wl_surface_destroy(tl->surface);
            free(tl); win->tl = NULL;
            return;
        }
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
                                              ptl_tl->xdg_surface, tl->positioner);
        xdg_positioner_destroy(tl->positioner);
        tl->positioner = NULL;
        if (!tl->xdg_popup) {
            xdg_surface_destroy(tl->xdg_surface);
            wl_surface_set_user_data(tl->surface, NULL);
            wl_surface_destroy(tl->surface);
            free(tl); win->tl = NULL;
            return;
        }
        xdg_popup_add_listener(tl->xdg_popup, &popup_listener,
                                mw_wl_cb_data_toplevel(tl));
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
    xdg_toplevel_add_listener(tl->xdg_toplevel, &toplevel_listener,
                              mw_wl_cb_data_toplevel(tl));

    /* Report the application's identity to the compositor.  The WM_CLASS
     * instance (falling back to the class) becomes the Wayland app_id, and
     * WM_NAME the title.  Without this every window was "org.motif.wayland",
     * so a window manager such as CoW could not tell one application from
     * another -- nor dtwm's front panel from its workspace window. */
    {
        XClassHint ch = { NULL, NULL };
        char sub_id[160];
        char *__null_terminated _Nullable sub_copy = NULL;
        const char *__null_terminated app_id = "org.motif.wayland";
        if (XGetClassHint(d, win->id, &ch) && ch.res_name) {
            if (*ch.res_name)
                app_id = mw_xlib_cstr(ch.res_name);
            else if (ch.res_class && *ch.res_class)
                app_id = mw_xlib_cstr(ch.res_class);
        }
        if (ch.res_class && strcmp(mw_xlib_cstr(ch.res_class), "Dtwm") == 0) {
            if (ch.res_name && strcmp(mw_xlib_cstr(ch.res_name), "FrontPanel") == 0) {
                app_id = "FrontPanel";
            } else {
                const char *__null_terminated rn =
                    (ch.res_name && *ch.res_name) ? mw_xlib_cstr(ch.res_name) : "sub";
                snprintf(sub_id, sizeof sub_id, "FrontPanelSubpanel-%s", rn);
                for (size_t j = 0; j + 1 < sizeof sub_id && sub_id[j]; j++)
                    if (sub_id[j] == ' ' || sub_id[j] == '\t')
                        sub_id[j] = '-';
                sub_copy = mw_strdup_bounded(sub_id, sizeof sub_id);
                app_id = sub_copy ? sub_copy : "sub";
            }
        }
        char wl_str[MW_WL_STRING_MAX];
        mw_wl_string(wl_str, sizeof wl_str, app_id, false);
        xdg_toplevel_set_app_id(tl->xdg_toplevel, wl_str);
        free(tl->app_id);
        tl->app_id = mw_strdup_bounded(wl_str, sizeof wl_str);
        free(sub_copy);
        XFree(ch.res_name);
        XFree(ch.res_class);

        char *__single _Nullable name = NULL;
        const char *__null_terminated tname = "Motif";
        if (XFetchName(d, win->id, &name) && name && *name)
            tname = mw_xlib_cstr(name);
        mw_wl_string(wl_str, sizeof wl_str, tname, false);
        xdg_toplevel_set_title(tl->xdg_toplevel, wl_str);
        free(tl->title);
        tl->title = mw_strdup_bounded(wl_str, sizeof wl_str);
        if (name) XFree(name);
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
            MwWindow *__single _Nullable pw = mw_window(d, tf);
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
        memset(&sh, 0, sizeof sh);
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
            zxdg_toplevel_decoration_v1_add_listener(
                tl->deco, &mw_deco_listener, mw_wl_cb_data_toplevel(tl));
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
}

/* Tears down raw Wayland/pixman resources and unlinks the dirty-list entry. */
void mw_toplevel_destroy(MwToplevel *tl)
{

    if (!tl) return;
    if (tl->win && tl->win->d) {
        mw_input_unobserve_toplevel(tl->win->d, tl);
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(tl->win->d)));
        MwToplevel *_Nullable *pp = &dp->dirty_toplevels;
        while (*pp) {
            if (*pp == tl) { *pp = tl->dirty_next; tl->in_dirty_list = false; break; }
            MwToplevel *cur = *pp;
            pp = &cur->dirty_next;
        }
    }
    tl->frame = NULL;
    if (tl->frame_cb) { wl_callback_destroy(tl->frame_cb); tl->frame_cb = NULL; }
    buffer_destroy(tl);
    pixman_region32_fini(&tl->damage);
    pixman_region32_fini(&tl->buf_damage[0]);
    pixman_region32_fini(&tl->buf_damage[1]);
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
}

void mw_toplevel_set_size(MwToplevel *tl, int w, int h)
{
    if (!tl) return;
    tl->req_w = w;
    tl->req_h = h + tl->tb_h;
    if (w != tl->width || (h + tl->tb_h) != tl->height) {
        buffer_create(tl, w, h + tl->tb_h);
        mw_toplevel_damage(tl);
    }
 }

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
{
    Atom state = mw_intern_atom(d, "_NET_WM_STATE", True);
    MwToplevel *__single tl = ((MwToplevel *__single)(win->tl));
    if (!state || !tl) return;
    unsigned long atoms[3];
    int n = 0;
    if (tl->fullscreen)
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", True);
    if (tl->maximized) {
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", True);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", True);
    }
    XChangeProperty(d, win->id, state, XA_ATOM, 32, PropModeReplace,
                    n ? (unsigned char *)atoms : NULL, n);
 }

void mw_toplevel_set_fullscreen(Display *d, MwWindow *win, bool on)
{
    MwToplevel *__single tl = win ? ((MwToplevel *__single)(win->tl)) : NULL;
    if (!tl || tl->is_popup || win->override_redirect) return;
    if (tl->fullscreen == on) return;

    tl->fullscreen = on;
    if (tl->xdg_toplevel) {
        if (on) xdg_toplevel_set_fullscreen(tl->xdg_toplevel, NULL);
        else    xdg_toplevel_unset_fullscreen(tl->xdg_toplevel);
    }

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
 }

/* Reads raw XClientMessageEvent data.l entries for EWMH state requests. */
void mw_wm_net_wm_state(Display *d, XClientMessageEvent *cm)
{

    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, cm->window)));
    if (!win || !win->tl || win->tl->is_popup) return;
    Atom fs = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", True);
    Atom mv = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", True);
    Atom mh = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", True);
    long *__counted_by(5) cdata = mw_event_client_data_l(cm);
    long action = cdata[0];              /* 0 remove, 1 add, 2 toggle */
    for (int i = 0; i < 2; i++) {
        Atom a = (Atom)cdata[1 + i];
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
}

/* EWMH _NET_WM_MOVERESIZE: the client asks the window manager to run an
 * interactive move or resize.  A client-side-decorated Firefox drags itself
 * this way (gdk_window_begin_move_drag); we are the window manager, so turn it
 * into an xdg-shell move/resize on the toplevel, with the serial of the press
 * that started the drag. */
/* Reads raw XClientMessageEvent data.l direction and emits xdg move/resize. */
void mw_wm_moveresize(Display *d, XClientMessageEvent *cm)
{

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
    long *__counted_by(5) cdata = mw_event_client_data_l(cm);
    long direction = cdata[2];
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
                            edges[(size_t)direction]);
    } else {
        return;
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: moveresize win=0x%lx dir=%ld serial=%u\n",
                win->id, direction, serial);
    if (dp->wl_display) wl_display_flush(dp->wl_display);
}

/* Maximize has no client-side geometry of its own: xdg_toplevel_set_maximized
 * lets the compositor size the window (keeping its decorations), and its
 * configure resizes the X window.  We only track the state and mirror it. */
void mw_toplevel_set_maximized(Display *d, MwWindow *win, bool on)
{
    MwToplevel *__single tl = win ? ((MwToplevel *__single)(win->tl)) : NULL;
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
 }

/* Maps a toplevel/popup and emits the initial Wayland surface commit. */
void mw_toplevel_map(MwToplevel *tl)
{
    if (!tl) return;
    MwWindow *__single _Nullable win = tl->win;
    if (!win || !win->d) return;
    Display *__single d = win->d;
    if (MW_TRACE())
        fprintf(stderr, "MW: map id=0x%lx %dx%d override=%d csd=%d\n",
                win->id, win->w, win->h, win->override_redirect, tl->csd);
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
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        uint32_t serial = dp->last_press_serial ? dp->last_press_serial
                                                : dp->last_input_serial;
        if (tl->xdg_popup && dp->wl_seat && serial) {   /* grab: since v1 */
            xdg_popup_grab(tl->xdg_popup, dp->wl_seat, serial);
            if (MW_TRACE())
                fprintf(stderr, "MW: xdg_popup_grab 0x%lx serial=%u\n", win->id, serial);
        }
    }
    mw_toplevel_damage(tl);
    /* The xdg-shell contract: commit with no buffer first, then ack the
     * resulting configure before attaching anything.  Attaching here would
     * raise "attached a buffer before configure event". */
    wl_surface_commit(tl->surface);
    wl_display_flush(MWD(d)->wl_display);
}

void mw_toplevel_unmap(MwToplevel *tl)
{
    if (!tl) return;
    tl->mapped = false;
    tl->popup_dismissed = true;
    tl->configured = false;
    tl->dirty = false;
    struct wl_surface *__single surface = ((struct wl_surface *__single)(tl->surface));
    if (surface) {
        wl_surface_attach(surface, NULL, 0, 0);
        wl_surface_commit(surface);
    }
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    Display *__single d = win ? win->d : NULL;
    if (d) {
        MWD(d)->last_flush_ms = (uint64_t)mw_now();
        if (MWD(d)->wl_display) wl_display_flush(MWD(d)->wl_display);
    }
 }

static void toplevel_mark_dirty_list(MwToplevel *tl)
{
    tl->dirty = true;
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    Display *__single d = win ? win->d : NULL;
    if (!d) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (tl->in_dirty_list) return;
    tl->in_dirty_list = true;
    tl->dirty_next = dp->dirty_toplevels;
    dp->dirty_toplevels = tl;
 }

void mw_toplevel_damage(MwToplevel *tl)
{
    if (!tl) return;
    tl->damage_full = true;
    toplevel_mark_dirty_list(tl);
 }

/* Accumulates pixman damage in raw per-buffer damage arrays. */
void mw_toplevel_damage_rect(MwToplevel *tl, int x, int y, int w, int h)
{

    if (!tl || w <= 0 || h <= 0) return;
    if (!tl->damage_full) {
        pixman_region32_union_rect(&tl->damage, &tl->damage, x, y,
                                   (unsigned)w, (unsigned)h);
        for (int bi = 0; bi < 2; bi++)
            pixman_region32_union_rect(&tl->buf_damage[bi], &tl->buf_damage[bi],
                                       x, y, (unsigned)w, (unsigned)h);
        if (pixman_region32_n_rects(&tl->damage) > 16) {
            pixman_box32_t *__single e = ((pixman_box32_t *__single)(pixman_region32_extents(&tl->damage)));
            pixman_region32_reset(&tl->damage, e);
        }
        for (int i = 0; i < 2; i++) {
            if (pixman_region32_n_rects(&tl->buf_damage[i]) > 16) {
                pixman_box32_t *e = pixman_region32_extents(&tl->buf_damage[i]);
                pixman_region32_reset(&tl->buf_damage[i], e);
            }
        }
    }
    toplevel_mark_dirty_list(tl);
 }

/* Creates a positioner and sends/repositions the xdg popup. */
void mw_toplevel_reposition(MwToplevel *tl)
{
    if (!tl || !tl->is_popup || !tl->xdg_popup) return;
    MwWindow *__single _Nullable parent = tl->parent_tl;
    if (!parent) return;
    /* reposition is only legal on a configured, acked popup. */
    if (!tl->configured) return;
    MwToplevel *__single ptl = ((MwToplevel *__single)(parent->tl));
    if (!ptl) return;
    MwWindow *__single _Nullable win = tl->win;
    if (!win) return;
    Display *__single _Nullable d_raw = win->d;
    if (!d_raw) return;
    Display *__single d = d_raw;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int rx = 0, ry = 0, tx = 0, ty = 0;
    mw_window_origin(win, &rx, &ry);
    mw_window_origin(parent, &tx, &ty);
    int relx = rx - tx;
    int rely = ry - ty;
    if (rely < 0) rely = 0;
    struct xdg_positioner *__single pos = ((struct xdg_positioner *__single)(xdg_wm_base_create_positioner(dp->wm_base)));
    if (!pos) return;
    int pw = win->w > 0 ? win->w : 1;
    int ph = win->h > 0 ? win->h : 1;
    xdg_positioner_set_size(pos, pw, ph);
    xdg_positioner_set_anchor_rect(pos, relx, rely, 1, 1);
    xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
    xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(pos,
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y);
    if (dp->wm_base_version >= 3)
        xdg_popup_reposition(tl->xdg_popup, pos, ++tl->reposition_token);
    xdg_positioner_destroy(pos);
    if (MW_TRACE())
        fprintf(stderr, "MW: popup reposition 0x%lx rel=(%d,%d)\n", win->id, relx, rely);
}

int mw_toplevel_content_offset(MwToplevel *tl)
{
    return (tl && tl->csd && !tl->is_popup) ? tl->tb_h : 0;
 }

/* Checks WM_PROTOCOLS before closing a toplevel. */
void mw_toplevel_close(MwToplevel *tl)
{
    if (!tl) return;
    MwWindow *__single _Nullable win = tl->win;
    if (!win) return;
    Display *__single _Nullable d = win->d;
    if (!d) return;
    Atom wmproto = mw_intern_atom(d, "WM_PROTOCOLS", True);
    Atom delwin = mw_intern_atom(d, "WM_DELETE_WINDOW", True);
    MwProp *__single _Nullable p = mw_get_prop(d, win, wmproto);
    bool supports = false;
    if (p && p->format == 32 && p->data) {
        /* mw_get_prop keeps format-32 values packed as 32-bit words, while
         * Atom is a 64-bit unsigned long, so read each item out explicitly. */
        for (unsigned long i = 0; i < p->nitems && (i + 1) * 4 <= p->nbytes; i++) {
            uint32_t v = (uint32_t)p->data[i * 4] |
                         ((uint32_t)p->data[i * 4 + 1] << 8) |
                         ((uint32_t)p->data[i * 4 + 2] << 16) |
                         ((uint32_t)p->data[i * 4 + 3] << 24);
            if ((Atom)v == delwin) supports = true;
        }
    }
    if (supports)
        mw_send_client_message(d, win, wmproto, (long)delwin,
                               (long)mw_now(), 0, 0, 0);
    else
        mw_unmap_window(d, win);
 }

/* ------------------------------------------------------------- compositor */

/* Recursively composites raw window-tree/surface pixels, shapes and damage. */
static void composite_rec(MwCanvas *c, MwToplevel *tl, MwWindow *win,
                          int ox, int oy, pixman_region32_t *dmg)
{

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
        const pixman_box32_t *__bidi_indexable b =
            mw_pixman_boxes_view(&win->shape, &n);
        if (n == 0 || !b) {
            mw_canvas_restore(c);
            return;
        }
        XRectangle stack_r[16];
        bool heap_r = n > 16;
        XRectangle *__bidi_indexable r = NULL;
        if (heap_r) {
            r = malloc((size_t)n * sizeof *r);
        } else {
            _Slice(XRectangle, stack_view, stack_r, 0, sizeof stack_r / sizeof stack_r[0]);
            (void)stack_view_n;
            r = stack_view;
        }
        if (r) {
            for (int i = 0; i < n; i++) {
                const pixman_box32_t *bx = &b[(size_t)i];
                r[(size_t)i].x = (short)bx->x1;
                r[(size_t)i].y = (short)bx->y1;
                r[(size_t)i].width  = (unsigned short)(bx->x2 - bx->x1);
                r[(size_t)i].height = (unsigned short)(bx->y2 - bx->y1);
            }
            mw_canvas_clip_rects_intersect(c, r, n, ox, oy);
            if (heap_r) free(r);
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
 }

/* Composites one toplevel frame over raw raster canvas/surface pixels. */
static void toplevel_render_one(MwToplevel *tl)
{

    if (!tl || !tl->mapped) return;
    if (!tl->configured) { tl->dirty = true; return; }
    MwWindow *__single _Nullable win = tl->win;
    if (!win || !win->d || !tl->surface) return;
    Display *__single d = win->d;
    struct wl_surface *__single surface = tl->surface;

    /* The output scale can change at runtime (the window moved to another
     * monitor, or the compositor's scale changed): buffers made for the old
     * scale are too small to wrap at the new one. */
    MwBuf *__single buf0 = &tl->bufs[0];
    if (buf0->buffer && tl->buf_scale != mw_display_scale(d))
        if (buffer_create(tl, tl->width, tl->height) != 0) return;
    int w = tl->width, h = tl->height;
    int tb = tl->tb_h;

    /* Double buffering: draw into a buffer the compositor is not reading. */
    int idx = -1;
    for (int i = 0; i < 2; i++) {
        MwBuf *__single bi = &tl->bufs[i];
        if (!bi->busy && bi->buffer) { idx = i; break; }
    }
    if (idx < 0) {
        uint64_t now = (uint64_t)mw_now();
        if (tl->last_commit_ms && now - tl->last_commit_ms < 200) {
            toplevel_mark_dirty_list(tl);
            return;
        }
        idx = (tl->last_idx + 1) & 1;
        if (MW_TRACE()) fprintf(stderr, "MW: buffer REUSE (stalled) -> %d\n", idx);
        if (!tl->bufs[idx].buffer) return;
    }

    /* Cache the MwSurface wrapper on MwBuf across frames of the same size/scale. */
    int sc = mw_display_scale(d);
    MwBuf *__single buf = &tl->bufs[idx];
    if (!buf->frame || buf->frame_w != w || buf->frame_h != h ||
        buf->frame_scale != sc) {
        if (buf->frame) mw_surface_destroy(buf->frame);
        if (!buf->pixels) return;
        buf->frame = mw_surface_create_for_data_scaled(
            buf->px, buf->words, w, h, buf->stride, sc);
        buf->frame_w = w;
        buf->frame_h = h;
        buf->frame_scale = sc;
        tl->damage_full = true;
    }
    tl->frame = buf->frame;
    if (!tl->frame) return;
    MwSurface *__single frame = tl->frame;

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
        pixman_region32_reset(&tl->buf_damage[1 - idx], &full_box);
        tl->damage_full = false;
    } else {
        pixman_region32_copy(&render_dmg, &tl->buf_damage[idx]);
        pixman_region32_intersect_rect(&render_dmg, &render_dmg, 0, 0,
                                       (unsigned)w, (unsigned)h);
        pixman_region32_copy(&submit_dmg, &tl->damage);
        pixman_region32_intersect_rect(&submit_dmg, &submit_dmg, 0, 0,
                                       (unsigned)w, (unsigned)h);
    }
    pixman_region32_clear(&tl->buf_damage[idx]);
    pixman_region32_clear(&tl->damage);

    uint32_t bg;
    if (win->depth >= 32)
        bg = win->have_background
                 ? (uint32_t)win->background_pixel
                 : 0x00000000u;
    else
        bg = 0xff000000u | (uint32_t)(win->background_pixel & 0xffffff);

    int nd = 0;
    const pixman_box32_t *__bidi_indexable db =
        mw_pixman_boxes_view(&render_dmg, &nd);
    if (full) {
        mw_surface_clear(frame, bg);
        MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(frame, NULL, 0, 0, 0)));
        if (c) {
            composite_rec(c, tl, win, 0, tb, NULL);
            mw_canvas_end(c);
        }
    } else if (nd > 0 && db) {
        XRectangle stack_r[16];
        bool heap_r = nd > 16;
        XRectangle *__bidi_indexable r = NULL;
        if (heap_r) {
            r = malloc((size_t)nd * sizeof *r);
        } else {
            _Slice(XRectangle, stack_view, stack_r, 0, sizeof stack_r / sizeof stack_r[0]);
            (void)stack_view_n;
            r = stack_view;
        }
        if (r) {
            for (int i = 0; i < nd; i++) {
                const pixman_box32_t *di = &db[(size_t)i];
                r[(size_t)i].x = (short)di->x1;
                r[(size_t)i].y = (short)di->y1;
                r[(size_t)i].width  = (unsigned short)(di->x2 - di->x1);
                r[(size_t)i].height = (unsigned short)(di->y2 - di->y1);
            }
            MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(frame, r, nd, 0, 0)));
            if (c) {
                mw_set_operator(c, GXcopy);
                mw_set_source_argb(c, bg);
                mw_paint(c);
                composite_rec(c, tl, win, 0, tb, &render_dmg);
                mw_canvas_end(c);
            }
            if (heap_r) free(r);
        }
    }

    /* An active over-the-spot XIM preedit is painted on top of the composited
     * client content, so it is redrawn on every repaint (xim.c). */
    mw_xim_overlay(d, tl);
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
        char *__null_terminated _Nullable dir_copy = NULL;
        const char *__null_terminated _Nullable dir =
            mw_secure_getenv("MW_DUMP_DIR");
        if (!dir || !*dir) {
            if (mw_runtime_dir(rdir, sizeof rdir))
                dir_copy = mw_strdup_bounded(rdir, sizeof rdir);
            dir = dir_copy;
        }
        if (dir && *dir) {
            char p[256];
            int seq = atomic_fetch_add_explicit(&dump_n, 1, memory_order_relaxed);
            int wlen = snprintf(p, sizeof p, "%s/mwroll-%02d.png", dir, seq % 16);
            if (wlen > 0 && (size_t)wlen < sizeof p) {
                char *__null_terminated _Nullable path =
                    mw_strdup_bounded(p, sizeof p);
                if (path) {
                    mw_surface_write_png(frame, path);
                    free(path);
                }
            }
        }
        free(dir_copy);
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: render 0x%lx %dx%d buf=%d full=%d\n",
                win->id, w, h, idx, full);

    mw_toplevel_request_frame(tl);
    if (tl->ack_serial && tl->xdg_surface) {
        if (MW_TRACE())
            fprintf(stderr, "MW: ack_configure xs=%p serial=%u win=0x%lx\n",
                    (void *)tl->xdg_surface, tl->ack_serial,
                    (unsigned long)win->id);
        xdg_surface_ack_configure(tl->xdg_surface, tl->ack_serial);
        tl->ack_serial = 0;
    }

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    uint32_t sv = dp->wl_compositor_version;
    if (sv >= 3) wl_surface_set_buffer_scale(surface, sc);
    mw_surface_flush(frame);
    if (buf_sync(buf) != 0 && MW_TRACE())
        fprintf(stderr, "MW: buffer sync failed for 0x%lx\n", win->id);
    wl_surface_attach(surface, buf->buffer, 0, 0);
    int ns = 0;
    const pixman_box32_t *__bidi_indexable sb =
        mw_pixman_boxes_view(&submit_dmg, &ns);
    if (ns == 0 || !sb) {
        if (sv >= 4) wl_surface_damage_buffer(surface, 0, 0, w * sc, h * sc);
        else         wl_surface_damage(surface, 0, 0, w, h);
    } else {
        for (int i = 0; i < ns; i++) {
            const pixman_box32_t *si = &sb[(size_t)i];
            int dx = si->x1, dy = si->y1;
            int dw = si->x2 - si->x1, dh = si->y2 - si->y1;
            if (sv >= 4) wl_surface_damage_buffer(surface, dx * sc, dy * sc,
                                                  dw * sc, dh * sc);
            else         wl_surface_damage(surface, dx, dy, dw, dh);
        }
    }
    wl_surface_commit(tl->surface);

    pixman_region32_fini(&render_dmg);
    pixman_region32_fini(&submit_dmg);

    uint64_t now = (uint64_t)mw_now();
    tl->bufs[idx].busy = true;
    tl->last_idx = idx;
    tl->last_commit_ms = now;
    tl->last_flush_ms = now;
    tl->dirty = false;
    tl->frame = NULL;

    MWD(d)->last_flush_ms = now;
}

/* Renders toplevel frames through the raster canvas backend. */
void mw_toplevel_render(MwToplevel *tl)
{

    if (!tl || !tl->win) return;
    toplevel_render_one(tl);
    Display *__single d = tl->win->d;
    if (d && MWD(d)->wl_display) wl_display_flush(MWD(d)->wl_display);
 }

/* Uploads raw damage/frame pixels to the Wayland shm buffer. */
void mw_flush_damage(Display *d)
{

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    bool flushed = false;
    for (MwToplevel *__single tl = ((MwToplevel *__single)(dp->dirty_toplevels)); tl; tl = tl->dirty_next) {
        if (tl->dirty) {
            toplevel_render_one(tl);
            flushed = true;
        }
    }
    if (flushed && dp->wl_display) wl_display_flush(dp->wl_display);
 }

/* Schedules/deduplicates raw damage flushes for a display. */
void mw_flush_damage_deferred(Display *d)
{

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
 }

/* ------------------------------------------------------------- listeners */

static void tl_configure(void *data, struct xdg_toplevel *t, int32_t w, int32_t h,
                         struct wl_array *states)
{

    (void)t;
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    if (!tl) return;
    /* Track the states the compositor reports (a maximize from the window
     * chrome does not go through the client's X request) and mirror them into
     * the window's _NET_WM_STATE property, which is what GDK and the
     * application read. */
    bool maximized = false, fullscreen = false;
    if (states && states->data && states->size) {
        unsigned char statebuf[64];
        size_t take = states->size;
        if (take > sizeof statebuf) take = sizeof statebuf;
        const unsigned char *__bidi_indexable sp =
            mw_xlib_text_bytes(states->data, (unsigned long)take);
        memcpy(statebuf, sp, take);
        for (size_t si = 0; si + sizeof(uint32_t) <= take;
             si += sizeof(uint32_t)) {
            uint32_t s = 0;
            memcpy(&s, statebuf + si, sizeof s);
            if (s == XDG_TOPLEVEL_STATE_MAXIMIZED)  maximized = true;
            else if (s == XDG_TOPLEVEL_STATE_FULLSCREEN) fullscreen = true;
        }
    }
    if (w > 0) tl->req_w = w > 32767 ? 32767 : w;
    if (h > 0) tl->req_h = h > 32767 ? 32767 : h;
    MwWindow *__single _Nullable win = tl->win;
    if (!tl->is_popup && win &&
        (maximized != tl->maximized || fullscreen != tl->fullscreen)) {
        tl->maximized = maximized;
        tl->fullscreen = fullscreen;
        if (win->d)
            toplevel_sync_net_wm_state(win->d, win);
    }
    /* The window is now managed, so relay _MOTIF_WM_HINTS.  The WM may not
     * have registered the window's title yet; the helper retries briefly. */
    if (!tl->motif_functions_sent && win && win->d)
        mw_apply_motif_functions(win->d, win);
    mw_toplevel_damage(tl);
}

static void tl_close(void *data, struct xdg_toplevel *t)
{
    (void)t;
    MwToplevel *__single tl = mw_wl_cb_toplevel(data);
    MwWindow *__single win = ((MwWindow *__single)(tl->win));
    Display *__single d = win ? win->d : NULL;
    if (tl && win && d && mw_motif_no_close(d, win->id))
        return;
    mw_toplevel_close(tl);
 }

static void tl_configure_bounds(void *data, struct xdg_toplevel *t,
                                int32_t w, int32_t h)
{  (void)data; (void)t; (void)w; (void)h;  }
static void tl_wm_capabilities(void *data, struct xdg_toplevel *t, struct wl_array *c)
{  (void)data; (void)t; (void)c;  }
