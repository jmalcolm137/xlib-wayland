/* display.c — Display lifecycle, screen/visual setup, object registry. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>

/* ------------------------------------------------------------- registry */

static size_t hash_id(XID id, size_t cap)
{
    return (size_t)((id * 2654435761u) & (cap - 1));
 }

/* Checked view of the display's registry table entries. */
static MwEntry *__single _Nullable table_slot(MwEntry *__bidi_indexable _Nullable tbl,
                                              size_t i)
{
    if (!tbl) return NULL;
    return &tbl[i];
}

static void entry_copy(MwEntry *__single dst, const MwEntry *__single src)
{
    dst->id = src->id;
    dst->kind = src->kind;
    dst->window = src->window;
    dst->pixmap = src->pixmap;
    dst->gc = src->gc;
    dst->colormap = src->colormap;
    dst->cursor = src->cursor;
    dst->font = src->font;
    dst->picture = src->picture;
    dst->glyphset = src->glyphset;
}

static void entry_clear(MwEntry *__single e)
{
    e->id = 0;
    e->kind = MW_OBJ_FREE;
    e->window = NULL;
    e->pixmap = NULL;
    e->gc = NULL;
    e->colormap = NULL;
    e->cursor = NULL;
    e->font = NULL;
    e->picture = NULL;
    e->glyphset = NULL;
}

static void table_grow(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    size_t ncap = dp->table_cap ? dp->table_cap * 2 : 256;
    MwEntry *__bidi_indexable nt = calloc(ncap, sizeof *nt);
    if (!nt) return;
    for (size_t i = 0; i < dp->table_cap; i++) {
        MwEntry *__single e = table_slot(dp->table, i);
        if (!e) continue;
        if (e->id) {
            size_t j = hash_id(e->id, ncap);
            MwEntry *__single dst = table_slot(nt, j);
            if (!dst) return;
            while (dst->id) {
                j = (j + 1) & (ncap - 1);
                dst = table_slot(nt, j);
                if (!dst) return;
            }
            entry_copy(dst, e);
        }
    }
    free(dp->table);
    dp->table = nt;
    dp->table_cap = ncap;
 }

static MwEntry *__single _Nullable
table_insert(Display *d, XID id, MwObjKind kind)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table) table_grow(d);
    if ((dp->table_used + 1) * 4 >= dp->table_cap * 3) table_grow(d);
    if (!dp->table) return NULL;
    size_t j = hash_id(id, dp->table_cap);
    MwEntry *__single slot = table_slot(dp->table, j);
    if (!slot) return NULL;
    while (slot->id && slot->id != id) {
        j = (j + 1) & (dp->table_cap - 1);
        slot = table_slot(dp->table, j);
        if (!slot) return NULL;
    }
    if (!slot->id) dp->table_used++;
    entry_clear(slot);
    slot->id = id;
    slot->kind = kind;
    return slot;
}

void mw_register_window(Display *d, XID id, MwWindow *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_WINDOW);
    if (slot) slot->window = obj;
}
void mw_register_pixmap(Display *d, XID id, MwPixmap *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_PIXMAP);
    if (slot) slot->pixmap = obj;
}
void mw_register_gc(Display *d, XID id, struct _XGC *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_GC);
    if (slot) slot->gc = obj;
}
void mw_register_colormap(Display *d, XID id, MwColormap *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_COLORMAP);
    if (slot) slot->colormap = obj;
}
void mw_register_cursor(Display *d, XID id, MwCursor *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_CURSOR);
    if (slot) slot->cursor = obj;
}
void mw_register_font(Display *d, XID id, MwXFont *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_FONT);
    if (slot) slot->font = obj;
}
void mw_register_picture(Display *d, XID id, struct MwRenderPicture *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_PICTURE);
    if (slot) slot->picture = obj;
}
void mw_register_glyphset(Display *d, XID id, struct MwGlyphSet *obj)
{
    MwEntry *__single slot = table_insert(d, id, MW_OBJ_GLYPHSET);
    if (slot) slot->glyphset = obj;
}

void mw_unregister(Display *d, XID id)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table || id == 0) return;
    /* A buffered Render request may still reference this object (cairo creates
     * a pixmap, pictures it, and frees it -- all before the request reaches us),
     * so dispatch pending requests before the id disappears. */
    if (!dp->render_draining) mw_render_drain(d);
    size_t mask = dp->table_cap - 1;
    size_t j = hash_id(id, dp->table_cap);
    MwEntry *__single slot = table_slot(dp->table, j);
    if (!slot) return;
    while (slot->id && slot->id != id) {
        j = (j + 1) & mask;
        slot = table_slot(dp->table, j);
        if (!slot) return;
    }
    if (slot->id != id) return;
    dp->table_used--;
    /* O(1) amortized backward-shift deletion: pull subsequent displaced entries
     * back into the hole without allocating or rehashing the whole table. */
    size_t hole = j;
    size_t cur = (hole + 1) & mask;
    MwEntry *__single ce = table_slot(dp->table, cur);
    if (!ce) return;
    while (ce->id) {
        size_t home = hash_id(ce->id, dp->table_cap);
        if (((hole - home) & mask) < ((cur - home) & mask)) {
            MwEntry *__single he = table_slot(dp->table, hole);
            if (!he) return;
            entry_copy(he, ce);
            hole = cur;
        }
        cur = (cur + 1) & mask;
        ce = table_slot(dp->table, cur);
        if (!ce) return;
    }
    MwEntry *__single he = table_slot(dp->table, hole);
    if (!he) return;
    entry_clear(he);
 }

static MwEntry *__single _Nullable
table_find(Display *d, XID id, MwObjKind kind)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table || id == 0) return NULL;
    size_t j = hash_id(id, dp->table_cap);
    MwEntry *__single slot = table_slot(dp->table, j);
    if (!slot) return NULL;
    while (slot->id) {
        if (slot->id == id) {
            if (kind == MW_OBJ_FREE || slot->kind == kind)
                return slot;
            return NULL;
        }
        j = (j + 1) & (dp->table_cap - 1);
        slot = table_slot(dp->table, j);
        if (!slot) return NULL;
    }
    return NULL;
 }

MwWindow *_Nullable mw_lookup_window(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_WINDOW);
    return e ? e->window : NULL;
}
MwPixmap *_Nullable mw_lookup_pixmap(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_PIXMAP);
    return e ? e->pixmap : NULL;
}
MwXFont *_Nullable mw_lookup_font(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_FONT);
    return e ? e->font : NULL;
}
MwColormap *_Nullable mw_lookup_colormap(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_COLORMAP);
    return e ? e->colormap : NULL;
}
MwCursor *_Nullable mw_lookup_cursor(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_CURSOR);
    return e ? e->cursor : NULL;
}
struct _XGC *_Nullable mw_lookup_gc(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_GC);
    return e ? e->gc : NULL;
}
struct MwRenderPicture *_Nullable mw_lookup_picture(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_PICTURE);
    return e ? e->picture : NULL;
}
struct MwGlyphSet *_Nullable mw_lookup_glyphset(Display *d, XID id)
{
    MwEntry *e = table_find(d, id, MW_OBJ_GLYPHSET);
    return e ? e->glyphset : NULL;
}

size_t mw_table_cap(Display *d)
{
    return MWD(d)->table_cap;
 }

bool mw_table_entry(Display *d, size_t index,
                    MwObjKind *_Nullable kind, XID *_Nullable id)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwEntry *__single e = table_slot(dp->table, index);
    if (!e || !e->id) return false;
    if (kind) *kind = e->kind;
    if (id) *id = e->id;
    return true;
 }

XID mw_alloc_id(Display *d)
{
    return MWD(d)->next_id++;
 }

/* The HiDPI device scale for the display, always >= 1.  Wayland surfaces are
 * rendered at this many physical pixels per logical pixel and the matching
 * wl_surface buffer scale is advertised to the compositor.  Derived from
 * wl_output.scale (see wl.c); 1 on a non-HiDPI output. */
int mw_display_scale(Display *d)
{
    int s = MWD(d)->output_scale;
    if (s < 1) s = 1;
    if (s > 4) s = 4;   /* the compositor never offers more; clamp defensively */
    return s;
 }

MwWindow   *_Nullable mw_window(Display *d, Window w)       { return mw_lookup_window(d, w); }
MwPixmap   *_Nullable mw_pixmap(Display *d, Pixmap p)       { return mw_lookup_pixmap(d, p); }
MwXFont    *_Nullable mw_font(Display *d, Font f)
{
    MwXFont *xf = mw_lookup_font(d, f);
    return xf && !xf->released ? xf : NULL;        /* a released ID is gone */
 }
MwColormap *_Nullable mw_colormap(Display *d, Colormap c)   { return mw_lookup_colormap(d, c); }
MwCursor   *_Nullable mw_cursor(Display *d, Cursor c)       { return mw_lookup_cursor(d, c); }

/* ------------------------------------------------------------- lifecycle */

/* Open displays, so that a repeated XOpenDisplay for the same display name
 * returns the same Display.  This is what Xlib does and what callers depend
 * on: Motif internally calls XOpenDisplay(XDisplayString(d)) for input methods
 * and render tables.  Returning a fresh Display there would hand Motif a
 * second X "server" with its own root window, XID space and Wayland
 * connection, so the widgets built from that handle (a file selection dialog,
 * for example) would be unreachable from the rest of the application. */
static XDisplayImpl *_Nullable open_displays;
static pthread_mutex_t display_list_lock = PTHREAD_MUTEX_INITIALIZER;

/* XAllocID is the macro (*dpy->resource_alloc)(dpy).  Ecosystem libraries --
 * libXrender above all -- allocate their object ids through it, so the field
 * must hold a real function or they call through NULL. */
static XID mw_display_resource_alloc(Display *d)
{
    return mw_alloc_id(d);
 }

/* Display construction initializes the Xlib ABI prefix, fixed screen/visual
 * arrays, output buffer and pthread lock in one ordered lifecycle block. */
Display *_Nullable XOpenDisplay(_Xconst char *__null_terminated _Nullable display_name)
{
    if (mw_raster_init() != 0) return NULL;

    /* Xlib reports an X display string ("host:display.screen") through
     * XDisplayString() and through the Display's display_name field.  The
     * name is informational here -- we always connect via WAYLAND_DISPLAY --
     * but it must be X-shaped: clients parse it.  CDE's DtSvc, for example,
     * splits it on ':' and dereferences the remainder, so exposing the raw
     * Wayland socket name ("wayland-0") made it crash in GetDisplayName().
     * Derive the name from XOpenDisplay's argument, then $DISPLAY, then a
     * local ":0", and use it as the open-display key so repeated opens of the
     * same display still return the same Display. */
    const char *__null_terminated _Nullable env = mw_getenv("DISPLAY");
    const char *__null_terminated resolved;
    if (display_name && *display_name) resolved = display_name;
    else if (env && *env) resolved = env;
    else resolved = ":0";

    pthread_mutex_lock(&display_list_lock);
    for (XDisplayImpl *__single _Nullable e = open_displays; e; e = e->open_next) {
        if (e->display_name) {
            const char *__null_terminated ename =
                e->display_name;
            if (strcmp(ename, resolved) == 0) {
                e->refcnt++;
                pthread_mutex_unlock(&display_list_lock);
                return (Display *)e;
            }
        }
    }
    pthread_mutex_unlock(&display_list_lock);

    XDisplayImpl *__single dp = calloc(1, sizeof *dp);
    if (!dp) return NULL;
    Display *__single d = dp;

    /* -1, not 0: the wake thread must not poll stdin before the session socket
     * is set up. */
    dp->session_fd = -1;
    dp->saver_prefer = PreferBlanking;
    dp->saver_allow = AllowExposures;
    dp->ptr_accel_num = 2;
    dp->ptr_accel_denom = 1;
    dp->ptr_threshold = 4;
    dp->key_click_percent = 0;
    dp->bell_percent = 50;
    dp->bell_pitch = 400;
    dp->bell_duration = 100;
    dp->led_mask = 0;
    dp->led_mode = LedModeOff;

    dp->proto_major_version = 11;
    dp->proto_minor_version = 0;
    dp->vendor = mw_strdup("Motif/Wayland");
    dp->release = 1;
    dp->byte_order = LSBFirst;
    dp->bitmap_unit = 32;
    dp->bitmap_pad = 32;
    dp->bitmap_bit_order = LSBFirst;
    dp->max_request_size = 65535;
    dp->resource_alloc = mw_display_resource_alloc;
    /* Output buffer: extension libraries (libXrender) build requests
     * directly into it through the Xlibint.h macros, so it must be real
     * memory. */
    {
        char *__bidi_indexable ob = calloc(1, 1u << 20);
        if (!ob) {
            free(dp->vendor);
            free(dp);
            return NULL;
        }
        dp->last_req = ob;
        dp->buffer = ob;
        dp->bufptr = ob;
        dp->bufmax = ob + (1u << 20);
    }
    {
        pthread_mutexattr_t ma;
        if (pthread_mutexattr_init(&ma) == 0) {
            pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
            if (pthread_mutex_init(&dp->display_lock, &ma) == 0)
                dp->display_lock_inited = true;
            pthread_mutexattr_destroy(&ma);
        }
    }
    dp->default_screen = 0;
    dp->min_keycode = 8;
    dp->max_keycode = 255;
    dp->next_id = MW_XID_BASE;
    /* Xwayland reports the fixed 256-event motion buffer in its setup reply. */
    dp->motion_buffer = 256;
    dp->fd = -1;
    dp->wl_fd = -1;
    dp->repeat.auto_mode = AutoRepeatModeOn;
    dp->display_name = mw_strdup(resolved);

    /* Bind to the compositor.  Xt passes the X DISPLAY name (":0") here; there
     * is no X server, so the name is informational only — we always connect
     * through WAYLAND_DISPLAY / the default Wayland socket. */
    if (mw_wl_connect(dp, NULL) != 0) {
        if (dp->display_lock_inited) pthread_mutex_destroy(&dp->display_lock);
        free(dp->buffer);
        free(dp->vendor);
        free(dp->display_name);
        free(dp);
        return NULL;
    }

    /* Screen + visual (single TrueColor 24-bit screen). */
    Screen *screens = calloc(1, sizeof(Screen));
    int nscreens = screens ? 1 : 0;
    dp->screens = screens, dp->nscreens = nscreens;
    if (!dp->screens) {
        mw_wl_disconnect(dp);
        if (dp->display_lock_inited) pthread_mutex_destroy(&dp->display_lock);
        free(dp->buffer);
        free(dp->vendor);
        free(dp->display_name);
        free(dp);
        return NULL;
    }
    Screen *scr = &dp->screens[0];
    dp->screen = scr;

    int sw = dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W;
    int sh = dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H;

    dp->visual.ext_data = NULL;
    dp->visual.visualid = 0x21;
    dp->visual.class = TrueColor;
    dp->visual.red_mask   = 0x00ff0000;
    dp->visual.green_mask = 0x0000ff00;
    dp->visual.blue_mask  = 0x000000ff;
    dp->visual.bits_per_rgb = 8;
    dp->visual.map_entries = 256;

    dp->depths[0].depth = 24;
    dp->depths[0].nvisuals = 1;
    dp->depths[0].visuals = &dp->visual;

    /* A 32-bit ARGB visual so GDK can offer an RGBA colormap and GTK can
     * request transparent windows; the Wayland compositor blends the alpha. */
    dp->visual32 = dp->visual;
    dp->visual32.visualid = 0x22;
    dp->depths[1].depth = 32;
    dp->depths[1].nvisuals = 1;
    dp->depths[1].visuals = &dp->visual32;

    dp->formats[0].ext_data = NULL;
    dp->formats[0].depth = 24;
    dp->formats[0].bits_per_pixel = 32;
    dp->formats[0].scanline_pad = 32;
    dp->formats[1].ext_data = NULL;
    dp->formats[1].depth = 32;
    dp->formats[1].bits_per_pixel = 32;
    dp->formats[1].scanline_pad = 32;
    dp->nformats = 2;
    dp->pixmap_format = dp->formats;

    scr->ext_data = NULL;
    scr->display = d;
    scr->width = sw;
    scr->height = sh;
    scr->mwidth = (int)(sw * 25.4 / MW_DEFAULT_DPI);
    scr->mheight = (int)(sh * 25.4 / MW_DEFAULT_DPI);
    scr->ndepths = 2;
    scr->depths = dp->depths;
    scr->root_depth = 24;
    scr->root_visual = &dp->visual;
    scr->white_pixel = 0x00ffffff;
    scr->black_pixel = 0x00000000;
    scr->max_maps = 256;
    scr->min_maps = 1;
    /* Xwayland reports WhenMapped as its screen backing-store capability. */
    scr->backing_store = WhenMapped;
    scr->save_unders = False;
    /* Xwayland's initial root window input mask (server setup field). */
    scr->root_input_mask = EnterWindowMask | LeaveWindowMask |
                           StructureNotifyMask | SubstructureNotifyMask |
                           SubstructureRedirectMask | FocusChangeMask |
                           PropertyChangeMask;

    mw_init_atoms(d);

    /* Root window. */
    XSetWindowAttributes rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.background_pixel = scr->black_pixel;
    rattr.event_mask = 0;
    MwWindow *__single root = ((MwWindow *__single)(mw_create_window(d, None, 0, 0, sw, sh, 0, 24,
                                      InputOutput, &dp->visual,
                                      CWBackPixel | CWEventMask, &rattr)));
    if (!root) {                 /* out of memory: fail the open cleanly */
        mw_wl_disconnect(dp);
        if (dp->atom_names) {
            for (int i = 0; i < dp->natoms; i++)
                free(dp->atom_names[i]);
            free(dp->atom_names);
        }
        if (dp->display_lock_inited) pthread_mutex_destroy(&dp->display_lock);
        free(dp->screens);
        free(dp->buffer);
        free(dp->vendor);
        free(dp->display_name);
        free(dp);
        return NULL;
    }
    scr->root = root->id;

    /* Default colormap + GC. */
    scr->cmap = XCreateColormap(d, root->id, &dp->visual, AllocNone);
    scr->default_gc = XCreateGC(d, root->id, 0, NULL);

    /* Synthetic WM window + workspace properties (CDE Workspace Manager). */
    mw_init_wm_window(d);

    /* Resources, keymap, selections, cursors, IMs, extensions. */
    XrmInitialize();
    dp->xdefaults = NULL;
    mw_load_resources(d);
    mw_keymap_init(d, NULL);
    mw_init_selection(d);
    mw_clipboard_init(d);
    mw_xdnd_init(d);
    mw_broker_init(d);
    mw_cursor_init(d);
    mw_xim_init(d);
    mw_xsettings_init(d);
    mw_shape_init(d);
    mw_xfixes_init(d);
    mw_xdamage_init(d);
    mw_session_init(d);

    /* Own _NET_WM_CM_S0 so GDK considers the screen composited.  Under Wayland
     * there is no separate X compositor -- the Wayland compositor blends our
     * surfaces -- so the shim stands in for it.  This is what makes
     * gdk_screen_is_composited() true, which lets GTK request RGBA (depth-32)
     * windows whose alpha the compositor blends.  (Set after mw_init_selection,
     * which resets the selection table.) */
    XSetSelectionOwner(d, mw_intern_atom(d, "_NET_WM_CM_S0", False),
                       MWSCR(d)->root, CurrentTime);

    /* The keymap comes from the compositor, but keymap-aware clients read the
     * layout names off the root window -- `setxkbmap -query` prints these. */
    {
        Atom xkbrules = XInternAtom(d, "_XKB_RULES_NAMES", False);
        static const char rules[] = "evdev\0pc105\0us\0\0";
        XChangeProperty(d, root->id, xkbrules, XA_STRING, 8, PropModeReplace,
                        (const unsigned char *)rules, (int)sizeof rules);
    }

    dp->ptr_x = sw / 2;
    dp->ptr_y = sh / 2;
    for (int i = 0; i < 10; i++) dp->ptr_mapping[i] = (unsigned char)(i + 1);
    dp->owns_display = true;
    dp->serial = 1;
    dp->refcnt = 1;

    /* Publish in the open-display list so a later XOpenDisplay for the same
     * name returns this very Display instead of a second, independent one. */
    pthread_mutex_lock(&display_list_lock);
    dp->open_next = open_displays;
    open_displays = dp;
    pthread_mutex_unlock(&display_list_lock);

    return d;
}

/* Teardown unwinds the ABI object table and subsystem close hooks in a strict
 * order while concurrently racing open-display list removal; keep the whole
 * lifecycle sequence in this audited block. */
int XCloseDisplay(Display *d)
{
    if (!d) return 1;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* Xlib semantics: closing a shared display just drops a reference.  The
     * connection is only torn down once the last reference goes away.  Unlink
     * from open_displays while holding the lock so a concurrent XOpenDisplay
     * cannot acquire a display that is being destroyed. */
    pthread_mutex_lock(&display_list_lock);
    if (dp->refcnt > 1) {
        dp->refcnt--;
        pthread_mutex_unlock(&display_list_lock);
        return 1;
    }
    {
        XDisplayImpl *__single _Nullable cur = open_displays;
        XDisplayImpl *__single _Nullable prev = NULL;
        while (cur) {
            if (cur == dp) {
                if (prev) prev->open_next = cur->open_next;
                else open_displays = cur->open_next;
                break;
            }
            prev = cur;
            cur = cur->open_next;
        }
    }
    pthread_mutex_unlock(&display_list_lock);

    /* Extensions free their per-display data first, while it is all alive. */
    mw_extensions_close(d);
    mw_render_fini(d);

    /* Tear down remaining windows (top-levels first, then children). */
    MwEntry *__bidi_indexable table = dp->table;
    if (table)
        for (size_t i = 0; i < dp->table_cap; i++) {
            MwEntry *entry = &table[i];
            if (entry->id && entry->kind == MW_OBJ_WINDOW) {
                MwWindow *w = mw_lookup_window(d, entry->id);
                if (w && w->tl) { mw_toplevel_destroy(w->tl); w->tl = NULL; }
            }
        }
    if (table)
    for (size_t i = 0; i < dp->table_cap; i++) {
        MwEntry *entry = &table[i];
        if (!entry->id) continue;
        switch (entry->kind) {
        case MW_OBJ_WINDOW: {
            MwWindow *w = mw_lookup_window(d, entry->id);
            if (w) { while (w->props) { MwProp *p = w->props;
                                        w->props = p->next;
                                        free(p->data); free(p); }
                     if (w->surface) mw_surface_destroy(w->surface);
                     if (w->has_shape) pixman_region32_fini(&w->shape);
                     free(w); }
            break; }
        case MW_OBJ_PIXMAP: {
            MwPixmap *p = mw_lookup_pixmap(d, entry->id);
            if (p) { if (p->surface) mw_surface_destroy(p->surface); free(p); }
            break; }
        case MW_OBJ_GC: {
            struct _XGC *gc = mw_lookup_gc(d, entry->id);
            if (gc) {
                free(gc->clip_rects);
                free(gc->dash_list);
                if (gc->clip_region) XDestroyRegion(gc->clip_region);
                free(gc);
            }
            break; }
        case MW_OBJ_FONT: {
            MwXFont *f = mw_lookup_font(d, entry->id);
            if (f) {
                if (f->fs) { free(f->fs->per_char); free(f->fs); }
                if (f->rfont) mw_font_destroy(f->rfont);
                free(f->fs_base_name);
                free(f);
            }
            break; }
        case MW_OBJ_COLORMAP: free(mw_lookup_colormap(d, entry->id)); break;
        case MW_OBJ_CURSOR: {
            MwCursor *c = mw_lookup_cursor(d, entry->id);
            if (c) {
                if (c->img_buffer) wl_buffer_destroy(c->img_buffer);
                if (c->surface && c->created_surface) wl_surface_destroy(c->surface);
                free(c->wl_name); free(c->img_pixels); free(c);
            }
            break; }
        default: break;
        }
    }
    /* Every object is freed: empty the table so a lookup by the fini hooks
     * below finds nothing instead of a dangling pointer. */
    if (table)
        for (size_t i = 0; i < dp->table_cap; i++) {
            MwEntry *entry = &table[i];
            entry_clear(entry);
        }
    dp->table_used = 0;

    /* Stop the broker before stopping the wake thread: broker_thread writes
     * to dp->wake.pipe[1] when a peer connects, so it must exit first. */
    mw_broker_fini(d);
    /* The wake thread polls the session socket and other fds closed below;
     * stop it before tearing down subsystems so it never polls a closed or
     * reused descriptor. */
    mw_wakeup_stop(dp);
    mw_contexts_fini(d);
    mw_xim_fini(d);
    mw_cursor_fini(d);
    mw_dnd_fini(d);
    mw_xdnd_fini(d);
    mw_xsettings_fini(d);
    mw_xfixes_fini(d);
    mw_xdamage_fini(d);
    mw_xi2_fini(d);
    mw_session_fini(d);
    mw_fini_selection(d);
    mw_keymap_fini(d);
    if (dp->csd_font) { mw_font_destroy(dp->csd_font); dp->csd_font = NULL; }
    mw_wl_disconnect(dp);

    if (dp->atom_names) {
        for (int i = 0; i < dp->natoms; i++)
            free(dp->atom_names[i]);
        free(dp->atom_names);
    }
    if (dp->defaults_db) XrmDestroyDatabase(dp->defaults_db);
    free(dp->cookie_unclaimed);
    /* Cookie data still queued was never handed out. */
    if (dp->queue && dp->qcap > 0)
        for (int i = 0; i < dp->qcount; i++) {
            XEvent *e = &dp->queue[(size_t)((dp->qhead + i) % dp->qcap)];
            if (e->type == GenericEvent) {
                XGenericEventCookie *c = mw_event_cookie(e);
                free(c->data);
            }
        }
    free(dp->errq);
    free(dp->render_reply_data);
    free(dp->xi2_data);
    free(dp->scratch_buffer);
    free(dp->buffer);                 /* Xlib output buffer */
    free(dp->atom_buf);
    free(dp->queue);
    free(dp->table);
    free(dp->screens);
    free(dp->vendor);
    free(dp->display_name);
    free(dp->xdefaults);
    for (int i = 0; i < 8; i++) free(dp->cutbuf[i]);
    if (dp->display_lock_inited) pthread_mutex_destroy(&dp->display_lock);
    free(dp);
    return 1;
}

/* --------------------------------------------------------- misc server ops */

char *XDisplayName(_Xconst char *__null_terminated _Nullable string)
{
    if (string && *string) return mw_abi_str(string);
    const char *__null_terminated _Nullable w = mw_getenv("WAYLAND_DISPLAY");
    if (w) return mw_abi_str(w);
    const char *__null_terminated _Nullable d = mw_getenv("DISPLAY");
    return d ? mw_abi_str(d) : NULL;
 }

int XSetCloseDownMode(Display *d, int mode)
{  (void)d; (void)mode; return 1;  }

int XScreenNumberOfScreen(Screen *screen)
{  (void)screen; return 0;  }
Screen *XScreenOfDisplay(Display *d, int scr)
{  (void)scr; return MWSCR(d);  }
Display *XDisplayOfScreen(Screen *s)
{  return s->display;  }
VisualID XVisualIDFromVisual(Visual *v)
{  return v->visualid;  }

/* How many motion events the server buffers for this client.  There is no
 * server-side event queue here, so report the value carried in the display
 * structure (zero, i.e. motion is not buffered); xdpyinfo prints it. */
unsigned long XDisplayMotionBufferSize(Display *d)
{  return MWD(d)->motion_buffer;  }

int XFlush(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Dispatch any buffered extension requests (Render) before the commit. */
    mw_render_drain(d);
    /* XFlush makes pending drawing visible, so commit accumulated damage
     * before flushing the connection.  The commit is capped to one frame per
     * refresh (and arms a frame callback when it defers), so a repaint built
     * from many drawing calls still presents as a single frame.
     *
     * Without this, drawing triggered by a source that never reaches the
     * shim's own event pump was never committed: xterm repaints in response to
     * pty output and then calls XFlush "before waiting", so on a compositor
     * that sends no further traffic the window stayed frozen even though the
     * application was alive and still reading its pty. */
    mw_flush_damage_deferred(d);
    if (dp->wl_display) wl_display_flush(dp->wl_display);
    return 1;
 }

int XSync(Display *d, Bool discard)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    mw_render_drain(d);
    mw_dispatch_errors(d);
    if (MW_TRACE()) fprintf(stderr, "MW: XSync\n");
    if (dp->wl_display) {
        wl_display_flush(dp->wl_display);
        mw_flush_damage(d);
        wl_display_dispatch_pending(dp->wl_display);
        wl_display_roundtrip(dp->wl_display);
        mw_input_settle(d);
    }
    dp->last_request_read = dp->request;
    /* discard: throw away everything queued (after the round trip, so
     * events it produced go too, as on X). */
    if (discard) {
        XEvent ev;
        while (dp->qcount > 0) XNextEvent(d, &ev);
    }
    return 1;
 }

static int mw_sync_after_fn(Display *d)
{
    return XSync(d, False);
 }

/* The legacy after_function hook is stored as a nullable function pointer
 * slot; toggling it off (NULL) will move with a field nullability update. */
int (*_Nullable XSynchronize(Display *d, Bool on))(Display *)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int (*_Nullable old)(Display *) = dp->after_fn;
    dp->syncing = on;
    dp->after_fn = on ? mw_sync_after_fn : NULL;
    return old;
}

int (*XSetErrorHandler(int (*handler)(Display *, XErrorEvent *)))(Display *, XErrorEvent *)
{
    XErrorHandler old = mw_error_handler();
    mw_set_error_handler(handler);
    return old;
 }

int (*XSetIOErrorHandler(int (*handler)(Display *)))(Display *)
{
    XIOErrorHandler old = mw_io_error_handler_get();
    mw_set_io_error_handler(handler);
    return old;
 }

/* XErrorDB is the resource file libX11 consults for XGetErrorText and
 * XGetErrorDatabaseText; load it once on demand. */
static pthread_once_t mw_err_db_once = PTHREAD_ONCE_INIT;
static XrmDatabase _Nullable mw_err_db;
static void mw_load_error_db(void)
{
    mw_err_db = XrmGetFileDatabase("/usr/share/X11/XErrorDB");
}

static int mw_error_db_lookup(const char *__null_terminated _Nullable name _Noescape,
                              const char *__null_terminated _Nullable msg _Noescape,
                              const char *__null_terminated _Nullable def _Noescape,
                              char *__counted_by_or_null(len) _Nullable buf,
                              int len)
{
    if (!buf || len <= 0) return 0;
    const char *defv = def ? def : "";
    if (name && msg) {
        char key[512];
        int kn = snprintf(key, sizeof key, "%s.%s", name, msg);
        if (kn > 0 && (size_t)kn < sizeof key) {
            pthread_once(&mw_err_db_once, mw_load_error_db);
            XrmDatabase db = mw_err_db;
            if (db) {
                char *__single _Nullable type = NULL;
                XrmValue val;
                val.addr = NULL;
                val.size = 0;
                if (XrmGetResource(db, key, key, &type, &val) &&
                    val.addr && val.size) {
                    const unsigned char *__bidi_indexable v =
                        mw_xlib_text_bytes(val.addr, val.size);
                    size_t take = val.size;
                    if (take >= (size_t)len) take = (size_t)len - 1;
                    for (size_t i = 0; i < take; i++) buf[i] = (char)v[i];
                    buf[take] = 0;
                    return 0;
                }
            }
        }
    }
    snprintf(buf, (size_t)len, "%s", defv);
    return 0;
}

int XGetErrorText(Display *d, int code, char *_Nullable buffer, int length)
{
    (void)d;
    if (!buffer || length <= 0) return 0;
    char codebuf[32];
    snprintf(codebuf, sizeof codebuf, "%d", code);
    if (code == 0) {
        snprintf(buffer, (size_t)length, "%s", codebuf);
        return 0;
    }
    return mw_error_db_lookup("XProtoError", codebuf, codebuf, buffer, length);
 }

int XGetErrorDatabaseText(Display *d, _Xconst char *__null_terminated _Nullable name,
                          _Xconst char *__null_terminated _Nullable msg,
                          _Xconst char *__null_terminated _Nullable def,
                          char *__counted_by_or_null(len) _Nullable buf, int len)
{
    (void)d;
    return mw_error_db_lookup(name, msg, def, buf, len);
 }
char *XResourceManagerString(Display *d)
{  return MWD(d)->xdefaults;  }
char *XScreenResourceString(Screen *screen)
{  (void)screen; return NULL;  }

long XMaxRequestSize(Display *d)
{  return (long)MWD(d)->max_request_size;  }
long XExtendedMaxRequestSize(Display *d)
{  (void)d; return 0;  }
unsigned long XLastKnownRequestProcessed(Display *d)
{  return MWD(d)->last_request_read;  }
unsigned long XNextRequest(Display *d)
{  return MWD(d)->request + 1;  }   /* only looks */   /* only looks */

int XBell(Display *d, int percent)
{  (void)d; (void)percent; return 1;  }
int XKillClient(Display *d, XID resource)
{  (void)d; (void)resource; return 0;  }
int XUngrabServer(Display *d)
{  (void)d; return 1;  }
int XGrabServer(Display *d)
{  (void)d; return 1;  }

int XAddConnectionWatch(Display *d, XConnectionWatchProc proc, XPointer data)
{  (void)d; (void)proc; (void)data; return 1;  }
void XRemoveConnectionWatch(Display *d, XConnectionWatchProc proc, XPointer data)
{  (void)d; (void)proc; (void)data;  }
void XProcessInternalConnection(Display *d, int fd)
{  (void)d; (void)fd;  }
int XInternalConnectionNumbers(Display *d,
                               int *_Nullable *_Nullable fd, int *_Nullable n)
{  (void)d; if (fd) *fd = NULL; if (n) *n = 0; return 1;  }
