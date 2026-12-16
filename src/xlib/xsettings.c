/* xsettings.c — provide the XSETTINGS manager the shim otherwise lacks.
 *
 * GDK's X11 backend reads many GTK settings — theme, font, icon theme, Xft
 * hinting/DPI, double-click and drag thresholds — from the XSETTINGS protocol:
 * the owner of the `_XSETTINGS_S<n>` selection exposes a `_XSETTINGS_SETTINGS`
 * property on its manager window and GDK watches that window for changes.
 *
 * There is no settings daemon inside a shim process, so without this every GTK2
 * client fell back to gtkrc/defaults.  The shim now becomes the manager itself:
 * it owns `_XSETTINGS_S<screen>` and publishes the settings read from a small
 * config file, re-publishing (with a new serial) when the file changes so GDK
 * clients update live.  A real settings daemon running in the same process can
 * still take the selection over; we only (re)assert ownership when nobody else
 * holds it.
 *
 * Config file (first match wins):
 *   $XLIB_WAYLAND_XSETTINGS
 *   $XDG_CONFIG_HOME/xlib-wayland/xsettings
 *   $HOME/.config/xlib-wayland/xsettings
 *
 * Format, one setting per line; `#` starts a comment:
 *
 *   Net/ThemeName   = TraditionalOk
 *   Gtk/FontName    = Sans 10
 *   Gtk/ToolbarStyle = 3
 *   Xft/DPI         = 98304
 *
 * A value is an integer when it is entirely a number (base 0), otherwise a
 * string; wrap it in double quotes to force a string.  Only settings present in
 * the file are published, so an empty/absent file changes nothing.
 */
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__)
#define XS_HOST_BIG_ENDIAN (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#else
#define XS_HOST_BIG_ENDIAN 0
#endif

/* XSETTINGS value types (from the protocol / GDK's xsettings-common.h). */
#define XS_TYPE_INT    0
#define XS_TYPE_STRING 1

#define XS_RECHECK_MS 500   /* how often the pump stats the config file */



/* ------------------------------------------------------------- byte buffer */

typedef struct { unsigned char *_Unchecked _Nullable p; size_t n, cap; bool oom; } XBuf;

/* Growable wire payload: reallocation and byte-store through the legacy
 * _Unchecked pointer stay at this audited allocation boundary. */
__unsafe static void xb_append(XBuf *b, const unsigned char *__counted_by(n) src, size_t n)
{
    if (b->oom) return;
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap : 256;
        while (c < b->n + n) c *= 2;
        unsigned char *__single np = ((unsigned char *__single)(realloc(b->p, c)));
        if (!np) { b->oom = true; return; }
        b->p = np;
        b->cap = c;
    }
    if (n) mw_memcpy((unsigned char *__unsafe_indexable)b->p + b->n, src, n);
    b->n += n;
}

/* String bytes for the length-prefixed name/value fields. */
__unsafe static void xb_append_cstr(XBuf *b, const char *s, size_t len)
{
    if (b->oom) return;
    if (b->n + len > b->cap) {
        size_t c = b->cap ? b->cap : 256;
        while (c < b->n + len) c *= 2;
        unsigned char *__single np = ((unsigned char *__single)(realloc(b->p, c)));
        if (!np) { b->oom = true; return; }
        b->p = np;
        b->cap = c;
    }
    if (len) mw_memcpy((unsigned char *__unsafe_indexable)b->p + b->n, s, len);
    b->n += len;
}

/* Returns a pointer into the settings item array; the array is a raw
 * _Unchecked allocation owned by the display. */
__unsafe static MwXSetting *xsetting_at(MwXSettings *x, int i)
{
    return __unsafe_forge_single(MwXSetting *,
        &((MwXSetting *__unsafe_indexable)x->items)[i]);
}

/* Grows the settings item array, moving the pointer-bearing entries into the
 * new calloc'd block; the old block is only released after the move. */
__unsafe static bool xsetting_grow(MwXSettings *x)
{
    int cap = x->cap ? x->cap * 2 : 16;
    MwXSetting *n = calloc((size_t)cap, sizeof *n);
    if (!n) return false;
    for (int k = 0; k < x->n; k++)
        n[k] = ((MwXSetting *__unsafe_indexable)x->items)[k];
    free(x->items);
    x->items = n;
    x->cap = cap;
    return true;
}

/* Interns a caller-built atom name string; isolates XInternAtom's string
 * retention contract for the stack-built _XSETTINGS_S<n> name. */
__unsafe static Atom xs_intern(Display *d, const char *__null_terminated name _Noescape)
{
    return XInternAtom(d, name, False);
}

/* mw_register takes a type-erased void *; isolate the typed window pointer. */
__unsafe static void xsetting_register_window(Display *d, XID id, MwWindow *win)
{
    mw_register(d, id, MW_OBJ_WINDOW, win);
}

/* Restores the NUL-terminated result contract for strdup'd settings strings. */
__unsafe static char *__null_terminated _Nullable xs_strdup(const char *s)
{
    if (!s) return NULL;
    return __unsafe_forge_null_terminated(char *, strdup(s));
}

static void xb8(XBuf *b, unsigned v)
{
    unsigned char x = (unsigned char)v;
    xb_append(b, &x, 1);
}

static void xb16(XBuf *b, unsigned v)
{
    uint16_t x = (uint16_t)v;
    unsigned char bytes[2];
    memcpy(bytes, &x, sizeof bytes);
    xb_append(b, bytes, sizeof bytes);
}

static void xb32(XBuf *b, uint32_t v)
{
    unsigned char bytes[4];
    memcpy(bytes, &v, sizeof bytes);
    xb_append(b, bytes, sizeof bytes);
}

/* A length-prefixed byte run padded to a 4-byte boundary (the encoding both the
 * setting name and a string value use). */
static void xb_pad(XBuf *b, const char *s, size_t len)
{
    xb_append_cstr(b, s, len);
    size_t pad = (4 - (len & 3)) & 3;
    for (size_t i = 0; i < pad; i++) xb8(b, 0);
}

static int host_little(void)
{
    return !XS_HOST_BIG_ENDIAN;
}

/* The `_XSETTINGS_SETTINGS` byte stream, in host byte order (the first byte
 * tells the reader which that is). */
static unsigned char *_Nullable xsettings_build(MwXSettings *x, size_t *out_len)
{
    XBuf b;
    memset(&b, 0, sizeof b);
    xb8(&b, host_little() ? LSBFirst : MSBFirst);
    xb8(&b, 0); xb8(&b, 0); xb8(&b, 0);
    xb32(&b, x->serial);
    xb32(&b, (uint32_t)x->n);
    for (int i = 0; i < x->n; i++) {
        MwXSetting *it = xsetting_at(x, i);
        const char *__null_terminated name = it->name ? it->name : "";
        size_t nl = strlen(name);
        xb8(&b, (unsigned)it->type);
        xb8(&b, 0);
        xb16(&b, (unsigned)nl);
        xb_pad(&b, name, nl);
        xb32(&b, x->serial);                 /* last_change_serial */
        if (it->type == XS_TYPE_INT) {
            xb32(&b, (uint32_t)it->i);
        } else {
            const char *__null_terminated s = it->s ? it->s : "";
            size_t sl = strlen(s);
            xb32(&b, (uint32_t)sl);
            xb_pad(&b, s, sl);
        }
    }
    *out_len = b.n;
    return b.p;
}

/* --------------------------------------------------------------- settings */

static void xsetting_free(MwXSetting *it)
{
    free(it->name);
    free(it->s);
}

static void xsettings_clear(MwXSettings *x)
{
    for (int i = 0; i < x->n; i++) xsetting_free(xsetting_at(x, i));
    free(x->items);
    x->items = NULL;
    x->n = x->cap = 0;
}

static void xsetting_set(MwXSettings *x, const char *__null_terminated name, int type,
                         long i, const char *__null_terminated _Nullable s)
{
    MwXSetting *__single it;
    for (int k = 0; k < x->n; k++) {
        MwXSetting *cur = xsetting_at(x, k);
        if (cur->name && strcmp(cur->name, name) == 0) {
            it = cur;
            free(it->s);
            it->type = type; it->i = i; it->s = s ? xs_strdup(s) : NULL;
            return;
        }
    }
    if (x->n == x->cap) {
        if (!xsetting_grow(x)) return;
    }
    it = xsetting_at(x, x->n);
    x->n++;
    it->name = NULL;
    it->s = NULL;
    it->type = type;
    it->i = i;
    it->name = xs_strdup(name);
    if (!it->name) { x->n--; return; }
    it->s = s ? xs_strdup(s) : NULL;
}

/* Config lines are parsed in-place with pointer scans and strtol end pointers;
 * the small destructive line parser stays in an audited block. */
static void xsettings_parse_line(MwXSettings *x, char *line)
{__unsafe {
    bool in_q = false;
    for (char *__single s = mw_cstr(line); *s; ({ char * __mw_old = (s); (s) = ((char *)mw_forge((( (char *__unsafe_indexable)(s)) + (1)))); __mw_old; })) {
        if (*s == '"') in_q = !in_q;
        else if (*s == '#' && !in_q) { *s = 0; break; }
    }

    char *__single p = mw_cstr(line);
    while (*p == ' ' || *p == '\t') ({ char * __mw_old = (p); (p) = ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
    char *end = ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (strlen(p)))));
    while (end > p && (((char *__unsafe_indexable)(end))[-1] == ' ' || ((char *__unsafe_indexable)(end))[-1] == '\t' ||
                       ((char *__unsafe_indexable)(end))[-1] == '\n' || ((char *__unsafe_indexable)(end))[-1] == '\r')) *((end) = ((char *)mw_forge((( (char *__unsafe_indexable)(end)) - (1))))) = 0;
    if (!*p) return;

    char *__single eq = mw_cstr(strchr(p, '='));
    if (!eq) return;
    *eq = 0;
    char *__single name = mw_cstr(p);
    char *ne = ((char *)mw_forge((( (char *__unsafe_indexable)(name)) + (strlen(name)))));
    while (ne > name && (((char *__unsafe_indexable)(ne))[-1] == ' ' || ((char *__unsafe_indexable)(ne))[-1] == '\t')) *((ne) = ((char *)mw_forge((( (char *__unsafe_indexable)(ne)) - (1))))) = 0;
    if (!*name) return;

    char *val = ((char *)mw_forge((( (char *__unsafe_indexable)(eq)) + (1))));
    while (*val == ' ' || *val == '\t') ({ char * __mw_old = (val); (val) = ((char *)mw_forge((( (char *__unsafe_indexable)(val)) + (1)))); __mw_old; });
    char *ve = ((char *)mw_forge((( (char *__unsafe_indexable)(val)) + (strlen(val)))));
    while (ve > val && (((char *__unsafe_indexable)(ve))[-1] == ' ' || ((char *__unsafe_indexable)(ve))[-1] == '\t')) *((ve) = ((char *)mw_forge((( (char *__unsafe_indexable)(ve)) - (1))))) = 0;
    if (!*val) return;

    int is_string = 0;
    if (((char *__unsafe_indexable)(val))[0] == '"') {
        is_string = 1;
        ({ char * __mw_old = (val); (val) = ((char *)mw_forge((( (char *__unsafe_indexable)(val)) + (1)))); __mw_old; });
        size_t l = strlen(val);
        if (l && ((char *__unsafe_indexable)(val))[l - 1] == '"') ((char *__unsafe_indexable)(val))[l - 1] = 0;
    }

    if (!is_string) {
        char *__single numend = mw_cstr(NULL);
        errno = 0;
        long v = strtol(val, &numend, 0);
        if (numend && *numend == 0 && errno == 0) {
            xsetting_set(x, name, XS_TYPE_INT, v, NULL);
            return;
        }
    }
    xsetting_set(x, name, XS_TYPE_STRING, 0, val);
}}

static void xsettings_load(MwXSettings *x)
{
    xsettings_clear(x);
    x->have_file = false;

    const char *__null_terminated path = x->path ? x->path : "";
    struct stat st;
    if (!x->path || stat(path, &st) != 0) return;
    x->have_file = true;
    x->mtime = st.st_mtime;
    x->size = st.st_size;

    FILE *__single f = ((FILE *__single)(fopen(path, "r")));
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f))
        xsettings_parse_line(x, line);
    fclose(f);
}

static void xsettings_publish(MwXSettings *x)
{
    size_t len = 0;
    unsigned char *_Nullable b = xsettings_build(x, &len);
    if (!b) return;
    XChangeProperty(x->d, x->win, x->prop, x->prop, 8, PropModeReplace,
                    b, (int)len);
    free(b);
    if (MW_TRACE())
        fprintf(stderr, "MW: XSETTINGS serial=%u entries=%d\n", x->serial, x->n);
}

/* Re-publish only while we still own the selection: a settings daemon in this
 * process is free to take it over. */
static bool xsettings_owns(MwXSettings *x)
{
    Window owner = XGetSelectionOwner(x->d, x->sel);
    return owner == None || owner == x->win;
}

/* Resolves the config path from the process environment, writing generated
 * paths into the caller buffer; environment strings are legacy pointer scans. */
__unsafe static const char *__null_terminated _Nullable
xsettings_path(char *__counted_by(sz) buf, size_t sz)
{
    const char *__single p = mw_cstr(mw_secure_getenv("XLIB_WAYLAND_XSETTINGS"));
    if (p && *p) return __unsafe_forge_null_terminated(const char *, p);

    const char *__single xdg = mw_cstr(mw_getenv("XDG_CONFIG_HOME"));
    if (xdg && *xdg) {
        snprintf(buf, sz, "%s/xlib-wayland/xsettings", xdg);
        return __unsafe_forge_null_terminated(const char *, buf);
    }
    const char *__single home = mw_cstr(mw_getenv("HOME"));
    if (!home || !*home) return NULL;
    snprintf(buf, sz, "%s/.config/xlib-wayland/xsettings", home);
    return __unsafe_forge_null_terminated(const char *, buf);
}

/* A high XID the sequential allocator will never reach, so creating the
 * manager window does not shift the ids of the application's own windows (the
 * golden tests reference them). */
#define XS_MANAGER_ID 0x00F00000UL

static Window xsettings_make_window(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    XID saved = dp->next_id;
    MwWindow *__single win = ((MwWindow *__single)(mw_create_window(d, XDefaultRootWindow(d), 0, 0, 1, 1, 0, 0,
                                     InputOnly, &dp->visual, 0, NULL)));
    if (!win) { dp->next_id = saved; return None; }
    mw_unregister(d, win->id);          /* keeps the object, drops the id */
    win->id = XS_MANAGER_ID;
    xsetting_register_window(d, win->id, win);
    dp->next_id = saved;                /* give the sequential space back */
    return win->id;
}

void mw_xsettings_init(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->xsettings) return;

    MwXSettings *__single x = ((MwXSettings *__single)(calloc(1, sizeof *x)));
    if (!x) return;
    x->d = d;
    x->serial = 1;

    char name[64];
    snprintf(name, sizeof name, "_XSETTINGS_S%d", XDefaultScreen(d));
    x->sel = xs_intern(d, name);
    x->prop = XInternAtom(d, "_XSETTINGS_SETTINGS", False);

    x->win = xsettings_make_window(d);
    char pathbuf[1024];
    const char *__null_terminated _Nullable path =
        xsettings_path(pathbuf, sizeof pathbuf);
    x->path = path ? xs_strdup(path) : NULL;

    xsettings_load(x);
    XSetSelectionOwner(d, x->sel, x->win, CurrentTime);
    xsettings_publish(x);
    dp->xsettings = x;
}

void mw_xsettings_fini(Display *d)
{
    MwXSettings *__single x = ((MwXSettings *__single)(MWD(d)->xsettings));
    if (!x) return;
    /* The window table is already torn down by XCloseDisplay; do not touch it. */
    xsettings_clear(x);
    free(x->path);
    free(x);
    MWD(d)->xsettings = NULL;
}

void mw_xsettings_pump(Display *d)
{
    MwXSettings *__single x = ((MwXSettings *__single)(MWD(d)->xsettings));
    if (!x) return;

    uint64_t now = (uint64_t)mw_now();
    if (now < x->next_check_ms) return;
    x->next_check_ms = now + XS_RECHECK_MS;

    struct stat st;
    const char *__null_terminated path = x->path ? x->path : "";
    int have = x->path && stat(path, &st) == 0;
    bool changed;
    if (have != x->have_file) changed = true;
    else if (have && ((time_t)st.st_mtime != x->mtime || (off_t)st.st_size != x->size)) changed = true;
    else changed = false;
    if (!changed) return;

    xsettings_load(x);
    if (!xsettings_owns(x)) return;
    x->serial++;
    xsettings_publish(x);
}
