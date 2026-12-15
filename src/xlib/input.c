/* input.c — wl_seat keyboard/pointer → X events, focus and grabs. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"
#include <X11/Xproto.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/file.h>

/* ------------------------------------------------------------- utilities */


MwWindow *mw_input_window_for_surface(Display *d, struct wl_surface *s)
{__unsafe { 
    if (!s) return NULL;
    MwWindow *__single w = ((MwWindow *__single)(wl_surface_get_user_data(s)));
    if (w && w->d == d && w->tl && w->tl->surface == s)
        return w;
    return NULL;
 }}

/* The core state of the keyboard: all eight modifiers (Lock, Num Lock and
 * AltGr included, which X clients see in event state) and the group. */
unsigned int mw_input_current_mods(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return dp->xkb_state ? mw_core_state(d, dp->xkb_state) : 0;
 }}

#define MW_MOTION_MASKS (PointerMotionMask | ButtonMotionMask | \
                         Button1MotionMask | Button2MotionMask | \
                         Button3MotionMask | Button4MotionMask | Button5MotionMask)

/* X event propagation: starting at `from`, the first window up the tree that
 * selected the event (`mask`; for motion, any motion mask that applies to
 * `state`), unless a window on the way lists it in its do_not_propagate_mask.
 * *subwindow is the child of that window on the path (None when it is `from`
 * itself).  NULL when nobody selected it. */
MwWindow *mw_propagate(MwWindow *from, long mask, unsigned int state,
                       Window *subwindow)
{__unsafe { 
    Window child = None;
    for (MwWindow *__single w = ((MwWindow *__single)(from)); w; child = w->id, w = w->parent) {
        bool sel = (mask & MW_MOTION_MASKS)
                   ? mw_motion_selected(w->event_mask, state)
                   : (w->event_mask & mask) != 0;
        if (sel) {
            if (subwindow) *subwindow = child;
            return w;
        }
        if (w->do_not_propagate_mask & mask) break;
    }
    if (subwindow) *subwindow = None;
    return NULL;
 }}

/* Offset of a window's content origin from its top-level surface origin.
 * Wayland gives pointer coordinates relative to the surface, so event
 * coordinates must be computed against this, not the fake X root position
 * (which for a menu or a geometrically placed window is non-zero). */
void mw_input_origin_rel(MwWindow *w, int *ox, int *oy)
{__unsafe { 
    int x = 0, y = 0;
    for (MwWindow *__single n = ((MwWindow *__single)(w)); n && !n->tl; n = n->parent) { x += n->x; y += n->y; }
    *ox = x; *oy = y;
 }}

#define MW_NO_XI2 1

static void pt_event(Display *d, MwWindow *w, XEvent *ev, int type,
                     int rx, int ry, unsigned int state, int detail,
                     int mode, int kind)
{__unsafe { 
    int wx, wy;
    mw_input_origin_rel(w, &wx, &wy);
    mw_memset(ev, 0, sizeof *ev);
    ev->xany.type = type;
    ev->xany.display = d;
    ev->xany.serial = MWD(d)->serial++;
    ev->xany.send_event = False;
    ev->xbutton.root = MWSCR(d)->root;
    ev->xbutton.subwindow = None;
    ev->xbutton.time = mw_now();
    ev->xbutton.x = rx - wx;
    ev->xbutton.y = ry - wy;
    /* x_root/y_root must be *screen* (root-relative) coordinates, not
     * coordinates within the toplevel.  Motif's _XmGetPointVisibility()
     * translates the widget's position to root coordinates and checks that the
     * event lands inside it, so a release whose x_root misses by the window's
     * own origin is treated as "outside the widget" and the gadget's activate
     * callback is never called: dialog buttons armed but did nothing, which is
     * exactly what NEdit's File -> Exit dialog did.  NEdit positions its
     * dialogs with XtNx/XtNy (centred on the pointer), so the missing offset
     * was hundreds of pixels. */
    {
        int ax, ay;
        mw_window_origin(w, &ax, &ay);
        ev->xbutton.x_root = ax + ev->xbutton.x;
        ev->xbutton.y_root = ay + ev->xbutton.y;
    }
    ev->xbutton.state = state;
    ev->xbutton.button = (unsigned int)detail;
    ev->xbutton.same_screen = True;
    if (type == EnterNotify || type == LeaveNotify) {
        /* XCrossingEvent's same_screen/focus/state follow a different layout
         * from XButtonEvent's: fill them through the right member. */
        /* focus: the event window is the focus window or inside it. */
        MwWindow *__single f = ((MwWindow *__single)(MWD(d)->kbd_focus));
        bool in_focus = false;
        for (MwWindow *__single a = ((MwWindow *__single)(w)); f && a; a = a->parent)
            if (a == f) { in_focus = true; break; }
        ev->xcrossing.same_screen = True;
        ev->xcrossing.focus = in_focus;
        ev->xcrossing.state = state;
    }

    /* Mirror the event as XInput2 for windows that selected it (the XI mask is
     * independent of the core event mask).  4/5 = ButtonPress/Release,
     * 6 = Motion, 7/8 = Enter/Leave. */
    {
        int xi = 0, cross = 0;
        switch (type) {
        case MotionNotify:  xi = 6; break;
        case ButtonPress:   xi = 4; break;
        case ButtonRelease: xi = 5; break;
        case EnterNotify:   xi = 7; cross = 1; break;
        case LeaveNotify:   xi = 8; cross = 1; break;
        default: break;
        }
        /* kind == MW_NO_XI2: the caller mirrors XI2 itself (or not at
         * all, for a virtual crossing). */
        if (xi && kind != MW_NO_XI2) {
            if (cross)
                mw_xi2_crossing(d, w->id, xi, mode, detail, 2, 2, 0,
                                ev->xbutton.x, ev->xbutton.y, ev->xbutton.time);
            else
                mw_xi2_event(d, w->id, xi, detail, 2, 2,
                             ev->xbutton.x, ev->xbutton.y, ev->xbutton.time);
        }
    }
    (void)mode;
 }}

static MwToplevel *win_toplevel(MwWindow *w);

/* ----------------------------------------------------------- pointer */

/* Pointer position expressed in the coordinate space of the toplevel that
 * owns `w`.  A crossing event must carry coordinates relative to the window
 * it is delivered to, but the pointer's stored position (ptr_surf_x/y) is
 * relative to the current toplevel -- which is a *different* one whenever a
 * grab leaves a menu for the window that grabbed, or a menu leaves for its
 * submenu (a separate popup).  Reusing the current toplevel's coordinates put
 * the leave at bogus positions (e.g. x=216 for a pointer actually at the
 * menu's right edge, x=413); GTK feeds those to its submenu-navigation and
 * scrolling logic, which then mis-handles the menu.  Convert via the screen
 * position so pt_event() recovers the correct window- and root-relative x/y. */
static void ptr_in_win_space(Display *d, MwWindow *w, int *x, int *y)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int sx = dp->ptr_surf_x, sy = dp->ptr_surf_y;
    if (dp->ptr_toplevel) {
        int ox, oy;
        int off = dp->ptr_toplevel->tl
                      ? mw_toplevel_content_offset(dp->ptr_toplevel->tl) : 0;
        mw_window_origin(dp->ptr_toplevel, &ox, &oy);
        sx = ox + dp->ptr_surf_x;
        sy = oy + dp->ptr_surf_y - off;
    }
    int wx, wy, rx, ry;
    mw_window_origin(w, &wx, &wy);
    mw_input_origin_rel(w, &rx, &ry);
    *x = sx - wx + rx;
    *y = sy - wy + ry;
 }}

/* Nesting depth of a window's popup chain (1 for an ordinary toplevel).  Used
 * to pick the deepest popup in a compositor enter burst. */
static int win_depth(MwWindow *w)
{__unsafe { 
    int n = 0;
    MwToplevel *__single tl = (w && w->tl) ? w->tl : NULL;
    while (tl) {
        n++;
        tl = (tl->parent_tl && tl->parent_tl->tl) ? tl->parent_tl->tl : NULL;
    }
    return n;
 }}

/* One crossing event, reported only to `w` itself (crossing events do not
 * propagate). */
static void cross_one(Display *d, MwWindow *w, int type, int mode, int detail,
                      int rx, int ry, Window subwindow)
{__unsafe { 
    if (!w) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: crossing %s -> 0x%lx at %d,%d mode=%d detail=%d\n",
                type == EnterNotify ? "Enter" : "Leave", w->id, rx, ry, mode, detail);
    XEvent ev;
    /* XI2 sees one Enter/Leave for the window itself, not the virtual ones
     * for the windows in between. */
    bool virt = detail == NotifyVirtual || detail == NotifyNonlinearVirtual;
    pt_event(d, w, &ev, type, rx, ry, mw_input_current_mods(d) | MWD(d)->ptr_state,
             detail, mode, virt ? MW_NO_XI2 : 0);
    ev.xcrossing.mode = mode;
    ev.xcrossing.detail = detail;
    ev.xcrossing.subwindow = subwindow;
    if (!(w->event_mask & (type == EnterNotify ? EnterWindowMask : LeaveWindowMask)))
        return;
    ev.xany.window = w->id;
    mw_put_event(d, &ev);
 }}

static bool inside(MwWindow *a, MwWindow *w)      /* w is a or an inferior */
{__unsafe { 
    for (; w; w = w->parent) if (w == a) return true;
    return false;
 }}

/* The child of `anc` on the path down to `w` (w must be inside anc). */
static MwWindow *child_toward(MwWindow *anc, MwWindow *w)
{__unsafe { 
    while (w && w->parent != anc) w = w->parent;
    return w;
 }}

/* The X crossing events for the pointer moving from `from` to `to`, either
 * of which may be NULL (outside this client's windows).  Windows between the
 * two get the virtual crossings X sends, with the details X uses: Inferior /
 * Ancestor / Virtual when one contains the other, Nonlinear(Virtual)
 * otherwise.  (rx,ry) is the pointer in `to`'s toplevel space; `from`'s side
 * is computed from the current pointer. */
static void pointer_cross(Display *d, MwWindow *from, MwWindow *to, int mode,
                          int rx, int ry)
{__unsafe { 
    if (from == to) return;
    int lx = 0, ly = 0;
    if (from) ptr_in_win_space(d, from, &lx, &ly);
    if (from && to && inside(from, to)) {
        /* Into an inferior. */
        cross_one(d, from, LeaveNotify, mode, NotifyInferior, lx, ly,
                  child_toward(from, to)->id);
        for (MwWindow *__single w = ((MwWindow *__single)(child_toward(from, to))); w != to; w = child_toward(w, to))
            cross_one(d, w, EnterNotify, mode, NotifyVirtual, rx, ry,
                      child_toward(w, to)->id);
        cross_one(d, to, EnterNotify, mode, NotifyAncestor, rx, ry, None);
    } else if (from && to && inside(to, from)) {
        /* Out to an ancestor. */
        cross_one(d, from, LeaveNotify, mode, NotifyAncestor, lx, ly, None);
        for (MwWindow *__single w = ((MwWindow *__single)(from->parent)); w != to; w = w->parent)
            cross_one(d, w, LeaveNotify, mode, NotifyVirtual, lx, ly,
                      child_toward(w, from)->id);
        cross_one(d, to, EnterNotify, mode, NotifyInferior, rx, ry,
                  child_toward(to, from)->id);
    } else {
        /* Neither contains the other: up to the common ancestor (the root
         * for a window of another client) and down again. */
        MwWindow *__single common = ((MwWindow *__single)(NULL));
        for (MwWindow *__single a = ((MwWindow *__single)(from)); a && !common; a = a->parent)
            if (to && inside(a, to)) common = a;
        if (from) {
            cross_one(d, from, LeaveNotify, mode, NotifyNonlinear, lx, ly, None);
            for (MwWindow *__single w = ((MwWindow *__single)(from->parent)); w && w != common && w->parent; w = w->parent)
                cross_one(d, w, LeaveNotify, mode, NotifyNonlinearVirtual, lx, ly,
                          child_toward(w, from)->id);
        }
        if (to) {
            MwWindow *path[64];
            int n = 0;
            for (MwWindow *__single w = ((MwWindow *__single)(to->parent)); w && w != common && w->parent && n < 64;
                 w = w->parent)
                ((MwWindow * *__unsafe_indexable)(path))[n++] = w;
            while (n-- > 0)
                cross_one(d, ((MwWindow * *__unsafe_indexable)(path))[n], EnterNotify, mode, NotifyNonlinearVirtual,
                          rx, ry, child_toward(((MwWindow * *__unsafe_indexable)(path))[n], to)->id);
            cross_one(d, to, EnterNotify, mode, NotifyNonlinear, rx, ry, None);
        }
    }
 }}

/* Move the pointer focus to `deep`, emitting the X crossing events. */
static void ptr_set_focus(Display *d, MwWindow *deep, int rx, int ry)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (deep == dp->ptr_focus) return;
    MwWindow *__single from = ((MwWindow *__single)(dp->ptr_focus));
    dp->ptr_focus = deep;
    pointer_cross(d, from, deep, NotifyNormal, rx, ry);
 }}

/* Move the pointer to `w` as if it had been entered (crossing events and
 * all); used by the unit tests. */
void mw_pointer_move_to(Display *d, MwWindow *w)
{__unsafe { 
    int x = 0, y = 0;
    if (w) ptr_in_win_space(d, w, &x, &y);
    ptr_set_focus(d, w, x, y);
 }}

/* Once a menu is open the compositor reports the whole popup chain
 * (application toplevel -> parent menu -> submenu) as a leave/enter burst on
 * every motion, and the ancestor enters carry stale coordinates -- the parent
 * menu's land on its first item.  Delivering those made GTK re-select that
 * item, which deselected the item whose submenu was open and popped the
 * submenu down (the "parent highlight jumps while I pick a submenu item"
 * symptom).  Buffer the burst and, when it settles, focus only the deepest
 * popup that was entered; the last event of a burst is not reliable, the
 * deepest popup is. */
void mw_input_settle(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->ptr_defer_active) return;
    MwWindow *__single top = ((MwWindow *__single)(dp->ptr_defer_top));
    MwWindow *__single deep = ((MwWindow *__single)(dp->ptr_defer_deep));
    struct wl_surface *__single surf = ((struct wl_surface *__single)(dp->ptr_defer_surface));
    int sx = dp->ptr_defer_sx, sy = dp->ptr_defer_sy;
    dp->ptr_defer_active = false;
    dp->ptr_defer_top = NULL;
    dp->ptr_defer_deep = NULL;

    if (top) {
        /* Adopt the deepest popup so the crossing is reported relative to the
         * right toplevel, then move the focus there. */
        dp->ptr_toplevel = top;
        dp->ptr_wl_surface = surf;
        dp->ptr_surf_x = sx;
        dp->ptr_surf_y = sy;
        int off = top->tl ? mw_toplevel_content_offset(top->tl) : 0;
        ptr_set_focus(d, deep, sx, sy - off);
        mw_pointer_update_cursor(d, deep);
    } else {
        /* The burst left everything: no popup remained under the pointer. */
        ptr_set_focus(d, NULL, 0, 0);
        dp->ptr_toplevel = NULL;
        dp->ptr_wl_surface = NULL;
        mw_pointer_update_cursor(d, NULL);
    }
 }}

static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy)
{__unsafe { 
    (void)p;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->ptr_enter_serial = serial;
    MwWindow *__single top = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    if (MW_TRACE())
        fprintf(stderr, "MW: ptr_enter surface=%p -> win=0x%lx%s\n", (void*)surface,
                top ? top->id : 0UL,
                (top && top->tl && top->tl->is_popup) ? " POPUP" : "");
    int off = (top && top->tl) ? mw_toplevel_content_offset(top->tl) : 0;
    int rx = wl_fixed_to_int(sx), ry = wl_fixed_to_int(sy) - off;
    MwWindow *__single deep = ((MwWindow *__single)((top && ry >= 0) ? mw_deepest_at(top, rx, ry, NULL, NULL) : NULL));

    if (dp->open_menu) {
        /* Buffer the burst; only the deepest popup is the real focus. */
        if (deep && (!dp->ptr_defer_active ||
                     win_depth(top) >= win_depth(dp->ptr_defer_top))) {
            dp->ptr_defer_surface = surface;
            dp->ptr_defer_top = top;
            dp->ptr_defer_deep = deep;
            dp->ptr_defer_sx = wl_fixed_to_int(sx);
            dp->ptr_defer_sy = wl_fixed_to_int(sy);
        }
        dp->ptr_defer_active = true;
        return;
    }

    dp->ptr_toplevel = top;
    dp->ptr_wl_surface = surface;
    dp->ptr_surf_x = wl_fixed_to_int(sx);
    dp->ptr_surf_y = wl_fixed_to_int(sy);
    ptr_set_focus(d, deep, rx, ry);
    mw_pointer_update_cursor(d, deep);
 }}

static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface)
{__unsafe { 
    (void)p; (void)serial;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->open_menu) {
        /* Part of the popup-chain churn the compositor sends while a menu is
         * open; folded into the focus at mw_input_settle. */
        dp->ptr_defer_active = true;
        return;
    }
    /* Only act on a leave for the surface we currently track.  When the
     * pointer moves between two popups (parent menu -> submenu) the compositor
     * can deliver leave(old) after enter(new); acting on it cleared
     * ptr_toplevel, so subsequent motion had no window under the pointer and
     * fell back to the grab window -- the parent menu -- whose highlighted
     * item then followed the pointer as if it were still over the parent.
     * Same shape as the stale key leave fixed in a800706. */
    if (dp->ptr_wl_surface && surface != dp->ptr_wl_surface)
        return;
    if (MW_TRACE()) fprintf(stderr, "MW: ptr_leave (wl)\n");
    /* A Motif drag that leaves its window becomes a Wayland drag, so the
     * compositor routes it to whatever is under the pointer (see xlib/dnd.c).
     * A drag that stays inside this application is left native. */
    mw_dnd_maybe_start(d);
    if (dp->ptr_focus) {
        MwWindow *__single from = ((MwWindow *__single)(dp->ptr_focus));
        dp->ptr_focus = NULL;
        pointer_cross(d, from, NULL, NotifyNormal, 0, 0);
    }
    dp->ptr_toplevel = NULL;
    dp->ptr_wl_surface = NULL;
 }}

/* ---- faithful pointer-grab layer ---- */

bool mw_input_is_ancestor(MwWindow *a, MwWindow *w)
{__unsafe { 
    for (; w; w = w->parent) if (w == a) return true;
    return false;
 }}

/* The toplevel (Wayland surface) a window belongs to, if any.  Used to tell
 * "focus moved inside this window" from "focus moved to another window". */
static MwToplevel *win_toplevel(MwWindow *w)
{__unsafe { 
    for (; w; w = w->parent) if (w->tl) return w->tl;
    return NULL;
 }}

bool mw_input_same_toplevel(MwWindow *a, MwWindow *b)
{__unsafe { 
    return win_toplevel(a) == win_toplevel(b);
 }}

/* An override-redirect menu/popup window.  X does not move the input focus to
 * one: such a window is the compositor's xdg_popup, whose grab makes the
 * compositor focus the popup surface -- but that focus is not the X input
 * focus, which stays on the application's own toplevel. */
bool mw_input_is_transient_popup(MwWindow *w)
{__unsafe { 
    return w && (w->override_redirect || (w->tl && w->tl->is_popup));
 }}

/* True when the pointer/keyboard focus is moving into the open menu popup that
 * `w`'s toplevel owns (rather than leaving the application). */
bool mw_input_focus_moving_into_popup(Display *d, MwWindow *w)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return w && dp->open_menu && dp->open_menu->popup_parent &&
           mw_input_same_toplevel(dp->open_menu->popup_parent, w);
 }}

/* Deepest window under the pointer, plus position relative to the toplevel. */
static MwWindow *ptr_deepest(Display *d, int *rx, int *ry)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    *rx = dp->ptr_surf_x;
    *ry = dp->ptr_surf_y;
    if (!dp->ptr_toplevel) return NULL;
    int off = dp->ptr_toplevel->tl ? mw_toplevel_content_offset(dp->ptr_toplevel->tl) : 0;
    *ry = dp->ptr_surf_y - off;
    if (*ry < 0) return NULL;
    return mw_deepest_at(dp->ptr_toplevel, *rx, *ry, NULL, NULL);
 }}

static void crossing(Display *d, MwWindow *w, int type, int mode, int detail,
                     int rx, int ry)
{__unsafe { 
    cross_one(d, w, type, mode, detail, rx, ry, None);
 }}

/* Report a pointer event (button or motion) the X way.  An active grab with
 * owner_events reports it normally when some window of the client selected
 * it, and otherwise to the grab window if the grab's mask selects it; an
 * implicit grab (the press window) is a grab without owner_events whose mask
 * is that window's own selection; with no grab the event propagates up from
 * the window under the pointer.  Returns the window it went to, or NULL. */
static MwWindow *pointer_deliver(Display *d, MwWindow *deep, int type,
                                 int rx, int ry, unsigned int state,
                                 int detail, long mask)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single t = ((MwWindow *__single)(NULL));
    Window sub = None;
    bool motion = (mask & MW_MOTION_MASKS) != 0;
    if (dp->ptr_grab_active) {
        if (dp->ptr_grab_owner && deep) t = mw_propagate(deep, mask, state, &sub);
        if (!t) {
            long gm = (long)dp->ptr_grab_mask;
            if (motion ? mw_motion_selected(gm, state) : (gm & mask) != 0)
                t = dp->ptr_grab_window;
        }
    } else if (dp->implicit_grab) {
        long im = dp->implicit_grab->event_mask;
        if (motion ? mw_motion_selected(im, state) : (im & mask) != 0)
            t = dp->implicit_grab;
    } else if (deep) {
        t = mw_propagate(deep, mask, state, &sub);
    }
    /* XI2 is mirrored from where the event happened (the grab window under
     * a grab, else the window under the pointer) -- its selections and
     * propagation are its own, independent of the core delivery below. */
    MwWindow *__single xi = ((MwWindow *__single)(dp->ptr_grab_active ? dp->ptr_grab_window
                 : dp->implicit_grab ? dp->implicit_grab : deep));
    if (xi) {
        int xx = rx, xy = ry;
        if (!deep || !mw_input_same_toplevel(xi, deep)) ptr_in_win_space(d, xi, &xx, &xy);
        XEvent xev;
        pt_event(d, xi, &xev, type, xx, xy, state, detail, NotifyNormal, 0);
    }
    if (!t) return NULL;
    /* (rx,ry) is in the pointer's toplevel; a grab window elsewhere (a menu
     * bar while the pointer is over its popup) gets its own coordinates. */
    int ex = rx, ey = ry;
    if (!deep || !mw_input_same_toplevel(t, deep)) ptr_in_win_space(d, t, &ex, &ey);
    XEvent ev;
    pt_event(d, t, &ev, type, ex, ey, state, detail, NotifyNormal, MW_NO_XI2);
    ev.xbutton.subwindow = sub;
    ev.xany.window = t->id;
    mw_put_event(d, &ev);
    return t;
 }}

static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t sx, wl_fixed_t sy)
{__unsafe { 
    (void)p; (void)time;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->ptr_surf_x = wl_fixed_to_int(sx);
    dp->ptr_surf_y = wl_fixed_to_int(sy);
    int rx, ry;
    MwWindow *__single deep = ((MwWindow *__single)(ptr_deepest(d, &rx, &ry)));
    dp->ptr_x = rx; dp->ptr_y = ry;

    /* Enter/Leave follow the real pointer position and are reported even
     * while a grab is active -- that is how X behaves, and Motif relies on it:
     * an XmMenuButton arms on EnterNotify and disarms on LeaveNotify, so
     * suppressing crossing events during the menu's XGrabPointer would leave
     * every item unarmed.  (The grab only decides which window receives the
     * button and motion events, handled below.)  Note ptr_focus was updated
     * unconditionally further down regardless of grab state, so deriving the
     * crossing events the same way keeps the two consistent. */
    bool hover_changed = (deep != dp->ptr_focus);
    if (deep && deep != dp->ptr_focus) ptr_set_focus(d, deep, rx, ry);
    /* Cursor inheritance follows the window under the pointer. */
    if (hover_changed) mw_pointer_update_cursor(d, deep);

    /* A grab whose window has gone away is no grab at all; without this the
     * events would be dropped and the client would look frozen. */
    if (dp->ptr_grab_active && !dp->ptr_grab_window) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
        dp->ptr_grab_mask = 0;
    }

    pointer_deliver(d, deep, MotionNotify, rx, ry,
                    mw_input_current_mods(d) | dp->ptr_state, 0, MW_MOTION_MASKS);
 }}

/* Does a passive grab registered for `grab_mods` fire for an event whose
 * state is `state`?  AnyModifier matches everything; otherwise the key
 * modifiers must be equal.  Caps Lock and Num Lock (Mod2) are ignored:
 * toolkits register a grab once per lock combination, and treating them as
 * significant only made a grab miss whenever a lock was on. */
bool mw_grab_mods_match(unsigned int grab_mods, unsigned int state)
{__unsafe { 
    if (grab_mods & AnyModifier) return true;
    const unsigned int ignore = LockMask | Mod2Mask;
    return ((grab_mods ^ state) & 0xff & ~ignore) == 0;
 }}

/* Is a MotionNotify with pointer state `state` selected by `mask`?
 * PointerMotionMask always; ButtonMotionMask while any button is held;
 * ButtonNMotionMask while button N is held (its bit coincides with ButtonNMask
 * in the state). */
bool mw_motion_selected(long mask, unsigned int state)
{__unsafe { 
    const unsigned int buttons = Button1Mask | Button2Mask | Button3Mask |
                                 Button4Mask | Button5Mask;
    if (mask & PointerMotionMask) return true;
    if ((mask & ButtonMotionMask) && (state & buttons)) return true;
    return ((unsigned long)mask & state & buttons) != 0;
 }}

/* Linux input button code -> X button number, as the X.Org libinput driver
 * maps them: left/middle/right are 1/2/3 (BTN_RIGHT is 0x111 but X button 3),
 * and BTN_SIDE onwards start at 8, past the wheel buttons 4-7.  0 for codes
 * that are not mouse buttons. */
unsigned int mw_wl_button_to_x(uint32_t code)
{__unsafe { 
    switch (code) {
    case 0x110: return 1;                 /* BTN_LEFT */
    case 0x112: return 2;                 /* BTN_MIDDLE */
    case 0x111: return 3;                 /* BTN_RIGHT */
    default:
        if (code >= 0x113 && code <= 0x117) return 8 + (code - 0x113);
        return 0;
    }
 }}

static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state)
{__unsafe { 
    (void)p; (void)time;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned int xbutton = mw_wl_button_to_x(button);
    if (xbutton == 0) return;
    bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;

    dp->last_input_serial = serial;
    if (pressed) dp->last_press_serial = serial;
    /* The state reported with a button event is the pointer state *just
     * before* it, so a ButtonRelease carries the mask of the button being
     * released.  Reporting only the modifier keys meant a released button
     * looked like no button at all, and Motif's push buttons (the buttons in
     * every NEdit dialog: Save / Don't Save / Cancel, OK, ...) armed on press
     * and then never fired on release. */
    /* ButtonNMask lives in the top byte of the state (Button1Mask == 1 << 8),
     * not at 1 << (button - 1).  Using the low bits meant a drag reported
     * state=1 (ShiftMask) instead of Button1Mask, so every translation that
     * depends on a held button -- NEdit's "Button1<MotionNotify>:
     * extend_adjust()" among them -- silently never matched and mouse
     * text selection did nothing. */
    /* Only buttons 1-5 have a state bit. */
    unsigned int btn_mask = (xbutton >= 1 && xbutton <= 5)
                            ? (1u << (8 + xbutton - 1)) : 0;
    unsigned int ev_state = mw_input_current_mods(d) | dp->ptr_state;
    if (pressed) dp->ptr_state |= btn_mask;
    else dp->ptr_state &= ~btn_mask;

    if (MW_TRACE())
        fprintf(stderr, "MW: ptr_button serial=%u button=%u %s surf=(%d,%d) top=%lx\n",
                serial, button, pressed ? "press" : "release", dp->ptr_surf_x,
                dp->ptr_surf_y, dp->ptr_toplevel ? dp->ptr_toplevel->id : 0UL);

    if (!dp->ptr_grab_active && dp->ptr_toplevel && dp->ptr_toplevel->tl &&
        mw_toplevel_content_offset(dp->ptr_toplevel->tl) > 0 &&
        dp->ptr_surf_y < dp->ptr_toplevel->tl->tb_h) {
        MwToplevel *__single tl = dp->ptr_toplevel->tl;
        if (pressed) {
            if (dp->ptr_surf_x >= tl->width - 22) mw_toplevel_close(tl);
            else if (tl->xdg_toplevel && dp->wl_seat &&
                     !mw_motif_no_move(d, dp->ptr_toplevel->id))
                xdg_toplevel_move(tl->xdg_toplevel, dp->wl_seat, serial);
        }
        return;
    }

    int rx, ry;
    MwWindow *__single deep = ((MwWindow *__single)(ptr_deepest(d, &rx, &ry)));
    dp->ptr_x = rx; dp->ptr_y = ry;

    /* As in ptr_motion: a grab on a destroyed window must not keep eating
     * events, or the application becomes unresponsive to the pointer. */
    if (dp->ptr_grab_active && !dp->ptr_grab_window) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
        dp->ptr_grab_mask = 0;
    }

    long bit = pressed ? ButtonPressMask : ButtonReleaseMask;

    /* A press with no grab in effect may activate a passive grab
     * (XGrabButton) on the window under the pointer or an ancestor. */
    if (pressed && deep && !dp->ptr_grab_active && !dp->implicit_grab) {
        for (MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs)); g; g = g->next) {
            if (g->button != xbutton && g->button != AnyButton) continue;
            if (!mw_grab_mods_match(g->modifiers, mw_input_current_mods(d))) continue;
            MwWindow *__single gw = ((MwWindow *__single)(mw_window(d, g->window)));
            if (gw && (deep == gw || mw_input_is_ancestor(gw, deep))) {
                dp->ptr_grab_window = gw;
                dp->ptr_grab_owner = g->owner_events;
                dp->ptr_grab_mask = g->event_mask;
                dp->ptr_grab_mode = g->pointer_mode;
                dp->ptr_grab_active = true;
                dp->ptr_grab_temporary = true;
                if (MW_TRACE())
                    fprintf(stderr, "MW: passive grab 0x%lx activated\n", gw->id);
                break;
            }
        }
    }

    MwWindow *__single target = ((MwWindow *__single)(pointer_deliver(d, deep, pressed ? ButtonPress : ButtonRelease,
                                       rx, ry, ev_state, (int)xbutton, bit)));
    if (MW_TRACE())
        fprintf(stderr, "MW: button %s -> target=0x%lx at %d,%d\n",
                pressed ? "press" : "release", target ? target->id : 0UL, rx, ry);

    /* The press window holds an implicit grab until the last release. */
    if (pressed && !dp->ptr_grab_active && !dp->implicit_grab)
        dp->implicit_grab = target;
    if (!pressed && dp->ptr_state == 0) {
        if (dp->ptr_grab_temporary) { dp->ptr_grab_active = false; dp->ptr_grab_temporary = false; }
        dp->implicit_grab = NULL;
    }
 }}

/* Deliver a synthetic ButtonRelease to the window Motif's drag grabbed.  When
 * the shim hands a drag to the compositor (mw_dnd_maybe_start) the pointer is
 * routed by Wayland, so Motif never sees the real release and its drag would
 * stay active with the pointer grabbed.  This gives it the release that ends
 * the drag. */
void mw_pointer_synthetic_release(Display *d, unsigned int xbutton)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Only buttons 1-5 have a state bit. */
    unsigned int btn_mask = (xbutton >= 1 && xbutton <= 5)
                            ? (1u << (8 + xbutton - 1)) : 0;
    if (dp->ptr_state & btn_mask) dp->ptr_state &= ~btn_mask;

    MwWindow *__single target = ((MwWindow *__single)(dp->ptr_grab_window));
    if (!target) target = dp->implicit_grab;
    if (!target) target = dp->ptr_focus;
    if (!target) return;

    bool want = true;
    if (dp->ptr_grab_active && target == dp->ptr_grab_window)
        want = (dp->ptr_grab_mask & ButtonReleaseMask) != 0;

    XEvent ev;
    pt_event(d, target, &ev, ButtonRelease, dp->ptr_x, dp->ptr_y,
             mw_input_current_mods(d) | dp->ptr_state, (int)xbutton, NotifyNormal, 0);
    if (want) { ev.xbutton.window = target->id; mw_put_event(d, &ev); }
    if (MW_TRACE())
        fprintf(stderr, "MW: synthetic ButtonRelease -> 0x%lx\n", target->id);

    if (dp->ptr_grab_temporary) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
    }
    dp->implicit_grab = NULL;
 }}

/* One wheel click as the X button clients expect: 4/5 vertical, 6/7 horizontal.
 * Wayland's positive direction is down/right, which X reports as 5 and 7. */
static void wheel_click(Display *d, int axis, int dir){__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned int b;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) b = dir > 0 ? 5 : 4;
    else                                         b = dir > 0 ? 7 : 6;
    /* Like any button: through grabs and propagation, with the held
     * buttons in the state. */
    unsigned int st = mw_input_current_mods(d) | dp->ptr_state;
    MwWindow *__single deep = ((MwWindow *__single)(dp->ptr_focus));
    pointer_deliver(d, deep, ButtonPress, dp->ptr_x, dp->ptr_y, st, (int)b,
                    ButtonPressMask);
    pointer_deliver(d, deep, ButtonRelease, dp->ptr_x, dp->ptr_y, st, (int)b,
                    ButtonReleaseMask);
 }}

/* Wayland delivers scroll on the axis, in surface-local coordinates; X clients
 * instead expect wheel-button clicks.  A wheel also carries a discrete step
 * count (axis_discrete, or axis_value120 once the seat is v8), which is the
 * reliable number of detents; the continuous value is the fallback for
 * touchpads and for compositors that send only that.  Events are collected for
 * the frame and turned into clicks in ptr_frame. */
static void ptr_axis(void *data, struct wl_pointer *p, uint32_t time,
                     uint32_t axis, wl_fixed_t value)
{__unsafe { 
    (void)p; (void)time;
    if (axis > 1) return;
    ((double *__unsafe_indexable)(MWD((Display *)data)->scroll_cont))[axis] += wl_fixed_to_double(value) / 10.0;
 }}

static void ptr_axis_source(void *d, struct wl_pointer *p, uint32_t s) {__unsafe {  (void)d;(void)p;(void)s;  }}
static void ptr_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) {__unsafe {  (void)d;(void)p;(void)t;(void)a;  }}

static void ptr_axis_discrete(void *data, struct wl_pointer *p, uint32_t axis, int32_t v)
{__unsafe { 
    (void)p;
    if (axis > 1) return;
    Display *__single d = ((Display *__single)(data));
    ((double *__unsafe_indexable)(MWD(d)->scroll_step))[axis] += v;
    ((_Bool *__unsafe_indexable)(MWD(d)->scroll_have_step))[axis] = true;
 }}

static void ptr_axis_value120(void *data, struct wl_pointer *p, uint32_t axis, int32_t v)
{__unsafe { 
    (void)p;
    if (axis > 1) return;
    Display *__single d = ((Display *__single)(data));
    ((double *__unsafe_indexable)(MWD(d)->scroll_step))[axis] += (double)v / 120.0;
    ((_Bool *__unsafe_indexable)(MWD(d)->scroll_have_step))[axis] = true;
 }}

static void ptr_frame(void *data, struct wl_pointer *p)
{__unsafe { 
    (void)p;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (int a = 0; a < 2; a++) {
        double delta;
        if (!((double *__unsafe_indexable)(dp->scroll_cont))[a] && !((_Bool *__unsafe_indexable)(dp->scroll_have_step))[a]) continue;
        delta = ((_Bool *__unsafe_indexable)(dp->scroll_have_step))[a] ? ((double *__unsafe_indexable)(dp->scroll_step))[a] : ((double *__unsafe_indexable)(dp->scroll_cont))[a];
        ((double *__unsafe_indexable)(dp->scroll_cont))[a] = 0;
        ((double *__unsafe_indexable)(dp->scroll_step))[a] = 0;
        ((_Bool *__unsafe_indexable)(dp->scroll_have_step))[a] = false;
        /* Keep the fraction so half-detent events still add up, and emit one
         * click per whole detent. */
        ((double *__unsafe_indexable)(dp->scroll_acc))[a] += delta;
        while (((double *__unsafe_indexable)(dp->scroll_acc))[a] >= 1.0)  { wheel_click(d, a, +1); ((double *__unsafe_indexable)(dp->scroll_acc))[a] -= 1.0; }
        while (((double *__unsafe_indexable)(dp->scroll_acc))[a] <= -1.0) { wheel_click(d, a, -1); ((double *__unsafe_indexable)(dp->scroll_acc))[a] += 1.0; }
    }
 }}

static const struct wl_pointer_listener pointer_listener = {
    .enter = ptr_enter,
    .leave = ptr_leave,
    .motion = ptr_motion,
    .button = ptr_button,
    .axis = ptr_axis,
    .frame = ptr_frame,
    .axis_source = ptr_axis_source,
    .axis_stop = ptr_axis_stop,
    .axis_discrete = ptr_axis_discrete,
    .axis_value120 = ptr_axis_value120,
};

/* ------------------------------------------------------------- touch */

/* Wayland touch -> XI2 touch events (XI_TouchBegin/Update/End).  The seat's
 * touch device is exposed through XIQueryDevice; here we only deliver events,
 * to the window that selected them.  Deferring to Wayland: the touch points,
 * timing and target surface all come straight from wl_touch. */
#define MW_XI_TOUCHBEGIN  18
#define MW_XI_TOUCHUPDATE 19
#define MW_XI_TOUCHEND    20

static void touch_send(Display *d, struct wl_surface *surface, int evtype,
                       int32_t id, wl_fixed_t sx, wl_fixed_t sy, uint32_t time)
{__unsafe { 
    if (!surface) return;
    MwWindow *__single top = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    if (!top) return;
    int dev = mw_xi2_touch_device(d);
    if (!dev) dev = 6;
    int off = top->tl ? mw_toplevel_content_offset(top->tl) : 0;
    mw_xi2_touch(d, top->id, evtype, id, dev, dev,
                 wl_fixed_to_double(sx), wl_fixed_to_double(sy) - off, time);
 }}

static void touch_down(void *data, struct wl_touch *t, uint32_t serial,
                       uint32_t time, struct wl_surface *surface, int32_t id,
                       wl_fixed_t x, wl_fixed_t y)
{__unsafe { 
    (void)t; (void)serial;
    Display *__single d = ((Display *__single)(data));
    MWD(d)->touch_surface = surface;
    MWD(d)->touch_lx = x;
    MWD(d)->touch_ly = y;
    touch_send(d, surface, MW_XI_TOUCHBEGIN, id, x, y, time);
 }}

static void touch_up(void *data, struct wl_touch *t, uint32_t serial,
                     uint32_t time, int32_t id)
{__unsafe { 
    (void)t; (void)serial;
    Display *__single d = ((Display *__single)(data));
    touch_send(d, MWD(d)->touch_surface, MW_XI_TOUCHEND, id,
               MWD(d)->touch_lx, MWD(d)->touch_ly, time);
 }}

static void touch_motion(void *data, struct wl_touch *t, uint32_t time,
                         int32_t id, wl_fixed_t x, wl_fixed_t y)
{__unsafe { 
    (void)t;
    Display *__single d = ((Display *__single)(data));
    MWD(d)->touch_lx = x;
    MWD(d)->touch_ly = y;
    touch_send(d, MWD(d)->touch_surface, MW_XI_TOUCHUPDATE, id, x, y, time);
 }}

static void touch_frame(void *data, struct wl_touch *t) {__unsafe {  (void)data; (void)t;  }}
static void touch_cancel(void *data, struct wl_touch *t) {__unsafe {  (void)data; (void)t;  }}
static void touch_shape(void *data, struct wl_touch *t, int32_t id,
                        wl_fixed_t x, wl_fixed_t y)
{__unsafe {  (void)data; (void)t; (void)id; (void)x; (void)y;  }}
static void touch_orientation(void *data, struct wl_touch *t, int32_t id,
                              wl_fixed_t o)
{__unsafe {  (void)data; (void)t; (void)id; (void)o;  }}

static const struct wl_touch_listener touch_listener = {
    .down = touch_down,
    .up = touch_up,
    .motion = touch_motion,
    .frame = touch_frame,
    .cancel = touch_cancel,
    .shape = touch_shape,
    .orientation = touch_orientation,
};

/* ------------------------------------------------------------- seat */

static void clear_all_observers(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table) return;
    for (size_t i = 0; i < dp->table_cap; i++) {
        if (((MwEntry *__unsafe_indexable)(dp->table))[i].id && ((MwEntry *__unsafe_indexable)(dp->table))[i].kind == MW_OBJ_WINDOW) {
            MwWindow *__single w = ((MwEntry *__unsafe_indexable)(dp->table))[i].obj;
            if (w && w->tl && w->tl->ptr_observer)
                mw_input_unobserve_toplevel(d, w->tl);
        }
    }
 }}

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps)
{__unsafe { 
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->seat_caps = caps;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !dp->wl_keyboard) {
        dp->wl_keyboard = wl_seat_get_keyboard(seat);
        if (dp->wl_keyboard)
            wl_keyboard_add_listener(dp->wl_keyboard, &mw_keyboard_listener, d);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && dp->wl_keyboard) {
        wl_keyboard_destroy(dp->wl_keyboard);
        dp->wl_keyboard = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !dp->wl_pointer) {
        dp->wl_pointer = wl_seat_get_pointer(seat);
        if (dp->wl_pointer) {
            wl_pointer_add_listener(dp->wl_pointer, &pointer_listener, d);
            if (dp->global_ptr_observe)
                mw_input_ensure_observers(d);
        }
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && dp->wl_pointer) {
        clear_all_observers(d);
        wl_pointer_destroy(dp->wl_pointer);
        dp->wl_pointer = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !dp->wl_touch) {
        dp->wl_touch = wl_seat_get_touch(seat);
        if (dp->wl_touch)
            wl_touch_add_listener(dp->wl_touch, &touch_listener, d);
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && dp->wl_touch) {
        wl_touch_destroy(dp->wl_touch);
        dp->wl_touch = NULL;
    }
 }}

static void seat_name(void *data, struct wl_seat *seat, const char *name)
{__unsafe {  (void)data; (void)seat; (void)name;  }}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name,
};

void mw_input_init(Display *d, struct wl_seat *seat)
{__unsafe { 
    MWD(d)->seat_caps = 0;
    wl_seat_add_listener(seat, &seat_listener, d);
 }}

void mw_input_fini(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->wl_keyboard) wl_keyboard_destroy(dp->wl_keyboard);
    if (dp->wl_pointer) wl_pointer_destroy(dp->wl_pointer);
    if (dp->wl_touch) wl_touch_destroy(dp->wl_touch);
    if (dp->wl_seat) wl_seat_destroy(dp->wl_seat);
    dp->wl_keyboard = NULL;
    dp->wl_pointer = NULL;
    dp->wl_touch = NULL;
    dp->wl_seat = NULL;
    MwBtnGrab *__single bg = ((MwBtnGrab *__single)(dp->btn_grabs));
    while (bg) { MwBtnGrab *__single n = ((MwBtnGrab *__single)(bg->next)); free(bg); bg = n; }
    MwKeyGrab *__single kg = ((MwKeyGrab *__single)(dp->key_grabs));
    while (kg) { MwKeyGrab *__single n = ((MwKeyGrab *__single)(kg->next)); free(kg); kg = n; }
    dp->btn_grabs = NULL; dp->key_grabs = NULL;
 }}

/* ------------------------------------------------------------- grabs */

int XGrabPointer(Display *d, Window grab_window, Bool owner_events,
                 unsigned int event_mask, int pointer_mode, int keyboard_mode,
                 Window confine_to, Cursor cursor, Time time)
{__unsafe { 
    (void)confine_to; (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single gw = ((MwWindow *__single)(mw_window(d, grab_window)));
    if (!gw) {
        mw_bad_resource(d, BadWindow, X_GrabPointer, grab_window);
        return GrabNotViewable;
    }
    dp->ptr_grab_window = gw;
    dp->ptr_grab_owner = owner_events;
    dp->ptr_grab_mask = event_mask;
    dp->ptr_grab_mode = pointer_mode;
    dp->ptr_grab_cursor = cursor;
    dp->ptr_grab_active = true;
    dp->ptr_grab_temporary = false;
    if (cursor != None) mw_set_pointer_cursor(d, cursor);
    (void)keyboard_mode;
    if (MW_TRACE())
        fprintf(stderr, "MW: XGrabPointer win=0x%lx owner=%d mask=0x%x\n",
                grab_window, owner_events, event_mask);
    if (dp->ptr_focus) {
        int lx, ly;
        ptr_in_win_space(d, dp->ptr_focus, &lx, &ly);
        crossing(d, dp->ptr_focus, LeaveNotify, NotifyGrab, NotifyNonlinear, lx, ly);
    }
    if (dp->ptr_grab_window) {
        int ex, ey;
        ptr_in_win_space(d, dp->ptr_grab_window, &ex, &ey);
        crossing(d, dp->ptr_grab_window, EnterNotify, NotifyGrab, NotifyNonlinear, ex, ey);
    }
    return GrabSuccess;
 }}

int XUngrabPointer(Display *d, Time time)
{__unsafe { 
    (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (MW_TRACE())
        fprintf(stderr, "MW: XUngrabPointer (was 0x%lx owner=%d active=%d)\n",
                dp->ptr_grab_window ? dp->ptr_grab_window->id : 0UL,
                dp->ptr_grab_owner, dp->ptr_grab_active);
    if (dp->ptr_grab_active) {
        if (dp->ptr_grab_window) {
            int lx, ly;
            ptr_in_win_space(d, dp->ptr_grab_window, &lx, &ly);
            crossing(d, dp->ptr_grab_window, LeaveNotify, NotifyUngrab,
                     NotifyNonlinear, lx, ly);
        }
        if (dp->ptr_focus) {
            int ex, ey;
            ptr_in_win_space(d, dp->ptr_focus, &ex, &ey);
            crossing(d, dp->ptr_focus, EnterNotify, NotifyUngrab, NotifyNonlinear,
                     ex, ey);
        }
    }
    dp->ptr_grab_active = false;
    dp->ptr_grab_temporary = false;
    dp->ptr_grab_window = NULL;
    dp->ptr_grab_mask = 0;
    return 1;
 }}

/* The compositor dismissed a popup (xdg_popup.popup_done): its Wayland grab is
 * gone, so a modeled XGrabPointer on the dead popup must not keep stranding
 * input on it.  Unlike XUngrabPointer this emits no crossing events -- the
 * popup is being unmapped anyway -- it just stops routing presses to it. */
void mw_pointer_drop_grab(Display *d, MwWindow *win)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!win) return;
    if (dp->ptr_grab_window == win) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
        dp->ptr_grab_window = NULL;
        dp->ptr_grab_owner = false;
        dp->ptr_grab_mask = 0;
    }
    if (dp->implicit_grab == win) dp->implicit_grab = NULL;
 }}

int XGrabButton(Display *d, unsigned int button, unsigned int modifiers,
                Window grab_window, Bool owner_events, unsigned int event_mask,
                int pointer_mode, int keyboard_mode, Window confine_to,
                Cursor cursor)
{__unsafe { 
    (void)confine_to;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Grabbing the same combination again replaces the earlier grab. */
    MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs));
    while (g && !(g->window == grab_window && g->button == button &&
                  g->modifiers == modifiers))
        g = g->next;
    if (!g) {
        g = calloc(1, sizeof *g);
        if (!g) return 0;
        g->next = dp->btn_grabs;
        dp->btn_grabs = g;
    }
    g->window = grab_window; g->button = button; g->modifiers = modifiers;
    g->owner_events = owner_events; g->event_mask = event_mask;
    g->pointer_mode = pointer_mode; g->keyboard_mode = keyboard_mode;
    g->cursor = cursor;
    return 1;
 }}

int XUngrabButton(Display *d, unsigned int button, unsigned int modifiers,
                  Window grab_window)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBtnGrab **__single pp = ((MwBtnGrab **__single)(&dp->btn_grabs));
    while (*pp) {
        if ((*pp)->window == grab_window &&
            ((*pp)->button == button || button == AnyButton) &&
            ((*pp)->modifiers == modifiers || modifiers == AnyModifier)) {
            MwBtnGrab *__single dead = ((MwBtnGrab *__single)(*pp)); *pp = dead->next; free(dead);
        } else pp = &(*pp)->next;
    }
    return 1;
 }}

int XGrabKey(Display *d, int keycode, unsigned int modifiers, Window grab_window,
             Bool owner_events, int pointer_mode, int keyboard_mode)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwKeyGrab *__single g = ((MwKeyGrab *__single)(dp->key_grabs));
    while (g && !(g->window == grab_window && g->keycode == (KeyCode)keycode &&
                  g->modifiers == modifiers))
        g = g->next;
    if (!g) {
        g = calloc(1, sizeof *g);
        if (!g) return 0;
        g->next = dp->key_grabs;
        dp->key_grabs = g;
    }
    g->window = grab_window; g->keycode = (KeyCode)keycode; g->modifiers = modifiers;
    if (MW_TRACE())
        fprintf(stderr, "MW: XGrabKey kc=%d mods=0x%x win=0x%lx\n",
                keycode, modifiers, grab_window);
    g->owner_events = owner_events; g->pointer_mode = pointer_mode;
    g->keyboard_mode = keyboard_mode;
    return 1;
 }}

int XUngrabKey(Display *d, int keycode, unsigned int modifiers, Window grab_window)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwKeyGrab **__single pp = ((MwKeyGrab **__single)(&dp->key_grabs));
    while (*pp) {
        if ((*pp)->window == grab_window &&
            ((*pp)->keycode == keycode || keycode == AnyKey) &&
            ((*pp)->modifiers == modifiers || modifiers == AnyModifier)) {
            MwKeyGrab *__single dead = ((MwKeyGrab *__single)(*pp)); *pp = dead->next; free(dead);
        } else pp = &(*pp)->next;
    }
    return 1;
 }}

int XGrabKeyboard(Display *d, Window w, Bool owner_events, int pointer_mode,
                  int keyboard_mode, Time time)
{__unsafe { 
    (void)pointer_mode; (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->kbd_grab_window = mw_window(d, w);
    dp->kbd_grab_owner = owner_events;
    dp->kbd_grab_mode = keyboard_mode;
    return GrabSuccess;
 }}

int XUngrabKeyboard(Display *d, Time time)
{__unsafe { 
    (void)time;
    MWD(d)->kbd_grab_window = NULL;
    return 1;
 }}

int XChangeActivePointerGrab(Display *d, unsigned int event_mask, Cursor cursor,
                             Time time)
{__unsafe { 
    (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->ptr_grab_mask = event_mask;
    if (cursor != None) mw_set_pointer_cursor(d, cursor);
    return 1;
 }}

/* --------------------------------------------- global pointer observation */

static void obs_position(void *data,
                         struct ext_input_position_observer_v1 *observer,
                         struct wl_surface *surface, uint32_t instance,
                         int32_t relative_x, int32_t relative_y)
{__unsafe { 
    (void)observer; (void)instance;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single top = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    if (!top || !top->tl) return;
    int sw = top->tl->width > 0 ? top->tl->width : top->w;
    int sh = top->tl->height > 0 ? top->tl->height : top->h;
    if (sw <= 0 || sh <= 0) return;
    int64_t num_x = (int64_t)relative_x * sw;
    int64_t num_y = (int64_t)relative_y * sh;
    int sx = (int)((num_x + (num_x >= 0 ? 32768 : -32768)) / 65536);
    int sy = (int)((num_y + (num_y >= 0 ? 32768 : -32768)) / 65536);
    int off = mw_toplevel_content_offset(top->tl);
    dp->obs_toplevel = top;
    dp->obs_x = sx;
    dp->obs_y = sy - off;
    dp->have_obs_pos = true;
 }}

static const struct ext_input_position_observer_v1_listener obs_listener = {
    .position = obs_position,
};

void mw_input_observe_toplevel(Display *d, MwToplevel *tl)
{__unsafe { 
    if (!d || !tl || tl->is_popup || !tl->surface || tl->ptr_observer) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->input_observation_mgr || !dp->wl_pointer) return;
    tl->ptr_observer = ext_input_observation_manager_v1_create_pointer_observer(
        dp->input_observation_mgr, dp->wl_pointer, tl->surface);
    if (!tl->ptr_observer) return;
    ext_input_position_observer_v1_add_listener(tl->ptr_observer, &obs_listener, d);
 }}

void mw_input_unobserve_toplevel(Display *d, MwToplevel *tl)
{__unsafe { 
    if (!tl) return;
    if (tl->ptr_observer) {
        ext_input_position_observer_v1_destroy(tl->ptr_observer);
        tl->ptr_observer = NULL;
    }
    if (d) {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        if (dp->obs_toplevel && dp->obs_toplevel == tl->win) {
            dp->obs_toplevel = NULL;
            dp->have_obs_pos = false;
        }
    }
 }}

void mw_input_ensure_observers(Display *d)
{__unsafe { 
    if (!d) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->input_observation_mgr || !dp->wl_pointer) return;
    for (size_t i = 0; i < dp->table_cap; i++) {
        if (((MwEntry *__unsafe_indexable)(dp->table))[i].id && ((MwEntry *__unsafe_indexable)(dp->table))[i].kind == MW_OBJ_WINDOW) {
            MwWindow *__single w = ((MwEntry *__unsafe_indexable)(dp->table))[i].obj;
            if (w && w->tl && !w->tl->is_popup && !w->tl->ptr_observer)
                mw_input_observe_toplevel(d, w->tl);
        }
    }
 }}

Bool XQueryPointer(Display *d, Window w, Window *root, Window *child,
                   int *root_x, int *root_y, int *win_x, int *win_y,
                   unsigned int *mask)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->input_observation_mgr && !dp->global_ptr_observe) {
        dp->global_ptr_observe = true;
        mw_input_ensure_observers(d);
    }
    /* Drain pending Wayland events (including ext_input_position_observer_v1)
     * so timer-driven callers like xeyes always see the latest pointer. */
    mw_process_events(d, false);

    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    /* dp->ptr_x/y are relative to the toplevel under the pointer; when the
     * pointer is outside our surfaces, fall back to the latest global position
     * reported by ext_input_position_observer_v1 (if available). */
    MwWindow *__single ref_tl = ((MwWindow *__single)(dp->ptr_toplevel));
    int px = dp->ptr_x, py = dp->ptr_y;
    if (!ref_tl && dp->have_obs_pos && dp->obs_toplevel) {
        ref_tl = dp->obs_toplevel;
        px = dp->obs_x;
        py = dp->obs_y;
    }
    if (ref_tl) {
        int tx, ty;
        mw_window_origin(ref_tl, &tx, &ty);
        px += tx; py += ty;
    }
    int ox = 0, oy = 0;
    if (win) mw_window_origin(win, &ox, &oy);
    int rx = px - ox;
    int ry = py - oy;
    if (root) *root = MWSCR(d)->root;
    if (root_x) *root_x = px;
    if (root_y) *root_y = py;
    if (win_x) *win_x = rx;
    if (win_y) *win_y = ry;
    if (mask) *mask = dp->ptr_state | mw_input_current_mods(d);
    /* The child of `w` under the pointer, or None when the pointer is on `w`
     * itself.  GDK uses this after an implicit grab ends to decide whether the
     * pointer left the grab window; always reporting None made it synthesize a
     * Leave and un-arm buttons. */
    if (child) {
        *child = None;
        if (win) {
            MwWindow *__single c = ((MwWindow *__single)(mw_child_at(win, rx, ry)));
            if (c) *child = c->id;
        }
    }
    return True;
 }}

/* Move the pointer to an absolute root position and emit the crossing and
 * motion events a real server sends on a warp.  GDK (and Motif) track the
 * window under the pointer from EnterNotify; without it a client that warps
 * and then synthesises a click (gdk_test_simulate_button) never arms the
 * target, and GTK's client-side-window hit test finds no window. */
static void ptr_warp(Display *d, int root_x, int root_y)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single root = mw_window(d, MWSCR(d)->root);
    if (!root) return;
    MwWindow *__single top = ((MwWindow *__single)(NULL));
    for (MwWindow *__single c = ((MwWindow *__single)(root->children)); c; c = c->next_sib) {
        if (!c->mapped || !c->tl) continue;
        int ox, oy;
        mw_window_origin(c, &ox, &oy);
        if (root_x >= ox && root_y >= oy &&
            root_x < ox + c->w && root_y < oy + c->h) { top = c; break; }
    }
    if (!top) return;
    int ox, oy;
    mw_window_origin(top, &ox, &oy);
    dp->ptr_toplevel = top;
    dp->ptr_surf_x = root_x - ox;
    dp->ptr_surf_y = root_y - oy;
    int off = top->tl ? mw_toplevel_content_offset(top->tl) : 0;
    int rx = dp->ptr_surf_x, ry = dp->ptr_surf_y - off;
    MwWindow *__single deep = ((MwWindow *__single)((ry >= 0) ? mw_deepest_at(top, rx, ry, NULL, NULL) : NULL));
    if (deep != dp->ptr_focus) ptr_set_focus(d, deep, rx, ry);
    dp->ptr_x = rx; dp->ptr_y = ry;
    if (deep) {
        XEvent ev;
        pt_event(d, deep, &ev, MotionNotify, rx, ry, mw_input_current_mods(d),
                 0, NotifyNormal, 0);
        ev.xmotion.window = deep->id;
        mw_put_event(d, &ev);
    }
    mw_pointer_update_cursor(d, deep);
 }}

int XWarpPointer(Display *d, Window src, Window dest, int sx, int sy,
                 unsigned int sw, unsigned int sh, int dx, int dy)
{__unsafe { 
    (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
    if (dest == None) {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        int tx = 0, ty = 0;
        if (dp->ptr_toplevel) mw_window_origin(dp->ptr_toplevel, &tx, &ty);
        ptr_warp(d, tx + dp->ptr_x + dx, ty + dp->ptr_y + dy);
        return 1;
    }
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dest)));
    if (!w) return 1;
    int wx, wy;
    mw_window_origin(w, &wx, &wy);
    ptr_warp(d, wx + dx, wy + dy);
    return 1;
 }}

int XChangePointerControl(Display *d, Bool do_accel, Bool do_thresh,
                          int accel_num, int accel_denom, int threshold)
{__unsafe {  (void)d;(void)do_accel;(void)do_thresh;(void)accel_num;(void)accel_denom;(void)threshold; return 1;  }}

int XGetPointerControl(Display *d, int *accel_num, int *accel_denom, int *threshold)
{__unsafe {  (void)d; if (accel_num)*accel_num=2; if (accel_denom)*accel_denom=1; if (threshold)*threshold=4; return 1;  }}

int XGetPointerMapping(Display *d, unsigned char *map, int nmap)
{__unsafe {  (void)d; if (nmap > 0) ((unsigned char *__unsafe_indexable)(map))[0]=1; if (nmap>1) ((unsigned char *__unsafe_indexable)(map))[1]=2; if (nmap>2) ((unsigned char *__unsafe_indexable)(map))[2]=3; return 3;  }}

int XSetPointerMapping(Display *d, _Xconst unsigned char *map, int nmap)
{__unsafe {  (void)d;(void)map;(void)nmap; return MappingSuccess;  }}

