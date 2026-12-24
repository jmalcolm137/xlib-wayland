/* window.c — the in-process X window tree and window-management API. */
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"
#include <X11/Xproto.h>

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* --------------------------------------------------------------- helpers */

static bool is_root(Display *d, MwWindow *w)
{ 
    return w && w->id == MWSCR(d)->root;
 }

/* Resolve a window's background to either a tiling pixmap (returned in
 * *pm_out) or a solid pixel (*pix_out).  A window has one background: a
 * pixmap or a pixel.  ParentRelative (and a window that never set a
 * background) walks up the tree, matching X's CopyFromParent inheritance. */
static void effective_background(MwWindow *win, MwPixmap *_Nullable *pm_out,
                                 uint32_t *pix_out)
{
    Display *__single d = ((Display *__single)(win->d));
    if (!d) return;
    uint32_t pix = MWSCR(d)->black_pixel;

    *pm_out = NULL;
    for (MwWindow *__single w = ((MwWindow *__single)(win)); w; w = w->parent) {
        if (w->background_pixmap != None &&
            w->background_pixmap != ParentRelative) {
            Display *__single wd = ((Display *__single)(w->d));
            MwPixmap *__single pm = ((MwPixmap *__single)(wd ? mw_pixmap(wd, w->background_pixmap) : NULL));
            /* Only tile a real (multi-plane) pixmap.  A 1-bit Bitmap
             * background is a stipple whose bits are drawn with the window's
             * foreground/background by Motif, not tiled as-is; tiling it here
             * painted the whole area from the bitmap's dummy pixels. */
            if (pm && pm->surface && pm->w > 0 && pm->h > 0 && pm->depth > 1) {
                *pm_out = pm;
                return;
            }
        } else if (w->background_pixmap == ParentRelative && w->parent) {
            continue;           /* use the parent's background */
        }
        if (w->have_background) {
            pix = (uint32_t)w->background_pixel;
            break;
        }
        if (!w->parent)
            break;
    }
    *pix_out = pix;
 }

/* Fill (x,y,w,h) of a window's own surface with its background, honouring a
 * tiling background pixmap (XSetWindowBackgroundPixmap / CWBackPixmap).  X
 * tiles from the window origin, so the tile phase does not depend on the
 * cleared rectangle.  Without this a window that only set a background
 * pixmap (e.g. CDE's Front-Panel handles) was filled with the default black
 * pixel instead of the pixmap. */
static void paint_background(MwWindow *win, int x, int y, int w, int h)
{
    if (!win || !win->surface || w <= 0 || h <= 0) return;

    MwPixmap *__single _Nullable pm = NULL;
    uint32_t pix = 0;
    effective_background(win, &pm, &pix);

    XRectangle r = { (short)x, (short)y, (unsigned short)w, (unsigned short)h };
    MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(win->surface, NULL, 0, 0, 0)));
    if (!c) return;
    mw_clip_rects(c, &r, 1, 0, 0);
    mw_set_operator(c, GXcopy);

    if (pm && pm->surface) {
        int pw = pm->w, ph = pm->h;
        for (int ty = (y / ph) * ph; ty < y + h; ty += ph)
            for (int tx = (x / pw) * pw; tx < x + w; tx += pw)
                mw_canvas_copy(c, pm->surface, 0, 0, tx, ty, pw, ph);
    } else {
        mw_set_source_argb(c, 0xff000000u | (pix & 0xffffff));
        mw_paint(c);
    }
    mw_canvas_end(c);
 }

void mw_window_ensure_surface(MwWindow *w)
{ 
    if (w->w <= 0 || w->h <= 0) return;
    /* Render at the output's device scale so the client's drawing (core fonts,
     * Xft text, lines and fills) is rasterised at physical resolution; the
     * compositor then presents it 1:1 instead of stretching a 1x buffer.  The
     * scale is part of the surface's identity: if the window moved to an output
     * with a different scale, recreate it, or the toplevel frame (which is
     * rebuilt at the current scale every render) would composite it at the
     * wrong size. */
    Display *__single d = ((Display *__single)(w->d));
    if (!d) return;
    int sc = mw_display_scale(d);
    /* The surface is the window's backing store, so it must match the window's
     * current size as well as its scale.  Checking only the scale left the
     * surface at whatever size the window had when it was created, and cairo
     * silently clips all later drawing to that surface -- so a window that was
     * created small and then resized (any client-side window, an XmText as it
     * grows) drew only as far as the old surface reached and the rest of it
     * stayed blank until something else forced a fresh allocation. */
    if (w->surface && w->surface_valid &&
        mw_surface_scale(w->surface) == sc &&
        mw_surface_width(w->surface) == w->w &&
        mw_surface_height(w->surface) == w->h)
        return;
    if (w->surface) mw_surface_destroy(w->surface);
    w->surface = mw_surface_create_scaled(w->w, w->h, sc);
    w->surface_valid = true;
    paint_background(w, 0, 0, w->w, w->h);
 }

void mw_window_origin(MwWindow *win, int *x, int *y)
{ 
    int ax = 0, ay = 0;
    for (MwWindow *__single w = ((MwWindow *__single)(win)); w; w = w->parent) { ax += w->x; ay += w->y; }
    *x = ax; *y = ay;
 }

/* Mapped, and so is every ancestor below the root.  The root itself is
 * always viewable (it is never mapped through mw_map_window). */
bool mw_window_is_viewable(MwWindow *win)
{ 
    if (!win) return false;
    for (MwWindow *__single w = ((MwWindow *__single)(win)); w && w->parent; w = w->parent)
        if (!w->mapped) return false;
    return true;
 }

static void unlink_child(MwWindow *win)
{ 
    if (win->prev_sib) win->prev_sib->next_sib = win->next_sib;
    else if (win->parent) win->parent->children = win->next_sib;
    if (win->next_sib) win->next_sib->prev_sib = win->prev_sib;
    else if (win->parent) win->parent->last_child = win->prev_sib;
    win->parent = NULL; win->next_sib = win->prev_sib = NULL;
 }

static void link_top(MwWindow *parent, MwWindow *win)
{ 
    win->parent = parent;
    win->prev_sib = parent->last_child;
    win->next_sib = NULL;
    if (parent->last_child) parent->last_child->next_sib = win;
    else parent->children = win;
    parent->last_child = win;
 }

static void link_bottom(MwWindow *parent, MwWindow *win)
{ 
    win->parent = parent;
    win->next_sib = parent->children;
    win->prev_sib = NULL;
    if (parent->children) parent->children->prev_sib = win;
    else parent->last_child = win;
    parent->children = win;
 }

static void link_above(MwWindow *parent, MwWindow *win, MwWindow *sib)
{ 
    win->parent = parent;
    win->prev_sib = sib;
    win->next_sib = sib->next_sib;
    if (sib->next_sib) sib->next_sib->prev_sib = win;
    else parent->last_child = win;
    sib->next_sib = win;
 }

static void link_below(MwWindow *parent, MwWindow *win, MwWindow *sib)
{ 
    win->parent = parent;
    win->next_sib = sib;
    win->prev_sib = sib->prev_sib;
    if (sib->prev_sib) sib->prev_sib->next_sib = win;
    else parent->children = win;
    sib->prev_sib = win;
 }

static bool windows_overlap(const MwWindow *a, const MwWindow *b)
{ 
    int ax2 = a->x + a->w + 2 * a->border_width;
    int ay2 = a->y + a->h + 2 * a->border_width;
    int bx2 = b->x + b->w + 2 * b->border_width;
    int by2 = b->y + b->h + 2 * b->border_width;
    return a->x < bx2 && ax2 > b->x && a->y < by2 && ay2 > b->y;
 }

static bool window_is_above(const MwWindow *a, const MwWindow *b)
{ 
    for (const MwWindow *__single c = ((const MwWindow *__single)(b->next_sib)); c; c = c->next_sib)
        if (c == a) return true;
    return false;
 }

void mw_window_damage_rect(MwWindow *win, int x, int y, int w, int h)
{ 
    if (!win || w <= 0 || h <= 0) return;
    int ox = x, oy = y;
    MwWindow *__single top = ((MwWindow *__single)(win));
    while (top && !top->tl) {
        ox += top->x;
        oy += top->y;
        top = top->parent;
    }
    if (top && top->tl)
        mw_toplevel_damage_rect(top->tl, ox, oy + top->tl->tb_h, w, h);

    if (win->d && MWD(win->d)->damages) {
        int dx = x, dy = y;
        for (MwWindow *__single n = ((MwWindow *__single)(win)); n; n = n->parent) {
            mw_xdamage_notify(win->d, n->id, dx, dy, w, h);
            dx += n->x;
            dy += n->y;
        }
    }
 }

void mw_window_damage(MwWindow *win)
{ 
    if (!win) return;
    mw_window_damage_rect(win, 0, 0, win->w, win->h);
 }

/* ------------------------------------------------------------ creation */

/* Window creation initializes tree/attributes and emits a CreateNotify
 * through the untagged XEvent union; keep that event-assembly boundary here. */
MwWindow *_Nullable mw_create_window(Display *d, Window parent, int x, int y, int w, int h,
                           int border_width, int depth, unsigned int c_class,
                           Visual *visual, unsigned long valuemask,
                           XSetWindowAttributes *_Nullable attr)
{
(void)visual;          /* one TrueColor visual */
    MwWindow *__single win = ((MwWindow *__single)(calloc(1, sizeof *win)));
    if (!win) return NULL;
    win->id = mw_alloc_id(d);
    win->d = d;
    win->x = x; win->y = y;
    win->w = w; win->h = h;
    win->border_width = border_width;
    /* CopyFromParent (0) means "take the parent's depth".  Storing 0 here made
     * XGetImage build an 8-bit image for every window created with
     * XCreateSimpleWindow (the common case), so readback kept only the low
     * byte of each pixel -- rendercheck saw blue but red=green=0 on all its
     * window destinations. */
    win->c_class = (int)c_class;
    win->input_only = (c_class == InputOnly);
    if (win->input_only) {
        win->depth = 0;
    } else {
        if (depth == 0) {
            MwWindow *__single par = ((MwWindow *__single)(mw_window(d, parent)));
            depth = par ? par->depth
                        : (MWSCR(d)->root_depth ? MWSCR(d)->root_depth : 24);
        }
        win->depth = depth > 0 ? depth : 24;
    }
    win->created = true;
    win->mapped = false;
    win->map_state = IsUnmapped;
    win->background_pixel = MWSCR(d)->black_pixel;
    win->border_pixel = MWSCR(d)->black_pixel;
    win->colormap = MWSCR(d)->cmap;
    win->cursor = None;
    win->bit_gravity = ForgetGravity;
    win->win_gravity = NorthWestGravity;
    win->backing_store = NotUseful;
    win->backing_planes = 0xffffffffUL;   /* Xorg default: 32-bit AllPlanes */
    win->event_mask = 0;

    if (attr) {
        /* A window has a single background: a pixel or a pixmap.  A None
         * background pixmap does not count as "having" a background, so the
         * window still inherits its parent's (see effective_background). */
        if (valuemask & CWBackPixel)    { win->background_pixel = attr->background_pixel; win->background_pixmap = None; win->have_background = true; }
        if (valuemask & CWBackPixmap)   { win->background_pixmap = attr->background_pixmap; if (attr->background_pixmap != None) win->have_background = true; }
        if (valuemask & CWBorderPixel)  win->border_pixel = attr->border_pixel;
        if (valuemask & CWBorderPixmap) win->border_pixmap = attr->border_pixmap;
        if (valuemask & CWBitGravity)   win->bit_gravity = attr->bit_gravity;
        if (valuemask & CWWinGravity)   win->win_gravity = attr->win_gravity;
        if (valuemask & CWBackingStore) win->backing_store = attr->backing_store;
        if (valuemask & CWBackingPlanes)win->backing_planes = attr->backing_planes;
        if (valuemask & CWBackingPixel) win->backing_pixel = attr->backing_pixel;
        if (valuemask & CWSaveUnder)    win->save_under = attr->save_under;
        if (valuemask & CWEventMask)    win->event_mask = attr->event_mask;
        if (valuemask & CWDontPropagate)win->do_not_propagate_mask = attr->do_not_propagate_mask;
        if (valuemask & CWOverrideRedirect) win->override_redirect = attr->override_redirect;
        if (valuemask & CWColormap)     win->colormap = attr->colormap;
        if (valuemask & CWCursor)       win->cursor = attr->cursor;
    }
    win->all_event_masks = win->event_mask;

    mw_register_window(d, win->id, win);
    if (MW_TRACE())
        fprintf(stderr, "MW: XCreateWindow id=0x%lx %dx%d@%d,%d parent=0x%lx class=%u override=%d\n",
                win->id, w, h, x, y, parent, c_class, win->override_redirect);

    if (parent != None) {
        MwWindow *__single par = ((MwWindow *__single)(mw_window(d, parent)));
        if (par) link_top(par, win);
        /* X inherits the background from the parent when the caller asks for
         * CopyFromParent (the usual case, and what all of Xt's widget windows
         * do).  Without this a window that is created or recreated without an
         * explicit background is painted black instead of its parent's
         * colour -- which is what made a resized window's newly exposed area
         * come out black. */
        if (par && !win->have_background && par->have_background) {
            win->background_pixel = par->background_pixel;
            win->have_background = true;
        }
        if (par && (par->event_mask & SubstructureNotifyMask)) {
            XCreateWindowEvent ce;
            memset(&ce, 0, sizeof ce);
            ce.type = CreateNotify; ce.display = d; ce.parent = par->id;
            ce.window = win->id; ce.x = x; ce.y = y;
            ce.width = w; ce.height = h; ce.border_width = border_width;
            ce.override_redirect = win->override_redirect;
            mw_put_event(d, mw_event_from_member(&ce));
        }
    }
    return win;
 }

/* When a menu closes, the open menu becomes the parent menu it nested under --
 * but a top-level menu's popup_parent is the ordinary toplevel it was anchored
 * to, which is not a menu.  Only keep a parent that is itself a live menu, or
 * the focus-deferral for "a menu is open" would outlive the menu. */
static MwWindow *_Nullable open_menu_after(MwWindow *win)
{
    MwWindow *__single par = ((MwWindow *__single)(win->popup_parent));
    if (par && par->override_redirect && par->mapped &&
        par->tl && par->tl->is_popup)
        return par;
    return NULL;
 }

static void destroy_tree(Display *d, MwWindow *win, bool top);

/* Dismiss every popup whose xdg_popup hangs off win's toplevel, for when that
 * toplevel is about to go away. */
/* Dismisses popup windows anchored to the window being destroyed. */
static void dismiss_anchored_popups(Display *d, MwWindow *win)
{
    for (size_t i = 0; i < mw_table_cap(d); i++) {
        MwObjKind kind = MW_OBJ_FREE;
        XID id = 0;
        if (!mw_table_entry(d, i, &kind, &id) || kind != MW_OBJ_WINDOW)
            continue;
        MwWindow *__single o = mw_window(d, id);
        if (!o || o == win) continue;
        bool anchored = o->popup_parent == win ||
                        (o->tl && o->tl->parent_tl == win);
        if (!anchored) continue;
        if (o->mapped) mw_unmap_window(d, o);
        mw_pointer_drop_grab(d, o);
        if (o->tl) { mw_toplevel_destroy(o->tl); o->tl = NULL; }
        o->popup_parent = NULL;
    }
 }

void mw_destroy_window(Display *d, MwWindow *win)
{ 
    destroy_tree(d, win, true);
 }

/* `top` is the window XDestroyWindow named; the rest are its inferiors.
 * Tree teardown also assembles FocusOut/DestroyNotify XEvent union records. */
static void destroy_tree(Display *d, MwWindow *win, bool top)
{
    if (!win) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: destroy 0x%lx override=%d toplevel=%d\n",
                win->id, win->override_redirect, win->tl != NULL);
    /* destroy children */
    while (win->last_child) destroy_tree(d, win->last_child, false);

    /* As in X, the window named is unmapped first (UnmapNotify, exposing
     * what it covered); its inferiors go with it and only get DestroyNotify.
     * Unmapping each of them as well sent UnmapNotify per descendant and
     * exposed siblings that were about to be destroyed too. */
    if (win->mapped) {
        if (top) mw_unmap_window(d, win);
        else { win->mapped = false; win->map_state = IsUnmapped; }
    }

    /* Popups (menus, tooltips) anchored to this window are root children, so
     * they survive it -- but their xdg_popup's parent is going away and they
     * would keep a pointer to freed memory.  Dismiss them the way the
     * compositor's popup_done does; mapping one again builds a new popup on
     * a live anchor.  Only a window with a Wayland surface can be an anchor,
     * so the object table is not scanned for every child widget. */
    if (win->tl) dismiss_anchored_popups(d, win);
    if (win->tl) { mw_toplevel_destroy(win->tl); win->tl = NULL; }

    /* Destroying the owner gives a selection up (without SelectionClear). */
    mw_selection_owner_destroyed(d, win->id);

    /* Forget this window in every piece of display state that refers to it.
     * The children have already been destroyed above, so each of them has
     * cleared its own references by the time control reaches here.
     * Missing this left dangling pointers into freed memory: a client that
     * destroys a dialog (NEdit does after File -> Open succeeds) then finds
     * the pointer/keyboard/grab state still aimed at the freed window, and
     * every later event -- menu bar clicks included -- is dispatched through
     * it instead of the live window. */
    {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        /* Hand the anchor over to another live toplevel rather than
         * clearing it: a popup posted before the pointer or focus state has
         * caught up still needs somewhere to anchor. */
        if (dp->active_toplevel == win)
            dp->active_toplevel = mw_any_mapped_toplevel(d, win);
        if (dp->open_menu      == win) dp->open_menu      = open_menu_after(win);
        if (dp->ptr_window     == win) dp->ptr_window     = NULL;
        if (dp->ptr_toplevel   == win) {
            dp->ptr_toplevel   = NULL;
            dp->ptr_wl_surface = NULL;
        }
        if (dp->ptr_focus      == win) dp->ptr_focus      = NULL;
        if (dp->kbd_focus      == win) {
            /* X delivers FocusOut when the focus window is destroyed; without
             * it GDK kept pointing at the dead window and ignored the next
             * window's FocusIn. */
            if (win->event_mask & FocusChangeMask) {
                XFocusChangeEvent fe;
                memset(&fe, 0, sizeof fe);
                fe.type = FocusOut; fe.display = d; fe.window = win->id;
                fe.mode = NotifyNormal; fe.detail = NotifyNonlinear;
                mw_put_event(d, mw_event_from_member(&fe));
            }
            dp->kbd_focus      = NULL;
        }
        /* An active grab whose window is destroyed has to be released, not
         * just forgotten: leaving ptr_grab_active set with a NULL grab window
         * made ptr_button()/ptr_motion() drop every event on the floor, so
         * the application stopped responding to the pointer entirely.  That
         * is what happened once a modal dialog that had grabbed the pointer
         * was destroyed (NEdit destroys the whole dialog after a successful
         * File -> Open). */
        if (dp->ptr_grab_window == win) {
            dp->ptr_grab_window = NULL;
            dp->ptr_grab_active = false;
            dp->ptr_grab_temporary = false;
            dp->ptr_grab_mask = 0;
        }
        if (dp->implicit_grab  == win) dp->implicit_grab  = NULL;
        if (dp->kbd_grab_window == win) dp->kbd_grab_window = NULL;
        if (dp->ptr_defer_top  == win) dp->ptr_defer_top  = NULL;
        if (dp->ptr_defer_deep == win) dp->ptr_defer_deep = NULL;
    }

    MwWindow *__single par = ((MwWindow *__single)(win->parent));
    if (win->event_mask & StructureNotifyMask) {
        XDestroyWindowEvent de;
        memset(&de, 0, sizeof de);
        de.type = DestroyNotify; de.display = d; de.event = win->id;
        de.window = win->id;
        mw_put_event(d, mw_event_from_member(&de));
    }
    if (par && (par->event_mask & SubstructureNotifyMask)) {
        XDestroyWindowEvent de;
        memset(&de, 0, sizeof de);
        de.type = DestroyNotify; de.display = d; de.event = par->id;
        de.window = win->id;
        mw_put_event(d, mw_event_from_member(&de));
    }

    unlink_child(win);
    mw_xfixes_window_gone(d, win->id);
    if (MWD(d)->damages) mw_xdamage_drawable_gone(d, win->id);
    if (MWD(d)->xi_selects) mw_xi2_window_gone(d, win->id);
    while (win->props) { MwProp *__single p = ((MwProp *__single)(win->props)); win->props = p->next;
                         free(p->data); free(p); }
    if (win->surface) mw_surface_destroy(win->surface);
    if (win->has_shape) pixman_region32_fini(&win->shape);
    if (win->has_input_shape) pixman_region32_fini(&win->input_shape);
    mw_unregister(d, win->id);
    free(win);
 }

/* Move the keyboard focus, reporting it with FocusOut / FocusIn as the X
 * server does; publishing the typed FocusChangeEvent as XEvent is the
 * audited union-assembly boundary. */
static void focus_event(Display *d, MwWindow *w, int type)
{

    if (!w || !(w->event_mask & FocusChangeMask)) return;
    XFocusChangeEvent fe;
    memset(&fe, 0, sizeof fe);
    fe.type = type; fe.display = d; fe.window = w->id;
    fe.mode = NotifyNormal; fe.detail = NotifyNonlinear;
    mw_put_event(d, mw_event_from_member(&fe));
 }

void mw_set_focus(Display *d, MwWindow *win)
{ 
    MwWindow *__single old = ((MwWindow *__single)(MWD(d)->kbd_focus));
    if (old == win) return;
    focus_event(d, old, FocusOut);
    MWD(d)->kbd_focus = win;
    if (MW_TRACE() && win)
        fprintf(stderr, "MW: FocusIn win=0x%lx mask=0x%lx focusselmask=%d\n",
                (unsigned long)win->id, win->event_mask,
                (win->event_mask & FocusChangeMask) != 0);
    focus_event(d, win, FocusIn);
 }

static void expose_area_tree(MwWindow *win, int x, int y, int w, int h);

/* Mapping promotes to a Wayland toplevel when appropriate and emits
 * MapNotify through the XEvent union. */
void mw_map_window(Display *d, MwWindow *win, bool raised)
{
if (!win || win->mapped) return;
    win->mapped = true;
    win->map_state = IsViewable;
    if (MW_TRACE())
        fprintf(stderr, "MW: XMapWindow id=0x%lx %dx%d toplevel=%d\n",
                win->id, win->w, win->h, win->parent && is_root(d, win->parent));

    /* A window becomes its own Wayland toplevel when its parent is the root
     * *or* when it is override-redirect.  On X an override-redirect window
     * bypasses the window manager regardless of its parent, and Motif parents
     * a menu popup to the application's toplevel shell -- not the root.  If we
     * only tested for the root, such a popup would instead be composited into
     * its parent's buffer: it would look open but would have no wl_surface,
     * no xdg_popup and no popup grab, so the compositor would keep routing
     * pointer input to the parent and the menu items would never be
     * selectable. */
    /* Only windows that are actually meant to be on screen become Wayland
     * surfaces.  An override-redirect window normally has to be anchored as a
     * popup: window managers do not manage those on X, but a Wayland toplevel
     * is always shown, so promoting a helper the application never expected
     * anyone to see put a stray window on screen next to the application
     * window. */
    bool promotable;
    bool focus_toplevel = false;
    /* Set when an override-redirect window becomes a toplevel in its own right
     * rather than a popup -- see below. */
    bool override_toplevel = false;
    if (win->input_only) {
        /* An InputOnly window has no pixels at all; it exists purely to
         * receive events.  Motif uses a 10x10 InputOnly window at (-100,-100)
         * as its modal grab window, and mapping that as a Wayland surface
         * gave it the input focus -- with an xdg_popup grab on top -- so
         * every click went to the invisible helper and the real dialog never
         * saw one.  It also showed up as a stray window on screen. */
        promotable = false;
    } else if (win->override_redirect) {
        /* Only as a popup anchored to an ordinary toplevel.  There is no
         * "unmanaged but visible" toplevel on Wayland, so a helper the
         * application never expected anyone to show (Motif's 10x10 window, or
         * dtwm's full-screen workspace/backdrop overlays, which are meant to be
         * invisible root covers) must stay out of the Wayland tree rather than
         * appear as a stray window.  A legitimate override-redirect *panel* is
         * not override-redirect in this sense -- CDE's front panel window is a
         * normal root child and is promoted by the branch above. */
        /* A window that covers the whole screen is a root cover, not a popup:
         * dtwm maps its per-workspace backdrop this way, and promoting it as a
         * popup paints the desktop (and the panel) over. */
        bool fullscreen = (win->w >= MWSCR(d)->width && win->h >= MWSCR(d)->height);
        MwWindow *__single anchor = ((MwWindow *__single)(fullscreen ? NULL : mw_popup_anchor(win)));
        /* With no toplevel to anchor to, an override-redirect *root child* is
         * not a helper but the application's own visible window: on X such a
         * window bypasses the window manager, is mapped, and is shown at the
         * geometry it asked for.  Dropping it instead left a client with no
         * window at all, and that is not an exotic client: any XForms form
         * shown with FL_NOBORDER is override-redirect (lib/win.c sets
         * CWOverrideRedirect for those), which is how a toolkit asks for a
         * window without window-manager decoration.  An application whose only
         * window is borderless then has nothing left to show.  So promote it to
         * an undecorated toplevel -- mw_toplevel_create() calls
         * mw_popup_anchor() itself and, finding the same NULL anchor, builds an
         * xdg_toplevel; override_redirect already marks the toplevel
         * undecorated.  A helper that is *not* a root child, and a full-screen
         * root cover, still stay out of the Wayland tree. */
        override_toplevel = (anchor == NULL && !fullscreen && is_root(d, win->parent));
        promotable = (anchor != NULL) || override_toplevel;
    } else {
        promotable = win->parent && is_root(d, win->parent);
    }

    if (promotable) {
        /* A popup the compositor dismissed has an inert xdg_popup that must
         * not be re-used: rebuild the Wayland object set for this posting.
         * Deferring it to here (rather than doing it in the popup_done
         * handler) means the X window always has a valid toplevel between
         * events, and Motif's re-post is what triggers the rebuild. */
        if (win->tl && win->tl->popup_dismissed) {
            MwToplevel *__single old = ((MwToplevel *__single)(win->tl));
            win->tl = NULL;
            mw_toplevel_destroy(old);
        }
        if (!win->tl) mw_toplevel_create(win);
        if (win->tl) mw_toplevel_map(win->tl);
        /* Remember this as the application toplevel a popup should anchor to
         * (Motif menu shells are parented to the root, so the X hierarchy
         * cannot be used to find it).  A borderless application toplevel is
         * such a window too: it is the one its own popups should hang off. */
        if (!win->override_redirect || override_toplevel) {
            MWD(d)->active_toplevel = win;
            focus_toplevel = true;
        } else if (win->tl && win->tl->is_popup) {
            /* Remember the open menu so a submenu mapped next nests under it
             * rather than becoming a sibling popup (see mw_popup_anchor). */
            MWD(d)->open_menu = win;
        }
    } else if (win->parent) {
        /* InputOnly windows have no visible surface to build. */
        if (!win->input_only) {
            mw_window_ensure_surface(win);
            mw_window_damage(win);
        }
    }
    /* As an X server does: a window that becomes viewable is exposed together
     * with every mapped descendant, which becomes viewable with it.  One with
     * an unmapped ancestor is not viewable and gets nothing yet -- it is
     * exposed when that ancestor is mapped.  (Exposing a menu's items when
     * they were mapped inside the still-unmapped menu, and not when the menu
     * was posted, left them unpainted.) */
    if (mw_window_is_viewable(win))
        expose_area_tree(win, 0, 0, win->w, win->h);
    if (win->parent && (win->parent->event_mask & SubstructureNotifyMask)) {
        /* The parent's SubstructureNotify view of a newly mapped child. */
        XMapEvent me;
        memset(&me, 0, sizeof me);
        me.type = MapNotify; me.display = d; me.event = win->parent->id;
        me.window = win->id; me.override_redirect = win->override_redirect;
        mw_put_event(d, mw_event_from_member(&me));
    }
    if (win->event_mask & StructureNotifyMask) {
        XMapEvent me;
        memset(&me, 0, sizeof me);
        me.type = MapNotify; me.display = d; me.event = win->id; me.window = win->id;
        me.override_redirect = win->override_redirect;
        mw_put_event(d, mw_event_from_member(&me));
    }
    /* A window manager focuses a newly mapped toplevel.  Mirror that here,
     * after the MapNotify (GTK ignores a FocusIn for a not-yet-mapped window),
     * so the client sees the focus before its event loop returns -- otherwise
     * the compositor's later wl_keyboard.enter lands after the client has
     * already checked gtk_widget_has_focus(). */
    if (raised && win->parent) {
        MwWindow *__single par = ((MwWindow *__single)(win->parent));
        unlink_child(win);
        link_top(par, win);
        mw_window_damage(par);
    }
    if (focus_toplevel) mw_set_focus(d, win);
 }

/* Pick a mapped ordinary toplevel to stand in when the active one goes away,
 * so a popup posted afterwards is not anchored to a window that is no longer
 * on screen (a dialog that has just been closed, for example). */
MwWindow *_Nullable mw_any_mapped_toplevel(Display *d, MwWindow *avoid)
{ 
    MwWindow *__single root = mw_window(d, MWSCR(d)->root);
    if (!root) return NULL;
    for (MwWindow *__single c = ((MwWindow *__single)(root->children)); c; c = c->next_sib)
        if (c != avoid && c->mapped && c->tl && !c->override_redirect)
            return c;
    return NULL;
 }

/* Unmapping releases backing state and emits UnmapNotify through the
 * XEvent union. */
void mw_unmap_window(Display *d, MwWindow *win)
{

    if (!win || !win->mapped) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: unmap 0x%lx override=%d toplevel=%d\n",
                win->id, win->override_redirect, win->tl != NULL);
    win->mapped = false;
    win->map_state = IsUnmapped;
    /* Release backing store for unmapped non-toplevel windows unless the client
     * explicitly requested backing_store; they receive Expose on remap. */
    if (win->surface && !win->tl && win->backing_store == NotUseful) {
        mw_surface_destroy(win->surface);
        win->surface = NULL;
        win->surface_valid = false;
    }
    /* A grab whose window (or an ancestor of it) is unmapped becomes
     * unviewable, and X releases it. */
    {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        for (MwWindow *__single g = ((MwWindow *__single)(dp->ptr_grab_window)); g; g = g->parent)
            if (g == win) {
                if (dp->ptr_grab_window) mw_pointer_drop_grab(d, dp->ptr_grab_window);
                break;
            }
        for (MwWindow *__single g = ((MwWindow *__single)(dp->kbd_grab_window)); g; g = g->parent)
            if (g == win) { dp->kbd_grab_window = NULL; break; }
    }
    if (MWD(d)->active_toplevel == win)
        MWD(d)->active_toplevel = mw_any_mapped_toplevel(d, win);
    if (MWD(d)->open_menu == win)
        MWD(d)->open_menu = open_menu_after(win);
    if (win->tl) mw_toplevel_unmap(win->tl);
    if (win->parent) {
        /* The parent is told about a child being unmapped whatever role the
         * child plays: on X every window has a parent, and a menu shell
         * parented to the application's toplevel is no exception.  Skipping
         * this for windows that are also Wayland toplevels left clients that
         * track their popups through SubstructureNotifyMask (as Motif does
         * for menu shells) believing a dismissed menu was still posted. */
        if (win->parent->event_mask & SubstructureNotifyMask) {
            XUnmapEvent ue;
            memset(&ue, 0, sizeof ue);
            ue.type = UnmapNotify; ue.display = d; ue.event = win->parent->id;
            ue.window = win->id; ue.from_configure = False;
            mw_put_event(d, mw_event_from_member(&ue));
        }
        mw_window_damage_rect(win->parent, win->x - win->border_width,
                              win->y - win->border_width,
                              win->w + 2 * win->border_width,
                              win->h + 2 * win->border_width);
        /* Only mapped siblings stacked below win whose bounds intersect it
         * become exposed. */
        int wx0 = win->x, wy0 = win->y, wx1 = win->x + win->w, wy1 = win->y + win->h;
        for (MwWindow *__single c = ((MwWindow *__single)(win->parent->children)); c && c != win; c = c->next_sib) {
            if (!c->mapped) continue;
            int ix0 = MW_MAX(wx0, c->x), iy0 = MW_MAX(wy0, c->y);
            int ix1 = MW_MIN(wx1, c->x + c->w), iy1 = MW_MIN(wy1, c->y + c->h);
            if (ix1 > ix0 && iy1 > iy0)
                mw_window_expose(c, ix0 - c->x, iy0 - c->y, ix1 - ix0, iy1 - iy0);
        }
    }
    if (win->event_mask & StructureNotifyMask) {
        XUnmapEvent ue;
        memset(&ue, 0, sizeof ue);
        ue.type = UnmapNotify; ue.display = d; ue.event = win->id; ue.window = win->id;
        mw_put_event(d, mw_event_from_member(&ue));
    }
 }

/* Report an expose region by assembling an XExposeEvent as an XEvent. */
void mw_window_expose(MwWindow *win, int x, int y, int w, int h)
{

    Display *__single d = win->d;
    if (!d) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: expose win=0x%lx %d,%d %dx%d\n", win->id, x, y, w, h);
    if (win->event_mask & ExposureMask) {
        XExposeEvent ee;
        memset(&ee, 0, sizeof ee);
        ee.type = Expose; ee.display = d; ee.window = win->id;
        ee.x = x; ee.y = y; ee.width = w; ee.height = h; ee.count = 0;
        mw_put_event(d, mw_event_from_member(&ee));
    }
 }

/* Send Expose to a window and every mapped descendant, which is what the X
 * server does for the regions that become visible when a window grows.  The
 * child widgets are separate X windows and repaint only when they receive
 * their own Expose, so exposing just the top-level left the grown area blank.
 * It rendered black because a child window's backing surface is recreated on
 * resize and, having no background of its own, is cleared to black. */
/* The compositor resized one of our toplevels -- an interactive resize now
 * that windows have server-side decorations.  Resize the X window *and tell
 * the client*, exactly as an X server does after the window manager
 * reconfigures a window.  Without the notification the application never
 * learns it has more room and its contents stay at the old size, so the
 * client area appeared not to resize. */
/* Shared by the client-initiated resize path (XResizeWindow and friends) and
 * the compositor-initiated one (mw_window_wm_resize).
 *
 * Only a client-side resize is reported back with xdg_toplevel.set_size():
 * echoing the compositor's own configure would be pointless, but a client that
 * resizes itself -- Motif snaps to character cells, and re-lays out as it
 * grows -- has to tell the compositor, or the two disagree for the rest of an
 * interactive resize and the window visibly overshoots and springs back. */
static void expose_area_tree(MwWindow *win, int x, int y, int w, int h)
{ 
    if (w <= 0 || h <= 0) return;
    mw_window_expose(win, x, y, w, h);
    for (MwWindow *__single c = ((MwWindow *__single)(win->children)); c; c = c->next_sib) {
        if (!c->mapped) continue;
        int x0 = c->x > x ? c->x : x;
        int y0 = c->y > y ? c->y : y;
        int x1 = (c->x + c->w) < (x + w) ? (c->x + c->w) : (x + w);
        int y1 = (c->y + c->h) < (y + h) ? (c->y + c->h) : (y + h);
        if (x1 > x0 && y1 > y0)
            expose_area_tree(c, x0 - c->x, y0 - c->y, x1 - x0, y1 - y0);
    }
 }

static void apply_child_gravity(Display *d, MwWindow *par, int dw, int dh)
{
    if (!d || !par || (dw == 0 && dh == 0)) return;
    for (MwWindow *__single c = ((MwWindow *__single)(par->children)); c; c = c->next_sib) {
        int dx = 0, dy = 0;
        switch (c->win_gravity) {
        case UnmapGravity:
            if (c->mapped) mw_unmap_window(d, c);
            continue;
        case NorthWestGravity:
        case StaticGravity:
            continue;
        case NorthGravity:     dx = dw / 2; dy = 0; break;
        case NorthEastGravity: dx = dw;     dy = 0; break;
        case WestGravity:      dx = 0;      dy = dh / 2; break;
        case CenterGravity:    dx = dw / 2; dy = dh / 2; break;
        case EastGravity:      dx = dw;     dy = dh / 2; break;
        case SouthWestGravity: dx = 0;      dy = dh; break;
        case SouthGravity:     dx = dw / 2; dy = dh; break;
        case SouthEastGravity: dx = dw;     dy = dh; break;
        default: continue;
        }
        if (dx == 0 && dy == 0) continue;
        c->x += dx;
        c->y += dy;
        XGravityEvent ge;
        if (c->event_mask & StructureNotifyMask) {
            memset(&ge, 0, sizeof ge);
            ge.type = GravityNotify; ge.display = d; ge.event = c->id;
            ge.window = c->id; ge.x = c->x; ge.y = c->y;
            mw_put_event(d, mw_event_from_member(&ge));
        }
        if (par->event_mask & SubstructureNotifyMask) {
            memset(&ge, 0, sizeof ge);
            ge.type = GravityNotify; ge.display = d; ge.event = par->id;
            ge.window = c->id; ge.x = c->x; ge.y = c->y;
            mw_put_event(d, mw_event_from_member(&ge));
        }
    }
}

static void window_resize(MwWindow *win, int x, int y, int w, int h)
{ 
    int old_w = win->w, old_h = win->h;
    win->x = x; win->y = y;
    bool resized = (w != old_w || h != old_h);
    win->w = w; win->h = h;
    /* Resizing discards the window's contents (ForgetGravity is the default,
     * and what Motif's widgets ask for) and a server then exposes the whole
     * window.  Exposing only the newly uncovered strip looked tempting -- it
     * is what a preserving bit gravity would give -- but Motif lays widgets
     * out again after a resize and repaints only as far as the Expose directs,
     * so partial exposes left the new area (and the scroll bar) unpainted
     * until something else forced a redraw. */
    if (resized) {
        apply_child_gravity(win->d, win, w - old_w, h - old_h);
        win->surface_valid = false;
        if (win->tl) mw_toplevel_set_size(win->tl, w, h);
    }
    if (win->tl) {
        if (win->tl->is_popup) mw_toplevel_reposition(win->tl);
        mw_toplevel_damage(win->tl);
    } else mw_window_damage(win);

    if (resized && win->mapped)
        expose_area_tree(win, 0, 0, w, h);
 }

void mw_window_wm_resize(MwWindow *win, int w, int h)
{ 
    if (!win || w < 1 || h < 1) return;
    if (w == win->w && h == win->h) return;
    window_resize(win, win->x, win->y, w, h);
    Display *__single d = ((Display *__single)(win->d));
    if (win->tl && d) mw_send_configure_notify(d, win);
 }

void mw_window_move_resize(MwWindow *win, int x, int y, int w, int h)
{ 
    window_resize(win, x, y, w, h);
 }

/* --------------------------------------------------------- hit testing */

MwWindow *_Nullable mw_child_at(MwWindow *parent, int x, int y)
{ 
    for (MwWindow *__single c = ((MwWindow *__single)(parent->last_child)); c; c = c->prev_sib) {
        if (!c->mapped) continue;
        if (x >= c->x && y >= c->y && x < c->x + c->w && y < c->y + c->h)
            return c;
    }
    return NULL;
 }

MwWindow *_Nullable mw_deepest_at(MwWindow *top, int x, int y,
                                  int *_Nullable cx, int *_Nullable cy)
{ 
    int rx = x, ry = y;
    MwWindow *__single w = ((MwWindow *__single)(top));
    for (;;) {
        MwWindow *__single c = ((MwWindow *__single)(mw_child_at(w, rx, ry)));
        if (!c) break;
        rx -= c->x; ry -= c->y;
        w = c;
    }
    if (cx) *cx = rx;
    if (cy) *cy = ry;
    return w;
 }

/* ------------------------------------------------------ drawable helpers */

MwSurface *_Nullable mw_drawable_surface(Display *d, Drawable dr, int *_Nullable w,
                                         int *_Nullable h, int *_Nullable depth)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
    if (win) {
        mw_window_ensure_surface(win);
        if (w) *w = win->w;
        if (h) *h = win->h;
        if (depth) *depth = win->depth;
        return win->surface;
    }
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, dr)));
    if (pm) {
        if (w) *w = pm->w;
        if (h) *h = pm->h;
        if (depth) *depth = pm->depth;
        return pm->surface;
    }
    return NULL;
 }

/* ------------------------------------------------ Xlib window functions */

Window XCreateWindow(Display *d, Window parent, int x, int y,
                     unsigned int width, unsigned int height,
                     unsigned int border_width, int depth, unsigned int c_class,
                     Visual *visual, unsigned long valuemask,
                     XSetWindowAttributes *attributes)
{ 
    if (width == 0 || height == 0) {
        mw_deliver_error(d, BadValue, X_CreateWindow, 0, parent, 0);
        return (Window)mw_alloc_id(d);
    }
    if (c_class == InputOnly && (border_width != 0 || depth != 0)) {
        mw_deliver_error(d, BadMatch, X_CreateWindow, 0, parent, 0);
        return (Window)mw_alloc_id(d);
    }
    MwWindow *__single w = ((MwWindow *__single)(mw_create_window(d, parent, x, y, (int)width, (int)height,
                                   (int)border_width, depth, c_class, visual,
                                   valuemask, attributes)));
    if (!w) { mw_bad_alloc(d, X_CreateWindow); return None; }
    return w->id;
 }

Window XCreateSimpleWindow(Display *d, Window parent, int x, int y,
                           unsigned int width, unsigned int height,
                           unsigned int border_width, unsigned long border,
                           unsigned long background)
{ 
    XSetWindowAttributes a;
    memset(&a, 0, sizeof a);
    a.background_pixel = background;
    a.border_pixel = border;
    a.event_mask = 0;
    a.colormap = MWSCR(d)->cmap;
    return XCreateWindow(d, parent, x, y, width, height, border_width,
                         CopyFromParent, InputOutput, CopyFromParent,
                         CWBackPixel | CWBorderPixel | CWColormap, &a);
 }

int XDestroyWindow(Display *d, Window w)
{ 
    mw_render_drain(d);
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_DestroyWindow, w);
        return 0;
    }
    if (!is_root(d, win)) mw_destroy_window(d, win);   /* root: no-op */
    return 1;
 }

int XDestroySubwindows(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 0;
    while (win->last_child) mw_destroy_window(d, win->last_child);
    return 1;
 }

int XMapWindow(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_MapWindow, w); return 1; }
    mw_map_window(d, win, false);
    return 1;
 }

int XMapRaised(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_MapWindow, w); return 1; }
    mw_map_window(d, win, true);
    return 1;
 }

int XMapSubwindows(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_MapSubwindows, w); return 1; }
    for (MwWindow *__single c = ((MwWindow *__single)(win->children)); c; c = c->next_sib)
        mw_map_window(d, c, false);
    return 1;
 }

int XUnmapWindow(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_UnmapWindow, w); return 1; }
    mw_unmap_window(d, win);
    return 1;
 }

int XUnmapSubwindows(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_UnmapSubwindows, w); return 1; }
    for (MwWindow *__single c = ((MwWindow *__single)(win->children)); c; c = c->next_sib)
        mw_unmap_window(d, c);
    return 1;
 }

/* A real server sends a ConfigureNotify to a window that has selected
 * StructureNotifyMask whenever it is moved or resized, and to the parent when
 * the parent has selected SubstructureNotifyMask.  The latter used to be the
 * only case handled here (and only for non-toplevels), which broke Xt's
 * window-manager negotiation: with XtNwaitForWm set, Xt will not update a
 * shell's geometry until it sees the ConfigureNotify for the size it asked
 * for, so an XmDialogShell stayed at the 1x1 it was created with and its
 * FileSelectionBox children -- the Cancel button included -- were laid out
 * outside the window and could never be hit. */
static void dispatch_configure_notify(Display *d, MwWindow *win)
{ 
    if (win->tl || (win->event_mask & StructureNotifyMask))
        mw_send_configure_notify(d, win);
    if (win->parent && (win->parent->event_mask & SubstructureNotifyMask))
        mw_send_configure_notify_to(d, win, win->parent->id);
 }

int XReconfigureWMWindow(Display *d, Window w, int screen, unsigned int value_mask,
                         XWindowChanges *changes)
{ 
    /* A client would normally ask the window manager to do this with a
     * _NET_MOVERESIZE_WINDOW message.  Our windows are their own toplevels and
     * the compositor positions them, so applying the change to the window
     * directly is both correct and simpler. */
    (void)screen;
    return XConfigureWindow(d, w, value_mask, changes);
 }

int XConfigureWindow(Display *d, Window w, unsigned int value_mask,
                     XWindowChanges *values)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    if (value_mask && !values) {
        mw_deliver_error(d, BadValue, X_ConfigureWindow, 0, w, 0);
        return 0;
    }
    MwWindow *__single sib = ((MwWindow *__single)(NULL));
    if (value_mask & CWSibling) {
        if (!(value_mask & CWStackMode)) {
            mw_deliver_error(d, BadMatch, X_ConfigureWindow, 0, w, 0);
            return 1;
        }
        sib = mw_window(d, values->sibling);
        if (!sib) {
            mw_bad_resource(d, BadWindow, X_ConfigureWindow, values->sibling);
            return 1;
        }
        if (sib == win || sib->parent != win->parent) {
            mw_deliver_error(d, BadMatch, X_ConfigureWindow, 0, values->sibling, 0);
            return 1;
        }
    }
    int x = win->x, y = win->y;
    int width = win->w, height = win->h;
    if (value_mask & CWX) x = values->x;
    if (value_mask & CWY) y = values->y;
    if (value_mask & CWWidth) {
        if (values->width <= 0) {
            mw_deliver_error(d, BadValue, X_ConfigureWindow, 0, w, 0);
            return 0;
        }
        width = values->width;
    }
    if (value_mask & CWHeight) {
        if (values->height <= 0) {
            mw_deliver_error(d, BadValue, X_ConfigureWindow, 0, w, 0);
            return 0;
        }
        height = values->height;
    }
    if (value_mask & CWBorderWidth) {
        if (win->input_only && values->border_width != 0) {
            mw_deliver_error(d, BadMatch, X_ConfigureWindow, 0, w, 0);
            return 0;
        }
        win->border_width = values->border_width;
    }
    if (value_mask & (CWX | CWY | CWWidth | CWHeight))
        mw_window_move_resize(win, x, y, width, height);
    if ((value_mask & CWStackMode) && win->parent) {
        MwWindow *__single par = ((MwWindow *__single)(win->parent));
        int mode = values->stack_mode;
        if (sib && sib != win) {
            if (mode == Above) {
                unlink_child(win);
                link_above(par, win, sib);
            } else if (mode == Below) {
                unlink_child(win);
                link_below(par, win, sib);
            } else if (mode == TopIf) {
                if (window_is_above(sib, win) && windows_overlap(sib, win)) {
                    unlink_child(win);
                    link_top(par, win);
                }
            } else if (mode == BottomIf) {
                if (window_is_above(win, sib) && windows_overlap(win, sib)) {
                    unlink_child(win);
                    link_bottom(par, win);
                }
            } else if (mode == Opposite) {
                if (window_is_above(sib, win) && windows_overlap(sib, win)) {
                    unlink_child(win);
                    link_top(par, win);
                } else if (window_is_above(win, sib) && windows_overlap(win, sib)) {
                    unlink_child(win);
                    link_bottom(par, win);
                }
            }
        } else if (!sib) {
            if (mode == Above) {
                unlink_child(win);
                link_top(par, win);
            } else if (mode == Below) {
                unlink_child(win);
                link_bottom(par, win);
            } else if (mode == TopIf || mode == BottomIf || mode == Opposite) {
                bool occluded = false, occludes = false;
                for (MwWindow *__single c = ((MwWindow *__single)(win->next_sib)); c; c = c->next_sib)
                    if (c->mapped && windows_overlap(c, win)) { occluded = true; break; }
                for (MwWindow *__single c = ((MwWindow *__single)(win->prev_sib)); c; c = c->prev_sib)
                    if (c->mapped && windows_overlap(win, c)) { occludes = true; break; }
                if ((mode == TopIf || mode == Opposite) && occluded) {
                    unlink_child(win);
                    link_top(par, win);
                } else if ((mode == BottomIf || mode == Opposite) && occludes) {
                    unlink_child(win);
                    link_bottom(par, win);
                }
            }
        }
        mw_window_damage(par);
    }
    dispatch_configure_notify(d, win);
    mw_window_damage(win);
    return 1;
 }

int XMoveWindow(Display *d, Window w, int x, int y)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    mw_window_move_resize(win, x, y, win->w, win->h);
    dispatch_configure_notify(d, win);
    return 1;
 }

int XResizeWindow(Display *d, Window w, unsigned int width, unsigned int height)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    if (width == 0 || height == 0) {
        mw_deliver_error(d, BadValue, X_ConfigureWindow, 0, w, 0);
        return 0;
    }
    mw_window_move_resize(win, win->x, win->y, (int)width, (int)height);
    dispatch_configure_notify(d, win);
    return 1;
 }

int XMoveResizeWindow(Display *d, Window w, int x, int y,
                      unsigned int width, unsigned int height)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    if (width == 0 || height == 0) {
        mw_deliver_error(d, BadValue, X_ConfigureWindow, 0, w, 0);
        return 0;
    }
    mw_window_move_resize(win, x, y, (int)width, (int)height);
    /* window_resize() has already exposed the window; exposing
     * the whole window here as well made every widget repaint from scratch on
     * each step of an interactive resize. */
    dispatch_configure_notify(d, win);
    return 1;
 }

int XRaiseWindow(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    if (!win->parent) return 0;
    /* unlink_child() clears win->parent, so it has to be read first --
     * dereferencing it afterwards crashed on the NULL.  NEdit calls this to
     * raise a document window as soon as a file has been loaded, so the whole
     * application died the moment an Open succeeded. */
    MwWindow *__single par = ((MwWindow *__single)(win->parent));
    unlink_child(win);
    link_top(par, win);
    dispatch_configure_notify(d, win);
    mw_window_damage(par);
    return 1;
 }

int XLowerWindow(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ConfigureWindow, w); return 1; }
    if (!win->parent) return 0;
    MwWindow *__single par = ((MwWindow *__single)(win->parent));
    unlink_child(win);
    link_bottom(par, win);
    dispatch_configure_notify(d, win);
    mw_window_damage(par);
    return 1;
 }

int mw_circulate_subwindows(Display *d, Window w, int direction)
{
    MwWindow *__single par = ((MwWindow *__single)(mw_window(d, w)));
    if (!par) { mw_bad_resource(d, BadWindow, X_CirculateWindow, w); return 0; }
    MwWindow *__single target = NULL;
    int place = PlaceOnTop;
    if (direction == RaiseLowest) {
        /* Lowest mapped child occluded by a higher mapped sibling, or fallback
         * to lowest child if none overlap. */
        for (MwWindow *__single c = ((MwWindow *__single)(par->children)); c; c = c->next_sib) {
            if (!c->mapped) continue;
            for (MwWindow *__single hi = c->next_sib; hi; hi = hi->next_sib) {
                if (hi->mapped && windows_overlap(hi, c)) { target = c; break; }
            }
            if (target) break;
        }
        place = PlaceOnTop;
    } else if (direction == LowerHighest) {
        for (MwWindow *__single c = ((MwWindow *__single)(par->last_child)); c; c = c->prev_sib) {
            if (!c->mapped) continue;
            for (MwWindow *__single lo = c->prev_sib; lo; lo = lo->prev_sib) {
                if (lo->mapped && windows_overlap(c, lo)) { target = c; break; }
            }
            if (target) break;
        }
        place = PlaceOnBottom;
    } else {
        mw_deliver_error(d, BadValue, X_CirculateWindow, 0, w, 0);
        return 0;
    }
    if (!target) return 1;
    unlink_child(target);
    if (place == PlaceOnTop) link_top(par, target);
    else link_bottom(par, target);
    XCirculateEvent ce;
    if (target->event_mask & StructureNotifyMask) {
        memset(&ce, 0, sizeof ce);
        ce.type = CirculateNotify; ce.display = d; ce.event = target->id;
        ce.window = target->id; ce.place = place;
        mw_put_event(d, mw_event_from_member(&ce));
    }
    if (par->event_mask & SubstructureNotifyMask) {
        memset(&ce, 0, sizeof ce);
        ce.type = CirculateNotify; ce.display = d; ce.event = par->id;
        ce.window = target->id; ce.place = place;
        mw_put_event(d, mw_event_from_member(&ce));
    }
    mw_window_damage(par);
    return 1;
 }

/* Reparenting updates the X tree/Wayland role and assembles ReparentNotify
 * events as the untagged XEvent union. */
int XReparentWindow(Display *d, Window w, Window parent, int x, int y)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ReparentWindow, w); return 0; }
    MwWindow *__single par = ((MwWindow *__single)(mw_window(d, parent)));
    if (!par) { mw_bad_resource(d, BadWindow, X_ReparentWindow, parent); return 0; }
    if (win == par) {
        mw_deliver_error(d, BadMatch, X_ReparentWindow, 0, w, 0);
        return 0;
    }
    if (par->input_only && !win->input_only) {
        mw_deliver_error(d, BadMatch, X_ReparentWindow, 0, w, 0);
        return 0;
    }
    /* Into one of its own inferiors is BadMatch: it would make a cycle (and
     * every walk up the tree would loop forever). */
    for (MwWindow *__single a = ((MwWindow *__single)(par)); a; a = a->parent)
        if (a == win) {
            mw_deliver_error(d, BadMatch, X_ReparentWindow, 0, w, 0);
            return 0;
        }
    MwWindow *__single old = ((MwWindow *__single)(win->parent));
    bool was_mapped = win->mapped;

    /* Per X11 protocol: if the window is mapped, UnmapNotify is emitted before
     * reparenting, then ReparentNotify, then MapNotify (no ConfigureNotify). */
    if (was_mapped) {
        XUnmapEvent ue;
        if (win->event_mask & StructureNotifyMask) {
            memset(&ue, 0, sizeof ue);
            ue.type = UnmapNotify; ue.display = d; ue.event = win->id;
            ue.window = win->id; ue.from_configure = False;
            mw_put_event(d, mw_event_from_member(&ue));
        }
        if (old && (old->event_mask & SubstructureNotifyMask)) {
            memset(&ue, 0, sizeof ue);
            ue.type = UnmapNotify; ue.display = d; ue.event = old->id;
            ue.window = win->id; ue.from_configure = False;
            mw_put_event(d, mw_event_from_member(&ue));
        }
    }

    unlink_child(win);
    link_top(par, win);
    win->x = x;
    win->y = y;

    /* Moving to or from the root changes what the window *is*.  A window
     * reparented into another window becomes an ordinary child and must be
     * composited into its ancestor's toplevel (XEmbed's plug into its socket),
     * not keep a Wayland surface of its own; one reparented to the root becomes
     * a toplevel again. */
    if (is_root(d, par)) {
        if (win->mapped) {
            if (!win->tl) mw_toplevel_create(win);
            if (win->tl) mw_toplevel_map(win->tl);
        }
    } else {
        if (win->tl) {
            /* Popups anchored here would otherwise keep pointing at a window
             * whose later destruction skips them (it no longer has a tl). */
            dismiss_anchored_popups(d, win);
            MwToplevel *__single tl = win->tl;
            win->tl = NULL;
            mw_toplevel_destroy(tl);
        }
        if (win->mapped && !win->input_only)
            mw_window_ensure_surface(win);
    }

    if (MW_TRACE())
        fprintf(stderr, "MW: XReparentWindow 0x%lx into 0x%lx at %d,%d\n",
                (unsigned long)w, (unsigned long)parent, x, y);

    /* ReparentNotify to the window itself -- an XEmbed plug learns which
     * window it was embedded into from xre->parent -- and to the old and new
     * parents when they selected SubstructureNotify. */
    XReparentEvent re;
    if (win->event_mask & StructureNotifyMask) {
        memset(&re, 0, sizeof re);
        re.type = ReparentNotify; re.display = d; re.event = win->id;
        re.window = win->id; re.parent = par->id; re.x = x; re.y = y;
        re.override_redirect = win->override_redirect;
        mw_put_event(d, mw_event_from_member(&re));
    }
    if (old && old != par && (old->event_mask & SubstructureNotifyMask)) {
        memset(&re, 0, sizeof re);
        re.type = ReparentNotify; re.display = d; re.event = old->id;
        re.window = win->id; re.parent = par->id; re.x = x; re.y = y;
        re.override_redirect = win->override_redirect;
        mw_put_event(d, mw_event_from_member(&re));
    }
    if (par->event_mask & SubstructureNotifyMask) {
        memset(&re, 0, sizeof re);
        re.type = ReparentNotify; re.display = d; re.event = par->id;
        re.window = win->id; re.parent = par->id; re.x = x; re.y = y;
        re.override_redirect = win->override_redirect;
        mw_put_event(d, mw_event_from_member(&re));
    }

    if (was_mapped) {
        XMapEvent me;
        if (win->event_mask & StructureNotifyMask) {
            memset(&me, 0, sizeof me);
            me.type = MapNotify; me.display = d; me.event = win->id;
            me.window = win->id; me.override_redirect = win->override_redirect;
            mw_put_event(d, mw_event_from_member(&me));
        }
        if (par->event_mask & SubstructureNotifyMask) {
            memset(&me, 0, sizeof me);
            me.type = MapNotify; me.display = d; me.event = par->id;
            me.window = win->id; me.override_redirect = win->override_redirect;
            mw_put_event(d, mw_event_from_member(&me));
        }
    }

    mw_window_damage(win);
    return 1;
 }

static void clear_win_rect(MwWindow *win, int x, int y, int w, int h)
{ 
    paint_background(win, x, y, w, h);
 }

int XClearWindow(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ClearArea, w); return 0; }
    if (win->input_only) {
        mw_deliver_error(d, BadMatch, X_ClearArea, 0, w, 0);
        return 0;
    }
    if (win->surface || win->background_pixmap != None) {
        mw_window_ensure_surface(win);
        clear_win_rect(win, 0, 0, win->w, win->h);
    }
    mw_window_damage(win);
    return 1;
 }

int XClearArea(Display *d, Window w, int x, int y,
               unsigned int width, unsigned int height, Bool exposures)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { mw_bad_resource(d, BadWindow, X_ClearArea, w); return 0; }
    if (win->input_only) {
        mw_deliver_error(d, BadMatch, X_ClearArea, 0, w, 0);
        return 0;
    }
    /* In long long: a huge width or offset must not wrap past the clamps. */
    long long lx = x, ly = y;
    long long cw = width ? (long long)width : win->w - lx;
    long long ch = height ? (long long)height : win->h - ly;
    if (lx < 0) { cw += lx; lx = 0; }
    if (ly < 0) { ch += ly; ly = 0; }
    if (lx + cw > win->w) cw = win->w - lx;
    if (ly + ch > win->h) ch = win->h - ly;
    if (cw <= 0 || ch <= 0) return 1;
    x = (int)lx; y = (int)ly;
    int iw = (int)cw, ih = (int)ch;
    if (MW_TRACE())
        fprintf(stderr, "MW: XClearArea 0x%lx %d,%d %dx%d exposures=%d\n",
                w, x, y, iw, ih, exposures);
    if (win->surface || win->background_pixmap != None) {
        mw_window_ensure_surface(win);
        clear_win_rect(win, x, y, iw, ih);
    }
    mw_window_damage_rect(win, x, y, iw, ih);
    if (exposures) mw_window_expose(win, x, y, iw, ih);
    return 1;
 }

Status XGetGeometry(Display *d, Drawable dr, Window *root_return,
                    int *x_return, int *y_return,
                    unsigned int *width_return, unsigned int *height_return,
                    unsigned int *border_width_return, unsigned int *depth_return)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
    if (win) {
        if (root_return) *root_return = MWSCR(d)->root;
        if (x_return) *x_return = win->x;
        if (y_return) *y_return = win->y;
        if (width_return) *width_return = win->w;
        if (height_return) *height_return = win->h;
        if (border_width_return) *border_width_return = win->border_width;
        if (depth_return) *depth_return = win->depth;
        return 1;
    }
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, dr)));
    if (pm) {
        if (root_return) *root_return = MWSCR(d)->root;
        if (x_return) *x_return = 0;
        if (y_return) *y_return = 0;
        if (width_return) *width_return = pm->w;
        if (height_return) *height_return = pm->h;
        if (border_width_return) *border_width_return = 0;
        if (depth_return) *depth_return = pm->depth;
        return 1;
    }
    mw_bad_resource(d, BadDrawable, X_GetGeometry, dr);
    return 0;
 }

Status XGetWindowAttributes(Display *d, Window w, XWindowAttributes *attr)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_GetWindowAttributes, w);
        return 0;
    }
    memset(attr, 0, sizeof *attr);
    attr->x = win->x; attr->y = win->y;
    attr->width = win->w; attr->height = win->h;
    attr->border_width = win->border_width;
    attr->depth = win->depth;
    attr->visual = win->depth >= 32 ? &MWD(d)->visual32 : &MWD(d)->visual;
    attr->root = MWSCR(d)->root;
    attr->class = win->c_class;
    attr->bit_gravity = win->bit_gravity;
    attr->win_gravity = win->win_gravity;
    attr->backing_store = win->backing_store;
    attr->backing_planes = win->backing_planes;
    attr->backing_pixel = win->backing_pixel;
    attr->save_under = win->save_under;
    attr->colormap = win->colormap;
    attr->map_installed = True;
    attr->map_state = !win->parent ? IsViewable          /* the root */
                    : !win->mapped ? IsUnmapped
                    : mw_window_is_viewable(win) ? IsViewable : IsUnviewable;
    attr->all_event_masks = win->all_event_masks;
    attr->your_event_mask = win->event_mask;
    attr->do_not_propagate_mask = win->do_not_propagate_mask;
    attr->override_redirect = win->override_redirect;
    attr->screen = MWSCR(d);
    return 1;
 }

int XChangeWindowAttributes(Display *d, Window w, unsigned long mask,
                            XSetWindowAttributes *attr)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_ChangeWindowAttributes, w);
        return 1;
    }
    if (!attr) return 0;
    if (win->input_only &&
        (mask & (CWBackPixmap | CWBackPixel | CWBorderPixmap | CWBorderPixel |
                 CWBitGravity | CWBackingStore | CWBackingPlanes |
                 CWBackingPixel | CWSaveUnder | CWColormap))) {
        mw_deliver_error(d, BadMatch, X_ChangeWindowAttributes, 0, w, 0);
        return 0;
    }
    if (mask & CWBackPixel)    { win->background_pixel = attr->background_pixel; win->background_pixmap = None; win->have_background = true; }
    if (mask & CWBackPixmap)   { win->background_pixmap = attr->background_pixmap; if (attr->background_pixmap != None) win->have_background = true; }
    if (mask & CWBorderPixel)  win->border_pixel = attr->border_pixel;
    if (mask & CWBorderPixmap) win->border_pixmap = attr->border_pixmap;
    if (mask & CWBitGravity)   win->bit_gravity = attr->bit_gravity;
    if (mask & CWWinGravity)   win->win_gravity = attr->win_gravity;
    if (mask & CWBackingStore) win->backing_store = attr->backing_store;
    if (mask & CWBackingPlanes)win->backing_planes = attr->backing_planes;
    if (mask & CWBackingPixel) win->backing_pixel = attr->backing_pixel;
    if (mask & CWSaveUnder)    win->save_under = attr->save_under;
    if (mask & CWEventMask)    { win->event_mask = attr->event_mask; win->all_event_masks = attr->event_mask; }
    if (mask & CWDontPropagate)win->do_not_propagate_mask = attr->do_not_propagate_mask;
    if (mask & CWOverrideRedirect) win->override_redirect = attr->override_redirect;
    if (mask & CWColormap)     win->colormap = attr->colormap;
    if (mask & CWCursor)       { win->cursor = attr->cursor; }
    return 1;
 }

/* XQueryTree allocates a caller-owned Window array returned through a raw
 * double pointer; keep that Xlib ownership boundary audited. */
Status XQueryTree(Display *d, Window w, Window *_Nullable root_return,
                  Window *_Nullable parent_return,
                  Window *_Nullable *children_return,
                  unsigned int *_Nullable nchildren_return)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_QueryTree, w);
        return 0;
    }
    if (root_return) *root_return = MWSCR(d)->root;
    if (parent_return) *parent_return = win->parent ? win->parent->id : None;
    int n = 0;
    for (MwWindow *__single c = ((MwWindow *__single)(win->children)); c; c = c->next_sib) n++;
    if (n == 0) {
        if (children_return) *children_return = NULL;
        if (nchildren_return) *nchildren_return = 0;
        return 1;
    }
    Window *__bidi_indexable arr = malloc(sizeof(Window) * (size_t)n);
    if (!arr) return 0;
    int i = 0;
    for (MwWindow *__single c = ((MwWindow *__single)(win->children)); c; c = c->next_sib)
        arr[i++] = c->id;
    if (children_return) *children_return = arr;
    else free(arr);
    if (nchildren_return) *nchildren_return = (unsigned int)n;
    return 1;
 }
Bool XTranslateCoordinates(Display *d, Window src, Window dest,
                           int src_x, int src_y, int *dest_x, int *dest_y,
                           Window *child_return)
{ 
    MwWindow *__single s = ((MwWindow *__single)(mw_window(d, src)));
    MwWindow *__single t = ((MwWindow *__single)(mw_window(d, dest)));
    if (!s || !t) return False;
    int sx, sy, tx, ty;
    mw_window_origin(s, &sx, &sy);
    mw_window_origin(t, &tx, &ty);
    /* Coordinates are relative to each window's inside-the-border origin,
     * matching the X protocol's TranslateCoords reply. */
    int rx = src_x + sx + s->border_width;
    int ry = src_y + sy + s->border_width;
    int dx = rx - (tx + t->border_width);
    int dy = ry - (ty + t->border_width);
    if (dest_x) *dest_x = dx;
    if (dest_y) *dest_y = dy;
    if (child_return) {
        /* The mapped child of dest containing the point (how clients find
         * the window under the pointer). */
        MwWindow *__single c = ((MwWindow *__single)(mw_child_at(t, rx - tx, ry - ty)));
        *child_return = c ? c->id : None;
    }
    return True;
 }

int XSetWindowBackground(Display *d, Window w, unsigned long pixel)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) {
        /* Setting the background only records the attribute.  X does not
         * change the window's current contents here; the new background is
         * used the next time the window is cleared or exposed.  Repainting
         * immediately wiped whatever the client had already drawn -- GDK
         * sets a window's background while handling a popup dismissal, which
         * erased a software-composited window except for the region the
         * client happened to redraw afterwards. */
        win->background_pixel = pixel;
        win->background_pixmap = None;
        win->have_background = true;
    }
    return 1;
 }

int XSetWindowBackgroundPixmap(Display *d, Window w, Pixmap pixmap)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) {
        win->background_pixmap = pixmap;
        win->have_background = (pixmap != None);
    }
    return 1;
 }

int XSetWindowBorder(Display *d, Window w, unsigned long pixel)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) win->border_pixel = pixel;
    return 1;
 }

int XSetWindowBorderPixmap(Display *d, Window w, Pixmap p)
{  MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w))); if (win) win->border_pixmap = p; return 1;  }
int XSetWindowBorderWidth(Display *d, Window w, unsigned int bw)
{  MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w))); if (win) win->border_width = bw; return 1;  }
int XSetWindowColormap(Display *d, Window w, Colormap cmap)
{  MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w))); if (win) win->colormap = cmap; return 1;  }

int XSetInputFocus(Display *d, Window w, int revert_to, Time time)
{ 
    (void)time;
    if (MW_TRACE())
        fprintf(stderr, "MW: XSetInputFocus -> 0x%lx\n", w);
    /* None and PointerRoot (0 and 1) are not windows. */
    MwWindow *__single win = ((MwWindow *__single)(NULL));
    if (w > PointerRoot) {
        win = mw_window(d, w);
        if (!win) { mw_bad_resource(d, BadWindow, X_SetInputFocus, w); return 1; }
    }
    mw_set_focus(d, win);
    MWD(d)->focus_explicit = true;
    MWD(d)->focus_is_pointer_root = (w == PointerRoot);
    MWD(d)->focus_revert_to = revert_to;
    return 1;
 }

int XGetInputFocus(Display *d, Window *focus, int *revert_to)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (focus) {
        if (dp->kbd_focus) *focus = dp->kbd_focus->id;
        else if (dp->focus_is_pointer_root) *focus = PointerRoot;
        else *focus = None;
    }
    if (revert_to) *revert_to = dp->focus_explicit ? dp->focus_revert_to : RevertToParent;
    return 1;
 }

Status XIconifyWindow(Display *d, Window w, int screen)
{ 
    (void)screen;
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win && win->tl && win->tl->xdg_toplevel)
        xdg_toplevel_set_minimized(win->tl->xdg_toplevel);
    return 1;
 }

Status XWithdrawWindow(Display *d, Window w, int screen)
{ 
    (void)screen;
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) mw_unmap_window(d, win);
    return 1;
 }

/* WM_NAME changes read the internal property blob (kept NUL-terminated by the
 * property store) and copy strings through the X title boundary. */
void mw_window_props_changed(Display *d, MwWindow *win, Atom a)
{
    MwToplevel *__single tl = ((MwToplevel *__single)(win->tl));
    if (!tl) return;
    const char *name = NULL;
    Atom wmname = mw_intern_atom(d, "WM_NAME", True);
    Atom netname = mw_intern_atom(d, "_NET_WM_NAME", True);
    Atom motif = mw_intern_atom(d, "_MOTIF_WM_HINTS", True);
    if (a == wmname || a == netname) {
        MwProp *_Nullable p = (a == wmname) ? mw_get_prop(d, win, wmname)
                                  : mw_get_prop(d, win, netname);
        if (!p || !p->data) return;
        char namebuf[MW_WL_STRING_MAX];
        size_t nlen = p->nbytes < sizeof namebuf - 1 ? p->nbytes : sizeof namebuf - 1;
        for (size_t i = 0; i < nlen; i++) namebuf[i] = (char)p->data[i];
        namebuf[nlen] = 0;
        name = namebuf;
        if (name && tl->xdg_toplevel) {
            char title[MW_WL_STRING_MAX];
            mw_wl_string(title, sizeof title, namebuf, p->type == XA_STRING);
            xdg_toplevel_set_title(tl->xdg_toplevel, title);
            free(tl->title);
            tl->title = strdup(title);
            /* Re-address the window in case the title is what we match on. */
            mw_apply_motif_functions(d, win);
        }
    } else if (a == motif) {
        /* The client changed the functions it allows; update the buttons. */
        mw_apply_motif_functions(d, win);
    }
 }
