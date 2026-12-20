/* xext.c — a libXext facade over the Wayland Xlib shim.
 *
 * Installed as libXext.so.6.  libXext carries a grab-bag: the extutil
 * machinery every other client extension library (libXi, libXtst, libXv, ...)
 * builds on, and a set of extensions (SHAPE, MIT-SHM, Sync, ...).  We shadow
 * the host's library so GDK's SHM/Sync calls reach the shim, but XShape is left
 * undefined here on purpose: it then resolves to the shim's own libX11
 * (src/xlib/xshape.c), which is where SHAPE lives for this project.
 *
 * extutil must be faithful -- libXi and libXtst use it to find their display
 * and would refuse to run (XMissingExtension) if it returned NULL.
 */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include "mw_event.h"
#include <stdatomic.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xext.h>
#pragma GCC visibility pop
/* extutil.h wants Xlib's private xEvent/xError types for hook signatures; we
 * never use those hooks, so incomplete types are enough. */
typedef struct _MwXextEvent xEvent;
typedef struct _MwXextError xError;
#pragma GCC visibility push(default)
#include <X11/extensions/extutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/dpms.h>
#include <X11/extensions/Xdbe.h>
#include <X11/extensions/MITMisc.h>
#include <X11/extensions/security.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/multibuf.h>
#include <X11/extensions/Xag.h>
#include <X11/extensions/Xcup.h>
#include <X11/extensions/XEVI.h>
#include <X11/extensions/XLbx.h>
#include <X11/extensions/Xge.h>
#include <X11/extensions/xtestext1.h>
#pragma GCC visibility pop

#include "mw_ext.h"
#pragma GCC visibility push(default)
#include <X11/Xauth.h>
#pragma GCC visibility pop

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Shim helper (src/xlib/xsync.c): allocate a counter id. */
extern int (*XESetCloseDisplay(Display *, int, int (*)(Display *, XExtCodes *)))(Display *, XExtCodes *);

/* --------------------------------------------------------------- extutil */

XExtensionInfo *_Nullable XextCreateExtension(void)
{ return calloc(1, sizeof(XExtensionInfo)); }

void XextDestroyExtension(XExtensionInfo *info)
{
    if (!info) return;
    XExtDisplayInfo *__single i = ((XExtDisplayInfo *__single)(info->head));
    while (i) { XExtDisplayInfo *__single n = ((XExtDisplayInfo *__single)(i->next)); free(i); i = n; }
    free(info);
}

XExtDisplayInfo *_Nullable XextAddDisplay(XExtensionInfo *_Nullable extinfo, Display *dpy,
                                _Xconst char *ext_name, XExtensionHooks *hooks,
                                int nevents, XPointer data)
{
    (void)nevents;
    if (!extinfo) return NULL;
    XExtCodes *__single codes = ((XExtCodes *__single)(XInitExtension(dpy, ext_name)));
    if (!codes) return NULL;
    /* The extension frees its per-display data from close_display (which
     * normally calls XextRemoveDisplay); XCloseDisplay has to run it. */
    if (hooks && hooks->close_display)
        XESetCloseDisplay(dpy, codes->extension, hooks->close_display);
    XExtDisplayInfo *__single info = ((XExtDisplayInfo *__single)(calloc(1, sizeof *info)));
    if (!info) return NULL;              /* codes belong to Xlib */
    info->display = dpy;
    info->codes = codes;
    info->data = data;
    info->next = extinfo->head;
    extinfo->head = info;
    extinfo->ndisplays++;
    return info;
}

int XextRemoveDisplay(XExtensionInfo *extinfo, Display *dpy)
{
    if (!extinfo) return 0;
    XExtDisplayInfo **__single pp = ((XExtDisplayInfo **__single)(&extinfo->head));
    while (*pp) {
        if ((*pp)->display == dpy) {
            XExtDisplayInfo *__single dead = ((XExtDisplayInfo *__single)(*pp));
            *pp = dead->next;
            free(dead);
            extinfo->ndisplays--;
            return 1;
        }
        pp = &(*pp)->next;
    }
    return 0;
}

XExtDisplayInfo *_Nullable XextFindDisplay(XExtensionInfo *_Nullable extinfo, Display *dpy)
{
    if (!extinfo) return NULL;
    for (XExtDisplayInfo *__single i = ((XExtDisplayInfo *__single)(extinfo->head)); i; i = i->next)
        if (i->display == dpy) return i;
    return NULL;
}

/* As libXext: an extension library reports a missing extension through a
 * replaceable handler, by default a message on stderr. */
static int default_extension_error(Display *dpy, _Xconst char *ext_name,
                                   _Xconst char *reason)
{
    fprintf(stderr, "Xlib:  extension \"%s\" %s on display \"%s\".\n",
            ext_name, reason, dpy ? XDisplayString(dpy) : "");
    return 0;
}

static _Atomic(XextErrorHandler) extension_error = default_extension_error;

XextErrorHandler XSetExtensionErrorHandler(XextErrorHandler _Nullable handler)
{
    XextErrorHandler next = handler ? handler : default_extension_error;
    return atomic_exchange_explicit(&extension_error, next, memory_order_acq_rel);
}

int XMissingExtension(Display *dpy, _Xconst char *ext_name)
{
    XextErrorHandler fn = atomic_load_explicit(&extension_error, memory_order_acquire);
    return fn(dpy, ext_name ? ext_name : X_EXTENSION_UNKNOWN,
              X_EXTENSION_MISSING);
}

/* ---------------------------------------------------------------- SHAPE */

/* The shape itself is window state in libX11 (src/xlib/xshape.c). */
Bool XShapeQueryExtension(Display *dpy, int *event_base, int *error_base)
{
    int major;
    return XQueryExtension(dpy, SHAPENAME, &major, event_base, error_base);
}

Status XShapeQueryVersion(Display *dpy, int *major, int *minor)
{
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 1;
    return 1;
}

void XShapeCombineRectangles(Display *dpy, Window dest, int kind, int x_off,
                             int y_off,
                             XRectangle *__counted_by(n_rects) _Nullable rects,
                             int n_rects, int op, int ordering)
{ mw_shape_combine_rectangles(dpy, dest, kind, x_off, y_off, rects, n_rects, op, ordering); }

void XShapeCombineMask(Display *dpy, Window dest, int kind, int x_off, int y_off,
                       Pixmap src, int op)
{ mw_shape_combine_mask(dpy, dest, kind, x_off, y_off, src, op); }

void XShapeCombineRegion(Display *dpy, Window dest, int kind, int x_off,
                         int y_off, Region r, int op)
{
    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    int n = mw_region_rectangles(r, &rects);
    if (n < 0) return;
    mw_shape_combine_rectangles(dpy, dest, kind, x_off, y_off, rects, n, op, 0);
    free(rects);
}

void XShapeCombineShape(Display *dpy, Window dest, int kind, int x_off, int y_off,
                        Window src, int src_kind, int op)
{ mw_shape_combine_shape(dpy, dest, kind, x_off, y_off, src, src_kind, op); }

void XShapeOffsetShape(Display *dpy, Window dest, int kind, int x_off, int y_off)
{ mw_shape_offset_shape(dpy, dest, kind, x_off, y_off); }

Status XShapeQueryExtents(Display *dpy, Window w, Bool *bounding_shaped,
                          int *xbs, int *ybs, unsigned int *wbs,
                          unsigned int *hbs, Bool *clip_shaped,
                          int *xcs, int *ycs, unsigned int *wcs,
                          unsigned int *hcs)
{
    return mw_shape_query_extents(dpy, w, bounding_shaped, xbs, ybs, wbs, hbs,
                                  clip_shaped, xcs, ycs, wcs, hcs);
}

XRectangle *__counted_by(*count) _Nullable
XShapeGetRectangles(Display *dpy, Window w, int kind, int *count,
                                int *ordering)
{ return mw_shape_get_rectangles(dpy, w, kind, count, ordering); }

void XShapeSelectInput(Display *dpy, Window w, unsigned long mask)
{ mw_shape_select_input(dpy, w, mask); }

unsigned long XShapeInputSelected(Display *dpy, Window w)
{ return mw_shape_input_selected(dpy, w); }

/* ------------------------------------------------------------------ SHM */

/* The shim has no server: an XShmSegmentInfo is the client's own shared
 * segment.  "Attach" merely succeeds, and PutImage blits the caller's pixels. */
Bool XShmQueryExtension(Display *dpy) { (void)dpy; return True; }

Status XShmQueryVersion(Display *dpy, int *major, int *minor, Bool *pixmaps)
{
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 2;
    /* No shm pixmaps: GDK then always draws shared images with XShmPutImage,
     * which we service, instead of a server-side pixmap that would not track
     * the segment. */
    if (pixmaps) *pixmaps = False;
    return True;
}

/* MW_XSHM_EVENT_BASE / MW_XSYNC_* are imported from mw_ext.h. */
int XShmGetEventBase(Display *dpy) { (void)dpy; return MW_XSHM_EVENT_BASE; }

/* XImage.obdata is a public char* opaque slot; store a pointerless heap token
 * there and map it back to the caller's XShmSegmentInfo without casting the
 * pointerful segment structure through char*. */
struct XshmBinding {
    char *token;
    XShmSegmentInfo *info;
    struct XshmBinding *_Nullable next;
};
static struct XshmBinding *_Nullable xshm_bindings;

static char *_Nullable xshm_token_for(XShmSegmentInfo *si)
{
    for (struct XshmBinding *b = xshm_bindings; b; b = b->next)
        if (b->info == si) return b->token;
    char *__single tok = malloc(1);
    struct XshmBinding *__single b = ((struct XshmBinding *__single)calloc(1, sizeof *b));
    if (!tok || !b) { free(tok); free(b); return NULL; }
    b->token = tok;
    b->info = si;
    b->next = xshm_bindings;
    xshm_bindings = b;
    return tok;
}

static XShmSegmentInfo *_Nullable xshm_info_for(char *token)
{
    if (!token) return NULL;
    for (struct XshmBinding *b = xshm_bindings; b; b = b->next)
        if (b->token == token) return b->info;
    return NULL;
}

/* The image struct is Xlib's, but its pixels belong to the caller's shm
 * segment, so destruction must not free them (XDestroyImage would). */
static int xshm_destroy_image(XImage *image)
{
    free(image);
    return 1;
}

XImage *_Nullable XShmCreateImage(Display *dpy, Visual *visual, unsigned int depth,
                        int format, char *data, XShmSegmentInfo *shminfo,
                        unsigned int width, unsigned int height)
{
    XImage *__single image = ((XImage *__single)(XCreateImage(dpy, visual, depth, format, 0, data,
                                 width, height, 32, 0)));
    if (!image) return NULL;
    image->obdata = shminfo ? xshm_token_for(shminfo) : NULL;
    image->f.destroy_image = xshm_destroy_image;
    return image;
}

Bool XShmAttach(Display *dpy, XShmSegmentInfo *shminfo)
{
    (void)dpy; (void)shminfo;
    return True;
}

Bool XShmDetach(Display *dpy, XShmSegmentInfo *shminfo)
{
    (void)dpy; (void)shminfo;
    return True;
}

Bool XShmPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
                  int src_x, int src_y, int dest_x, int dest_y,
                  unsigned int width, unsigned int height, Bool send_event)
{
    if (!image) return False;
    (void)XPutImage(dpy, d, gc, image, src_x, src_y, dest_x, dest_y,
                    width, height);
    /* With send_event the client waits for ShmCompletion before it reuses
     * the segment (SDL, video players): without it they waited forever. */
    if (send_event) {
        XShmCompletionEvent ce;
        memset(&ce, 0, sizeof ce);
        ce.type = MW_XSHM_EVENT_BASE + ShmCompletion;
        ce.display = dpy;
        ce.drawable = d;
        ce.major_code = 143;                /* MIT-SHM major opcode */
        ce.minor_code = 3;                  /* X_ShmPutImage */
        XShmSegmentInfo *__single _Nullable si =
            image ? xshm_info_for(image->obdata) : NULL;
        ce.shmseg = si ? si->shmseg : 0;
        ce.offset = 0;
        mw_queue_event(dpy, mw_event_from_member(&ce));
    }
    return True;
}

Bool XShmGetImage(Display *dpy, Drawable d, XImage *_Nullable image,
                  int x, int y, unsigned long plane_mask)
{
    if (!dpy || !image || !image->data || image->width <= 0 || image->height <= 0 ||
        image->bytes_per_line <= 0)
        return False;
    XImage *__single _Nullable src_raw =
        XGetImage(dpy, d, x, y, (unsigned)image->width,
                  (unsigned)image->height, plane_mask, ZPixmap);
    if (!src_raw) return False;
    XImage *__single src = src_raw;
    if (!src->data || src->bytes_per_line <= 0) {
        XDestroyImage(src);
        return False;
    }
    size_t row_bytes = (size_t)(image->bytes_per_line < src->bytes_per_line
                                ? image->bytes_per_line : src->bytes_per_line);
    size_t dbpl = (size_t)image->bytes_per_line, sbpl = (size_t)src->bytes_per_line;
    if ((size_t)image->height > SIZE_MAX / dbpl ||
        (size_t)image->height > SIZE_MAX / sbpl) return False;
    unsigned char *__bidi_indexable idst =
        mw_xlib_bytes_mut(image->data, dbpl * (size_t)image->height);
    const unsigned char *__bidi_indexable isrc =
        mw_xlib_text_bytes(src->data, sbpl * (size_t)image->height);
    for (int row = 0; row < image->height; row++) {
        size_t doff = (size_t)row * dbpl;
        size_t soff = (size_t)row * sbpl;
        _Slice(unsigned char, dslice, idst, doff, row_bytes);
        _Slice(const unsigned char, sslice, isrc, soff, row_bytes);
        (void)dslice_n;
        (void)sslice_n;
        memcpy(dslice, sslice, row_bytes);
    }
    XDestroyImage(src);
    return True;
}

Pixmap XShmCreatePixmap(Display *dpy, Drawable d, char *data,
                        XShmSegmentInfo *shminfo, unsigned int width,
                        unsigned int height, unsigned int depth)
{
    (void)data; (void)shminfo;
    return XCreatePixmap(dpy, d, width, height, depth);
}

int XShmPixmapFormat(Display *dpy) { (void)dpy; return ZPixmap; }

/* ----------------------------------------------------------------- Sync */

Status XSyncQueryExtension(Display *dpy, int *event_base, int *error_base)
{
    (void)dpy;
    if (event_base) *event_base = MW_XSYNC_EVENT_BASE;
    if (error_base) *error_base = MW_XSYNC_ERROR_BASE;
    return 1;
}

Status XSyncInitialize(Display *dpy, int *major, int *minor)
{
    (void)dpy;
    if (major) *major = 3;
    if (minor) *minor = 1;
    return 1;
}

void XSyncIntToValue(XSyncValue *pv, int i)
{
    pv->hi = i < 0 ? -1 : 0;
    pv->lo = (unsigned int)i;
}

void XSyncIntsToValue(XSyncValue *pv, unsigned int l, int h)
{
    pv->lo = l;
    pv->hi = h;
}

Bool XSyncValueGreaterThan(XSyncValue a, XSyncValue b)
{ return a.hi > b.hi || (a.hi == b.hi && a.lo > b.lo); }
Bool XSyncValueLessThan(XSyncValue a, XSyncValue b)
{ return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo); }
Bool XSyncValueGreaterOrEqual(XSyncValue a, XSyncValue b)
{ return a.hi > b.hi || (a.hi == b.hi && a.lo >= b.lo); }
Bool XSyncValueLessOrEqual(XSyncValue a, XSyncValue b)
{ return a.hi < b.hi || (a.hi == b.hi && a.lo <= b.lo); }
Bool XSyncValueEqual(XSyncValue a, XSyncValue b)
{ return a.hi == b.hi && a.lo == b.lo; }
Bool XSyncValueIsNegative(XSyncValue v) { return v.hi < 0; }
Bool XSyncValueIsZero(XSyncValue a) { return a.hi == 0 && a.lo == 0; }
Bool XSyncValueIsPositive(XSyncValue v) { return v.hi >= 0; }
unsigned int XSyncValueLow32(XSyncValue v) { return v.lo; }
int XSyncValueHigh32(XSyncValue v) { return v.hi; }

/* 64-bit two's-complement arithmetic; overflow is signed overflow, as in
 * libXext's macros. */
static long long sync_ll(XSyncValue v)
{ return (long long)(((unsigned long long)(unsigned)v.hi << 32) | (unsigned)v.lo); }

static void sync_set(XSyncValue *r, unsigned long long v)
{
    r->lo = (unsigned int)v;
    r->hi = (int)(unsigned int)(v >> 32);
}

void XSyncValueAdd(XSyncValue *r, XSyncValue a, XSyncValue b, int *overflow)
{
    long long res;
    int o = __builtin_add_overflow(sync_ll(a), sync_ll(b), &res);
    sync_set(r, (unsigned long long)res);
    if (overflow) *overflow = o;
}

void XSyncValueSubtract(XSyncValue *r, XSyncValue a, XSyncValue b, int *overflow)
{
    long long res;
    int o = __builtin_sub_overflow(sync_ll(a), sync_ll(b), &res);
    sync_set(r, (unsigned long long)res);
    if (overflow) *overflow = o;
}

void XSyncMaxValue(XSyncValue *pv) { pv->hi = 0x7fffffff; pv->lo = 0xffffffffu; }
void XSyncMinValue(XSyncValue *pv) { pv->hi = (int)0x80000000; pv->lo = 0; }

typedef struct MwSyncCounter {
    Display              *_Nullable dpy;
    XSyncCounter          id;
    XSyncValue            val;
    struct MwSyncCounter *_Nullable next;
} MwSyncCounter;

typedef struct MwSyncAlarm {
    Display             *_Nullable dpy;
    XSyncAlarm           id;
    XSyncAlarmAttributes attr;
    struct MwSyncAlarm  *_Nullable next;
} MwSyncAlarm;

typedef struct MwSyncFence {
    Display            *_Nullable dpy;
    XSyncFence          id;
    Bool                triggered;
    struct MwSyncFence *_Nullable next;
} MwSyncFence;

typedef struct MwSyncDpyHook {
    Display              *_Nullable dpy;
    struct MwSyncDpyHook *_Nullable next;
} MwSyncDpyHook;

static pthread_mutex_t sync_lock = PTHREAD_MUTEX_INITIALIZER;
static MwSyncCounter  *_Nullable sync_counters;
static MwSyncAlarm    *_Nullable sync_alarms;
static MwSyncFence    *_Nullable sync_fences;
static MwSyncDpyHook  *_Nullable sync_hooks;

static int sync_close_display(Display *dpy, XExtCodes *codes)
{
    (void)codes;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *_Nullable *pp = &sync_counters; *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncCounter *c = *pp; *pp = c->next; free(c);
        } else pp = &(*pp)->next;
    }
    for (MwSyncAlarm *_Nullable *pp = &sync_alarms; *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncAlarm *a = *pp; *pp = a->next; free(a);
        } else pp = &(*pp)->next;
    }
    for (MwSyncFence *_Nullable *pp = &sync_fences; *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncFence *f = *pp; *pp = f->next; free(f);
        } else pp = &(*pp)->next;
    }
    for (MwSyncDpyHook *_Nullable *pp = &sync_hooks; *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncDpyHook *h = *pp; *pp = h->next; free(h);
        } else pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&sync_lock);
    return 0;
}

static void sync_ensure_close_hook(Display *dpy)
{
    if (!dpy) return;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncDpyHook *__single h = ((MwSyncDpyHook *__single)(sync_hooks)); h; h = h->next) {
        if (h->dpy == dpy) { pthread_mutex_unlock(&sync_lock); return; }
    }
    MwSyncDpyHook *__single h = ((MwSyncDpyHook *__single)(calloc(1, sizeof *h)));
    if (!h) { pthread_mutex_unlock(&sync_lock); return; }
    h->dpy = dpy;
    h->next = sync_hooks;
    sync_hooks = h;
    pthread_mutex_unlock(&sync_lock);
    XExtCodes *__single ec = ((XExtCodes *__single)(XAddExtension(dpy)));
    if (ec) XESetCloseDisplay(dpy, ec->extension, sync_close_display);
}

XSyncCounter XSyncCreateCounter(Display *dpy, XSyncValue value)
{
    sync_ensure_close_hook(dpy);
    MwSyncCounter *__single c = ((MwSyncCounter *__single)(calloc(1, sizeof *c)));
    if (!c) return None;
    c->dpy = dpy;
    c->id = (XSyncCounter)mw_xsync_new_counter(dpy);
    c->val = value;
    pthread_mutex_lock(&sync_lock);
    c->next = sync_counters;
    sync_counters = c;
    pthread_mutex_unlock(&sync_lock);
    return c->id;
}

Status XSyncSetCounter(Display *dpy, XSyncCounter counter, XSyncValue value)
{
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *c = sync_counters; c; c = c->next)
        if (c->dpy == dpy && c->id == counter) { c->val = value; break; }
    pthread_mutex_unlock(&sync_lock);
    return 1;
}

Status XSyncChangeCounter(Display *dpy, XSyncCounter counter, XSyncValue value)
{
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *c = sync_counters; c; c = c->next) {
        if (c->dpy == dpy && c->id == counter) {
            Bool ov = False;
            XSyncValueAdd(&c->val, c->val, value, &ov);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
}

Status XSyncDestroyCounter(Display *dpy, XSyncCounter counter)
{
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *_Nullable *pp = &sync_counters; *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == counter) {
            MwSyncCounter *c = *pp;
            *pp = c->next;
            free(c);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
}

Status XSyncQueryCounter(Display *dpy, XSyncCounter counter, XSyncValue *value)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *c = sync_counters; c; c = c->next) {
        if (c->dpy == dpy && c->id == counter) {
            if (value) *value = c->val;
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    if (!ok && value) XSyncIntToValue(value, 0);
    return ok;
}

Status XSyncAwait(Display *dpy, XSyncWaitCondition *list, int n)
{ (void)dpy; (void)list; (void)n; return 1; }

struct XsyncSystemIdCache {
    Display *_Nullable dpy;
    XSyncCounter ids[10];
    struct XsyncSystemIdCache *_Nullable next;
};
static struct XsyncSystemIdCache *_Nullable xsync_system_ids;
static char xsync_name_dev9[] = "DEVICEIDLETIME 9";
static char xsync_name_dev8[] = "DEVICEIDLETIME 8";
static char xsync_name_dev7[] = "DEVICEIDLETIME 7";
static char xsync_name_dev6[] = "DEVICEIDLETIME 6";
static char xsync_name_dev5[] = "DEVICEIDLETIME 5";
static char xsync_name_dev4[] = "DEVICEIDLETIME 4";
static char xsync_name_dev3[] = "DEVICEIDLETIME 3";
static char xsync_name_dev2[] = "DEVICEIDLETIME 2";
static char *xsync_device_names[8] = {
    xsync_name_dev9, xsync_name_dev8, xsync_name_dev7, xsync_name_dev6,
    xsync_name_dev5, xsync_name_dev4, xsync_name_dev3, xsync_name_dev2
};
static char xsync_name_idle[] = "IDLETIME";
static char xsync_name_server[] = "SERVERTIME";

XSyncSystemCounter *_Nullable XSyncListSystemCounters(Display *dpy, int *_Nullable n)
{
    (void)dpy;
    if (n) *n = 0;
    if (!dpy) return NULL;
    struct XsyncSystemIdCache *cache = NULL;
    for (struct XsyncSystemIdCache *c = xsync_system_ids; c; c = c->next)
        if (c->dpy == dpy) { cache = c; break; }
    if (!cache) {
        cache = calloc(1, sizeof *cache);
        if (!cache) return NULL;
        cache->dpy = dpy;
        for (int i = 0; i < 10; i++) {
            XSyncValue v;
            XSyncIntToValue(&v, 0);
            cache->ids[i] = XSyncCreateCounter(dpy, v);
        }
        cache->next = xsync_system_ids;
        xsync_system_ids = cache;
    }
    XSyncSystemCounter *__bidi_indexable list =
        calloc(10, sizeof *list);
    if (!list) return NULL;
    XSyncValue res;
    XSyncIntsToValue(&res, 4, 0);
    for (int i = 0; i < 10; i++) {
        list[i].name = i < 8 ? xsync_device_names[i] :
                       i == 8 ? xsync_name_idle : xsync_name_server;
        list[i].counter = cache->ids[i];
        list[i].resolution = res;
    }
    if (n) *n = 10;
    return list;
}
void XSyncFreeSystemCounterList(XSyncSystemCounter *list)
{
    free(list);
}

XSyncAlarm XSyncCreateAlarm(Display *dpy, unsigned long mask,
                            XSyncAlarmAttributes *attr)
{
    sync_ensure_close_hook(dpy);
    MwSyncAlarm *__single a = ((MwSyncAlarm *__single)(calloc(1, sizeof *a)));
    if (!a) return None;
    a->dpy = dpy;
    a->id = (XSyncAlarm)mw_xsync_new_counter(dpy);
    a->attr.trigger.counter = None;
    a->attr.trigger.value_type = XSyncAbsolute;
    XSyncIntToValue(&a->attr.trigger.wait_value, 0);
    a->attr.trigger.test_type = XSyncPositiveComparison;
    XSyncIntToValue(&a->attr.delta, 1);
    a->attr.events = True;
    if (attr) {
        if (mask & XSyncCACounter)   a->attr.trigger.counter = attr->trigger.counter;
        if (mask & XSyncCAValueType) a->attr.trigger.value_type = attr->trigger.value_type;
        if (mask & XSyncCAValue)     a->attr.trigger.wait_value = attr->trigger.wait_value;
        if (mask & XSyncCATestType)  a->attr.trigger.test_type = attr->trigger.test_type;
        if (mask & XSyncCADelta)     a->attr.delta = attr->delta;
        if (mask & XSyncCAEvents)    a->attr.events = attr->events;
    }
    a->attr.state = XSyncAlarmActive;
    pthread_mutex_lock(&sync_lock);
    a->next = sync_alarms;
    sync_alarms = a;
    pthread_mutex_unlock(&sync_lock);
    return a->id;
}

Status XSyncDestroyAlarm(Display *dpy, XSyncAlarm alarm)
{
    pthread_mutex_lock(&sync_lock);
    for (MwSyncAlarm *_Nullable *pp = &sync_alarms; *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == alarm) {
            MwSyncAlarm *a = *pp;
            *pp = a->next;
            free(a);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
}

Status XSyncQueryAlarm(Display *dpy, XSyncAlarm alarm, XSyncAlarmAttributes *attr)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncAlarm *__single a = ((MwSyncAlarm *__single)(sync_alarms)); a; a = a->next) {
        if (a->dpy == dpy && a->id == alarm) {
            if (attr) *attr = a->attr;
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
}

Status XSyncChangeAlarm(Display *dpy, XSyncAlarm alarm, unsigned long mask,
                        XSyncAlarmAttributes *attr)
{
    if (!attr) return 1;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncAlarm *__single a = ((MwSyncAlarm *__single)(sync_alarms)); a; a = a->next) {
        if (a->dpy == dpy && a->id == alarm) {
            if (mask & XSyncCACounter)   a->attr.trigger.counter = attr->trigger.counter;
            if (mask & XSyncCAValueType) a->attr.trigger.value_type = attr->trigger.value_type;
            if (mask & XSyncCAValue)     a->attr.trigger.wait_value = attr->trigger.wait_value;
            if (mask & XSyncCATestType)  a->attr.trigger.test_type = attr->trigger.test_type;
            if (mask & XSyncCADelta)     a->attr.delta = attr->delta;
            if (mask & XSyncCAEvents)    a->attr.events = attr->events;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
}

/* ----------------------------------------------------------------- DPMS */

/* libXext also carries DPMS.  The shim has no power management; report off. */
Status DPMSInfo(Display *dpy, unsigned short *power_level, unsigned char *state)
{
    (void)dpy; (void)power_level; (void)state;
    return 0;
}

Bool   DPMSQueryExtension(Display *dpy, int *e, int *r)
{ (void)dpy; (void)e; (void)r; return False; }
Status DPMSGetVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; (void)maj; (void)min; return 0; }
Bool   DPMSCapable(Display *dpy) { (void)dpy; return False; }
Status DPMSSetTimeouts(Display *dpy, unsigned short a, unsigned short b, unsigned short c)
{ (void)dpy; (void)a; (void)b; (void)c; return 0; }
Bool   DPMSGetTimeouts(Display *dpy, unsigned short *a, unsigned short *b, unsigned short *c)
{ (void)dpy; (void)a; (void)b; (void)c; return False; }
Status DPMSEnable(Display *dpy) { (void)dpy; return 0; }
Status DPMSDisable(Display *dpy) { (void)dpy; return 0; }
Status DPMSForceLevel(Display *dpy, unsigned short level) { (void)dpy; (void)level; return 0; }

/* ------------------------------------------------------- Xdbe / Xmbuf / misc */

/* Double buffering: back-buffer names are pixmaps associated with their
 * swap window; SwapBuffers copies the pixmap into the visible window. */
struct XdbeBuffer {
    Display *_Nullable dpy;
    XdbeBackBuffer id;
    Window window;
    Pixmap pixmap;
    struct XdbeBuffer *_Nullable next;
};
static struct XdbeBuffer *_Nullable xdbe_buffers;

Status XdbeQueryExtension(Display *dpy, int *major, int *minor)
{
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 0;
    return 1;
}

XdbeBackBuffer XdbeAllocateBackBufferName(Display *dpy, Window w, XdbeSwapAction a)
{
    (void)a;
    Window root = None;
    int x = 0, y = 0;
    unsigned int width = 0, height = 0, bw = 0, depth = 0;
    if (!XGetGeometry(dpy, w, &root, &x, &y, &width, &height, &bw, &depth))
        return None;
    Pixmap pm = XCreatePixmap(dpy, w, width, height, depth);
    if (pm == None) return None;
    struct XdbeBuffer *__single b =
        ((struct XdbeBuffer *__single)(calloc(1, sizeof *b)));
    if (!b) { XFreePixmap(dpy, pm); return None; }
    b->dpy = dpy;
    b->id = (XdbeBackBuffer)pm;
    b->window = w;
    b->pixmap = pm;
    b->next = xdbe_buffers;
    xdbe_buffers = b;
    return b->id;
}

Status XdbeDeallocateBackBufferName(Display *dpy, XdbeBackBuffer b)
{
    struct XdbeBuffer *_Nullable *pp = &xdbe_buffers;
    while (*pp) {
        struct XdbeBuffer *cur = *pp;
        if (cur->dpy == dpy && cur->id == b) {
            *pp = cur->next;
            XFreePixmap(dpy, cur->pixmap);
            free(cur);
            return 1;
        }
        pp = &cur->next;
    }
    return 0;
}

Status XdbeSwapBuffers(Display *dpy, XdbeSwapInfo *info, int n)
{
    if (!info || n <= 0) return 1;
    const unsigned char *__bidi_indexable raw =
        mw_xlib_text_bytes(info, (size_t)n * sizeof *info);
    for (int i = 0; i < n; i++) {
        XdbeSwapInfo sw;
        _Slice(const unsigned char, sp, raw, (size_t)i * sizeof sw, sizeof sw);
        (void)sp_n;
        memcpy(&sw, sp, sizeof sw);
        Window w = sw.swap_window;
        for (struct XdbeBuffer *b = xdbe_buffers; b; b = b->next) {
            if (b->dpy != dpy || b->window != w) continue;
            Window root = None;
            int x = 0, y = 0;
            unsigned int width = 0, height = 0, bw = 0, depth = 0;
            if (!XGetGeometry(dpy, w, &root, &x, &y, &width, &height, &bw, &depth))
                break;
            GC gc = XCreateGC(dpy, w, 0, NULL);
            if (gc) {
                XCopyArea(dpy, b->pixmap, w, gc, 0, 0, width, height, 0, 0);
                XFreeGC(dpy, gc);
            }
            break;
        }
    }
    return 1;
}

Status XdbeBeginIdiom(Display *dpy) { (void)dpy; return 1; }
Status XdbeEndIdiom(Display *dpy) { (void)dpy; return 1; }

XdbeScreenVisualInfo *_Nullable XdbeGetVisualInfo(Display *dpy, Drawable *screens, int *_Nullable n)
{
    if (!dpy || !screens || !n || *n <= 0) {
        if (n) *n = 0;
        return NULL;
    }
    int count = *n;
    int ntotal = 0;
    XVisualInfo vt;
    memset(&vt, 0, sizeof vt);
    XVisualInfo *vinfo = XGetVisualInfo(dpy, 0, &vt, &ntotal);
    XdbeScreenVisualInfo *__bidi_indexable out =
        calloc((size_t)count, sizeof *out);
    if (!out) { if (vinfo) XFree(vinfo); return NULL; }
    int total = 0;
    const unsigned char *__bidi_indexable sraw =
        mw_xlib_text_bytes(screens, (size_t)count * sizeof *screens);
    int default_screen = XDefaultScreen(dpy);
    int *__bidi_indexable screen_ids = calloc((size_t)count, sizeof *screen_ids);
    if (!screen_ids) { free(out); if (vinfo) XFree(vinfo); return NULL; }
    for (int i = 0; i < count; i++) {
        Drawable scr = None;
        _Slice(const unsigned char, sp, sraw, (size_t)i * sizeof scr, sizeof scr);
        (void)sp_n;
        memcpy(&scr, sp, sizeof scr);
        int screen = default_screen;
        Drawable root = XDefaultRootWindow(dpy);
        if (scr != root) {
            for (int s = 0; s < XScreenCount(dpy); s++) {
                if (XRootWindow(dpy, s) == scr) { screen = s; break; }
            }
        }
        screen_ids[i] = screen;
        for (int j = 0; vinfo && j < ntotal; j++)
            if (vinfo[j].screen == screen) total++;
    }
    XdbeVisualInfo *__bidi_indexable vis =
        calloc((size_t)(total ? total : 1), sizeof *vis);
    if (!vis) {
        free(screen_ids);
        free(out);
        if (vinfo) XFree(vinfo);
        return NULL;
    }
    int at = 0;
    for (int i = 0; i < count; i++) {
        out[i].visinfo = vis + at;
        for (int j = 0; vinfo && j < ntotal; j++) {
            if (vinfo[j].screen != screen_ids[i]) continue;
            vis[at].visual = vinfo[j].visualid;
            vis[at].depth = vinfo[j].depth;
            vis[at].perflevel = 0;
            at++;
            out[i].count++;
        }
    }
    free(screen_ids);
    if (vinfo) XFree(vinfo);
    return out;
}
void XdbeFreeVisualInfo(XdbeScreenVisualInfo *v)
{
    if (!v) return;
    /* All per-screen visual arrays live in one contiguous allocation whose
     * base is v[0].visinfo, so freeing it releases every screen's visuals. */
    free(v->visinfo);
    free(v);
}

XdbeBackBufferAttributes *_Nullable XdbeGetBackBufferAttributes(Display *dpy, XdbeBackBuffer b)
{
    Window found = None;
    for (struct XdbeBuffer *cur = xdbe_buffers; cur; cur = cur->next)
        if (cur->dpy == dpy && cur->id == b) { found = cur->window; break; }
    XdbeBackBufferAttributes *__single a =
        ((XdbeBackBufferAttributes *__single)(calloc(1, sizeof *a)));
    if (!a) return NULL;
    a->window = found;
    return a;
}

/* Multi-buffering: the extension is absent. */
Bool XmbufQueryExtension(Display *dpy, int *e, int *r)
{ (void)dpy; if (e) *e = 0; if (r) *r = 0; return False; }
Status XmbufGetVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return 0; }
int XmbufCreateBuffers(Display *dpy, Window w, int count, int update_action,
                       int update_hint,
                       Multibuffer *__counted_by(count) buffers)
{ (void)dpy; (void)w; (void)count; (void)update_action; (void)update_hint; (void)buffers; return 0; }
void XmbufDestroyBuffers(Display *dpy, Window w) { (void)dpy; (void)w; }
void XmbufDisplayBuffers(Display *dpy, int count, Multibuffer *buffers,
                         int min_delay, int max_delay)
{ (void)dpy; (void)count; (void)buffers; (void)min_delay; (void)max_delay; }
Status XmbufGetWindowAttributes(Display *dpy, Window w, XmbufWindowAttributes *attr)
{ (void)dpy; (void)w; (void)attr; return 0; }
void XmbufChangeWindowAttributes(Display *dpy, Window w, unsigned long mask,
                                 XmbufSetWindowAttributes *attr)
{ (void)dpy; (void)w; (void)mask; (void)attr; }
Status XmbufGetBufferAttributes(Display *dpy, Multibuffer b, XmbufBufferAttributes *attr)
{ (void)dpy; (void)b; (void)attr; return 0; }
void XmbufChangeBufferAttributes(Display *dpy, Multibuffer b, unsigned long mask,
                                 XmbufSetBufferAttributes *attr)
{ (void)dpy; (void)b; (void)mask; (void)attr; }
Status XmbufGetScreenInfo(Display *dpy, Drawable d, int *nmono,
                          XmbufBufferInfo *_Nullable *mono, int *nstereo,
                          XmbufBufferInfo *_Nullable *stereo)
{
    (void)dpy; (void)d;
    if (nmono) *nmono = 0;
    if (mono) *mono = NULL;
    if (nstereo) *nstereo = 0;
    if (stereo) *stereo = NULL;
    return 0;
}
Window XmbufCreateStereoWindow(Display *dpy, Window parent, int x, int y,
                               unsigned int width, unsigned int height,
                               unsigned int border_width, int depth,
                               unsigned int class, Visual *visual,
                               unsigned long mask, XSetWindowAttributes *attr,
                               Multibuffer *left, Multibuffer *right)
{
    (void)dpy; (void)parent; (void)x; (void)y; (void)width; (void)height;
    (void)border_width; (void)depth; (void)class; (void)visual; (void)mask; (void)attr;
    if (left) *left = None;
    if (right) *right = None;
    return None;
}
void XmbufClearBufferArea(Display *dpy, Multibuffer b, int x, int y,
                          unsigned int width, unsigned int height, Bool exposures)
{ (void)dpy; (void)b; (void)x; (void)y; (void)width; (void)height; (void)exposures; }

/* MIT-SUNDRY-NONSTANDARD and XSecurity. */
Bool   XMITMiscQueryExtension(Display *dpy, int *e, int *r)
{ (void)dpy; (void)e; (void)r; return False; }
Status XMITMiscSetBugMode(Display *dpy, int on) { (void)dpy; (void)on; return 0; }
Bool   XMITMiscGetBugMode(Display *dpy) { (void)dpy; return False; }

Status XSecurityQueryExtension(Display *dpy, int *maj, int *min)
{
    (void)dpy;
    if (maj) *maj = 1;
    if (min) *min = 0;
    return 1;
}
Xauth *_Nullable XSecurityAllocXauth(void)
{
    return calloc(1, sizeof(Xauth));
}
Status XSecurityRevokeAuthorization(Display *dpy, XSecurityAuthorization id)
{ (void)dpy; (void)id; return 0; }
void   XSecurityFreeXauth(Xauth *a)
{
    if (!a) return;
    free(a->address);
    free(a->number);
    free(a->name);
    free(a->data);
    free(a);
}
Xauth *_Nullable XSecurityGenerateAuthorization(Display *dpy, Xauth *auth,
                                      unsigned long mask,
                                      XSecurityAuthorizationAttributes *attributes,
                                      XSecurityAuthorization *auth_id_return)
{
    (void)dpy; (void)auth; (void)mask; (void)attributes;
    if (auth_id_return) *auth_id_return = 0;
    return NULL;
}

/* In-process Sync fences. */
XSyncFence XSyncCreateFence(Display *dpy, Drawable d, Bool initially_triggered)
{
    (void)d;
    sync_ensure_close_hook(dpy);
    MwSyncFence *__single f = ((MwSyncFence *__single)(calloc(1, sizeof *f)));
    if (!f) return None;
    f->dpy = dpy;
    f->id = (XSyncFence)mw_xsync_new_counter(dpy);
    f->triggered = initially_triggered ? True : False;
    pthread_mutex_lock(&sync_lock);
    f->next = sync_fences;
    sync_fences = f;
    pthread_mutex_unlock(&sync_lock);
    return f->id;
}

Status XSyncDestroyFence(Display *dpy, XSyncFence fence)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *_Nullable *pp = &sync_fences; *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == fence) {
            MwSyncFence *f = *pp;
            *pp = f->next;
            free(f);
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
}

Status XSyncQueryFence(Display *dpy, XSyncFence fence, Bool *triggered)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *__single f = ((MwSyncFence *__single)(sync_fences)); f; f = f->next) {
        if (f->dpy == dpy && f->id == fence) {
            if (triggered) *triggered = f->triggered;
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    if (!ok && triggered) *triggered = False;
    return ok;
}

Status XSyncAwaitFence(Display *dpy, const XSyncFence *f, int n)
{ (void)dpy; (void)f; (void)n; return 1; }

Status XSyncTriggerFence(Display *dpy, XSyncFence fence)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *__single f = ((MwSyncFence *__single)(sync_fences)); f; f = f->next) {
        if (f->dpy == dpy && f->id == fence) { f->triggered = True; ok = 1; break; }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
}

Status XSyncResetFence(Display *dpy, XSyncFence fence)
{
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *__single f = ((MwSyncFence *__single)(sync_fences)); f; f = f->next) {
        if (f->dpy == dpy && f->id == fence) { f->triggered = False; ok = 1; break; }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
}
Status XSyncSetPriority(Display *dpy, XID id, int priority)
{ (void)dpy; (void)id; (void)priority; return 1; }
/* Every client has the default priority, 0. */
Status XSyncGetPriority(Display *dpy, XID id, int *priority)
{ (void)dpy; (void)id; if (priority) *priority = 0; return 1; }

/* -------------------------------------------- Generic Event Extension */

/* GenericEvents (XInput2) are delivered in-process; report GE exactly when
 * the extension table does, so the two queries agree. */
Bool XGEQueryExtension(Display *dpy, int *event_base, int *error_base)
{
    int major;
    return XQueryExtension(dpy, "Generic Event Extension", &major,
                           event_base, error_base);
}

Bool XGEQueryVersion(Display *dpy, int *major, int *minor)
{
    int ev, err;
    if (!XGEQueryExtension(dpy, &ev, &err)) return False;
    if (major) *major = 1;
    if (minor) *minor = 0;
    return True;
}

/* ------------------------------------- obsolete extensions, all absent */

/* Application groups, colormap utilisation, extended visual information, LBX
 * and the XTest-1 input synthesis predate any compositor: each reports its
 * extension missing and every request fails, as libXext does against a
 * server without them. */
Bool XagQueryVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; (void)maj; (void)min; return False; }
Status XagCreateEmbeddedApplicationGroup(Display *dpy, VisualID root_visual,
                                         Colormap cmap, unsigned long black,
                                         unsigned long white, XAppGroup *ret)
{
    (void)dpy; (void)root_visual; (void)cmap; (void)black; (void)white;
    if (ret) *ret = None;
    return 0;
}
Status XagCreateNonembeddedApplicationGroup(Display *dpy, XAppGroup *ret)
{ (void)dpy; if (ret) *ret = None; return 0; }
Status XagDestroyApplicationGroup(Display *dpy, XAppGroup group)
{ (void)dpy; (void)group; return 0; }
Status XagGetApplicationGroupAttributes(Display *dpy, XAppGroup group, ...)
{ (void)dpy; (void)group; return 0; }
Status XagQueryApplicationGroup(Display *dpy, XID resource_base, XAppGroup *ret)
{ (void)dpy; (void)resource_base; if (ret) *ret = None; return 0; }
Status XagCreateAssociation(Display *dpy, Window *window_ret, void *system_window)
{ (void)dpy; (void)system_window; if (window_ret) *window_ret = None; return 0; }
Status XagDestroyAssociation(Display *dpy, Window window)
{ (void)dpy; (void)window; return 0; }

Bool XcupQueryVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; (void)maj; (void)min; return False; }
Status XcupGetReservedColormapEntries(Display *dpy, int screen, XColor *_Nullable *colors,
                                      int *ncolors)
{ (void)dpy; (void)screen; if (colors) *colors = NULL; if (ncolors) *ncolors = 0; return 0; }
Status XcupStoreColors(Display *dpy, Colormap cmap, XColor *colors, int ncolors)
{ (void)dpy; (void)cmap; (void)colors; (void)ncolors; return 0; }

Bool XeviQueryExtension(Display *dpy) { (void)dpy; return False; }
Status XeviQueryVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; (void)maj; (void)min; return 0; }
Status XeviGetVisualInfo(Display *dpy, VisualID *query, int nquery,
                         ExtendedVisualInfo *_Nullable *info, int *ninfo)
{
    (void)dpy; (void)query; (void)nquery; (void)info; (void)ninfo;
    return 0;
}

Bool XLbxQueryExtension(Display *dpy, int *request, int *event_base, int *error_base)
{
    (void)dpy; (void)request; (void)event_base; (void)error_base;
    return False;
}
Bool XLbxQueryVersion(Display *dpy, int *maj, int *min)
{ (void)dpy; (void)maj; (void)min; return False; }
int XLbxGetEventBase(Display *dpy) { (void)dpy; return -1; }

/* XTest-1 (not XTEST): every call returns -1, "extension not present". */
MW_EXPORT int XTestInputActionType = 0;
MW_EXPORT int XTestFakeAckType = 1;
int XTestFakeInput(Display *dpy, char *actions, int size, int ack)
{ (void)dpy; (void)actions; (void)size; (void)ack; return -1; }
int XTestGetInput(Display *dpy, int handling) { (void)dpy; (void)handling; return -1; }
int XTestQueryInputSize(Display *dpy, unsigned long *size)
{ (void)dpy; if (size) *size = 0; return -1; }
int XTestPressKey(Display *dpy, int device, unsigned long delay,
                  unsigned int keycode, unsigned int action)
{ (void)dpy; (void)device; (void)delay; (void)keycode; (void)action; return -1; }
int XTestPressButton(Display *dpy, int device, unsigned long delay,
                     unsigned int button, unsigned int action)
{ (void)dpy; (void)device; (void)delay; (void)button; (void)action; return -1; }
int XTestMovePointer(Display *dpy, int device, unsigned long *delay, int *x,
                     int *y, unsigned int count)
{ (void)dpy; (void)device; (void)delay; (void)x; (void)y; (void)count; return -1; }
int XTestFlush(Display *dpy) { (void)dpy; return -1; }
int XTestStopInput(Display *dpy) { (void)dpy; return -1; }
int XTestReset(Display *dpy) { (void)dpy; return -1; }
