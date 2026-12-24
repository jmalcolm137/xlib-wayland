/* cursor.c — X cursors mapped onto the Wayland cursor API. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include <X11/Xproto.h>
#include "xcursor_io.h"

#include <wayland-cursor.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>

struct cursor_name { unsigned int glyph; const char *__null_terminated name; };

/* A small subset of the X cursor font glyphs → freedesktop cursor names. */
static const struct cursor_name names[] = {
    { XC_left_ptr,    "left_ptr" },
    { XC_xterm,       "xterm" },
    { XC_watch,       "watch" },
    { XC_hand1,       "hand1" },
    { XC_hand2,       "hand2" },
    { XC_X_cursor,    "X_cursor" },
    { XC_crosshair,   "crosshair" },
    { XC_sb_h_double_arrow, "sb_h_double_arrow" },
    { XC_sb_v_double_arrow, "sb_v_double_arrow" },
    { XC_fleur,       "fleur" },
    { XC_question_arrow, "question_arrow" },
    { XC_coffee_mug,  "coffee_mug" },
    { XC_pirate,      "pirate" },
    { XC_plus,        "plus" },
    { XC_sizing,      "sizing" },
};

static const char *cursor_name_for(unsigned int glyph)
{
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (names[i].glyph == glyph) return names[i].name;
    return "left_ptr";
 }

/* libwayland-cursor's struct wl_cursor exposes images as an unannotated
 * pointer array plus image_count. */
static struct wl_cursor_image *_Nullable
cursor_first_image(struct wl_cursor *_Nullable cursor)
{
    if (!cursor || cursor->image_count == 0 || !cursor->images) return NULL;
    return cursor->images[0];
}

void mw_cursor_init(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->cursor_theme = NULL;
    dp->cursor_theme_size = 24;
    dp->default_cursor = NULL;
    dp->xcursor_theme = NULL;
    dp->xcursor_size = 24;
    if (!dp->wl_shm) return;
    dp->cursor_theme = wl_cursor_theme_load(NULL, dp->cursor_theme_size,
                                            dp->wl_shm);
 }

void mw_cursor_fini(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cursor_theme) wl_cursor_theme_destroy(dp->cursor_theme);
    dp->cursor_theme = NULL;
    free(dp->xcursor_theme);
    dp->xcursor_theme = NULL;
 }

Cursor XCreateFontCursor(Display *d, unsigned int shape)
{ 
    MwCursor *__single c = ((MwCursor *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->shape = shape;
    c->fg = 0xff000000;
    c->bg = 0xffffffff;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cursor_theme) {
        struct wl_cursor *__single wc = ((struct wl_cursor *__single)(wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                          cursor_name_for(shape))));
        c->wl = wc;
    }
    c->wl_name = strdup(cursor_name_for(shape));
    mw_register_cursor(d, c->id, c);
    return c->id;
 }

Cursor XCreatePixmapCursor(Display *d, Pixmap source, Pixmap mask,
                           XColor *foreground, XColor *background,
                           unsigned int xhot, unsigned int yhot)
{ 
    (void)source; (void)mask; (void)xhot; (void)yhot;
    MwCursor *__single c = ((MwCursor *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->id = mw_alloc_id(d);
    if (foreground) c->fg = 0xff000000u | (uint32_t)(foreground->pixel & 0xffffff);
    if (background) c->bg = 0xff000000u | (uint32_t)(background->pixel & 0xffffff);
    mw_register_cursor(d, c->id, c);
    return c->id;
 }

Cursor XCreateGlyphCursor(Display *d, Font source_font, Font mask_font,
                          unsigned int source_char, unsigned int mask_char,
                          const XColor *foreground, const XColor *background)
{ 
    (void)source_font; (void)mask_font; (void)mask_char;
    MwCursor *__single c = ((MwCursor *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->shape = source_char;
    if (foreground) c->fg = 0xff000000u | (uint32_t)(foreground->pixel & 0xffffff);
    if (background) c->bg = 0xff000000u | (uint32_t)(background->pixel & 0xffffff);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cursor_theme) {
        struct wl_cursor *__single wc = ((struct wl_cursor *__single)(wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                          cursor_name_for(source_char))));
        c->wl = wc;
    }
    c->wl_name = strdup(cursor_name_for(source_char));
    /* Real XFixesGetCursorName returns "" for a glyph cursor until a name is
     * explicitly set, even though the glyph maps to a theme cursor name. */
    c->no_xfixes_name = true;
    mw_register_cursor(d, c->id, c);
    return c->id;
 }

int XFreeCursor(Display *d, Cursor cursor)
{ 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, cursor)));
    if (!c) {
        mw_bad_resource(d, BadCursor, X_FreeCursor, cursor);
        return 1;
    }
    if (c->img_buffer) wl_buffer_destroy(c->img_buffer);
    if (c->created_surface && c->surface) wl_surface_destroy(c->surface);
    free(c->img_pixels);
    free(c->wl_name);
    mw_unregister(d, cursor);
    free(c);
    return 1;
 }

/* An ARGB cursor buffer for an XcursorImage (no libwayland-cursor theme). */
/* Shared-memory cursor buffers write pixels into the memfd directly instead
 * of mapping it; keeps mmap/munmap out of the cursor path. */
static struct wl_buffer *_Nullable
make_argb_buffer(Display *d, const uint32_t *__counted_by((size_t)w * (size_t)h) pix, int w, int h)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Real cursors are at most a few hundred pixels; bound w*4 and size. */
    if (!dp->wl_shm || w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    size_t size = (size_t)w * h * 4;
    int fd = memfd_create("mw-cursor", MFD_CLOEXEC);
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return NULL; }
    const unsigned char *__bidi_indexable bytes =
        mw_xlib_text_bytes(pix, size);
    size_t off = 0;
    while (off < size) {
        ssize_t n = pwrite(fd, bytes + off, size - off, (off_t)off);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return NULL;
        }
        if (n == 0) { close(fd); return NULL; }
        off += (size_t)n;
    }
    struct wl_shm_pool *__single pool = ((struct wl_shm_pool *__single)(wl_shm_create_pool(dp->wl_shm, fd, (int32_t)size)));
    struct wl_buffer *__single buf = ((struct wl_buffer *__single)(wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                                      WL_SHM_FORMAT_ARGB8888)));
    wl_shm_pool_destroy(pool);
    close(fd);
    return buf;
}

static void apply_cursor(Display *d, MwCursor *c)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Resolve an XFixesChangeCursor alias (a theme change replaced this
     * cursor's image).  Bounded: A -> B -> A must not loop forever. */
    for (int hops = 0; c && c->alias_to != None && hops < 16; hops++) {
        MwCursor *__single n = ((MwCursor *__single)(mw_cursor(d, c->alias_to)));
        if (!n || n == c) break;
        c = n;
    }
    if (c && c->img_pixels && !c->img_buffer)
        c->img_buffer = make_argb_buffer(d, c->img_pixels, c->img_w, c->img_h);
    if ((!c || (!c->img_buffer && !c->wl)) && dp->cursor_theme) {
        /* A cursor the theme does not provide, or a pixmap cursor (which we
         * cannot render), must not blank the pointer: fall back to the default
         * arrow. */
        if (!dp->default_cursor) {
            struct wl_cursor *__single def = ((struct wl_cursor *__single)(wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                               "left_ptr")));
            if (def) {
                MwCursor *__single dc = ((MwCursor *__single)(calloc(1, sizeof *dc)));
                if (dc) {
                    dc->id = mw_alloc_id(d);
                    dc->wl = def;
                    dc->wl_name = strdup("left_ptr");
                    dc->no_xfixes_name = true;
                    mw_register_cursor(d, dc->id, dc);
                    dp->default_cursor = dc;
                }
            }
        }
        if (dp->default_cursor) c = dp->default_cursor;
    }
    /* Remembered for XFixesGetCursorImage and XFixesShowCursor. */
    dp->cursor_shown = c ? c->id : None;
    if (!dp->wl_pointer) return;
    if (!c || (!c->img_buffer && !c->wl) || dp->xfixes.hide_count > 0) {
        wl_pointer_set_cursor(dp->wl_pointer, dp->ptr_enter_serial, NULL, 0, 0);
        return;
    }
    if (!c->surface) {
        c->surface = wl_compositor_create_surface(dp->wl_compositor);
        c->created_surface = c->surface != NULL;
    }
    if (c->img_buffer) {
        wl_surface_attach(c->surface, c->img_buffer, 0, 0);
        wl_surface_damage(c->surface, 0, 0, c->img_w, c->img_h);
        wl_surface_commit(c->surface);
        wl_pointer_set_cursor(dp->wl_pointer, dp->ptr_enter_serial,
                              c->surface, c->img_hx, c->img_hy);
        return;
    }
    struct wl_cursor_image *img = cursor_first_image(c->wl);
    if (!img) return;
    struct wl_buffer *__single _Nullable buf = wl_cursor_image_get_buffer(img);
    if (!buf) return;
    wl_surface_attach(c->surface, buf, 0, 0);
    wl_surface_damage(c->surface, 0, 0, (int32_t)img->width, (int32_t)img->height);
    wl_surface_commit(c->surface);
    wl_pointer_set_cursor(dp->wl_pointer, dp->ptr_enter_serial, c->surface,
                          img->hotspot_x, img->hotspot_y);
 }

/* XFixesShowCursor: put the remembered cursor back. */
void mw_cursor_reapply(Display *d)
{ 
    apply_cursor(d, mw_cursor(d, MWD(d)->cursor_shown));
 }

int XDefineCursor(Display *d, Window w, Cursor cursor)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 0;
    win->cursor = cursor;
    apply_cursor(d, mw_cursor(d, cursor));
    return 1;
 }

int XUndefineCursor(Display *d, Window w)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) win->cursor = None;
    apply_cursor(d, NULL);
    return 1;
 }

int XRecolorCursor(Display *d, Cursor cursor, XColor *foreground, XColor *background)
{ 
    MwCursor *__single c = ((MwCursor *__single)(mw_cursor(d, cursor)));
    if (c) {
        if (foreground) c->fg = 0xff000000u | (uint32_t)(foreground->pixel & 0xffffff);
        if (background) c->bg = 0xff000000u | (uint32_t)(background->pixel & 0xffffff);
    }
    return 1;
 }

int XQueryBestCursor(Display *d, Drawable dr, unsigned int width,
                     unsigned int height, unsigned int *w_ret, unsigned int *h_ret)
{ 
    (void)d; (void)dr;
    if (w_ret) *w_ret = width;
    if (h_ret) *h_ret = height;
    return 1;
 }

void mw_set_pointer_cursor(Display *d, Cursor cursor)
{ 
    apply_cursor(d, mw_cursor(d, cursor));
 }

/* Apply the cursor of the window under the pointer, or of its nearest ancestor
 * that has one.  X applies a window's cursor whenever the pointer is inside it,
 * so this has to be re-evaluated as the pointer moves; the shim previously only
 * applied a cursor when the client called XDefineCursor, so a pointer moving
 * from one widget to another kept the first widget's cursor. */
void mw_pointer_update_cursor(Display *d, MwWindow *_Nullable w)
{ 
    MwCursor *__single c = ((MwCursor *__single)(NULL));
    for (MwWindow *__single n = ((MwWindow *__single)(w)); n; n = n->parent) {
        if (n->cursor != None) { c = mw_cursor(d, n->cursor); break; }
    }
    apply_cursor(d, c);
 }

/* ------------------------------------------------------ Xcursor (libXcursor) */

static void cursor_theme_reload(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->default_cursor) {
        mw_unregister(d, dp->default_cursor->id);
        if (dp->default_cursor->img_buffer)
            wl_buffer_destroy(dp->default_cursor->img_buffer);
        if (dp->default_cursor->created_surface && dp->default_cursor->surface)
            wl_surface_destroy(dp->default_cursor->surface);
        free(dp->default_cursor->img_pixels);
        free(dp->default_cursor->wl_name);
        free(dp->default_cursor);
        dp->default_cursor = NULL;
    }
    struct wl_cursor_theme *__single old = ((struct wl_cursor_theme *__single)(dp->cursor_theme));
    dp->cursor_theme = NULL;
    if (dp->wl_shm) {
        int size = dp->xcursor_size > 0 ? dp->xcursor_size : 24;
        const char *__null_terminated _Nullable theme =
            (dp->xcursor_theme && *dp->xcursor_theme) ? dp->xcursor_theme : NULL;
        dp->cursor_theme = wl_cursor_theme_load(theme, size, dp->wl_shm);
        dp->cursor_theme_size = size;
    }
    /* Every cursor still pointing into the old theme is looked up again in
     * the new one before the old one is freed. */
    for (size_t i = 0; i < mw_table_cap(d); i++) {
        MwObjKind kind = MW_OBJ_FREE;
        XID id = 0;
        if (!mw_table_entry(d, i, &kind, &id) || kind != MW_OBJ_CURSOR)
            continue;
        MwCursor *__single _Nullable c = mw_cursor(d, id);
        if (!c || !c->wl) continue;
        const char *__null_terminated _Nullable nm = c->wl_name;
        c->wl = (dp->cursor_theme && nm)
                ? wl_cursor_theme_get_cursor(dp->cursor_theme, nm) : NULL;
    }
    if (old) wl_cursor_theme_destroy(old);
 }

Cursor mw_cursor_load_named(Display *d, const char *name)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->cursor_theme || !name || !*name) return None;
    struct wl_cursor *__single wc = ((struct wl_cursor *__single)(wl_cursor_theme_get_cursor(dp->cursor_theme, name)));
    if (!wc) return None;
    MwCursor *__single c = ((MwCursor *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->wl = wc;
    c->wl_name = strdup(name);
    mw_register_cursor(d, c->id, c);
    return c->id;
 }

/* GDK passes a GdkCursorType, whose values are the X cursor-font glyph
 * numbers, so reuse the glyph table. */
Cursor mw_cursor_load_shape(Display *d, unsigned int shape)
{ 
    return mw_cursor_load_named(d, cursor_name_for(shape));
 }

Cursor mw_cursor_from_image(Display *d, int w, int h, int xhot, int yhot,
                            const uint32_t *pixels)
{ 
    if (w <= 0 || h <= 0 || !pixels) return None;
    MwCursor *__single c = ((MwCursor *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->img_w = w; c->img_h = h; c->img_hx = xhot; c->img_hy = yhot;
    c->img_pixels = malloc((size_t)w * h * 4);
    if (!c->img_pixels) { free(c); return None; }
    memcpy(c->img_pixels, pixels, (size_t)w * h * 4);
    mw_register_cursor(d, c->id, c);
    return c->id;
 }

/* The theme name, owned by the display (NULL when none is set). */
char *__null_terminated _Nullable mw_cursor_theme_peek(Display *d)
{
    return MWD(d)->xcursor_theme;
 }

char *__null_terminated _Nullable mw_cursor_theme_get(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return dp->xcursor_theme ? strdup(dp->xcursor_theme) : NULL;
 }

int mw_cursor_size_get(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return dp->xcursor_size > 0 ? dp->xcursor_size : 24;
 }

void mw_cursor_theme_set(Display *d, const char *__null_terminated _Nullable theme)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    free(dp->xcursor_theme);
    dp->xcursor_theme = (theme && *theme) ? strdup(theme) : NULL;
    cursor_theme_reload(d);
 }

void mw_cursor_size_set(Display *d, int size)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (size <= 0 || size > 1024) return;
    dp->xcursor_size = size;
    cursor_theme_reload(d);
 }

/* ------------------------------------------- cursor pixels (XFixes images) */

/* libwayland-cursor keeps a theme cursor's pixels in a private shm pool, so
 * XFixesGetCursorImage reads the Xcursor file it loaded via the shared
 * xcursor_io.h reader (the first image of the nominal size nearest the theme
 * size). */
static uint32_t *_Nullable theme_image(const char *theme, const char *name,
                                       int size, int *w, int *h,
                                       int *xhot, int *yhot, int depth)
{ 
    (void)depth;
    FILE *__single f = ((FILE *__single)(mw_xcur_scan_theme(theme, name, mw_xcur_default_path(), 0)));
    if (!f) return NULL;
    uint32_t *__single px = ((uint32_t *__single)(mw_xcur_read_best_image(f, size, w, h, xhot, yhot)));
    fclose(f);
    return px;
 }

/* The ARGB pixels of a cursor (malloc'd), or NULL when they are unknown. */
uint32_t *_Nullable mw_cursor_pixels(Display *d, MwCursor *c, int *w, int *h,
                                      int *xhot, int *yhot)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!c) return NULL;
    if (c->img_pixels) {
        size_t bytes = (size_t)c->img_w * (size_t)c->img_h * 4;
        uint32_t *__bidi_indexable px = malloc(bytes);
        if (!px) return NULL;
        memcpy(px, c->img_pixels, bytes);
        *w = c->img_w; *h = c->img_h; *xhot = c->img_hx; *yhot = c->img_hy;
        return px;
    }
    if (!c->wl) return NULL;
    const char *__null_terminated _Nullable nmv = c->wl_name;
    if (!nmv) return NULL;
    const char *__null_terminated nm = nmv;
    const char *__null_terminated _Nullable tn = dp->xcursor_theme;
    const char *__null_terminated theme = "default";
    if (tn && *tn) theme = tn;
    uint32_t *_Nullable px = theme_image(theme, nm, dp->cursor_theme_size,
                                         w, h, xhot, yhot, 0);
    if (!px && strcmp(theme, "default"))
        px = theme_image("default", nm, dp->cursor_theme_size,
                         w, h, xhot, yhot, 0);
    return px;
 }
