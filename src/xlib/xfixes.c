/* xfixes.c — the XFIXES surface GDK uses.
 *
 * The shim is an in-process X server, so there is no extension opcode; the
 * libXfixes facade (src/xfixes/xfixes.c) calls straight into these helpers.
 * What matters for GTK2 is XFixesSelectSelectionInput + XFixesSelectionNotify:
 * GDK registers interest in the CLIPBOARD (and PRIMARY) atoms on its leader
 * window and updates the paste UI from the notifications.  Emitting them from
 * XSetSelectionOwner means a change made by another shim process (relayed
 * through the broker into our own X selection) reaches the app too.
 */
#include "mw_safe.h"
#include "internal.h"

#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shapeconst.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Bool mw_xfixes_query(int *event_base, int *error_base)
{__unsafe { 
    if (event_base) *event_base = MW_XFIXES_EVENT_BASE;
    if (error_base) *error_base = MW_XFIXES_ERROR_BASE;
    return True;
 }}

void mw_xfixes_init(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->xfixes.sels = NULL;
    dp->xfixes.regions = NULL;
    dp->xfixes.hide_count = 0;
    dp->xfixes.disconnect_mode = XFixesClientDisconnectFlagDefault;
 }}

void mw_xfixes_fini(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXfixesSel *__single s = ((MwXfixesSel *__single)(dp->xfixes.sels));
    while (s) { MwXfixesSel *__single n = ((MwXfixesSel *__single)(s->next)); free(s); s = n; }
    dp->xfixes.sels = NULL;
    MwXfixesRegion *__single r = ((MwXfixesRegion *__single)(dp->xfixes.regions));
    while (r) {
        MwXfixesRegion *__single n = ((MwXfixesRegion *__single)(r->next));
        if (r->r) XDestroyRegion(r->r);
        free(r);
        r = n;
    }
    dp->xfixes.regions = NULL;
 }}

void mw_xfixes_select_input(Display *d, Window w, Atom selection,
                            unsigned long mask)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwXfixesSel **__single pp = ((MwXfixesSel **__single)(&dp->xfixes.sels)); *pp; pp = &(*pp)->next) {
        MwXfixesSel *__single s = ((MwXfixesSel *__single)(*pp));
        if (s->window != w || s->selection != selection) continue;
        if (mask) { s->mask = mask; return; }
        *pp = s->next;                     /* an empty mask deselects */
        free(s);
        return;
    }
    if (!mask) return;
    MwXfixesSel *__single s = ((MwXfixesSel *__single)(calloc(1, sizeof *s)));
    if (!s) return;
    s->window = w;
    s->selection = selection;
    s->mask = mask;
    s->next = dp->xfixes.sels;
    dp->xfixes.sels = s;
 }}

void mw_xfixes_selection_notify(Display *d, Atom selection, Window owner,
                                Time time)
{__unsafe { 
    mw_xfixes_selection_event(d, selection, owner, time,
                              XFixesSetSelectionOwnerNotify);
 }}

/* `subtype` is XFixesSetSelectionOwnerNotify, ...WindowDestroyNotify or
 * ...ClientCloseNotify; each goes to the windows that selected its mask. */
void mw_xfixes_selection_event(Display *d, Atom selection, Window owner,
                               Time time, int subtype)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xfixes.sels) return;
    if (time == CurrentTime) time = mw_now();

    for (MwXfixesSel *__single s = ((MwXfixesSel *__single)(dp->xfixes.sels)); s; s = s->next) {
        if (s->selection != selection) continue;
        if (!(s->mask & (1ul << subtype))) continue;

        XFixesSelectionNotifyEvent ev;
        mw_memset(&ev, 0, sizeof ev);
        ev.type = MW_XFIXES_EVENT_BASE + XFixesSelectionNotify;
        ev.window = s->window;
        ev.subtype = subtype;
        ev.owner = owner;
        ev.selection = selection;
        ev.timestamp = time;
        ev.selection_timestamp = time;
        mw_put_event(d, (XEvent *)&ev);
        if (MW_TRACE())
            fprintf(stderr, "MW: XFixesSelectionNotify win=0x%lx sel=%lu owner=0x%lx\n",
                    (unsigned long)s->window, (unsigned long)selection,
                    (unsigned long)owner);
    }
 }}

/* A destroyed window's selections go with it (as the server forgets a
 * window's event selections). */
void mw_xfixes_window_gone(Display *d, Window w)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwXfixesSel **__single pp = ((MwXfixesSel **__single)(&dp->xfixes.sels)); *pp; ) {
        if ((*pp)->window == w) {
            MwXfixesSel *__single dead = ((MwXfixesSel *__single)(*pp));
            *pp = dead->next;
            free(dead);
        } else {
            pp = &(*pp)->next;
        }
    }
 }}

/* Regions are client-side Xlib regions behind an XID. */
unsigned long mw_xfixes_new_region(Display *d, XRectangle *_Nullable rects, int n)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXfixesRegion *__single r = ((MwXfixesRegion *__single)(calloc(1, sizeof *r)));
    if (!r) return 0;
    r->r = XCreateRegion();
    if (!r->r) { free(r); return 0; }
    for (int i = 0; rects && i < n; i++)
        XUnionRectWithRegion(((XRectangle *)mw_forge(&((XRectangle *__unsafe_indexable)(rects))[i])), r->r, r->r);
    r->id = mw_alloc_id(d);
    r->next = dp->xfixes.regions;
    dp->xfixes.regions = r;
    return r->id;
 }}

Region mw_xfixes_region(Display *d, unsigned long region)
{__unsafe { 
    for (MwXfixesRegion *__single r = ((MwXfixesRegion *__single)(MWD(d)->xfixes.regions)); r; r = r->next)
        if (r->id == region) return r->r;
    return NULL;
 }}

void mw_xfixes_free_region(Display *d, unsigned long region)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwXfixesRegion **__single pp = ((MwXfixesRegion **__single)(&dp->xfixes.regions)); *pp; pp = &(*pp)->next) {
        if ((*pp)->id == region) {
            MwXfixesRegion *__single dead = ((MwXfixesRegion *__single)(*pp));
            *pp = dead->next;
            if (dead->r) XDestroyRegion(dead->r);
            free(dead);
            return;
        }
    }
 }}

/* XFixesChangeCursor(image, target): GDK loads a new themed cursor `image` and
 * asks that everything currently using `target` show it instead, so a theme
 * change updates the cursors already set on windows.  Follow the alias when a
 * cursor is applied. */
void mw_xfixes_change_cursor(Display *d, Cursor image, Cursor target)
{__unsafe { 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, target)));
    if (c) c->alias_to = image;
    /* The alias is followed the next time a cursor is applied (the pointer
     * moving over a window re-evaluates it), which is enough for a theme
     * change. */
 }}

/* XFixesHideCursor / ShowCursor nest per client: the pointer stays hidden on
 * our surfaces until every hide is matched by a show. */
void mw_xfixes_hide_cursor(Display *d, Bool hide)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (hide) dp->xfixes.hide_count++;
    else if (dp->xfixes.hide_count > 0) dp->xfixes.hide_count--;
    else return;
    if (dp->xfixes.hide_count <= 1) mw_cursor_reapply(d);
 }}

/* The image of the cursor last applied (malloc'd ARGB), or NULL. */
uint32_t *mw_xfixes_cursor_pixels(Display *d, int *w, int *h, int *xhot,
                                  int *yhot, unsigned long *serial, Atom *name)
{__unsafe { 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, MWD(d)->cursor_shown)));
    if (!c) return NULL;
    uint32_t *__single px = ((uint32_t *__single)(mw_cursor_pixels(d, c, w, h, xhot, yhot)));
    if (!px) return NULL;
    *serial = c->id;
    *name = mw_xfixes_cursor_name(d, c->id);
    return px;
 }}

/* A cursor's name: one set with XFixesSetCursorName, else the theme name it
 * was loaded by (libXcursor names its cursors the same way). */
Atom mw_xfixes_cursor_name(Display *d, Cursor cursor)
{__unsafe { 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, cursor)));
    if (!c) return None;
    if (c->xfixes_name == None && c->wl_name)
        c->xfixes_name = XInternAtom(d, c->wl_name, False);
    return c->xfixes_name;
 }}

void mw_xfixes_set_cursor_name(Display *d, Cursor cursor, Atom name)
{__unsafe { 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, cursor)));
    if (c) c->xfixes_name = name;
 }}

void mw_xfixes_change_cursor_by_name(Display *d, Cursor image, Atom name)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (size_t i = 0; i < dp->table_cap; i++) {
        if (!((MwEntry *__unsafe_indexable)(dp->table))[i].id || ((MwEntry *__unsafe_indexable)(dp->table))[i].kind != MW_OBJ_CURSOR) continue;
        MwCursor *__single c = ((MwEntry *__unsafe_indexable)(dp->table))[i].obj;
        if (c && c->id != image && mw_xfixes_cursor_name(d, c->id) == name)
            c->alias_to = image;
    }
 }}

/* XFixesSetWindowShapeRegion: the region, offset, becomes the bounding/clip
 * shape; None removes it.  Input shapes are not tracked. */
void mw_xfixes_set_window_shape(Display *d, Window win, int kind, int x_off,
                                int y_off, Region _Nullable region)
{__unsafe { 
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, win)));
    if (!w || (kind != ShapeBounding && kind != ShapeClip)) return;
    if (w->has_shape) pixman_region32_fini(&w->shape);
    w->has_shape = false;
    if (region) {
        XRectangle *__single rects = ((XRectangle *__single)(NULL));
        int n = mw_region_rectangles(region, &rects);
        pixman_region32_init(&w->shape);
        w->has_shape = true;
        for (int i = 0; i < n; i++)
            pixman_region32_union_rect(&w->shape, &w->shape, ((XRectangle *__unsafe_indexable)(rects))[i].x + x_off,
                                       ((XRectangle *__unsafe_indexable)(rects))[i].y + y_off, ((XRectangle *__unsafe_indexable)(rects))[i].width,
                                       ((XRectangle *__unsafe_indexable)(rects))[i].height);
        free(rects);
    }
    mw_window_damage(w);
 }}

/* XFixesCreateRegionFromGC: the GC's clip rectangles go into `out`; a clip
 * mask is returned for the caller to turn into a region. */
Pixmap mw_xfixes_gc_clip(GC gc, Region out)
{__unsafe { 
    if (gc->clip_mask != None) return gc->clip_mask;
    for (int i = 0; gc->has_clip_rects && i < gc->nclip; i++)
        XUnionRectWithRegion(((XRectangle *)mw_forge(&((XRectangle *__unsafe_indexable)(gc->clip_rects))[i])), out, out);
    return None;
 }}

void mw_xfixes_set_disconnect_mode(Display *d, int mode)
{__unsafe { 
    MWD(d)->xfixes.disconnect_mode = mode;
 }}

int mw_xfixes_disconnect_mode(Display *d)
{__unsafe { 
    return MWD(d)->xfixes.disconnect_mode;
 }}
