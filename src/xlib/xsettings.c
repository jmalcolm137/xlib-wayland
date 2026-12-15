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

/* XSETTINGS value types (from the protocol / GDK's xsettings-common.h). */
#define XS_TYPE_INT    0
#define XS_TYPE_STRING 1

#define XS_RECHECK_MS 500   /* how often the pump stats the config file */

typedef struct MwXSetting {
    char *_Unchecked _Nullable name;
    int   type;
    long  i;
    char *_Unchecked _Nullable s;
} MwXSetting;

typedef struct MwXSettings MwXSettings;

struct MwXSettings {
    Display    *_Unchecked _Nullable d;
    Window      win;
    Atom        sel;
    Atom        prop;
    uint32_t    serial;

    MwXSetting *_Unchecked _Nullable items;
    int         n, cap;

    char       *_Unchecked _Nullable path;
    bool        have_file;
    time_t      mtime;
    off_t       size;
    uint64_t    next_check_ms;
};

/* ------------------------------------------------------------- byte buffer */

typedef struct { unsigned char *_Unchecked _Nullable p; size_t n, cap; bool oom; } XBuf;

static bool xb_need(XBuf *b, size_t n)
{__unsafe { 
    if (b->oom) return false;
    if (b->n + n <= b->cap) return true;
    size_t c = b->cap ? b->cap : 256;
    while (c < b->n + n) c *= 2;
    unsigned char *__single np = ((unsigned char *__single)(realloc(b->p, c)));
    if (!np) { b->oom = true; return false; }
    b->p = np;
    b->cap = c;
    return true;
 }}

static void xb8(XBuf *b, unsigned v)  {__unsafe {  if (xb_need(b, 1)) ((unsigned char *__unsafe_indexable)(b->p))[b->n++] = (unsigned char)v;  }}

static void xb16(XBuf *b, unsigned v)
{__unsafe { 
    if (!xb_need(b, 2)) return;
    uint16_t x = (uint16_t)v;
    mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(b->p)) + (b->n)))), &x, 2);
    b->n += 2;
 }}

static void xb32(XBuf *b, uint32_t v)
{__unsafe { 
    if (!xb_need(b, 4)) return;
    mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(b->p)) + (b->n)))), &v, 4);
    b->n += 4;
 }}

/* A length-prefixed byte run padded to a 4-byte boundary (the encoding both the
 * setting name and a string value use). */
static void xb_pad(XBuf *b, const char *s, size_t len)
{__unsafe { 
    if (!xb_need(b, len)) return;
    mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(b->p)) + (b->n)))), s, len);
    b->n += len;
    size_t pad = (4 - (len & 3)) & 3;
    for (size_t i = 0; i < pad; i++) xb8(b, 0);
 }}

static int host_little(void)
{__unsafe { 
    uint32_t v = 1;
    return *(unsigned char *)&v == 1;
 }}

/* The `_XSETTINGS_SETTINGS` byte stream, in host byte order (the first byte
 * tells the reader which that is). */
static unsigned char *xsettings_build(MwXSettings *x, size_t *out_len)
{__unsafe { 
    XBuf b;
    mw_memset(&b, 0, sizeof b);
    xb8(&b, host_little() ? LSBFirst : MSBFirst);
    xb8(&b, 0); xb8(&b, 0); xb8(&b, 0);
    xb32(&b, x->serial);
    xb32(&b, (uint32_t)x->n);
    for (int i = 0; i < x->n; i++) {
        MwXSetting *it = ((MwXSetting *)mw_forge(&((MwXSetting *__unsafe_indexable)(x->items))[i]));
        size_t nl = strlen(it->name);
        xb8(&b, (unsigned)it->type);
        xb8(&b, 0);
        xb16(&b, (unsigned)nl);
        xb_pad(&b, it->name, nl);
        xb32(&b, x->serial);                 /* last_change_serial */
        if (it->type == XS_TYPE_INT) {
            xb32(&b, (uint32_t)it->i);
        } else {
            size_t sl = it->s ? strlen(it->s) : 0;
            xb32(&b, (uint32_t)sl);
            xb_pad(&b, it->s ? it->s : "", sl);
        }
    }
    *out_len = b.n;
    return b.p;
 }}

/* --------------------------------------------------------------- settings */

static void xsetting_free(MwXSetting *it)
{__unsafe { 
    free(it->name);
    free(it->s);
 }}

static void xsettings_clear(MwXSettings *x)
{__unsafe { 
    for (int i = 0; i < x->n; i++) xsetting_free(((MwXSetting *)mw_forge(&((MwXSetting *__unsafe_indexable)(x->items))[i])));
    free(x->items);
    x->items = NULL;
    x->n = x->cap = 0;
 }}

static void xsetting_set(MwXSettings *x, const char *name, int type,
                         long i, const char *s)
{__unsafe { 
    MwXSetting *__single it;
    for (int k = 0; k < x->n; k++)
        if (strcmp(((MwXSetting *__unsafe_indexable)(x->items))[k].name, name) == 0) {
            it = ((MwXSetting *)mw_forge(&((MwXSetting *__unsafe_indexable)(x->items))[k]));
            free(it->s);
            it->type = type; it->i = i; it->s = s ? mw_strdup(s) : NULL;
            return;
        }
    if (x->n == x->cap) {
        int cap = x->cap ? x->cap * 2 : 16;
        MwXSetting *__single n = ((MwXSetting *__single)(realloc(x->items, (size_t)cap * sizeof *n)));
        if (!n) return;
        x->items = n;
        x->cap = cap;
    }
    it = __unsafe_forge_single(MwXSetting *, &((MwXSetting *__unsafe_indexable)(x->items))[x->n++]);
    mw_memset(it, 0, sizeof *it);
    it->name = mw_strdup(name);
    if (!it->name) { x->n--; return; }
    it->type = type;
    it->i = i;
    it->s = s ? mw_strdup(s) : NULL;
 }}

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
{__unsafe { 
    xsettings_clear(x);
    x->have_file = false;

    struct stat st;
    if (!x->path || stat(x->path, &st) != 0) return;
    x->have_file = true;
    x->mtime = st.st_mtime;
    x->size = st.st_size;

    FILE *__single f = ((FILE *__single)(fopen(x->path, "r")));
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f))
        xsettings_parse_line(x, line);
    fclose(f);
 }}

static void xsettings_publish(MwXSettings *x)
{__unsafe { 
    size_t len = 0;
    unsigned char *__single b = ((unsigned char *__single)(xsettings_build(x, &len)));
    if (!b) return;
    XChangeProperty(x->d, x->win, x->prop, x->prop, 8, PropModeReplace,
                    b, (int)len);
    free(b);
    if (MW_TRACE())
        fprintf(stderr, "MW: XSETTINGS serial=%u entries=%d\n", x->serial, x->n);
 }}

/* Re-publish only while we still own the selection: a settings daemon in this
 * process is free to take it over. */
static bool xsettings_owns(MwXSettings *x)
{__unsafe { 
    Window owner = XGetSelectionOwner(x->d, x->sel);
    return owner == None || owner == x->win;
 }}

static const char *xsettings_path(char *buf, size_t sz)
{__unsafe { 
    const char *__single p = mw_cstr(mw_secure_getenv("XLIB_WAYLAND_XSETTINGS"));
    if (p && *p) return p;

    const char *__single xdg = mw_cstr(mw_getenv("XDG_CONFIG_HOME"));
    if (xdg && *xdg) {
        snprintf(buf, sz, "%s/xlib-wayland/xsettings", xdg);
        return buf;
    }
    const char *__single home = mw_cstr(mw_getenv("HOME"));
    if (!home || !*home) return NULL;
    snprintf(buf, sz, "%s/.config/xlib-wayland/xsettings", home);
    return buf;
 }}

/* A high XID the sequential allocator will never reach, so creating the
 * manager window does not shift the ids of the application's own windows (the
 * golden tests reference them). */
#define XS_MANAGER_ID 0x00F00000UL

static Window xsettings_make_window(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    XID saved = dp->next_id;
    MwWindow *__single win = ((MwWindow *__single)(mw_create_window(d, XDefaultRootWindow(d), 0, 0, 1, 1, 0, 0,
                                     InputOnly, &dp->visual, 0, NULL)));
    if (!win) { dp->next_id = saved; return None; }
    mw_unregister(d, win->id);          /* keeps the object, drops the id */
    win->id = XS_MANAGER_ID;
    mw_register(d, win->id, MW_OBJ_WINDOW, win);
    dp->next_id = saved;                /* give the sequential space back */
    return win->id;
 }}

void mw_xsettings_init(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->xsettings) return;

    MwXSettings *__single x = ((MwXSettings *__single)(calloc(1, sizeof *x)));
    if (!x) return;
    x->d = d;
    x->serial = 1;

    char name[64];
    snprintf(name, sizeof name, "_XSETTINGS_S%d", XDefaultScreen(d));
    x->sel = XInternAtom(d, name, False);
    x->prop = XInternAtom(d, "_XSETTINGS_SETTINGS", False);

    x->win = xsettings_make_window(d);
    char pathbuf[1024];
    const char *__single path = mw_cstr(xsettings_path(pathbuf, sizeof pathbuf));
    x->path = path ? mw_strdup(path) : NULL;

    xsettings_load(x);
    XSetSelectionOwner(d, x->sel, x->win, CurrentTime);
    xsettings_publish(x);
    dp->xsettings = x;
 }}

void mw_xsettings_fini(Display *d)
{__unsafe { 
    MwXSettings *__single x = ((MwXSettings *__single)(MWD(d)->xsettings));
    if (!x) return;
    /* The window table is already torn down by XCloseDisplay; do not touch it. */
    xsettings_clear(x);
    free(x->path);
    free(x);
    MWD(d)->xsettings = NULL;
 }}

void mw_xsettings_pump(Display *d)
{__unsafe { 
    MwXSettings *__single x = ((MwXSettings *__single)(MWD(d)->xsettings));
    if (!x) return;

    uint64_t now = (uint64_t)mw_now();
    if (now < x->next_check_ms) return;
    x->next_check_ms = now + XS_RECHECK_MS;

    struct stat st;
    int have = x->path && stat(x->path, &st) == 0;
    bool changed;
    if (have != x->have_file) changed = true;
    else if (have && ((time_t)st.st_mtime != x->mtime || (off_t)st.st_size != x->size)) changed = true;
    else changed = false;
    if (!changed) return;

    xsettings_load(x);
    if (!xsettings_owns(x)) return;
    x->serial++;
    xsettings_publish(x);
 }}
