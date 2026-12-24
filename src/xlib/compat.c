/* compat.c — the long tail of Xlib entry points. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <ctype.h>

/* The XStandardColormap / XIconSize property adapters reinterpret raw
 * 32-bit property long arrays, so they stay in audited unsafe blocks. */
/* ----------------------------------------------------- selection input */

int XSelectInput(Display *d, Window w, long event_mask)
{ 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 0;
    if (MW_TRACE())
        fprintf(stderr, "MW: XSelectInput 0x%lx mask=0x%lx\n", w, event_mask);
    win->event_mask = event_mask;
    win->all_event_masks |= event_mask;
    return 1;
 }

int XSetNormalHints(Display *d, Window w, XSizeHints *hints)
{
    /* Real Xlib's obsolete XSetNormalHints writes the 15-long ICCCM
     * WM_NORMAL_HINTS format (no base size or gravity). */
    long prop[15];
    prop[0]  = hints->flags;
    prop[1]  = hints->x;            prop[2]  = hints->y;
    prop[3]  = hints->width;        prop[4]  = hints->height;
    prop[5]  = hints->min_width;    prop[6]  = hints->min_height;
    prop[7]  = hints->max_width;    prop[8]  = hints->max_height;
    prop[9]  = hints->width_inc;    prop[10] = hints->height_inc;
    prop[11] = hints->min_aspect.x; prop[12] = hints->min_aspect.y;
    prop[13] = hints->max_aspect.x; prop[14] = hints->max_aspect.y;
    XChangeProperty(d, w, XA_WM_NORMAL_HINTS, XA_WM_SIZE_HINTS, 32,
                    PropModeReplace, (const unsigned char *)prop, 15);
    return 1;
 }

void XSetRGBColormaps(Display *d, Window w, XStandardColormap *__counted_by_or_null(count) cmaps, int count,
                      Atom property)
{
    if (count < 0 || !cmaps) return;
    const unsigned char *__bidi_indexable bytes =
        mw_xlib_text_bytes(cmaps, (size_t)count * sizeof(XStandardColormap));
    XChangeProperty(d, w, property, XA_RGB_COLOR_MAP, 32, PropModeReplace,
                    bytes,
                    count * (int)(sizeof(XStandardColormap) / sizeof(long)));
}

Status XGetRGBColormaps(Display *d, Window w, XStandardColormap *_Nullable *cmaps,
                        int *count, Atom property)
{
    Atom at; int af; unsigned long ni, ba;
    unsigned char *__single _Nullable data = NULL;
    if (XGetWindowProperty(d, w, property, 0, 0x7fffffff, False, XA_RGB_COLOR_MAP,
                           &at, &af, &ni, &ba, &data) != Success || !data ||
        af != 32) {
        free(data);
        *cmaps = NULL; *count = 0; return 0;
    }
    size_t unit = sizeof(XStandardColormap) / sizeof(long);
    size_t n = (size_t)ni / unit;
    size_t nbytes = n * sizeof(XStandardColormap);
    if (n > SIZE_MAX / sizeof(XStandardColormap)) {
        free(data); *cmaps = NULL; *count = 0; return 0;
    }
    XStandardColormap *__single out = calloc(1, nbytes ? nbytes : 1);
    if (!out) { free(data); *cmaps = NULL; *count = 0; return 0; }
    if (nbytes) {
        const unsigned char *__bidi_indexable src =
            mw_xlib_text_bytes(data, nbytes);
        unsigned char *__bidi_indexable dst = mw_xlib_bytes_mut(out, nbytes);
        memcpy(dst, src, nbytes);
    }
    free(data);
    *cmaps = out;
    *count = (int)n;
    return 1;
}

/* Text property conversion reads/writes the raw NUL-separated XTextProperty
 * value blob and its caller-supplied string list pointers; keep these
 * conversions at an audited boundary. */
/* ------------------------------------------------------- text properties */

/* The STRING-encoding pair.  Unlike the Xmb... variants these take no
 * Display, so STRING is the only encoding they can recognise -- exactly the
 * limitation the reference implementation has.  xterm uses the pair to parse
 * text it has just read back off a property. */
Status XTextPropertyToStringList(XTextProperty *tp,
                                 char **__null_terminated _Nullable *list_rtrn,
                                 int *count_rtrn)
{
    if (!list_rtrn || !count_rtrn) return 0;
    /* Xorg leaves the caller's output arguments untouched when the
     * XTextProperty is not a valid STRING property. */
    if (!tp || tp->format != 8 || tp->encoding != XA_STRING)
        return 0;
    if (tp->nitems == 0) {
        *list_rtrn = NULL;
        *count_rtrn = 0;
        return 1;
    }
    if (!tp->value)
        return 0;
    *list_rtrn = NULL;
    *count_rtrn = 0;
    /* NUL-separated; the last string need not end in a NUL (libX11 counts
     * NULs + 1, so "foo" from XStoreName is one string, not none). */
    const unsigned char *__bidi_indexable val =
        mw_xlib_text_bytes(tp->value, tp->nitems);
    int count = 1;
    for (unsigned long i = 0; i < tp->nitems; i++)
        if (val[i] == 0) count++;
    char *_Nullable *__bidi_indexable v = calloc((size_t)count + 1, sizeof(char *));
    if (!v) return 0;
    int n = 0;
    unsigned long start = 0;
    for (unsigned long i = 0; i <= tp->nitems; i++) {
        if (i < tp->nitems && val[i] != 0) continue;
        size_t len = i - start;
        char *__single _Nullable s = malloc(len + 1);
        if (!s) {
            for (int j = 0; j < n; j++) free(v[j]);
            free(v);
            return 0;
        }
        unsigned char *__bidi_indexable sv = mw_xlib_bytes_mut(s, len + 1);
        _Slice(const unsigned char, src, val, start, len);
        (void)src_n;
        if (len) memcpy(sv, src, len);
        sv[len] = 0;
        v[n] = s;
        n++;
        start = i + 1;
    }
    v[n] = NULL;
    *list_rtrn = mw_xlib_strlist_nullable(&v[0]);
    *count_rtrn = n;
    /* Non-zero on success, as the reference implementation. */
    return 1;
}

Status XStringListToTextProperty(char *__null_terminated _Nullable *__counted_by(count) list,
                                 int count, XTextProperty *tp)
{
    size_t total = count > 0 ? (size_t)count - 1 : 0;
    for (int i = 0; i < count; i++) {
        const char *__null_terminated _Nullable s = list[i];
        if (s) total += strlen(s);
    }
    unsigned char *__bidi_indexable buf = calloc(total + 1, 1);
    if (!buf) return 0;
    size_t o = 0;
    for (int i = 0; i < count; i++) {
        const char *__null_terminated _Nullable s = list[i];
        if (s) {
            size_t n = strlen(s);
            if (n) memcpy(&buf[o], __null_terminated_to_indexable(s), n);
            o += n;
        }
        if (i + 1 < count) buf[o++] = 0;
    }
    tp->value = buf;
    tp->encoding = XA_STRING;
    tp->format = 8;
    tp->nitems = o;
    return 1;
 }

void XFreeStringList(char **__null_terminated _Nullable list)
{
    if (!list) return;
    for (char **__bidi_indexable p = __null_terminated_to_indexable(list); *p; p++) free(*p);
    free(list);
 }

void XmbSetWMProperties(Display *d, Window w,
                          _Xconst char *__null_terminated _Nullable window_name,
                          _Xconst char *__null_terminated _Nullable icon_name,
                          char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                          int argc, XSizeHints *normal_hints, XWMHints *wm_hints,
                          XClassHint *class_hints)
{ 
    if (window_name) {
        XTextProperty tp;
        tp.value = (unsigned char *)mw_abi_str(window_name);
        tp.encoding = XA_STRING; tp.format = 8;
        tp.nitems = strlen(window_name);
        XSetWMName(d, w, &tp);
    }
    XSetWMProperties(d, w, NULL, NULL, argv, argc, normal_hints, wm_hints, class_hints);
    if (icon_name) XSetIconName(d, w, icon_name);
 }

void Xutf8SetWMProperties(Display *d, Window w,
                            _Xconst char *__null_terminated _Nullable wn,
                            _Xconst char *__null_terminated _Nullable in,
                            char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                            int argc, XSizeHints *nh, XWMHints *wh, XClassHint *ch)
{  XmbSetWMProperties(d, w, wn, in, argv, argc, nh, wh, ch);  }

/* --------------------------------------------------------------- names */

Status XFetchName(Display *d, Window w, char *_Nullable *name)
{ 
    unsigned char *__single _Nullable data = mw_prop_get(d, w, XA_WM_NAME, AnyPropertyType, 0, NULL);
    if (!data) {
        *name = NULL; return 0;
    }
    *name = (char *)data;
    return 1;
 }

/* ----------------------------------------------------------- Xrm default */
/* Resource lookups cross XrmValue's untyped void *data field and the
 * display's unchecked xdefaults string; keep this adapter audited. */

/* As in libX11: an Xrm lookup of "program.name" / "Program.Name" in the
 * display's resource database, so loose bindings (*name) and wildcards
 * match, and the result stays valid (it is owned by the database).  The
 * program name is used without its directory.  The database is the shim's
 * own, built from RESOURCE_MANAGER, not dpy->db, which Xt installs and frees
 * itself. */
char *XGetDefault(Display *d, _Xconst char *prog, _Xconst char *name)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!prog || !name) return NULL;
    /* XrmSetDatabase installs the caller's database in the public display
     * slot; prefer it, as libX11 does, and fall back to the RESOURCE_MANAGER
     * snapshot when no database is installed. */
    XrmDatabase db = dp->db;
    if (!db) {
        if (!dp->defaults_db) {
            const char *__null_terminated ds = dp->xdefaults ?
                mw_xlib_cstr(dp->xdefaults) : "";
            dp->defaults_db = XrmGetStringDatabase(ds);
            if (!dp->defaults_db) return NULL;
        }
        db = dp->defaults_db;
    }
    if (!db) return NULL;
    const char *slash = strrchr(prog, '/');
    const char *base = slash ? slash + 1 : prog;
    XrmQuark names[3], classes[3];
    names[0] = XrmStringToQuark(base);
    names[1] = XrmStringToQuark(name);
    names[2] = NULLQUARK;
    classes[0] = XrmStringToQuark("Program");
    classes[1] = XrmStringToQuark("Name");
    classes[2] = NULLQUARK;
    XrmRepresentation type;
    XrmValue v;
    if (XrmQGetResource(db, names, classes, &type, &v) && v.addr)
        return v.addr;
    return NULL;
}

/* ------------------------------------------------------- keyboard/pointer */

int XChangeKeyboardControl(Display *d, unsigned long mask, XKeyboardControl *v)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (v && dp) {
        if (mask & KBKeyClickPercent) dp->key_click_percent = v->key_click_percent;
        if (mask & KBBellPercent)     dp->bell_percent = v->bell_percent;
        if (mask & KBBellPitch)       dp->bell_pitch = (unsigned int)v->bell_pitch;
        if (mask & KBBellDuration)    dp->bell_duration = (unsigned int)v->bell_duration;
        if (mask & KBLedMode)         dp->led_mode = v->led_mode;
        if (mask & KBLed) {
            if (v->led) dp->led_mask |= 1UL;
            else        dp->led_mask &= ~1UL;
        }
    }
    if ((mask & KBAutoRepeatMode) && v)
        mw_keyboard_set_autorepeat(d, v->auto_repeat_mode);
    return 1;
 }

int XGetKeyboardControl(Display *d, XKeyboardState *s)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!s) return 0;
    memset(s, 0, sizeof *s);
    if (dp) {
        s->key_click_percent = dp->key_click_percent;
        s->bell_percent = dp->bell_percent;
        s->bell_pitch = dp->bell_pitch;
        s->bell_duration = dp->bell_duration;
        s->led_mask = dp->led_mask;
    } else {
        s->bell_percent = 50;
        s->bell_pitch = 400;
        s->bell_duration = 100;
    }
    s->global_auto_repeat = mw_keyboard_autorepeat_mode(d);
    memset(s->auto_repeats, 0xff, sizeof s->auto_repeats);
    /* Keycodes 0..7 are invalid in core X, so the first repeat byte is clear. */
    s->auto_repeats[0] = 0;
    return 1;
 }

int XQueryKeymap(Display *d, char keys[32])
{ 
    (void)d;
    memset(keys, 0, 32);
    return 1;
 }

int XAutoRepeatOn(Display *d) {  mw_keyboard_set_autorepeat(d, AutoRepeatModeOn); return 1;  }
int XAutoRepeatOff(Display *d) {  mw_keyboard_set_autorepeat(d, AutoRepeatModeOff); return 1;  }

XTimeCoord *XGetMotionEvents(Display *d, Window w, Time start, Time stop,
                             int *nevents)
{ 
    (void)d; (void)w; (void)start; (void)stop;
    if (nevents) *nevents = 0;
    return NULL;
 }

int XQueryBestSize(Display *d, int class, Drawable dr, unsigned int width,
                   unsigned int height, unsigned int *w, unsigned int *h)
{
    (void)d; (void)dr;
    /* Xwayland's screen QueryBestSize rounds tile/stipple widths up to the
     * next power of two while at most 32 (observed fb/xwl sizing); larger
     * widths, all heights and cursor sizes are returned unchanged. */
    if ((class == TileShape || class == StippleShape) && width > 1 &&
        width <= 32) {
        unsigned int p = 1;
        while (p < width) p <<= 1;
        width = p;
    }
    if (w) *w = width;
    if (h) *h = height;
    return 1;
}

int XQueryBestTile(Display *d, Drawable dr, unsigned int width,
                   unsigned int height, unsigned int *w, unsigned int *h)
{  return XQueryBestSize(d, TileShape, dr, width, height, w, h);  }

int XQueryBestStipple(Display *d, Drawable dr, unsigned int width,
                      unsigned int height, unsigned int *w, unsigned int *h)
{  return XQueryBestSize(d, StippleShape, dr, width, height, w, h);  }

int XSetScreenSaver(Display *d, int timeout, int interval, int prefer_blank,
                    int allow_exposures)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp) {
        dp->saver_timeout = timeout;
        dp->saver_interval = interval;
        dp->saver_prefer = prefer_blank;
        dp->saver_allow = allow_exposures;
    }
    return 1;
}

int XGetScreenSaver(Display *d, int *timeout, int *interval, int *prefer_blank,
                    int *allow_exposures)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (timeout) *timeout = dp ? dp->saver_timeout : 0;
    if (interval) *interval = dp ? dp->saver_interval : 0;
    if (prefer_blank)
        *prefer_blank = dp ? dp->saver_prefer : PreferBlanking;
    if (allow_exposures)
        *allow_exposures = dp ? dp->saver_allow : AllowExposures;
    return 1;
 }

int XForceScreenSaver(Display *d, int mode) {  (void)d; (void)mode; return 1;  }
int XActivateScreenSaver(Display *d) {  (void)d; return 1;  }
int XResetScreenSaver(Display *d) {  (void)d; return 1;  }

int XNoOp(Display *d)
{
    if (d) {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        dp->request++;
        if (dp->serial < dp->request) dp->serial = dp->request;
    }
    return 1;
 }

int (*_Nullable XSetAfterFunction(Display *d, int (*proc)(Display *)))(Display *)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int (*_Nullable old)(Display *) = dp->after_fn;
    dp->after_fn = proc;
    return old;
}

int XAllocColorPlanes(Display *d, Colormap cmap, Bool contig,
                      unsigned long *__counted_by(ncolors) pixels,
                      int ncolors, int nreds, int ngreens, int nblues,
                      unsigned long *_Nullable rmask,
                      unsigned long *_Nullable gmask,
                      unsigned long *_Nullable bmask)
{ 
    (void)contig; (void)pixels; (void)ncolors;
    (void)nreds; (void)ngreens; (void)nblues;
    MwColormap *__single cm = ((MwColormap *__single)(mw_colormap(d, cmap)));
    int cls = MWD(d)->visual.class;
    if (cm) {
        Visual *__single _Nullable v = cm->visual;
        if (v) cls = v->class;
    }
    if (cls != PseudoColor && cls != DirectColor && cls != GrayScale)
        return 0;
    if (rmask) *rmask = 0x00ff0000;
    if (gmask) *gmask = 0x0000ff00;
    if (bmask) *bmask = 0x000000ff;
    return 1;
 }

int XStoreNamedColor(Display *d, Colormap cmap, _Xconst char *color,
                     unsigned long pixel, int flags)
{
    (void)color; (void)pixel; (void)flags;
    /* Read-only TrueColor colormap: real libX11 returns 0 and the server
     * reports BadAccess for StoreNamedColor. */
    mw_deliver_error(d, BadAccess, 90 /* X_StoreNamedColor */, 0, cmap, 0);
    return 0;
 }

XIconSize *XAllocIconSize(void) {  return calloc(1, sizeof(XIconSize));  }

int XSetIconSizes(Display *d, Window w, XIconSize *__counted_by_or_null(count) size_list, int count)
{
    if (count < 0 || (size_t)count > SIZE_MAX / (6 * sizeof(long)))
        return 0;
    /* XIconSize holds ints, but format-32 property data must be a long array,
     * so convert rather than passing the struct. */
    long *__bidi_indexable prop = NULL;
    if (count) {
        prop = malloc((size_t)count * 6 * sizeof(long));
        if (!prop) {
            mw_bad_alloc(d, 0);
            return 0;
        }
    }
    for (int i = 0; i < count && prop; i++) {
        const XIconSize *sz = &size_list[i];
        prop[(size_t)i * 6 + 0] = sz->min_width;
        prop[(size_t)i * 6 + 1] = sz->min_height;
        prop[(size_t)i * 6 + 2] = sz->max_width;
        prop[(size_t)i * 6 + 3] = sz->max_height;
        prop[(size_t)i * 6 + 4] = sz->width_inc;
        prop[(size_t)i * 6 + 5] = sz->height_inc;
    }
    const unsigned char *__bidi_indexable bytes = NULL;
    if (count && prop)
        bytes = mw_xlib_text_bytes(prop, (size_t)count * 6 * sizeof(long));
    int r = XChangeProperty(d, w, XA_WM_ICON_SIZE, XA_WM_ICON_SIZE, 32,
                            PropModeReplace, bytes, count * 6);
    free(prop);
    return r;
}

int XGetIconSizes(Display *d, Window w, XIconSize *_Nullable *size_list, int *count)
{
    unsigned long ni = 0;
    unsigned char *__single _Nullable data = mw_prop_get(d, w, XA_WM_ICON_SIZE, XA_WM_ICON_SIZE,
                                                        32, &ni);
    if (!data) { *size_list = NULL; *count = 0; return 0; }
    /* Property data comes back as a long array; XIconSize holds ints. */
    int n = (int)(ni / 6);
    if ((size_t)n > SIZE_MAX / sizeof(XIconSize)) {
        free(data); *size_list = NULL; *count = 0; return 0;
    }
    XIconSize *__bidi_indexable out = NULL;
    if (n) {
        out = malloc((size_t)n * sizeof(XIconSize));
        if (!out) { free(data); *size_list = NULL; *count = 0; return 0; }
    }
    if (ni && (size_t)ni > SIZE_MAX / sizeof(long)) {
        free(out); free(data); *size_list = NULL; *count = 0; return 0;
    }
    const long *__bidi_indexable p =
        ni ? mw_xlib_long_view(data, (size_t)ni) : NULL;
    for (int i = 0; i < n && p && out; i++) {
        const long *src = &p[(size_t)i * 6];
        out[i].min_width  = (int)src[0];
        out[i].min_height = (int)src[1];
        out[i].max_width  = (int)src[2];
        out[i].max_height = (int)src[3];
        out[i].width_inc  = (int)src[4];
        out[i].height_inc = (int)src[5];
    }
    free(data);
    *size_list = out;
    *count = n;
    return 1;
}

int XSetAccessControl(Display *d, int mode) {  (void)d; (void)mode; return 1;  }
int XAddHost(Display *d, XHostAddress *h) {  (void)d; (void)h; return 1;  }
int XRemoveHost(Display *d, XHostAddress *h) {  (void)d; (void)h; return 1;  }
int XEnableAccessControl(Display *d) {  (void)d; return 1;  }
int XDisableAccessControl(Display *d) {  (void)d; return 1;  }
XHostAddress *XListHosts(Display *d, int *nhosts, Bool *state)
{  (void)d; if (nhosts) *nhosts = 0; if (state) *state = False; return NULL;  }

int XAddToSaveSet(Display *d, Window w) {  (void)d; (void)w; return 1;  }
int XRemoveFromSaveSet(Display *d, Window w) {  (void)d; (void)w; return 1;  }
int XChangeSaveSet(Display *d, Window w, int mode) {  (void)d; (void)w; (void)mode; return 1;  }

unsigned long XAllPlanes(void) {  return ~0UL;  }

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
