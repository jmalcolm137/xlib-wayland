#define _GNU_SOURCE
/* xdnd.c — bridge the XDND drag-and-drop protocol to the Wayland data device.
 *
 * XDND in one paragraph: a drag source owns the `XdndSelection` selection and
 * sends `XdndEnter` / `XdndPosition` / `XdndDrop` ClientMessages to the drop
 * site (a window advertising `XdndAware`); the site answers `XdndStatus`, pulls
 * the data from `XdndSelection` with XConvertSelection after the drop, and then
 * sends `XdndFinished` back to the source.
 *
 * None of that crosses between shim processes -- each is its own X server -- so
 * this mirrors the Motif bridge (dnd.c): the compositor routes the drag over
 * Wayland and this file speaks XDND to the X client in each process.  As the X
 * side, the shim is the XDND *source* to its own X clients: it presents the
 * Wayland offer as a synthetic XDND source window (`XdndTypeList` /
 * `XdndActionList`), drives Enter/Position/Drop, and serves `XdndSelection`
 * converts from the offer's bytes.  The X client replies Status/Finished.
 */
#include "mw_safe.h"
#include "internal.h"

#include <X11/Xatom.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#define XDND_VERSION 5

static int xdnd_trace(void)
{
    return MW_TRACE();
 }
#define TR(...) do { if (xdnd_trace()) fprintf(stderr, "MWXDND: " __VA_ARGS__); } while (0)

/* ----------------------------------------------------------------- atoms */

static Atom a_aware(Display *d)      {  return mw_intern_atom(d, "XdndAware", False);  }
static Atom a_sel(Display *d)        {  return mw_intern_atom(d, "XdndSelection", False);  }
static Atom a_typelist(Display *d)   {  return mw_intern_atom(d, "XdndTypeList", False);  }
static Atom a_actionlist(Display *d) {  return mw_intern_atom(d, "XdndActionList", False);  }
static Atom a_enter(Display *d)      {  return mw_intern_atom(d, "XdndEnter", False);  }
static Atom a_leave(Display *d)      {  return mw_intern_atom(d, "XdndLeave", False);  }
static Atom a_position(Display *d)   {  return mw_intern_atom(d, "XdndPosition", False);  }
static Atom a_drop(Display *d)       {  return mw_intern_atom(d, "XdndDrop", False);  }
static Atom a_status(Display *d)     {  return mw_intern_atom(d, "XdndStatus", False);  }
static Atom a_finished(Display *d)   {  return mw_intern_atom(d, "XdndFinished", False);  }
static Atom a_copy(Display *d)       {  return mw_intern_atom(d, "XdndActionCopy", False);  }
static Atom a_move(Display *d)       {  return mw_intern_atom(d, "XdndActionMove", False);  }
static Atom a_targets(Display *d)    {  return mw_intern_atom(d, "TARGETS", False);  }

Atom mw_xdnd_selection(Display *d) {  return a_sel(d);  }

/* -------------------------------------------------------------- life cycle */

void mw_xdnd_init(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(calloc(1, sizeof *x)));
    if (!x) return;
    x->d = d;
    MWD(d)->xdnd = x;
 }

void mw_xdnd_fini(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x) return;
    /* x->src is not destroyed here: XCloseDisplay has already freed every
     * window, and a lookup would return the freed one. */
    if (x->mimes)
        for (int i = 0; i < x->nmimes; i++) free(x->mimes[i]);
    free(x->mimes);
    free(x->drop_data);
    free(x);
    MWD(d)->xdnd = NULL;
 }

bool mw_xdnd_owns_window(Display *d, Window w)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    return x && w != None && w == x->src;
 }

/* X property format-32 values are returned as an array of longs; XDND only
 * uses the low 32 bits of each argument, matching the wire format. */
__unsafe static unsigned long xdnd_prop_long_at(const unsigned char *data,
                                                unsigned long i)
{
    unsigned long v = 0;
    mw_memcpy(&v, ((const unsigned char *__unsafe_indexable)data) +
                  (size_t)i * sizeof(long), 4);
    return v;
}

/* The XdndAware property holds the protocol version the window supports. */
bool mw_xdnd_aware(Display *d, Window win)
{
    if (win == None) return false;
    unsigned long n = 0;
    unsigned char *_Nullable data = mw_prop_get(d, win, a_aware(d), XA_ATOM, 32, &n);
    if (!data) return false;
    bool ok = n >= 1 && xdnd_prop_long_at(data, 0) >= 3;
    free(data);
    return ok;
 }

static void ensure_src(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || x->src != None) return;
    x->src = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
 }

/* ------------------------------------------------------------- messages */

/* XEvent is an untagged union and XSendEvent reads the client-message member;
 * assembling and sending the union stays in this audited ABI boundary. */
__unsafe static void send_msg(Display *d, Window win, Atom msg,
                              long l0, long l1, long l2, long l3, long l4)
{
    XClientMessageEvent cm;
    mw_memset(&cm, 0, sizeof cm);
    cm.type = ClientMessage;
    cm.display = d;
    cm.window = win;
    cm.message_type = msg;
    cm.format = 32;
    cm.data.l[0] = l0; cm.data.l[1] = l1; cm.data.l[2] = l2;
    cm.data.l[3] = l3; cm.data.l[4] = l4;
    XSendEvent(d, win, False, 0, (XEvent *)&cm);
}

/* Root coordinates of the pointer over the toplevel the drag is on. */
static void root_xy(Display *d, double sx, double sy, int *rx, int *ry)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    *rx = (int)(sx + 0.5);
    *ry = (int)(sy + 0.5);
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dp->drag_window)));
    if (!w) return;
    int ox = 0, oy = 0;
    mw_window_origin(w, &ox, &oy);
    int off = w->tl ? mw_toplevel_content_offset(w->tl) : 0;
    *rx = ox + (int)(sx + 0.5);
    *ry = oy + (int)(sy + 0.5) - off;
 }

static void send_position(Display *d, MwXdnd *x)
{
    send_msg(d, x->target, a_position(d), (long)x->src, 0,
             (long)(((x->root_x & 0xffff) << 16) | (x->root_y & 0xffff)),
             (long)mw_now(), (long)x->action);
 }

/* MwWlOffer is shared with the still-unconverted clipboard bridge, so its MIME
 * pointer array stays an unchecked field there; validate indices here. */
__unsafe static const char *__null_terminated _Nullable
xdnd_offer_mime(const MwWlOffer *o, int i)
{
    if (!o || !o->mimes || i < 0 || i >= o->nmimes) return NULL;
    char *p = ((char * *__unsafe_indexable)(o->mimes))[i];
    if (!p) return NULL;
    return __unsafe_forge_null_terminated(const char *, p);
}

/* Advertise every offered MIME as an XDND target, plus the text aliases. */
static void set_type_list(Display *d, MwXdnd *x, MwWlOffer *o)
{
    long list[64];
    int n = 0;
    for (int i = 0; i < o->nmimes && n < 60; i++) {
        const char *__null_terminated _Nullable m = xdnd_offer_mime(o, i);
        if (m) list[n++] = (long)mw_intern_atom(d, m, False);
    }
    if (o->mime) {
        if (n < 63) list[n++] = (long)mw_intern_atom(d, "UTF8_STRING", False);
        if (n < 63) list[n++] = (long)XA_STRING;
        if (n < 63) list[n++] = (long)mw_intern_atom(d, "TEXT", False);
    }
    XChangeProperty(d, x->src, a_typelist(d), XA_ATOM, 32, PropModeReplace,
                    (const unsigned char *)list, n);
    Atom acts[2] = { a_copy(d), a_move(d) };
    XChangeProperty(d, x->src, a_actionlist(d), XA_ATOM, 32, PropModeReplace,
                    (const unsigned char *)acts, 2);
 }

/* ---------------------------------------------------- target side (Wayland) */

void mw_xdnd_wl_enter(Display *d, struct wl_surface *s, double sx, double sy)
{
    (void)s;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXdnd *__single x = ((MwXdnd *__single)(dp->xdnd));
    if (!x) return;
    Window tgt = dp->drag_window;
    MwWlOffer *__single o = ((MwWlOffer *__single)(dp->drag_offer));
    if (tgt == None || !o) return;
    if (!mw_xdnd_aware(d, tgt)) return;

    ensure_src(d);
    set_type_list(d, x, o);
    XSetSelectionOwner(d, a_sel(d), x->src, CurrentTime);

    if (x->mimes)
        for (int i = 0; i < x->nmimes; i++) free(x->mimes[i]);
    free(x->mimes);
    x->mimes = NULL, x->nmimes = 0;
    int ncap = o->nmimes > 0 ? o->nmimes : 1;
    char *__null_terminated *__bidi_indexable mimes = calloc((size_t)ncap, sizeof *mimes);
    if (mimes) {
        int n = 0;
        for (int i = 0; i < o->nmimes; i++) {
            const char *__null_terminated _Nullable m = xdnd_offer_mime(o, i);
            if (!m) break;
            mimes[n] = strdup(m);
            if (!mimes[n]) break;
            n++;
        }
        if (n == o->nmimes) {
            x->mimes = mimes, x->nmimes = n;
        } else {
            for (int j = 0; j < n; j++) free(mimes[j]);
            free(mimes);
        }
    }
    free(x->drop_data);
    x->drop_data = NULL;
    x->drop_len = 0;
    x->drop_ready = false;

    x->target = tgt;
    x->action = a_copy(d);
    root_xy(d, sx, sy, &x->root_x, &x->root_y);

    long t0 = 0, t1 = 0, t2 = 0;
    const char *__null_terminated _Nullable m0 = xdnd_offer_mime(o, 0);
    const char *__null_terminated _Nullable m1 = xdnd_offer_mime(o, 1);
    const char *__null_terminated _Nullable m2 = xdnd_offer_mime(o, 2);
    if (m0) t0 = (long)mw_intern_atom(d, m0, False);
    if (m1) t1 = (long)mw_intern_atom(d, m1, False);
    if (m2) t2 = (long)mw_intern_atom(d, m2, False);
    long more = o->nmimes > 3 ? 1 : 0;
    send_msg(d, tgt, a_enter(d), (long)x->src,
             (long)((XDND_VERSION << 24) | more), t0, t1, t2);
    send_position(d, x);

    x->entered = true;
    x->active = true;
    x->dropped = false;
    TR("enter tgt=0x%lx src=0x%lx root=%d,%d mimes=%d\n",
       (unsigned long)tgt, (unsigned long)x->src, x->root_x, x->root_y, o->nmimes);
 }

void mw_xdnd_wl_motion(Display *d, double sx, double sy)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || !x->active || x->dropped) return;
    root_xy(d, sx, sy, &x->root_x, &x->root_y);
    send_position(d, x);
 }

void mw_xdnd_wl_leave(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || !x->active) return;
    if (x->entered && !x->dropped && x->target != None)
        send_msg(d, x->target, a_leave(d), (long)x->src, 0, 0, 0, 0);
    x->active = false;
    x->entered = false;
    x->dropped = false;
 }

void mw_xdnd_wl_drop(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || !x->active || x->target == None) return;
    send_msg(d, x->target, a_drop(d), (long)x->src, 0, (long)mw_now(), 0, 0);
    x->dropped = true;
    TR("drop tgt=0x%lx\n", (unsigned long)x->target);
    /* The target now converts XdndSelection; the bytes were stashed when the
     * Wayland drop arrived (mw_xdnd_store_drop) and are served from there. */
 }

/* The dropped bytes have arrived (fetched before the Wayland offer is torn down
 * with the drag); stash them and only then tell the target it may drop, so its
 * XdndSelection convert finds them ready. */
void mw_xdnd_store_drop(Display *d,
                        const unsigned char *__counted_by_or_null(len) _Nullable data,
                        size_t len)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x) return;
    free(x->drop_data);
    x->drop_data = NULL;
    x->drop_len = 0;
    if (data && len) {
        x->drop_data = malloc(len);
        if (x->drop_data) {
            memcpy(x->drop_data, data, len);
            x->drop_len = len;
        }
    }
    x->drop_ready = true;
    TR("stored drop %zu bytes mimes=%d\n", len, x->nmimes);
    mw_xdnd_wl_drop(d);
 }

/* ------------------------------------------------------- XdndSelection serve */

/* XEvent is an untagged union; constructing the SelectionNotify member and
 * publishing it as the union is the audited event-assembly boundary. */
__unsafe static void post_notify(Display *d, Window requestor, Atom selection, Atom target,
                                 Atom property, Time time)
{
    XSelectionEvent se;
    mw_memset(&se, 0, sizeof se);
    se.type = SelectionNotify;
    se.display = d;
    se.requestor = requestor;
    se.selection = selection;
    se.target = target;
    se.property = property;
    se.time = time;
    mw_put_event(d, (XEvent *)&se);
}

bool mw_xdnd_xconvert(Display *d, Atom selection, Atom target, Atom property,
                      Window requestor, Time time)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (selection != a_sel(d)) return false;
    MwXdnd *__single x = ((MwXdnd *__single)(dp->xdnd));
    if (!x) return false;

    Atom prop = property == None ? target : property;

    if (target == a_targets(d)) {
        long list[64];
        int n = 0;
        if (x->mimes)
            for (int i = 0; i < x->nmimes && n < 60; i++) {
                const char *__null_terminated m = x->mimes[i];
                if (m) list[n++] = (long)mw_intern_atom(d, m, False);
            }
        XChangeProperty(d, requestor, prop, XA_ATOM, 32, PropModeReplace,
                        (const unsigned char *)list, n);
        post_notify(d, requestor, selection, target, prop, time);
        return true;
    }

    if (!x->drop_ready || !x->drop_data) return false;
    XChangeProperty(d, requestor, prop, target, 8, PropModeReplace,
                    x->drop_data, (int)x->drop_len);
    post_notify(d, requestor, selection, target, prop, time);
    TR("xconvert served %zu bytes type=%lu\n", x->drop_len, (unsigned long)target);
    return true;
 }

/* --------------------------------------------------- target -> source msgs */

bool mw_xdnd_client_message(Display *d, XClientMessageEvent *cm)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || cm->window != x->src) return false;

    if (cm->message_type == a_status(d)) {
        TR("status accepted=%ld\n", cm->data.l[1] & 1);
        return true;
    }
    if (cm->message_type == a_finished(d)) {
        TR("finished\n");
        x->active = false;
        x->entered = false;
        x->dropped = false;
        return true;
    }
    return true;   /* any other message for our source window is ours to swallow */
 }

/* ------------------------------------------- source side (X drag -> Wayland) */

void mw_xdnd_source_done(Display *d)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x) return;
    x->drag_started = false;
    x->x_src = None;
 }

static void xdnd_start_wayland_drag(Display *d,
                                    const Atom *__counted_by(nt) targets, int nt)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXdnd *__single x = ((MwXdnd *__single)(dp->xdnd));
    if (!x || x->drag_started) return;
    if (!dp->data_device || !dp->dnd_mgr || !dp->wl_seat) return;

    MwWindow *__single sw = ((MwWindow *__single)(mw_window(d, x->x_src)));
    while (sw && !sw->tl) sw = sw->parent;
    if (!sw || !sw->tl || !sw->tl->surface) { TR("no source surface\n"); return; }

    struct wl_data_source *__single src = ((struct wl_data_source *__single)(mw_clipboard_make_source(d, a_sel(d))));
    if (!src) return;

    int offered = 0;
    for (int i = 0; i < nt; i++) {
        const char *__null_terminated _Nullable nm = mw_atom_name(d, targets[i]);
        if (!nm) continue;
        if (strcmp(nm, "TARGETS") != 0 && strcmp(nm, "SAVE_TARGETS") != 0) {
            wl_data_source_offer(src, nm);
            offered++;
        }
    }
    if (!offered) {
        TR("no targets to offer\n");
        mw_clipboard_free_source(d, src);    /* it would never be used */
        return;
    }

    if (wl_data_source_get_version(src) >= 3)   /* set_actions: v3 */
        wl_data_source_set_actions(src,
            WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
            WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
    x->drag_started = true;
    wl_data_device_start_drag(dp->data_device, src, sw->tl->surface, NULL,
                              dp->last_press_serial);
    wl_display_flush(dp->wl_display);
    TR("started Wayland drag src=0x%lx offered=%d serial=%u\n",
       (unsigned long)x->x_src, offered, dp->last_press_serial);
 }

void mw_xdnd_selection_changed(Display *d, Atom selection, Window owner)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || selection != a_sel(d)) return;
    if (owner == None) {
        x->x_src = None;
        x->q_pending = false;
        x->drag_started = false;
        return;
    }
    if (x->drag_started || x->q_pending) return;
    x->x_src = owner;
    /* GDK sets XdndTypeList only when it sends XdndEnter, which it cannot do
     * for a target in another process; ask it for its target list instead. */
    x->q_prop = mw_intern_atom(d, "MW_XDND_TARGETS", False);
    x->q_pending = true;
    TR("XdndSelection owner=0x%lx -> query TARGETS\n", (unsigned long)owner);
    XConvertSelection(d, a_sel(d), a_targets(d), x->q_prop, mw_clip_window(d),
                      CurrentTime);
 }

bool mw_xdnd_notify(Display *d, XSelectionEvent *se)
{
    MwXdnd *__single x = ((MwXdnd *__single)(MWD(d)->xdnd));
    if (!x || !x->q_pending) return false;
    if (se->selection != a_sel(d) || se->requestor != mw_clip_window(d))
        return false;
    if (se->property != x->q_prop && se->property != None)
        return false;
    x->q_pending = false;
    if (se->property == None) return true;

    Atom type; int fmt; unsigned long n, ba;
    unsigned char *__single _Nullable data = NULL;
    XGetWindowProperty(d, se->requestor, se->property, 0, 0x7fffffff, True,
                       XA_ATOM, &type, &fmt, &n, &ba, &data);
    if (data && fmt != 32) { free(data); data = NULL; }
    if (data && n > 0 && n <= (unsigned long)INT_MAX) {
        int nt = (int)n;
        Atom *__bidi_indexable targets = malloc((size_t)nt * sizeof *targets);
        if (targets) {
            for (int i = 0; i < nt; i++)
                targets[i] = (Atom)xdnd_prop_long_at(data, (unsigned long)i);
            xdnd_start_wayland_drag(d, targets, nt);
            free(targets);
        }
    }
    free(data);
    return true;
 }
