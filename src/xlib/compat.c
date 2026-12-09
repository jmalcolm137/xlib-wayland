/* compat.c — the long tail of Xlib entry points. */
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <ctype.h>

/* ----------------------------------------------------- selection input */

int XSelectInput(Display *d, Window w, long event_mask)
{
    MwWindow *win = mw_window(d, w);
    if (!win) return 0;
    if (MW_TRACE())
        fprintf(stderr, "MW: XSelectInput 0x%lx mask=0x%lx\n", w, event_mask);
    win->event_mask = event_mask;
    win->all_event_masks |= event_mask;
    return 1;
}

int XSetNormalHints(Display *d, Window w, XSizeHints *hints)
{ XSetWMNormalHints(d, w, hints); return 1; }

void XSetRGBColormaps(Display *d, Window w, XStandardColormap *cmaps, int count,
                      Atom property)
{ XChangeProperty(d, w, property, XA_RGB_COLOR_MAP, 32, PropModeReplace,
                         (unsigned char *)cmaps,
                         count * (int)(sizeof(XStandardColormap) / sizeof(long))); }

Status XGetRGBColormaps(Display *d, Window w, XStandardColormap **cmaps,
                        int *count, Atom property)
{
    Atom at; int af; unsigned long ni, ba; unsigned char *data = NULL;
    if (XGetWindowProperty(d, w, property, 0, 0x7fffffff, False, XA_RGB_COLOR_MAP,
                           &at, &af, &ni, &ba, &data) != Success || !data ||
        af != 32) {
        free(data);
        *cmaps = NULL; *count = 0; return 0;
    }
    *cmaps = (XStandardColormap *)data;
    *count = (int)(ni / (sizeof(XStandardColormap) / sizeof(long)));
    return 1;
}

/* ------------------------------------------------------- text properties */

/* The STRING-encoding pair.  Unlike the Xmb... variants these take no
 * Display, so STRING is the only encoding they can recognise -- exactly the
 * limitation the reference implementation has.  xterm uses the pair to parse
 * text it has just read back off a property. */
Status XTextPropertyToStringList(XTextProperty *tp, char ***list_rtrn,
                                 int *count_rtrn)
{
    if (!list_rtrn || !count_rtrn) return 0;
    *list_rtrn = NULL;
    *count_rtrn = 0;
    if (!tp || tp->format != 8 || tp->encoding != XA_STRING || !tp->value)
        return 0;
    if (tp->nitems == 0) {
        char **v = calloc(1, sizeof(char *));
        if (!v) return 0;
        *list_rtrn = v;
        *count_rtrn = 0;
        return 1;
    }
    /* NUL-separated; the last string need not end in a NUL (libX11 counts
     * NULs + 1, so "foo" from XStoreName is one string, not none). */
    int count = 1;
    for (unsigned long i = 0; i < tp->nitems; i++)
        if (tp->value[i] == 0) count++;
    char **v = calloc((size_t)count + 1, sizeof(char *));
    if (!v) return 0;
    int n = 0;
    unsigned long start = 0;
    for (unsigned long i = 0; i <= tp->nitems; i++) {
        if (i < tp->nitems && tp->value[i] != 0) continue;
        if (i == tp->nitems && start == i && i != 0) break;   /* ended in NUL */
        size_t len = i - start;
        v[n] = malloc(len + 1);
        if (!v[n]) { XFreeStringList(v); return 0; }
        memcpy(v[n], tp->value + start, len);
        v[n][len] = 0;
        n++;
        start = i + 1;
    }
    v[n] = NULL;
    *list_rtrn = v;
    *count_rtrn = n;
    /* Non-zero on success, as the reference implementation. */
    return 1;
}

Status XStringListToTextProperty(char **list, int count, XTextProperty *tp)
{
    size_t total = 0;
    for (int i = 0; i < count; i++)
        total += (list[i] ? strlen(list[i]) : 0) + 1;
    unsigned char *buf = calloc(total + 1, 1);
    if (!buf) return 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        size_t n = list[i] ? strlen(list[i]) : 0;
        if (n) memcpy(buf + o, list[i], n);
        o += n;
        buf[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = XA_STRING;
    tp->format = 8;
    tp->nitems = o;
    return 1;
}

void XFreeStringList(char **list)
{
    if (!list) return;
    for (char **p = list; *p; p++) free(*p);
    free(list);
}

void XmbSetWMProperties(Display *d, Window w, _Xconst char *window_name,
                          _Xconst char *icon_name, char **argv, int argc,
                          XSizeHints *normal_hints, XWMHints *wm_hints,
                          XClassHint *class_hints)
{
    if (window_name) {
        XTextProperty tp;
        tp.value = (unsigned char *)window_name;
        tp.encoding = XA_STRING; tp.format = 8;
        tp.nitems = strlen(window_name);
        XSetWMName(d, w, &tp);
    }
    XSetWMProperties(d, w, NULL, NULL, argv, argc, normal_hints, wm_hints, class_hints);
    if (icon_name) XSetIconName(d, w, icon_name);
}

void Xutf8SetWMProperties(Display *d, Window w, _Xconst char *wn,
                            _Xconst char *in, char **argv, int argc,
                            XSizeHints *nh, XWMHints *wh, XClassHint *ch)
{ XmbSetWMProperties(d, w, wn, in, argv, argc, nh, wh, ch); }

/* --------------------------------------------------------------- names */

Status XFetchName(Display *d, Window w, char **name)
{
    Atom at; int af; unsigned long ni, ba; unsigned char *data = NULL;
    if (XGetWindowProperty(d, w, XA_WM_NAME, 0, 1024, False, AnyPropertyType,
                           &at, &af, &ni, &ba, &data) != Success || !data) {
        *name = NULL; return 0;
    }
    *name = (char *)data;
    return 1;
}

MW_EXPORT void XSetName(Display *d, Window w, _Xconst char *name)
{
    XChangeProperty(d, w, XA_WM_NAME, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)name, (int)strlen(name));
}

/* ------------------------------------------------------------- contexts */

struct MwContext { XID rid; XContext ctx; XPointer data; struct MwContext *next; };

int XSaveContext(Display *d, XID rid, XContext context, _Xconst char *data)
{
    XDisplayImpl *dp = MWD(d);
    for (struct MwContext *c = dp->contexts; c; c = c->next)
        if (c->rid == rid && c->ctx == context) { c->data = (XPointer)data; return 0; }
    struct MwContext *c = calloc(1, sizeof *c);
    c->rid = rid; c->ctx = context; c->data = (XPointer)data;
    c->next = dp->contexts; dp->contexts = c;
    return 0;
}

int XFindContext(Display *d, XID rid, XContext context, XPointer *data)
{
    for (struct MwContext *c = MWD(d)->contexts; c; c = c->next)
        if (c->rid == rid && c->ctx == context) { if (data) *data = c->data; return 0; }
    return XCNOENT;
}

int XDeleteContext(Display *d, XID rid, XContext context)
{
    XDisplayImpl *dp = MWD(d);
    struct MwContext **pp = &dp->contexts;
    while (*pp) {
        if ((*pp)->rid == rid && (*pp)->ctx == context) {
            struct MwContext *dead = *pp; *pp = dead->next; free(dead); return 0;
        }
        pp = &(*pp)->next;
    }
    return XCNOENT;
}

void mw_contexts_fini(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    while (dp->contexts) {
        struct MwContext *n = dp->contexts->next;
        free(dp->contexts);
        dp->contexts = n;
    }
}

/* ----------------------------------------------------------- Xrm default */

/* As in libX11: an Xrm lookup of "program.name" / "Program.Name" in the
 * display's resource database, so loose bindings (*name) and wildcards
 * match, and the result stays valid (it is owned by the database).  The
 * program name is used without its directory.  The database is the shim's
 * own, built from RESOURCE_MANAGER, not dpy->db, which Xt installs and frees
 * itself. */
char *XGetDefault(Display *d, _Xconst char *prog, _Xconst char *name)
{
    XDisplayImpl *dp = MWD(d);
    if (!prog || !name) return NULL;
    if (!dp->defaults_db) {
        dp->defaults_db = XrmGetStringDatabase(dp->xdefaults ? dp->xdefaults : "");
        if (!dp->defaults_db) return NULL;
    }
    const char *base = strrchr(prog, '/');
    base = base ? base + 1 : prog;
    XrmQuark names[3], classes[3];
    names[0] = XrmStringToQuark(base);
    names[1] = XrmStringToQuark(name);
    names[2] = NULLQUARK;
    classes[0] = XrmStringToQuark("Program");
    classes[1] = XrmStringToQuark("Name");
    classes[2] = NULLQUARK;
    XrmRepresentation type;
    XrmValue v;
    if (XrmQGetResource(dp->defaults_db, names, classes, &type, &v) && v.addr)
        return (char *)v.addr;
    return NULL;
}

/* --------------------------------------------------------- extensions */

static bool render_enabled(void)
{
    return (mw_trace_flags() & MW_TF_NO_RENDER) == 0;
}

static void xi2_request_wrap(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{
    (void)seq;
    mw_xi2_request(d, req, len);
}

/* Single authoritative extension registry driving XQueryExtension,
 * XListExtensions, buffered request dispatch, _XReply and _XRead. */
static const MwExtOps mw_ext_table[] = {
    { "XInputExtension", 131, 70, 137, NULL,
      xi2_request_wrap, mw_xi2_reply, mw_xi2_read, NULL },
    { "RENDER",          138, 0, 142, render_enabled,
      mw_render_request, mw_render_reply, mw_render_read,
      mw_render_dispatch_async },
    { "SHAPE",           139, 64, 64, NULL, NULL, NULL, NULL, NULL },
    { "RANDR",           140, 90, 90, NULL, NULL, NULL, NULL, NULL },
    { "XFIXES",          141, MW_XFIXES_EVENT_BASE, MW_XFIXES_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "DAMAGE",          142, MW_XDAMAGE_EVENT_BASE, MW_XDAMAGE_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "MIT-SHM",         143, MW_XSHM_EVENT_BASE, 128,
      NULL, NULL, NULL, NULL, NULL },
    { "SYNC",            144, MW_XSYNC_EVENT_BASE, MW_XSYNC_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "Composite",       145, 0, 0, NULL, NULL, NULL, NULL, NULL },
    { "XINERAMA",        146, 0, 0, NULL, NULL, NULL, NULL, NULL },
};

#define MW_EXT_COUNT (sizeof(mw_ext_table) / sizeof(mw_ext_table[0]))

static const MwExtOps *ext_by_name(const char *name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (strcmp(mw_ext_table[i].name, name) == 0) {
            if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled())
                return NULL;
            return &mw_ext_table[i];
        }
    }
    return NULL;
}

static const MwExtOps *ext_by_opcode(int opcode)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].opcode == opcode) {
            if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled())
                return NULL;
            return &mw_ext_table[i];
        }
    }
    return NULL;
}

bool mw_ext_dispatch_request(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{
    if (!req || len < 4) return false;
    const MwExtOps *ext = ext_by_opcode(req[0]);
    if (ext) {
        if (ext->request) ext->request(d, req, len, seq);
        return true;
    }
    static unsigned char warned[256];
    if (MW_TRACE() && !warned[req[0]]) {
        warned[req[0]] = 1;
        fprintf(stderr, "MW: unknown request opcode %u (minor %u, len %zu)\n",
                req[0], req[1], len);
    }
    mw_deliver_error(d, BadRequest, req[0], req[1], 0, 0);
    return false;
}

int mw_ext_reply(Display *d, void *rep)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].dispatch_async)
            mw_ext_table[i].dispatch_async(d);
    }
    if (!rep) return 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].reply && mw_ext_table[i].reply(d, rep))
            return 1;
    }
    return 0;
}

int mw_ext_read(Display *d, char *data, size_t size)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].read) {
            int r = mw_ext_table[i].read(d, data, size);
            if (r >= 0) return r;
        }
    }
    return -1;
}

Bool XQueryExtension(Display *d, _Xconst char *name, int *major_opcode,
                     int *first_event, int *first_error)
{
    (void)d;
    if (MW_TRACE())
        fprintf(stderr, "MW: XQueryExtension \"%s\"\n", name ? name : "(null)");
    const MwExtOps *ext = ext_by_name(name);
    if (ext) {
        if (major_opcode) *major_opcode = ext->opcode;
        if (first_event)  *first_event  = ext->event_base;
        if (first_error)  *first_error  = ext->error_base;
        return True;
    }
    if (major_opcode) *major_opcode = 0;
    if (first_event)  *first_event  = 0;
    if (first_error)  *first_error  = 0;
    return False;
}

/* A display's record of an extension: the codes Xlib hands out (and keeps
 * ownership of) and its close hook. */
static XExtCodes *ext_record(Display *d, int extension)
{
    XDisplayImpl *dp = MWD(d);
    MwExtension *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->codes.extension = extension;
    e->next = dp->extensions;
    dp->extensions = e;
    return &e->codes;
}

XExtCodes *XInitExtension(Display *d, _Xconst char *name)
{
    /* XextAddDisplay (libXext) calls this to learn an extension's codes, and a
     * NULL return means "the server does not have this extension": libraries
     * built on libXext -- libXi above all -- then refuse to run at all.  Report
     * the codes of the extensions the shim does provide. */
    int major, first_event, first_error;
    if (!XQueryExtension(d, name, &major, &first_event, &first_error))
        return NULL;
    static int next_extension = 1;   /* XAddExtension uses 128 and up */
    XExtCodes *e = ext_record(d, __atomic_fetch_add(&next_extension, 1, __ATOMIC_RELAXED));
    if (!e) return NULL;
    e->major_opcode = major;
    e->first_event = first_event;
    e->first_error = first_error;
    return e;
}

char **XListExtensions(Display *d, int *nextensions)
{
    (void)d;
    char **e = calloc(MW_EXT_COUNT + 1, sizeof(char *));
    if (!e) { if (nextensions) *nextensions = 0; return NULL; }
    int n = 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        e[n] = strdup(mw_ext_table[i].name);
        if (e[n]) n++;
    }
    e[n] = NULL;
    if (nextensions) *nextensions = n;
    return e;
}

int XFreeExtensionList(char **list)
{
    if (list) { for (char **p = list; *p; p++) free(*p); free(list); }
    return 1;
}

XExtCodes *XAddExtension(Display *d)
{
    /* Real Xlib allocates a client-side extension record with a unique
     * extension number.  Motif (ColorObj) stores dpy here and reads
     * xExt->extension for XESetCloseDisplay. */
    static int next_extension = 128;
    return ext_record(d, __atomic_fetch_add(&next_extension, 1, __ATOMIC_RELAXED));
}

XExtData **XEHeadOfExtensionList(XEDataObject object)
{ (void)object; return NULL; }
XExtData *XFindOnExtensionList(XExtData **head, int number)
{
    if (!head) return NULL;
    for (XExtData *e = *head; e; e = e->next)
        if (e->number == number) return e;
    return NULL;
}

MW_EXPORT int (*XESetCloseDisplay(Display *d, int extension,
                        int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *)
{
    for (MwExtension *e = MWD(d)->extensions; e; e = e->next)
        if (e->codes.extension == extension) {
            int (*old)(Display *, XExtCodes *) = e->close_display;
            e->close_display = proc;
            return old;
        }
    return NULL;
}

/* XCloseDisplay: run the extensions' close hooks (newest first, as libX11),
 * then free the records. */
void mw_extensions_close(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    for (MwExtension *e = dp->extensions; e; e = e->next)
        if (e->close_display) e->close_display(d, &e->codes);
    while (dp->extensions) {
        MwExtension *n = dp->extensions->next;
        free(dp->extensions);
        dp->extensions = n;
    }
}

/* ------------------------------------------------------- keyboard/pointer */

int XChangeKeyboardControl(Display *d, unsigned long mask, XKeyboardControl *v)
{
    /* Only auto-repeat has a meaning here; the rest (key click, bell, LEDs)
     * has no Wayland equivalent, so accept it silently. */
    if ((mask & KBAutoRepeatMode) && v)
        mw_keyboard_set_autorepeat(d, v->auto_repeat_mode);
    return 1;
}

int XGetKeyboardControl(Display *d, XKeyboardState *s)
{
    memset(s, 0, sizeof *s);
    s->bell_percent = 50;
    s->global_auto_repeat = mw_keyboard_autorepeat_mode(d);
    memset(s->auto_repeats, 0xff, sizeof s->auto_repeats);
    return 1;
}

int XQueryKeymap(Display *d, char keys[32])
{
    (void)d;
    memset(keys, 0, 32);
    return 1;
}

int XAutoRepeatOn(Display *d) { mw_keyboard_set_autorepeat(d, AutoRepeatModeOn); return 1; }
int XAutoRepeatOff(Display *d) { mw_keyboard_set_autorepeat(d, AutoRepeatModeOff); return 1; }

XTimeCoord *XGetMotionEvents(Display *d, Window w, Time start, Time stop,
                             int *nevents)
{
    (void)d; (void)w; (void)start; (void)stop;
    if (nevents) *nevents = 0;
    return NULL;
}

int XQueryBestSize(Display *d, int class, Drawable dr, unsigned int width,
                   unsigned int height, unsigned int *w, unsigned int *h)
{ (void)d; (void)class; (void)dr; if (w) *w = width; if (h) *h = height; return 1; }

int XQueryBestTile(Display *d, Drawable dr, unsigned int width,
                   unsigned int height, unsigned int *w, unsigned int *h)
{ return XQueryBestSize(d, 0, dr, width, height, w, h); }

int XQueryBestStipple(Display *d, Drawable dr, unsigned int width,
                      unsigned int height, unsigned int *w, unsigned int *h)
{ return XQueryBestSize(d, 0, dr, width, height, w, h); }

int XSetScreenSaver(Display *d, int timeout, int interval, int prefer_blank,
                    int allow_exposures)
{ (void)d; (void)timeout; (void)interval; (void)prefer_blank; (void)allow_exposures; return 1; }

int XGetScreenSaver(Display *d, int *timeout, int *interval, int *prefer_blank,
                    int *allow_exposures)
{
    (void)d;
    if (timeout) *timeout = 600;
    if (interval) *interval = 600;
    if (prefer_blank) *prefer_blank = PreferBlanking;
    if (allow_exposures) *allow_exposures = AllowExposures;
    return 1;
}

int XForceScreenSaver(Display *d, int mode) { (void)d; (void)mode; return 1; }
int XActivateScreenSaver(Display *d) { (void)d; return 1; }
int XResetScreenSaver(Display *d) { (void)d; return 1; }

int XNoOp(Display *d) { (void)d; return 1; }

int (*XSetAfterFunction(Display *d, int (*proc)(Display *)))(Display *)
{ (void)d; (void)proc; return NULL; }

int XAllocColorPlanes(Display *d, Colormap cmap, Bool contig, unsigned long *pixels,
                      int ncolors, int nreds, int ngreens, int nblues,
                      unsigned long *rmask, unsigned long *gmask, unsigned long *bmask)
{
    (void)d; (void)cmap; (void)contig; (void)pixels; (void)ncolors;
    (void)nreds; (void)ngreens; (void)nblues;
    if (rmask) *rmask = 0x00ff0000;
    if (gmask) *gmask = 0x0000ff00;
    if (bmask) *bmask = 0x000000ff;
    return 1;
}

int XStoreNamedColor(Display *d, Colormap cmap, _Xconst char *color,
                     unsigned long pixel, int flags)
{
    (void)d; (void)cmap; (void)color; (void)pixel; (void)flags;
    return 1;
}

XIconSize *XAllocIconSize(void) { return calloc(1, sizeof(XIconSize)); }

int XSetIconSizes(Display *d, Window w, XIconSize *size_list, int count)
{
    /* XIconSize holds ints, but format-32 property data must be a long array,
     * so convert rather than passing the struct. */
    long *prop = malloc((size_t)count * 6 * sizeof(long));
    for (int i = 0; i < count; i++) {
        prop[i * 6 + 0] = size_list[i].min_width;
        prop[i * 6 + 1] = size_list[i].min_height;
        prop[i * 6 + 2] = size_list[i].max_width;
        prop[i * 6 + 3] = size_list[i].max_height;
        prop[i * 6 + 4] = size_list[i].width_inc;
        prop[i * 6 + 5] = size_list[i].height_inc;
    }
    int r = XChangeProperty(d, w, XA_WM_ICON_SIZE, XA_WM_ICON_SIZE, 32,
                            PropModeReplace, (unsigned char *)prop, count * 6);
    free(prop);
    return r;
}

int XGetIconSizes(Display *d, Window w, XIconSize **size_list, int *count)
{
    unsigned long ni = 0;
    unsigned char *data = mw_prop_get(d, w, XA_WM_ICON_SIZE, XA_WM_ICON_SIZE,
                                      32, &ni);
    if (!data) { *size_list = NULL; *count = 0; return 0; }
    /* Property data comes back as a long array; XIconSize holds ints. */
    int n = (int)(ni / 6);
    XIconSize *out = n ? malloc((size_t)n * sizeof(XIconSize)) : NULL;
    if (n && !out) { free(data); *size_list = NULL; *count = 0; return 0; }
    const long *p = (const long *)data;
    for (int i = 0; i < n; i++) {
        out[i].min_width  = (int)p[i * 6 + 0];
        out[i].min_height = (int)p[i * 6 + 1];
        out[i].max_width  = (int)p[i * 6 + 2];
        out[i].max_height = (int)p[i * 6 + 3];
        out[i].width_inc  = (int)p[i * 6 + 4];
        out[i].height_inc = (int)p[i * 6 + 5];
    }
    free(data);
    *size_list = out;
    *count = n;
    return 1;
}

int XSetAccessControl(Display *d, int mode) { (void)d; (void)mode; return 1; }
int XAddHost(Display *d, XHostAddress *h) { (void)d; (void)h; return 1; }
int XRemoveHost(Display *d, XHostAddress *h) { (void)d; (void)h; return 1; }
int XEnableAccessControl(Display *d) { (void)d; return 1; }
int XDisableAccessControl(Display *d) { (void)d; return 1; }
XHostAddress *XListHosts(Display *d, int *nhosts, Bool *state)
{ (void)d; if (nhosts) *nhosts = 0; if (state) *state = True; return NULL; }

int XAddToSaveSet(Display *d, Window w) { (void)d; (void)w; return 1; }
int XRemoveFromSaveSet(Display *d, Window w) { (void)d; (void)w; return 1; }
int XChangeSaveSet(Display *d, Window w, int mode) { (void)d; (void)w; (void)mode; return 1; }

unsigned long XAllPlanes(void) { return ~0UL; }

int XAddToExtensionList(XExtData **structure, XExtData *ext_data)
{
    if (!structure || !ext_data) return 0;
    ext_data->next = *structure;
    *structure = ext_data;
    return 1;
}

void XSetAuthorization(char *name, int namelen, char *data, int datalen)
{
    (void)name; (void)namelen; (void)data; (void)datalen;
}

void XSetIOErrorExitHandler(Display *d, XIOErrorExitHandler handler,
                            void *user_data)
{
    (void)d; (void)handler; (void)user_data;
}

char *Xpermalloc(unsigned int size)
{
    return malloc(size ? size : 1);
}
