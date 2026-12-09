/* cursor.c — X cursors mapped onto the Wayland cursor API. */
#define _GNU_SOURCE
#include "internal.h"

#include <wayland-cursor.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>

struct cursor_name { unsigned int glyph; const char *name; };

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

void mw_cursor_init(Display *d)
{
    XDisplayImpl *dp = MWD(d);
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
    XDisplayImpl *dp = MWD(d);
    if (dp->cursor_theme) wl_cursor_theme_destroy(dp->cursor_theme);
    dp->cursor_theme = NULL;
    free(dp->xcursor_theme);
    dp->xcursor_theme = NULL;
}

Cursor XCreateFontCursor(Display *d, unsigned int shape)
{
    MwCursor *c = calloc(1, sizeof *c);
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->shape = shape;
    c->fg = 0xff000000;
    c->bg = 0xffffffff;
    XDisplayImpl *dp = MWD(d);
    if (dp->cursor_theme) {
        struct wl_cursor *wc = wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                          cursor_name_for(shape));
        c->wl = wc;
    }
    c->wl_name = strdup(cursor_name_for(shape));
    mw_register(d, c->id, MW_OBJ_CURSOR, c);
    return c->id;
}

Cursor XCreatePixmapCursor(Display *d, Pixmap source, Pixmap mask,
                           XColor *foreground, XColor *background,
                           unsigned int xhot, unsigned int yhot)
{
    (void)source; (void)mask; (void)xhot; (void)yhot;
    MwCursor *c = calloc(1, sizeof *c);
    if (!c) return None;
    c->id = mw_alloc_id(d);
    if (foreground) c->fg = 0xff000000u | (uint32_t)(foreground->pixel & 0xffffff);
    if (background) c->bg = 0xff000000u | (uint32_t)(background->pixel & 0xffffff);
    mw_register(d, c->id, MW_OBJ_CURSOR, c);
    return c->id;
}

Cursor XCreateGlyphCursor(Display *d, Font source_font, Font mask_font,
                          unsigned int source_char, unsigned int mask_char,
                          const XColor *foreground, const XColor *background)
{
    (void)source_font; (void)mask_font; (void)mask_char;
    MwCursor *c = calloc(1, sizeof *c);
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->shape = source_char;
    if (foreground) c->fg = 0xff000000u | (uint32_t)(foreground->pixel & 0xffffff);
    if (background) c->bg = 0xff000000u | (uint32_t)(background->pixel & 0xffffff);
    XDisplayImpl *dp = MWD(d);
    if (dp->cursor_theme) {
        struct wl_cursor *wc = wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                          cursor_name_for(source_char));
        c->wl = wc;
    }
    c->wl_name = strdup(cursor_name_for(source_char));
    mw_register(d, c->id, MW_OBJ_CURSOR, c);
    return c->id;
}

int XFreeCursor(Display *d, Cursor cursor)
{
    MwCursor *c = mw_cursor(d, cursor);
    if (c) {
        if (c->img_buffer) wl_buffer_destroy(c->img_buffer);
        if (c->created_surface && c->surface) wl_surface_destroy(c->surface);
        free(c->img_pixels);
        free(c->wl_name);
        mw_unregister(d, cursor);
        free(c);
    }
    return 1;
}

/* An ARGB cursor buffer for an XcursorImage (no libwayland-cursor theme). */
static struct wl_buffer *make_argb_buffer(Display *d, const uint32_t *pix,
                                          int w, int h)
{
    XDisplayImpl *dp = MWD(d);
    /* Real cursors are at most a few hundred pixels; bound w*4 and size. */
    if (!dp->wl_shm || w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    size_t size = (size_t)w * h * 4;
    int fd = memfd_create("mw-cursor", MFD_CLOEXEC);
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return NULL; }
    void *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { close(fd); return NULL; }
    memcpy(map, pix, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(dp->wl_shm, fd, (int32_t)size);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                                      WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    munmap(map, size);
    close(fd);
    return buf;
}

static void apply_cursor(Display *d, MwCursor *c)
{
    XDisplayImpl *dp = MWD(d);
    /* Resolve an XFixesChangeCursor alias (a theme change replaced this
     * cursor's image).  Bounded: A -> B -> A must not loop forever. */
    for (int hops = 0; c && c->alias_to != None && hops < 16; hops++) {
        MwCursor *n = mw_cursor(d, c->alias_to);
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
            struct wl_cursor *def = wl_cursor_theme_get_cursor(dp->cursor_theme,
                                                               "left_ptr");
            if (def) {
                MwCursor *dc = calloc(1, sizeof *dc);
                if (dc) {
                    dc->id = mw_alloc_id(d);
                    dc->wl = def;
                    dc->wl_name = strdup("left_ptr");
                    mw_register(d, dc->id, MW_OBJ_CURSOR, dc);
                    dp->default_cursor = dc;
                }
            }
        }
        if (dp->default_cursor) c = dp->default_cursor;
    }
    /* Remembered for XFixesGetCursorImage and XFixesShowCursor. */
    dp->cursor_shown = c ? c->id : None;
    if (!dp->wl_pointer) return;
    if (!c || (!c->img_buffer && !c->wl) || dp->xfixes_hide_count > 0) {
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
    struct wl_cursor_image *img = c->wl->images[0];
    struct wl_buffer *buf = wl_cursor_image_get_buffer(img);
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
    MwWindow *win = mw_window(d, w);
    if (!win) return 0;
    win->cursor = cursor;
    apply_cursor(d, mw_cursor(d, cursor));
    return 1;
}

int XUndefineCursor(Display *d, Window w)
{
    MwWindow *win = mw_window(d, w);
    if (win) win->cursor = None;
    apply_cursor(d, NULL);
    return 1;
}

int XRecolorCursor(Display *d, Cursor cursor, XColor *foreground, XColor *background)
{
    MwCursor *c = mw_cursor(d, cursor);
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
void mw_pointer_update_cursor(Display *d, MwWindow *w)
{
    MwCursor *c = NULL;
    for (MwWindow *n = w; n; n = n->parent) {
        if (n->cursor != None) { c = mw_cursor(d, n->cursor); break; }
    }
    apply_cursor(d, c);
}

/* ------------------------------------------------------ Xcursor (libXcursor) */

static void cursor_theme_reload(Display *d)
{
    XDisplayImpl *dp = MWD(d);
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
    struct wl_cursor_theme *old = dp->cursor_theme;
    dp->cursor_theme = NULL;
    if (dp->wl_shm) {
        int size = dp->xcursor_size > 0 ? dp->xcursor_size : 24;
        const char *theme = (dp->xcursor_theme && *dp->xcursor_theme)
                                ? dp->xcursor_theme : NULL;
        dp->cursor_theme = wl_cursor_theme_load(theme, size, dp->wl_shm);
        dp->cursor_theme_size = size;
    }
    /* Every cursor still pointing into the old theme is looked up again in
     * the new one before the old one is freed. */
    for (size_t i = 0; i < dp->table_cap; i++) {
        if (!dp->table[i].id || dp->table[i].kind != MW_OBJ_CURSOR) continue;
        MwCursor *c = dp->table[i].obj;
        if (!c || !c->wl) continue;
        c->wl = (dp->cursor_theme && c->wl_name)
                ? wl_cursor_theme_get_cursor(dp->cursor_theme, c->wl_name) : NULL;
    }
    if (old) wl_cursor_theme_destroy(old);
}

Cursor mw_cursor_load_named(Display *d, const char *name)
{
    XDisplayImpl *dp = MWD(d);
    if (!dp->cursor_theme || !name || !*name) return None;
    struct wl_cursor *wc = wl_cursor_theme_get_cursor(dp->cursor_theme, name);
    if (!wc) return None;
    MwCursor *c = calloc(1, sizeof *c);
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->wl = wc;
    c->wl_name = strdup(name);
    mw_register(d, c->id, MW_OBJ_CURSOR, c);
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
    MwCursor *c = calloc(1, sizeof *c);
    if (!c) return None;
    c->id = mw_alloc_id(d);
    c->img_w = w; c->img_h = h; c->img_hx = xhot; c->img_hy = yhot;
    c->img_pixels = malloc((size_t)w * h * 4);
    if (!c->img_pixels) { free(c); return None; }
    memcpy(c->img_pixels, pixels, (size_t)w * h * 4);
    mw_register(d, c->id, MW_OBJ_CURSOR, c);
    return c->id;
}

/* The theme name, owned by the display (NULL when none is set). */
const char *mw_cursor_theme_peek(Display *d)
{
    return MWD(d)->xcursor_theme;
}

char *mw_cursor_theme_get(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    return dp->xcursor_theme ? strdup(dp->xcursor_theme) : NULL;
}

int mw_cursor_size_get(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    return dp->xcursor_size > 0 ? dp->xcursor_size : 24;
}

void mw_cursor_theme_set(Display *d, const char *theme)
{
    XDisplayImpl *dp = MWD(d);
    free(dp->xcursor_theme);
    dp->xcursor_theme = (theme && *theme) ? strdup(theme) : NULL;
    cursor_theme_reload(d);
}

void mw_cursor_size_set(Display *d, int size)
{
    XDisplayImpl *dp = MWD(d);
    if (size <= 0 || size > 1024) return;
    dp->xcursor_size = size;
    cursor_theme_reload(d);
}

/* ------------------------------------------- cursor pixels (XFixes images) */

/* libwayland-cursor keeps a theme cursor's pixels in a private shm pool, so
 * XFixesGetCursorImage reads the Xcursor file it loaded: the first image of
 * the nominal size nearest the theme size. */
#define XCUR_MAGIC 0x72756358u           /* "Xcur" */
#define XCUR_IMAGE 0xfffd0002u

static uint32_t rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}

static uint32_t *xcursor_file_image(const char *path, int size, int *w, int *h,
                                    int *xhot, int *yhot)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char *buf = NULL;
    size_t len = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > 16 && n < (16l << 20) && fseek(f, 0, SEEK_SET) == 0 &&
            (buf = malloc((size_t)n)) && fread(buf, 1, (size_t)n, f) == (size_t)n)
            len = (size_t)n;
    }
    fclose(f);
    uint32_t *out = NULL;
    if (!len || rd32(buf) != XCUR_MAGIC) goto done;
    uint32_t hdr = rd32(buf + 4), ntoc = rd32(buf + 12);
    if (hdr < 16 || hdr > len || ntoc > (len - hdr) / 12) goto done;
    uint32_t best = 0, pos = 0;
    for (uint32_t i = 0; i < ntoc; i++) {
        const unsigned char *t = buf + hdr + i * 12;
        if (rd32(t) != XCUR_IMAGE) continue;
        uint32_t sub = rd32(t + 4);
        if (!pos || abs((int)sub - size) < abs((int)best - size)) {
            best = sub;
            pos = rd32(t + 8);
        }
    }
    if (!pos || pos > len || len - pos < 36) goto done;
    const unsigned char *c = buf + pos;
    uint32_t cw = rd32(c + 16), ch = rd32(c + 20);
    if (rd32(c + 4) != XCUR_IMAGE || cw == 0 || ch == 0 || cw > 0x7fff ||
        ch > 0x7fff || (len - pos - 36) / 4 / cw < ch)
        goto done;
    out = malloc((size_t)cw * ch * 4);
    if (!out) goto done;
    for (size_t i = 0; i < (size_t)cw * ch; i++) out[i] = rd32(c + 36 + i * 4);
    *w = (int)cw; *h = (int)ch;
    *xhot = (int)rd32(c + 24); *yhot = (int)rd32(c + 28);
done:
    free(buf);
    return out;
}

static uint32_t *theme_image(const char *theme, const char *name, int size,
                             int *w, int *h, int *xhot, int *yhot, int depth)
{
    if (depth > 8 || !theme || !*theme || strchr(theme, '/')) return NULL;
    const char *env = getenv("XCURSOR_PATH");
    const char *path = env && *env ? env :
        "~/.local/share/icons:~/.icons:/usr/share/icons:/usr/share/pixmaps";
    const char *home = getenv("HOME");
    char dir[1024], file[1400];
    char inherits[512] = "";
    for (const char *p = path; *p; ) {
        size_t n = strcspn(p, ":");
        if (n && n < sizeof dir) {
            if (p[0] == '~' && home)
                snprintf(dir, sizeof dir, "%s%.*s", home, (int)n - 1, p + 1);
            else
                snprintf(dir, sizeof dir, "%.*s", (int)n, p);
            snprintf(file, sizeof file, "%s/%s/cursors/%s", dir, theme, name);
            uint32_t *px = xcursor_file_image(file, size, w, h, xhot, yhot);
            if (px) return px;
            snprintf(file, sizeof file, "%s/%s/index.theme", dir, theme);
            FILE *f = !*inherits ? fopen(file, "r") : NULL;
            if (f) {
                char line[512];
                while (fgets(line, sizeof line, f))
                    if (!strncmp(line, "Inherits", 8)) {
                        char *v = strchr(line, '=');
                        if (v) snprintf(inherits, sizeof inherits, "%s", v + 1);
                        break;
                    }
                fclose(f);
            }
        }
        p += n;
        if (*p == ':') p++;
    }
    for (char *save = NULL, *t = strtok_r(inherits, ",; \t\r\n", &save); t;
         t = strtok_r(NULL, ",; \t\r\n", &save)) {
        uint32_t *px = theme_image(t, name, size, w, h, xhot, yhot, depth + 1);
        if (px) return px;
    }
    return NULL;
}

/* The ARGB pixels of a cursor (malloc'd), or NULL when they are unknown. */
uint32_t *mw_cursor_pixels(Display *d, MwCursor *c, int *w, int *h,
                           int *xhot, int *yhot)
{
    XDisplayImpl *dp = MWD(d);
    if (!c) return NULL;
    if (c->img_pixels) {
        uint32_t *px = malloc((size_t)c->img_w * c->img_h * 4);
        if (!px) return NULL;
        memcpy(px, c->img_pixels, (size_t)c->img_w * c->img_h * 4);
        *w = c->img_w; *h = c->img_h; *xhot = c->img_hx; *yhot = c->img_hy;
        return px;
    }
    if (!c->wl || !c->wl_name) return NULL;
    const char *theme = dp->xcursor_theme && *dp->xcursor_theme
                        ? dp->xcursor_theme : "default";
    uint32_t *px = theme_image(theme, c->wl_name, dp->cursor_theme_size,
                               w, h, xhot, yhot, 0);
    if (!px && strcmp(theme, "default"))
        px = theme_image("default", c->wl_name, dp->cursor_theme_size,
                         w, h, xhot, yhot, 0);
    return px;
}
