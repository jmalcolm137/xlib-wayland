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

/* Wayland protocol listener registration takes type-erased callback data. */

/* Wayland surfaces carry a type-erased MwWindow user-data pointer; restore
 * the concrete window type at this audited callback boundary. */
MwWindow *mw_input_window_for_surface(Display *d, struct wl_surface *s)
{
    if (!s) return NULL;
    MwWindow *__single w = mw_wl_cb_window(wl_surface_get_user_data(s));
    if (w && w->d == d && w->tl && w->tl->surface == s)
        return w;
    return NULL;
 }

/* The core state of the keyboard: all eight modifiers (Lock, Num Lock and
 * AltGr included, which X clients see in event state) and the group. */
unsigned int mw_input_current_mods(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct xkb_state *__single st = ((struct xkb_state *__single)(dp->xkb_state));
    return st ? mw_core_state(d, st) : 0;
 }

#define MW_MOTION_MASKS (PointerMotionMask | ButtonMotionMask | \
                         Button1MotionMask | Button2MotionMask | \
                         Button3MotionMask | Button4MotionMask | Button5MotionMask)

/* X event propagation: starting at `from`, the first window up the tree that
 * selected the event (`mask`; for motion, any motion mask that applies to
 * `state`), unless a window on the way lists it in its do_not_propagate_mask.
 * *subwindow is the child of that window on the path (None when it is `from`
 * itself).  NULL when nobody selected it. */
MwWindow *_Nullable mw_propagate(MwWindow *from, long mask, unsigned int state,
                                 Window *subwindow)
{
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
 }

/* Offset of a window's content origin from its top-level surface origin.
 * Wayland gives pointer coordinates relative to the surface, so event
 * coordinates must be computed against this, not the fake X root position
 * (which for a menu or a geometrically placed window is non-zero). */
void mw_input_origin_rel(MwWindow *w, int *ox, int *oy)
{
    int x = 0, y = 0;
    for (MwWindow *__single n = ((MwWindow *__single)(w)); n && !n->tl; n = n->parent) { x += n->x; y += n->y; }
    *ox = x; *oy = y;
 }

#define MW_NO_XI2 1

/* Fill an untagged XEvent union via typed member views forged at this
 * audited event-construction boundary. */
static void pt_event(Display *d, MwWindow *w, XEvent *ev, int type,
                     int rx, int ry, unsigned int state, int detail,
                     int mode, int kind)
{
    int wx, wy;
    mw_input_origin_rel(w, &wx, &wy);
    memset(ev, 0, sizeof *ev);
    XAnyEvent *any = mw_event_any(ev);
    XButtonEvent *be = mw_event_button(ev);
    any->type = type;
    any->display = d;
    any->serial = MWD(d)->serial++;
    any->send_event = False;
    be->root = MWSCR(d)->root;
    be->subwindow = None;
    be->time = mw_now();
    be->x = rx - wx;
    be->y = ry - wy;
    /* x_root/y_root must be screen (root-relative) coordinates, not
     * coordinates within the toplevel: Motif translates widget positions to
     * root coordinates when checking visibility, so a missing origin offset
     * makes dialog buttons fail to activate. */
    {
        int ax, ay;
        mw_window_origin(w, &ax, &ay);
        be->x_root = ax + be->x;
        be->y_root = ay + be->y;
    }
    be->state = state;
    be->button = (unsigned int)detail;
    be->same_screen = True;
    if (type == EnterNotify || type == LeaveNotify) {
        /* XCrossingEvent's same_screen/focus/state follow a different layout
         * from XButtonEvent's, so fill them through the crossing member. */
        MwWindow *__single f = ((MwWindow *__single)(MWD(d)->kbd_focus));
        bool in_focus = false;
        for (MwWindow *__single a = ((MwWindow *__single)(w)); f && a; a = a->parent)
            if (a == f) { in_focus = true; break; }
        XCrossingEvent *ce = mw_event_crossing(ev);
        ce->same_screen = True;
        ce->focus = in_focus;
        ce->state = state;
    }
    /* Mirror the event as XInput2 for windows that selected it (4/5 =
     * ButtonPress/Release, 6 = Motion, 7/8 = Enter/Leave). */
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
        if (xi && kind != MW_NO_XI2) {
            if (cross)
                mw_xi2_crossing(d, w->id, xi, mode, detail, 2, 2, 0,
                                be->x, be->y, be->time);
            else
                mw_xi2_event(d, w->id, xi, detail, 2, 2,
                             be->x, be->y, be->time);
        }
    }
    (void)mode;
}

static MwToplevel *_Nullable win_toplevel(MwWindow *_Nullable w)
{
    for (MwWindow *__single p = ((MwWindow *__single)(w)); p; p = p->parent)
        if (p->tl) return p->tl;
    return NULL;
 }

/* Nesting depth of a window's popup chain (1 for an ordinary toplevel).  Used
 * to pick the deepest popup in a compositor enter burst. */
/* Pointer position in the coordinate space of the toplevel that owns `w`. */
static void ptr_in_win_space(Display *d, MwWindow *w, int *x, int *y)
{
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
 }

static int win_depth(MwWindow *w)
{
    int n = 0;
    MwToplevel *__single tl = (w && w->tl) ? w->tl : NULL;
    while (tl) {
        n++;
        tl = (tl->parent_tl && tl->parent_tl->tl) ? tl->parent_tl->tl : NULL;
    }
    return n;
 }

/* One crossing event, reported only to `w` itself (crossing events do not
 * propagate). */
static void cross_one(Display *d, MwWindow *_Nullable w, int type, int mode, int detail,
                      int rx, int ry, Window subwindow)
{
    if (!w) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: crossing %s -> 0x%lx at %d,%d mode=%d detail=%d\n",
                type == EnterNotify ? "Enter" : "Leave", w->id, rx, ry, mode, detail);
    XEvent ev;
    bool virt = detail == NotifyVirtual || detail == NotifyNonlinearVirtual;
    pt_event(d, w, &ev, type, rx, ry, mw_input_current_mods(d) | MWD(d)->ptr_state,
             detail, mode, virt ? MW_NO_XI2 : 0);
    XCrossingEvent *ce = mw_event_crossing(&ev);
    ce->mode = mode;
    ce->detail = detail;
    ce->subwindow = subwindow;
    if (!(w->event_mask & (type == EnterNotify ? EnterWindowMask : LeaveWindowMask)))
        return;
    XAnyEvent *any = mw_event_any(&ev);
    any->window = w->id;
    mw_put_event(d, &ev);
}

static bool inside(MwWindow *a, MwWindow *_Nullable w)
{
    for (MwWindow *__single p = ((MwWindow *__single)(w)); p; p = p->parent)
        if (p == a) return true;
    return false;
 }

/* The child of `anc` on the path down to `w` (w must be inside anc). */
static MwWindow *child_toward(MwWindow *anc, MwWindow *w)
{
    MwWindow *__single cur = ((MwWindow *__single)(w));
    while (cur && cur->parent != anc) cur = cur->parent;
    if (!cur) return anc;
    return cur;
 }

/* The X crossing events for the pointer moving from `from` to `to`, either
 * of which may be NULL (outside this client's windows).  Windows between the
 * two get the virtual crossings X sends, with the details X uses: Inferior /
 * Ancestor / Virtual when one contains the other, Nonlinear(Virtual)
 * otherwise.  (rx,ry) is the pointer in `to`'s toplevel space; `from`'s side
 * is computed from the current pointer. */
static void pointer_cross(Display *d, MwWindow *_Nullable from,
                          MwWindow *_Nullable to, int mode,
                          int rx, int ry)
{
    if (from == to) return;
    int lx = 0, ly = 0;
    if (from) ptr_in_win_space(d, from, &lx, &ly);
    if (from && to && inside(from, to)) {
        cross_one(d, from, LeaveNotify, mode, NotifyInferior, lx, ly,
                  child_toward(from, to)->id);
        for (MwWindow *__single w = ((MwWindow *__single)(child_toward(from, to))); w != to; w = child_toward(w, to))
            cross_one(d, w, EnterNotify, mode, NotifyVirtual, rx, ry,
                      child_toward(w, to)->id);
        cross_one(d, to, EnterNotify, mode, NotifyAncestor, rx, ry, None);
    } else if (from && to && inside(to, from)) {
        cross_one(d, from, LeaveNotify, mode, NotifyAncestor, lx, ly, None);
        for (MwWindow *__single w = ((MwWindow *__single)(from->parent)); w && w != to; w = w->parent)
            cross_one(d, w, LeaveNotify, mode, NotifyVirtual, lx, ly,
                      child_toward(w, from)->id);
        cross_one(d, to, EnterNotify, mode, NotifyInferior, rx, ry,
                  child_toward(to, from)->id);
    } else {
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
                path[n++] = w;
            while (n-- > 0)
                cross_one(d, path[n], EnterNotify, mode, NotifyNonlinearVirtual,
                          rx, ry, child_toward(path[n], to)->id);
            cross_one(d, to, EnterNotify, mode, NotifyNonlinear, rx, ry, None);
        }
    }
 }

/* Move the pointer focus to `deep`, emitting the X crossing events. */
static void ptr_set_focus(Display *d, MwWindow *_Nullable deep, int rx, int ry)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (deep == dp->ptr_focus) return;
    MwWindow *__single from = ((MwWindow *__single)(dp->ptr_focus));
    dp->ptr_focus = deep;
    pointer_cross(d, from, deep, NotifyNormal, rx, ry);
 }

/* Move the pointer to `w` as if it had been entered (crossing events and
 * all); used by the unit tests. */
void mw_pointer_move_to(Display *d, MwWindow *_Nullable w)
{
    int x = 0, y = 0;
    if (w) ptr_in_win_space(d, w, &x, &y);
    ptr_set_focus(d, w, x, y);
 }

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
{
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
        dp->ptr_toplevel = top;
        dp->ptr_wl_surface = surf;
        dp->ptr_surf_x = sx;
        dp->ptr_surf_y = sy;
        int off = top->tl ? mw_toplevel_content_offset(top->tl) : 0;
        ptr_set_focus(d, deep, sx, sy - off);
        mw_pointer_update_cursor(d, deep);
    } else {
        ptr_set_focus(d, NULL, 0, 0);
        dp->ptr_toplevel = NULL;
        dp->ptr_wl_surface = NULL;
        mw_pointer_update_cursor(d, NULL);
    }
 }

static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy)
{
    (void)p;
    Display *__single d = mw_wl_cb_display(data);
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
 }

static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial,
                      struct wl_surface *surface)
{
    (void)p; (void)serial;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->open_menu) {
        dp->ptr_defer_active = true;
        return;
    }
    if (dp->ptr_wl_surface && surface != dp->ptr_wl_surface)
        return;
    if (MW_TRACE()) fprintf(stderr, "MW: ptr_leave (wl)\n");
    mw_dnd_maybe_start(d);
    if (dp->ptr_focus) {
        MwWindow *__single from = ((MwWindow *__single)(dp->ptr_focus));
        dp->ptr_focus = NULL;
        pointer_cross(d, from, NULL, NotifyNormal, 0, 0);
    }
    dp->ptr_toplevel = NULL;
    dp->ptr_wl_surface = NULL;
 }

/* ---- faithful pointer-grab layer ---- */

bool mw_input_is_ancestor(MwWindow *a, MwWindow *_Nullable w)
{
    for (MwWindow *__single p = ((MwWindow *__single)(w)); p; p = p->parent)
        if (p == a) return true;
    return false;
 }


bool mw_input_same_toplevel(MwWindow *_Nullable a, MwWindow *_Nullable b)
{
    return win_toplevel(a) == win_toplevel(b);
 }

/* An override-redirect menu/popup window.  X does not move the input focus to
 * one: such a window is the compositor's xdg_popup, whose grab makes the
 * compositor focus the popup surface -- but that focus is not the X input
 * focus, which stays on the application's own toplevel. */
bool mw_input_is_transient_popup(MwWindow *_Nullable w)
{
    return w && (w->override_redirect || (w->tl && w->tl->is_popup));
 }

/* True when the pointer/keyboard focus is moving into the open menu popup that
 * `w`'s toplevel owns (rather than leaving the application). */
bool mw_input_focus_moving_into_popup(Display *d, MwWindow *_Nullable w)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return w && dp->open_menu && dp->open_menu->popup_parent &&
           mw_input_same_toplevel(dp->open_menu->popup_parent, w);
 }

/* Deepest window under the pointer, plus position relative to the toplevel. */
static MwWindow *_Nullable ptr_deepest(Display *d, int *rx, int *ry)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    *rx = dp->ptr_surf_x;
    *ry = dp->ptr_surf_y;
    if (!dp->ptr_toplevel) return NULL;
    int off = dp->ptr_toplevel->tl ? mw_toplevel_content_offset(dp->ptr_toplevel->tl) : 0;
    *ry = dp->ptr_surf_y - off;
    if (*ry < 0) return NULL;
    return mw_deepest_at(dp->ptr_toplevel, *rx, *ry, NULL, NULL);
 }

static void crossing(Display *d, MwWindow *_Nullable w, int type, int mode,
                     int detail, int rx, int ry)
{
    cross_one(d, w, type, mode, detail, rx, ry, None);
 }

/* Report a pointer event (button or motion) the X way.  Assembles XButtonEvent
 * through the untagged XEvent union at this event-delivery boundary.  An active grab with
 * owner_events reports it normally when some window of the client selected
 * it, and otherwise to the grab window if the grab's mask selects it; an
 * implicit grab (the press window) is a grab without owner_events whose mask
 * is that window's own selection; with no grab the event propagates up from
 * the window under the pointer.  Returns the window it went to, or NULL. */
static MwWindow *_Nullable pointer_deliver(Display *d, MwWindow *_Nullable deep, int type,
                                 int rx, int ry, unsigned int state,
                                 int detail, long mask)
{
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
    mw_event_button(&ev)->subwindow = sub;
    mw_event_any(&ev)->window = t->id;
    mw_put_event(d, &ev);
    return t;
}

static void ptr_motion(void *data, struct wl_pointer *p, uint32_t time,
                       wl_fixed_t sx, wl_fixed_t sy)
{
    (void)p; (void)time;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->ptr_surf_x = wl_fixed_to_int(sx);
    dp->ptr_surf_y = wl_fixed_to_int(sy);
    int rx, ry;
    MwWindow *__single deep = ((MwWindow *__single)(ptr_deepest(d, &rx, &ry)));
    dp->ptr_x = rx; dp->ptr_y = ry;

    bool hover_changed = (deep != dp->ptr_focus);
    if (deep && deep != dp->ptr_focus) ptr_set_focus(d, deep, rx, ry);
    if (hover_changed) mw_pointer_update_cursor(d, deep);

    if (dp->ptr_grab_active && !dp->ptr_grab_window) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
        dp->ptr_grab_mask = 0;
    }

    pointer_deliver(d, deep, MotionNotify, rx, ry,
                    mw_input_current_mods(d) | dp->ptr_state, 0, MW_MOTION_MASKS);
 }

/* Does a passive grab registered for `grab_mods` fire for an event whose
 * state is `state`?  AnyModifier matches everything; otherwise the key
 * modifiers must be equal.  Caps Lock and Num Lock (Mod2) are ignored:
 * toolkits register a grab once per lock combination, and treating them as
 * significant only made a grab miss whenever a lock was on. */
bool mw_grab_mods_match(unsigned int grab_mods, unsigned int state)
{
    if (grab_mods & AnyModifier) return true;
    const unsigned int ignore = LockMask | Mod2Mask;
    return ((grab_mods ^ state) & 0xff & ~ignore) == 0;
 }

/* Is a MotionNotify with pointer state `state` selected by `mask`?
 * PointerMotionMask always; ButtonMotionMask while any button is held;
 * ButtonNMotionMask while button N is held (its bit coincides with ButtonNMask
 * in the state). */
bool mw_motion_selected(long mask, unsigned int state)
{
    const unsigned int buttons = Button1Mask | Button2Mask | Button3Mask |
                                 Button4Mask | Button5Mask;
    if (mask & PointerMotionMask) return true;
    if ((mask & ButtonMotionMask) && (state & buttons)) return true;
    return ((unsigned long)mask & state & buttons) != 0;
 }

/* Linux input button code -> X button number, as the X.Org libinput driver
 * maps them: left/middle/right are 1/2/3 (BTN_RIGHT is 0x111 but X button 3),
 * and BTN_SIDE onwards start at 8, past the wheel buttons 4-7.  0 for codes
 * that are not mouse buttons. */
unsigned int mw_wl_button_to_x(uint32_t code)
{
    switch (code) {
    case 0x110: return 1;                 /* BTN_LEFT */
    case 0x112: return 2;                 /* BTN_MIDDLE */
    case 0x111: return 3;                 /* BTN_RIGHT */
    default:
        if (code >= 0x113 && code <= 0x117) return 8 + (code - 0x113);
        return 0;
    }
 }

static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial,
                       uint32_t time, uint32_t button, uint32_t state)
{
    (void)p; (void)time;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned int xbutton = mw_wl_button_to_x(button);
    if (xbutton == 0) return;
    bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;

    dp->last_input_serial = serial;
    if (pressed) dp->last_press_serial = serial;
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

    if (dp->ptr_grab_active && !dp->ptr_grab_window) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
        dp->ptr_grab_mask = 0;
    }

    long bit = pressed ? ButtonPressMask : ButtonReleaseMask;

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

    if (pressed && !dp->ptr_grab_active && !dp->implicit_grab)
        dp->implicit_grab = target;
    if (!pressed && dp->ptr_state == 0) {
        if (dp->ptr_grab_temporary) { dp->ptr_grab_active = false; dp->ptr_grab_temporary = false; }
        dp->implicit_grab = NULL;
    }
 }

/* Deliver a synthetic ButtonRelease to the window Motif's drag grabbed.  When
 * the shim hands a drag to the compositor (mw_dnd_maybe_start) the pointer is
 * routed by Wayland, so Motif never sees the real release and its drag would
 * stay active with the pointer grabbed.  This gives it the release that ends
 * the drag through the legacy XEvent button union. */
void mw_pointer_synthetic_release(Display *d, unsigned int xbutton)
{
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
    if (want) { mw_event_button(&ev)->window = target->id; mw_put_event(d, &ev); }
    if (MW_TRACE())
        fprintf(stderr, "MW: synthetic ButtonRelease -> 0x%lx\n", target->id);

    if (dp->ptr_grab_temporary) {
        dp->ptr_grab_active = false;
        dp->ptr_grab_temporary = false;
    }
    dp->implicit_grab = NULL;
}

/* One wheel click as the X button clients expect: 4/5 vertical, 6/7 horizontal.
 * Wayland's positive direction is down/right, which X reports as 5 and 7. */
static void wheel_click(Display *d, int axis, int dir)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned int b;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) b = dir > 0 ? 5 : 4;
    else                                         b = dir > 0 ? 7 : 6;
    unsigned int st = mw_input_current_mods(d) | dp->ptr_state;
    MwWindow *__single deep = ((MwWindow *__single)(dp->ptr_focus));
    pointer_deliver(d, deep, ButtonPress, dp->ptr_x, dp->ptr_y, st, (int)b,
                    ButtonPressMask);
    pointer_deliver(d, deep, ButtonRelease, dp->ptr_x, dp->ptr_y, st, (int)b,
                    ButtonReleaseMask);
 }

/* Wayland delivers scroll on the axis, in surface-local coordinates; X clients
 * instead expect wheel-button clicks.  A wheel also carries a discrete step
 * count (axis_discrete, or axis_value120 once the seat is v8), which is the
 * reliable number of detents; the continuous value is the fallback for
 * touchpads and for compositors that send only that.  Events are collected for
 * the frame and turned into clicks in ptr_frame. */
static void ptr_axis(void *data, struct wl_pointer *p, uint32_t time,
                     uint32_t axis, wl_fixed_t value)
{
    (void)p; (void)time;
    if (axis > 1) return;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->scroll_cont[axis] += wl_fixed_to_double(value) / 10.0;
 }

static void ptr_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d;(void)p;(void)s; }
static void ptr_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d;(void)p;(void)t;(void)a; }

static void ptr_axis_discrete(void *data, struct wl_pointer *p, uint32_t axis, int32_t v)
{
    (void)p;
    if (axis > 1) return;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->scroll_step[axis] += v;
    MWD(d)->scroll_have_step[axis] = true;
 }

static void ptr_axis_value120(void *data, struct wl_pointer *p, uint32_t axis, int32_t v)
{
    (void)p;
    if (axis > 1) return;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->scroll_step[axis] += (double)v / 120.0;
    MWD(d)->scroll_have_step[axis] = true;
 }

static void ptr_frame(void *data, struct wl_pointer *p)
{
    (void)p;
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (int a = 0; a < 2; a++) {
        double delta;
        if (!dp->scroll_cont[a] && !dp->scroll_have_step[a]) continue;
        delta = dp->scroll_have_step[a] ? dp->scroll_step[a] : dp->scroll_cont[a];
        dp->scroll_cont[a] = 0;
        dp->scroll_step[a] = 0;
        dp->scroll_have_step[a] = false;
        dp->scroll_acc[a] += delta;
        while (dp->scroll_acc[a] >= 1.0)  { wheel_click(d, a, +1); dp->scroll_acc[a] -= 1.0; }
        while (dp->scroll_acc[a] <= -1.0) { wheel_click(d, a, -1); dp->scroll_acc[a] += 1.0; }
    }
 }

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
{
    if (!surface) return;
    MwWindow *__single top = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    if (!top) return;
    int dev = mw_xi2_touch_device(d);
    if (!dev) dev = 6;
    int off = top->tl ? mw_toplevel_content_offset(top->tl) : 0;
    mw_xi2_touch(d, top->id, evtype, id, dev, dev,
                 wl_fixed_to_double(sx), wl_fixed_to_double(sy) - off, time);
 }

static void touch_down(void *data, struct wl_touch *t, uint32_t serial,
                       uint32_t time, struct wl_surface *surface, int32_t id,
                       wl_fixed_t x, wl_fixed_t y)
{
    (void)t; (void)serial;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->touch_surface = surface;
    MWD(d)->touch_lx = x;
    MWD(d)->touch_ly = y;
    touch_send(d, surface, MW_XI_TOUCHBEGIN, id, x, y, time);
 }

static void touch_up(void *data, struct wl_touch *t, uint32_t serial,
                     uint32_t time, int32_t id)
{
    (void)t; (void)serial;
    Display *__single d = mw_wl_cb_display(data);
    touch_send(d, MWD(d)->touch_surface, MW_XI_TOUCHEND, id,
               MWD(d)->touch_lx, MWD(d)->touch_ly, time);
 }

static void touch_motion(void *data, struct wl_touch *t, uint32_t time,
                         int32_t id, wl_fixed_t x, wl_fixed_t y)
{
    (void)t;
    Display *__single d = mw_wl_cb_display(data);
    MWD(d)->touch_lx = x;
    MWD(d)->touch_ly = y;
    touch_send(d, MWD(d)->touch_surface, MW_XI_TOUCHUPDATE, id, x, y, time);
 }

static void touch_frame(void *data, struct wl_touch *t) { (void)data; (void)t; }
static void touch_cancel(void *data, struct wl_touch *t) { (void)data; (void)t; }
static void touch_shape(void *data, struct wl_touch *t, int32_t id,
                        wl_fixed_t x, wl_fixed_t y)
{ (void)data; (void)t; (void)id; (void)x; (void)y; }
static void touch_orientation(void *data, struct wl_touch *t, int32_t id,
                              wl_fixed_t o)
{ (void)data; (void)t; (void)id; (void)o; }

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
{
    for (size_t i = 0; i < mw_table_cap(d); i++) {
        MwObjKind kind = MW_OBJ_FREE;
        XID id = 0;
        if (!mw_table_entry(d, i, &kind, &id) || kind != MW_OBJ_WINDOW)
            continue;
        MwWindow *__single w = mw_window(d, id);
        if (w && w->tl && w->tl->ptr_observer)
            mw_input_unobserve_toplevel(d, w->tl);
    }
 }

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps)
{
    Display *__single d = mw_wl_cb_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->seat_caps = caps;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !dp->wl_keyboard) {
        dp->wl_keyboard = wl_seat_get_keyboard(seat);
        if (dp->wl_keyboard)
            wl_keyboard_add_listener(dp->wl_keyboard, &mw_keyboard_listener, mw_wl_cb_data_display(d));
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && dp->wl_keyboard) {
        wl_keyboard_destroy(dp->wl_keyboard);
        dp->wl_keyboard = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !dp->wl_pointer) {
        dp->wl_pointer = wl_seat_get_pointer(seat);
        if (dp->wl_pointer) {
            wl_pointer_add_listener(dp->wl_pointer, &pointer_listener, mw_wl_cb_data_display(d));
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
            wl_touch_add_listener(dp->wl_touch, &touch_listener, mw_wl_cb_data_display(d));
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && dp->wl_touch) {
        wl_touch_destroy(dp->wl_touch);
        dp->wl_touch = NULL;
    }
 }

static void seat_name(void *data, struct wl_seat *seat, const char *name)
{ (void)data; (void)seat; (void)name; }

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_caps,
    .name = seat_name,
};

void mw_input_init(Display *d, struct wl_seat *seat)
{
    MWD(d)->seat_caps = 0;
    wl_seat_add_listener(seat, &seat_listener, mw_wl_cb_data_display(d));
 }

void mw_input_fini(Display *d)
{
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
 }

/* ------------------------------------------------------------- grabs */

int XGrabPointer(Display *d, Window grab_window, Bool owner_events,
                 unsigned int event_mask, int pointer_mode, int keyboard_mode,
                 Window confine_to, Cursor cursor, Time time)
{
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
 }

int XUngrabPointer(Display *d, Time time)
{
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
 }

/* The compositor dismissed a popup (xdg_popup.popup_done): its Wayland grab is
 * gone, so a modeled XGrabPointer on the dead popup must not keep stranding
 * input on it.  Unlike XUngrabPointer this emits no crossing events -- the
 * popup is being unmapped anyway -- it just stops routing presses to it. */
void mw_pointer_drop_grab(Display *d, MwWindow *win)
{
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
 }

int XGrabButton(Display *d, unsigned int button, unsigned int modifiers,
                Window grab_window, Bool owner_events, unsigned int event_mask,
                int pointer_mode, int keyboard_mode, Window confine_to,
                Cursor cursor)
{
    (void)confine_to;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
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
 }

int XUngrabButton(Display *d, unsigned int button, unsigned int modifiers,
                  Window grab_window)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBtnGrab *__single prev = NULL;
    MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs));
    while (g) {
        MwBtnGrab *__single next = ((MwBtnGrab *__single)(g->next));
        if (g->window == grab_window &&
            (g->button == button || button == AnyButton) &&
            (g->modifiers == modifiers || modifiers == AnyModifier)) {
            if (prev) prev->next = next;
            else dp->btn_grabs = next;
            free(g);
        } else {
            prev = g;
        }
        g = next;
    }
    return 1;
 }

int XGrabKey(Display *d, int keycode, unsigned int modifiers, Window grab_window,
             Bool owner_events, int pointer_mode, int keyboard_mode)
{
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
 }

int XUngrabKey(Display *d, int keycode, unsigned int modifiers, Window grab_window)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwKeyGrab *__single prev = NULL;
    MwKeyGrab *__single g = ((MwKeyGrab *__single)(dp->key_grabs));
    while (g) {
        MwKeyGrab *__single next = ((MwKeyGrab *__single)(g->next));
        if (g->window == grab_window &&
            (g->keycode == keycode || keycode == AnyKey) &&
            (g->modifiers == modifiers || modifiers == AnyModifier)) {
            if (prev) prev->next = next;
            else dp->key_grabs = next;
            free(g);
        } else {
            prev = g;
        }
        g = next;
    }
    return 1;
 }

int XGrabKeyboard(Display *d, Window w, Bool owner_events, int pointer_mode,
                  int keyboard_mode, Time time)
{
    (void)pointer_mode; (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->kbd_grab_window = mw_window(d, w);
    dp->kbd_grab_owner = owner_events;
    dp->kbd_grab_mode = keyboard_mode;
    return GrabSuccess;
 }

int XUngrabKeyboard(Display *d, Time time)
{
    (void)time;
    MWD(d)->kbd_grab_window = NULL;
    return 1;
 }

int XChangeActivePointerGrab(Display *d, unsigned int event_mask, Cursor cursor,
                             Time time)
{
    (void)time;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->ptr_grab_mask = event_mask;
    if (cursor != None) mw_set_pointer_cursor(d, cursor);
    return 1;
 }

/* --------------------------------------------- global pointer observation */

static void obs_position(void *data,
                         struct ext_input_position_observer_v1 *observer,
                         struct wl_surface *surface, uint32_t instance,
                         int32_t relative_x, int32_t relative_y)
{
    (void)observer; (void)instance;
    Display *__single d = mw_wl_cb_display(data);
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
 }

static const struct ext_input_position_observer_v1_listener obs_listener = {
    .position = obs_position,
};

void mw_input_observe_toplevel(Display *d, MwToplevel *tl)
{
    if (!d || !tl || tl->is_popup || !tl->surface || tl->ptr_observer) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->input_observation_mgr || !dp->wl_pointer) return;
    tl->ptr_observer = ext_input_observation_manager_v1_create_pointer_observer(
        dp->input_observation_mgr, dp->wl_pointer, tl->surface);
    if (!tl->ptr_observer) return;
    ext_input_position_observer_v1_add_listener(tl->ptr_observer, &obs_listener, mw_wl_cb_data_display(d));
 }

void mw_input_unobserve_toplevel(Display *d, MwToplevel *tl)
{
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
 }

void mw_input_ensure_observers(Display *d)
{
    if (!d) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->input_observation_mgr || !dp->wl_pointer) return;
    for (size_t i = 0; i < mw_table_cap(d); i++) {
        MwObjKind kind = MW_OBJ_FREE;
        XID id = 0;
        if (!mw_table_entry(d, i, &kind, &id) || kind != MW_OBJ_WINDOW)
            continue;
        MwWindow *__single w = mw_window(d, id);
        if (w && w->tl && !w->tl->is_popup && !w->tl->ptr_observer)
            mw_input_observe_toplevel(d, w->tl);
    }
 }

Bool XQueryPointer(Display *d, Window w, Window *_Nullable root,
                   Window *_Nullable child, int *_Nullable root_x,
                   int *_Nullable root_y, int *_Nullable win_x,
                   int *_Nullable win_y, unsigned int *_Nullable mask)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->input_observation_mgr && !dp->global_ptr_observe) {
        dp->global_ptr_observe = true;
        mw_input_ensure_observers(d);
    }
    mw_process_events(d, false);

    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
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
    if (child) {
        *child = None;
        if (win) {
            MwWindow *__single c = ((MwWindow *__single)(mw_child_at(win, rx, ry)));
            if (c) *child = c->id;
        }
    }
    return True;
 }

/* Move the pointer to an absolute root position and emit the crossing and
 * motion events a real server sends on a warp.  GDK (and Motif) track the
 * window under the pointer from EnterNotify; without it a client that warps
 * and then synthesises a click (gdk_test_simulate_button) never arms the
 * target, and GTK's client-side-window hit test finds no window.  Emits the
 * synthetic motion through the untagged XEvent union. */
static void ptr_warp(Display *d, int root_x, int root_y)
{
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
        mw_event_motion(&ev)->window = deep->id;
        mw_put_event(d, &ev);
    }
    mw_pointer_update_cursor(d, deep);

 }

int XWarpPointer(Display *d, Window src, Window dest, int sx, int sy,
                 unsigned int sw, unsigned int sh, int dx, int dy)
{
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
 }

int XChangePointerControl(Display *d, Bool do_accel, Bool do_thresh,
                          int accel_num, int accel_denom, int threshold)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp) return 0;
    if (do_accel) {
        dp->ptr_accel_num = accel_num;
        dp->ptr_accel_denom = accel_denom;
    }
    if (do_thresh)
        dp->ptr_threshold = threshold;
    return 1;
}

int XGetPointerControl(Display *d, int *_Nullable accel_num,
                       int *_Nullable accel_denom, int *_Nullable threshold)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp) return 0;
    if (accel_num) *accel_num = dp->ptr_accel_num;
    if (accel_denom) *accel_denom = dp->ptr_accel_denom;
    if (threshold) *threshold = dp->ptr_threshold;
    return 1;
}

int XGetPointerMapping(Display *d,
                       unsigned char *__counted_by_or_null(nmap) map, int nmap)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Xwayland exposes the core 10-button mapping.  As in Xlib, the return
     * value is the full map length regardless of the caller's buffer. */
    int n = nmap > 10 ? 10 : nmap;
    if (n < 0) n = 0;
    for (int i = 0; map && i < n; i++)
        map[i] = dp ? dp->ptr_mapping[i] : (unsigned char)(i + 1);
    return 10;
}

int XSetPointerMapping(Display *d,
                       _Xconst unsigned char *__counted_by(nmap) map, int nmap)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* The core request's map length is fixed at 10; other lengths are a
     * BadValue with the length as the error value.  Duplicate nonzero button
     * values are also rejected with BadValue and leave the mapping unchanged. */
    if (nmap != 10) {
        mw_deliver_error(d, BadValue, 116 /* X_SetPointerMapping */, 0,
                         (XID)nmap, 0);
        return MappingSuccess;
    }
    if (!map || !dp) return MappingSuccess;
    for (int i = 0; i < 10; i++) {
        for (int j = i + 1; j < 10; j++) {
            if (map[i] != 0 && map[i] == map[j]) {
                mw_deliver_error(d, BadValue, 116, 0, (XID)map[i], 0);
                return MappingSuccess;
            }
        }
    }
    for (int i = 0; i < 10; i++) dp->ptr_mapping[i] = map[i];
    return MappingSuccess;
}

