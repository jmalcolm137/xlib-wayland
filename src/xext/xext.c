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

XExtensionInfo *XextCreateExtension(void)
{__unsafe { 
    return calloc(1, sizeof(XExtensionInfo));
 }}

void XextDestroyExtension(XExtensionInfo *info)
{__unsafe { 
    if (!info) return;
    XExtDisplayInfo *__single i = ((XExtDisplayInfo *__single)(info->head));
    while (i) { XExtDisplayInfo *__single n = ((XExtDisplayInfo *__single)(i->next)); free(i); i = n; }
    free(info);
 }}

XExtDisplayInfo *XextAddDisplay(XExtensionInfo *extinfo, Display *dpy,
                                _Xconst char *ext_name, XExtensionHooks *hooks,
                                int nevents, XPointer data)
{__unsafe { 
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
 }}

int XextRemoveDisplay(XExtensionInfo *extinfo, Display *dpy)
{__unsafe { 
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
 }}

XExtDisplayInfo *XextFindDisplay(XExtensionInfo *extinfo, Display *dpy)
{__unsafe { 
    if (!extinfo) return NULL;
    for (XExtDisplayInfo *__single i = ((XExtDisplayInfo *__single)(extinfo->head)); i; i = i->next)
        if (i->display == dpy) return i;
    return NULL;
 }}

/* As libXext: an extension library reports a missing extension through a
 * replaceable handler, by default a message on stderr. */
static int default_extension_error(Display *dpy, _Xconst char *ext_name,
                                   _Xconst char *reason)
{__unsafe { 
    fprintf(stderr, "Xlib:  extension \"%s\" %s on display \"%s\".\n",
            ext_name, reason, dpy ? DisplayString(dpy) : "");
    return 0;
 }}

static _Atomic(XextErrorHandler) extension_error = default_extension_error;

XextErrorHandler XSetExtensionErrorHandler(XextErrorHandler handler)
{__unsafe { 
    XextErrorHandler next = handler ? handler : default_extension_error;
    return atomic_exchange_explicit(&extension_error, next, memory_order_acq_rel);
 }}

int XMissingExtension(Display *dpy, _Xconst char *ext_name)
{__unsafe { 
    XextErrorHandler fn = atomic_load_explicit(&extension_error, memory_order_acquire);
    return fn(dpy, ext_name ? ext_name : X_EXTENSION_UNKNOWN,
              X_EXTENSION_MISSING);
 }}

/* ---------------------------------------------------------------- SHAPE */

/* The shape itself is window state in libX11 (src/xlib/xshape.c). */
Bool XShapeQueryExtension(Display *dpy, int *event_base, int *error_base)
{__unsafe { 
    int major;
    return XQueryExtension(dpy, SHAPENAME, &major, event_base, error_base);
 }}

Status XShapeQueryVersion(Display *dpy, int *major, int *minor)
{__unsafe { 
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 1;
    return 1;
 }}

void XShapeCombineRectangles(Display *dpy, Window dest, int kind, int x_off,
                             int y_off, XRectangle *rects, int n_rects,
                             int op, int ordering)
{__unsafe {  mw_shape_combine_rectangles(dpy, dest, kind, x_off, y_off, rects, n_rects, op, ordering);  }}

void XShapeCombineMask(Display *dpy, Window dest, int kind, int x_off, int y_off,
                       Pixmap src, int op)
{__unsafe {  mw_shape_combine_mask(dpy, dest, kind, x_off, y_off, src, op);  }}

void XShapeCombineRegion(Display *dpy, Window dest, int kind, int x_off,
                         int y_off, Region r, int op)
{__unsafe { 
    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    int n = mw_region_rectangles(r, &rects);
    if (n < 0) return;
    mw_shape_combine_rectangles(dpy, dest, kind, x_off, y_off, rects, n, op, 0);
    free(rects);
 }}

void XShapeCombineShape(Display *dpy, Window dest, int kind, int x_off, int y_off,
                        Window src, int src_kind, int op)
{__unsafe {  mw_shape_combine_shape(dpy, dest, kind, x_off, y_off, src, src_kind, op);  }}

void XShapeOffsetShape(Display *dpy, Window dest, int kind, int x_off, int y_off)
{__unsafe {  mw_shape_offset_shape(dpy, dest, kind, x_off, y_off);  }}

Status XShapeQueryExtents(Display *dpy, Window w, Bool *bounding_shaped,
                          int *xbs, int *ybs, unsigned int *wbs,
                          unsigned int *hbs, Bool *clip_shaped,
                          int *xcs, int *ycs, unsigned int *wcs,
                          unsigned int *hcs)
{__unsafe { 
    return mw_shape_query_extents(dpy, w, bounding_shaped, xbs, ybs, wbs, hbs,
                                  clip_shaped, xcs, ycs, wcs, hcs);
 }}

XRectangle *XShapeGetRectangles(Display *dpy, Window w, int kind, int *count,
                                int *ordering)
{__unsafe {  return mw_shape_get_rectangles(dpy, w, kind, count, ordering);  }}

void XShapeSelectInput(Display *dpy, Window w, unsigned long mask)
{__unsafe {  (void)dpy; (void)w; (void)mask;  }}

unsigned long XShapeInputSelected(Display *dpy, Window w)
{__unsafe {  (void)dpy; (void)w; return 0;  }}

/* ------------------------------------------------------------------ SHM */

/* The shim has no server: an XShmSegmentInfo is the client's own shared
 * segment.  "Attach" merely succeeds, and PutImage blits the caller's pixels. */
Bool XShmQueryExtension(Display *dpy) {__unsafe {  (void)dpy; return True;  }}

Status XShmQueryVersion(Display *dpy, int *major, int *minor, Bool *pixmaps)
{__unsafe { 
    (void)dpy;
    if (major) *major = 1;
    if (minor) *minor = 2;
    /* No shm pixmaps: GDK then always draws shared images with XShmPutImage,
     * which we service, instead of a server-side pixmap that would not track
     * the segment. */
    if (pixmaps) *pixmaps = False;
    return True;
 }}

/* MW_XSHM_EVENT_BASE / MW_XSYNC_* are imported from mw_ext.h. */
int XShmGetEventBase(Display *dpy) {__unsafe {  (void)dpy; return MW_XSHM_EVENT_BASE;  }}

/* The image struct is Xlib's, but its pixels belong to the caller's shm
 * segment, so destruction must not free them (XDestroyImage would). */
static int xshm_destroy_image(XImage *image)
{__unsafe { 
    free(image);
    return 1;
 }}

XImage *XShmCreateImage(Display *dpy, Visual *visual, unsigned int depth,
                        int format, char *data, XShmSegmentInfo *shminfo,
                        unsigned int width, unsigned int height)
{__unsafe { 
    XImage *__single image = ((XImage *__single)(XCreateImage(dpy, visual, depth, format, 0, data,
                                 width, height, 32, 0)));
    if (!image) return NULL;
    image->obdata = (char *)shminfo;          /* as libXext does */
    image->f.destroy_image = xshm_destroy_image;
    return image;
 }}

Bool XShmAttach(Display *dpy, XShmSegmentInfo *shminfo)
{__unsafe { 
    (void)dpy; (void)shminfo;
    return True;
 }}

Bool XShmDetach(Display *dpy, XShmSegmentInfo *shminfo)
{__unsafe { 
    (void)dpy; (void)shminfo;
    return True;
 }}

Bool XShmPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
                  int src_x, int src_y, int dest_x, int dest_y,
                  unsigned int width, unsigned int height, Bool send_event)
{__unsafe { 
    Bool ok = XPutImage(dpy, d, gc, image, src_x, src_y, dest_x, dest_y,
                        width, height);
    /* With send_event the client waits for ShmCompletion before it reuses
     * the segment (SDL, video players): without it they waited forever. */
    if (send_event) {
        XShmCompletionEvent ce;
        mw_memset(&ce, 0, sizeof ce);
        ce.type = MW_XSHM_EVENT_BASE + ShmCompletion;
        ce.display = dpy;
        ce.drawable = d;
        ce.major_code = 143;                /* MIT-SHM major opcode */
        ce.minor_code = 3;                  /* X_ShmPutImage */
        XShmSegmentInfo *__single si = ((XShmSegmentInfo *__single)(image ? (XShmSegmentInfo *)image->obdata : NULL));
        ce.shmseg = si ? si->shmseg : 0;
        ce.offset = 0;
        mw_queue_event(dpy, (XEvent *)&ce);
    }
    return ok;
 }}

Bool XShmGetImage(Display *dpy, Drawable d, XImage *image, int x, int y,
                  unsigned long plane_mask)
{__unsafe { 
    if (!dpy || !image || !image->data || image->width <= 0 || image->height <= 0 ||
        image->bytes_per_line <= 0)
        return False;
    XImage *__single src = ((XImage *__single)(XGetImage(dpy, d, x, y, (unsigned)image->width,
                            (unsigned)image->height, plane_mask, ZPixmap)));
    if (!src || !src->data || src->bytes_per_line <= 0) {
        if (src) XDestroyImage(src);
        return False;
    }
    size_t row_bytes = (size_t)(image->bytes_per_line < src->bytes_per_line
                                ? image->bytes_per_line : src->bytes_per_line);
    for (int row = 0; row < image->height; row++)
        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(image->data)) + ((size_t)row * (size_t)image->bytes_per_line)))),
               ((char *)mw_forge((( (char *__unsafe_indexable)(src->data)) + ((size_t)row * (size_t)src->bytes_per_line)))),
               row_bytes);
    XDestroyImage(src);
    return True;
 }}

Pixmap XShmCreatePixmap(Display *dpy, Drawable d, char *data,
                        XShmSegmentInfo *shminfo, unsigned int width,
                        unsigned int height, unsigned int depth)
{__unsafe { 
    (void)data; (void)shminfo;
    return XCreatePixmap(dpy, d, width, height, depth);
 }}

int XShmPixmapFormat(Display *dpy) {__unsafe {  (void)dpy; return ZPixmap;  }}

/* ----------------------------------------------------------------- Sync */

Status XSyncQueryExtension(Display *dpy, int *event_base, int *error_base)
{__unsafe { 
    (void)dpy;
    if (event_base) *event_base = MW_XSYNC_EVENT_BASE;
    if (error_base) *error_base = MW_XSYNC_ERROR_BASE;
    return 1;
 }}

Status XSyncInitialize(Display *dpy, int *major, int *minor)
{__unsafe { 
    (void)dpy;
    if (major) *major = 3;
    if (minor) *minor = 1;
    return 1;
 }}

void XSyncIntToValue(XSyncValue *pv, int i)
{__unsafe { 
    pv->hi = i < 0 ? -1 : 0;
    pv->lo = (unsigned int)i;
 }}

void XSyncIntsToValue(XSyncValue *pv, unsigned int l, int h)
{__unsafe { 
    pv->lo = l;
    pv->hi = h;
 }}

Bool XSyncValueGreaterThan(XSyncValue a, XSyncValue b)
{__unsafe {  return a.hi > b.hi || (a.hi == b.hi && a.lo > b.lo);  }}
Bool XSyncValueLessThan(XSyncValue a, XSyncValue b)
{__unsafe {  return a.hi < b.hi || (a.hi == b.hi && a.lo < b.lo);  }}
Bool XSyncValueGreaterOrEqual(XSyncValue a, XSyncValue b)
{__unsafe {  return a.hi > b.hi || (a.hi == b.hi && a.lo >= b.lo);  }}
Bool XSyncValueLessOrEqual(XSyncValue a, XSyncValue b)
{__unsafe {  return a.hi < b.hi || (a.hi == b.hi && a.lo <= b.lo);  }}
Bool XSyncValueEqual(XSyncValue a, XSyncValue b)
{__unsafe {  return a.hi == b.hi && a.lo == b.lo;  }}
Bool XSyncValueIsNegative(XSyncValue v) {__unsafe {  return v.hi < 0;  }}
Bool XSyncValueIsZero(XSyncValue a) {__unsafe {  return a.hi == 0 && a.lo == 0;  }}
Bool XSyncValueIsPositive(XSyncValue v) {__unsafe {  return v.hi >= 0;  }}
unsigned int XSyncValueLow32(XSyncValue v) {__unsafe {  return v.lo;  }}
int XSyncValueHigh32(XSyncValue v) {__unsafe {  return v.hi;  }}

/* 64-bit two's-complement arithmetic; overflow is signed overflow, as in
 * libXext's macros. */
static long long sync_ll(XSyncValue v)
{__unsafe {  return (long long)(((unsigned long long)(unsigned)v.hi << 32) | (unsigned)v.lo);  }}

static void sync_set(XSyncValue *r, unsigned long long v)
{__unsafe { 
    r->lo = (unsigned int)v;
    r->hi = (int)(unsigned int)(v >> 32);
 }}

void XSyncValueAdd(XSyncValue *r, XSyncValue a, XSyncValue b, int *overflow)
{__unsafe { 
    long long res;
    int o = __builtin_add_overflow(sync_ll(a), sync_ll(b), &res);
    sync_set(r, (unsigned long long)res);
    if (overflow) *overflow = o;
 }}

void XSyncValueSubtract(XSyncValue *r, XSyncValue a, XSyncValue b, int *overflow)
{__unsafe { 
    long long res;
    int o = __builtin_sub_overflow(sync_ll(a), sync_ll(b), &res);
    sync_set(r, (unsigned long long)res);
    if (overflow) *overflow = o;
 }}

void XSyncMaxValue(XSyncValue *pv) {__unsafe {  pv->hi = 0x7fffffff; pv->lo = 0xffffffffu;  }}
void XSyncMinValue(XSyncValue *pv) {__unsafe {  pv->hi = (int)0x80000000; pv->lo = 0;  }}

typedef struct MwSyncCounter {
    Display              *_Unchecked _Nullable dpy;
    XSyncCounter          id;
    XSyncValue            val;
    struct MwSyncCounter *_Unchecked _Nullable next;
} MwSyncCounter;

typedef struct MwSyncAlarm {
    Display             *_Unchecked _Nullable dpy;
    XSyncAlarm           id;
    XSyncAlarmAttributes attr;
    struct MwSyncAlarm  *_Unchecked _Nullable next;
} MwSyncAlarm;

typedef struct MwSyncFence {
    Display            *_Unchecked _Nullable dpy;
    XSyncFence          id;
    Bool                triggered;
    struct MwSyncFence *_Unchecked _Nullable next;
} MwSyncFence;

typedef struct MwSyncDpyHook {
    Display              *_Unchecked _Nullable dpy;
    struct MwSyncDpyHook *_Unchecked _Nullable next;
} MwSyncDpyHook;

static pthread_mutex_t sync_lock = PTHREAD_MUTEX_INITIALIZER;
static MwSyncCounter  *_Nullable sync_counters;
static MwSyncAlarm    *_Nullable sync_alarms;
static MwSyncFence    *_Nullable sync_fences;
static MwSyncDpyHook  *_Nullable sync_hooks;

static int sync_close_display(Display *dpy, XExtCodes *codes)
{__unsafe { 
    (void)codes;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter **__single pp = ((MwSyncCounter **__single)(&sync_counters)); *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncCounter *__single c = ((MwSyncCounter *__single)(*pp)); *pp = c->next; free(c);
        } else pp = &(*pp)->next;
    }
    for (MwSyncAlarm **__single pp = ((MwSyncAlarm **__single)(&sync_alarms)); *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncAlarm *__single a = ((MwSyncAlarm *__single)(*pp)); *pp = a->next; free(a);
        } else pp = &(*pp)->next;
    }
    for (MwSyncFence **__single pp = ((MwSyncFence **__single)(&sync_fences)); *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncFence *__single f = ((MwSyncFence *__single)(*pp)); *pp = f->next; free(f);
        } else pp = &(*pp)->next;
    }
    for (MwSyncDpyHook **__single pp = ((MwSyncDpyHook **__single)(&sync_hooks)); *pp; ) {
        if ((*pp)->dpy == dpy) {
            MwSyncDpyHook *__single h = ((MwSyncDpyHook *__single)(*pp)); *pp = h->next; free(h);
        } else pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&sync_lock);
    return 0;
 }}

static void sync_ensure_close_hook(Display *dpy)
{__unsafe { 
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
 }}

XSyncCounter XSyncCreateCounter(Display *dpy, XSyncValue value)
{__unsafe { 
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
 }}

Status XSyncSetCounter(Display *dpy, XSyncCounter counter, XSyncValue value)
{__unsafe { 
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *__single c = ((MwSyncCounter *__single)(sync_counters)); c; c = c->next)
        if (c->dpy == dpy && c->id == counter) { c->val = value; break; }
    pthread_mutex_unlock(&sync_lock);
    return 1;
 }}

Status XSyncChangeCounter(Display *dpy, XSyncCounter counter, XSyncValue value)
{__unsafe { 
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *__single c = ((MwSyncCounter *__single)(sync_counters)); c; c = c->next) {
        if (c->dpy == dpy && c->id == counter) {
            Bool ov = False;
            XSyncValueAdd(&c->val, c->val, value, &ov);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
 }}

Status XSyncDestroyCounter(Display *dpy, XSyncCounter counter)
{__unsafe { 
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter **__single pp = ((MwSyncCounter **__single)(&sync_counters)); *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == counter) {
            MwSyncCounter *__single c = ((MwSyncCounter *__single)(*pp));
            *pp = c->next;
            free(c);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
 }}

Status XSyncQueryCounter(Display *dpy, XSyncCounter counter, XSyncValue *value)
{__unsafe { 
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncCounter *__single c = ((MwSyncCounter *__single)(sync_counters)); c; c = c->next) {
        if (c->dpy == dpy && c->id == counter) {
            if (value) *value = c->val;
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    if (!ok && value) XSyncIntToValue(value, 0);
    return ok;
 }}

Status XSyncAwait(Display *dpy, XSyncWaitCondition *list, int n)
{__unsafe {  (void)dpy; (void)list; (void)n; return 1;  }}

XSyncSystemCounter *XSyncListSystemCounters(Display *dpy, int *n)
{__unsafe {  (void)dpy; if (n) *n = 0; return NULL;  }}
void XSyncFreeSystemCounterList(XSyncSystemCounter *list) {__unsafe {  (void)list;  }}

XSyncAlarm XSyncCreateAlarm(Display *dpy, unsigned long mask,
                            XSyncAlarmAttributes *attr)
{__unsafe { 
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
 }}

Status XSyncDestroyAlarm(Display *dpy, XSyncAlarm alarm)
{__unsafe { 
    pthread_mutex_lock(&sync_lock);
    for (MwSyncAlarm **__single pp = ((MwSyncAlarm **__single)(&sync_alarms)); *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == alarm) {
            MwSyncAlarm *__single a = ((MwSyncAlarm *__single)(*pp));
            *pp = a->next;
            free(a);
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return 1;
 }}

Status XSyncQueryAlarm(Display *dpy, XSyncAlarm alarm, XSyncAlarmAttributes *attr)
{__unsafe { 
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
 }}

Status XSyncChangeAlarm(Display *dpy, XSyncAlarm alarm, unsigned long mask,
                        XSyncAlarmAttributes *attr)
{__unsafe { 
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
 }}

/* ----------------------------------------------------------------- DPMS */

/* libXext also carries DPMS.  The shim has no power management; report off. */
Status DPMSInfo(Display *dpy, unsigned short *power_level, unsigned char *state)
{__unsafe { 
    (void)dpy;
    if (power_level) *power_level = 0;
    if (state) *state = 0;
    return 0;
 }}

Bool   DPMSQueryExtension(Display *dpy, int *e, int *r)
{__unsafe {  (void)dpy; if (e) *e = 0; if (r) *r = 0; return False;  }}
Status DPMSGetVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return 0;  }}
Bool   DPMSCapable(Display *dpy) {__unsafe {  (void)dpy; return False;  }}
Status DPMSSetTimeouts(Display *dpy, unsigned short a, unsigned short b, unsigned short c)
{__unsafe {  (void)dpy; (void)a; (void)b; (void)c; return 0;  }}
Bool   DPMSGetTimeouts(Display *dpy, unsigned short *a, unsigned short *b, unsigned short *c)
{__unsafe {  (void)dpy; if (a) *a = 0; if (b) *b = 0; if (c) *c = 0; return False;  }}
Status DPMSEnable(Display *dpy) {__unsafe {  (void)dpy; return 0;  }}
Status DPMSDisable(Display *dpy) {__unsafe {  (void)dpy; return 0;  }}
Status DPMSForceLevel(Display *dpy, unsigned short level) {__unsafe {  (void)dpy; (void)level; return 0;  }}

/* ------------------------------------------------------- Xdbe / Xmbuf / misc */

/* Double buffering and multi-buffering have no backend here; the Query*
 * functions report the extension missing, which is how a client skips them. */

Status XdbeQueryExtension(Display *dpy, int *e, int *r)
{__unsafe {  (void)dpy; if (e) *e = 0; if (r) *r = 0; return 0;  }}
XdbeBackBuffer XdbeAllocateBackBufferName(Display *dpy, Window w, XdbeSwapAction a)
{__unsafe {  (void)dpy; (void)w; (void)a; return None;  }}
Status XdbeDeallocateBackBufferName(Display *dpy, XdbeBackBuffer b)
{__unsafe {  (void)dpy; (void)b; return 0;  }}
Status XdbeSwapBuffers(Display *dpy, XdbeSwapInfo *i, int n)
{__unsafe {  (void)dpy; (void)i; (void)n; return 0;  }}
Status XdbeBeginIdiom(Display *dpy) {__unsafe {  (void)dpy; return 0;  }}
Status XdbeEndIdiom(Display *dpy) {__unsafe {  (void)dpy; return 0;  }}
XdbeScreenVisualInfo *XdbeGetVisualInfo(Display *dpy, Drawable *screens, int *n)
{__unsafe {  (void)dpy; (void)screens; if (n) *n = 0; return NULL;  }}
void XdbeFreeVisualInfo(XdbeScreenVisualInfo *v) {__unsafe {  (void)v;  }}
XdbeBackBufferAttributes *XdbeGetBackBufferAttributes(Display *dpy, XdbeBackBuffer b)
{__unsafe {  (void)dpy; (void)b; return NULL;  }}

/* Multi-buffering: the extension is absent. */
Bool XmbufQueryExtension(Display *dpy, int *e, int *r)
{__unsafe {  (void)dpy; if (e) *e = 0; if (r) *r = 0; return False;  }}
Status XmbufGetVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return 0;  }}
int XmbufCreateBuffers(Display *dpy, Window w, int count, int update_action,
                       int update_hint, Multibuffer *buffers)
{__unsafe {  (void)dpy; (void)w; (void)count; (void)update_action; (void)update_hint; (void)buffers; return 0;  }}
void XmbufDestroyBuffers(Display *dpy, Window w) {__unsafe {  (void)dpy; (void)w;  }}
void XmbufDisplayBuffers(Display *dpy, int count, Multibuffer *buffers,
                         int min_delay, int max_delay)
{__unsafe {  (void)dpy; (void)count; (void)buffers; (void)min_delay; (void)max_delay;  }}
Status XmbufGetWindowAttributes(Display *dpy, Window w, XmbufWindowAttributes *attr)
{__unsafe {  (void)dpy; (void)w; (void)attr; return 0;  }}
void XmbufChangeWindowAttributes(Display *dpy, Window w, unsigned long mask,
                                 XmbufSetWindowAttributes *attr)
{__unsafe {  (void)dpy; (void)w; (void)mask; (void)attr;  }}
Status XmbufGetBufferAttributes(Display *dpy, Multibuffer b, XmbufBufferAttributes *attr)
{__unsafe {  (void)dpy; (void)b; (void)attr; return 0;  }}
void XmbufChangeBufferAttributes(Display *dpy, Multibuffer b, unsigned long mask,
                                 XmbufSetBufferAttributes *attr)
{__unsafe {  (void)dpy; (void)b; (void)mask; (void)attr;  }}
Status XmbufGetScreenInfo(Display *dpy, Drawable d, int *nmono,
                          XmbufBufferInfo **mono, int *nstereo,
                          XmbufBufferInfo **stereo)
{__unsafe { 
    (void)dpy; (void)d;
    if (nmono) *nmono = 0;
    if (mono) *mono = NULL;
    if (nstereo) *nstereo = 0;
    if (stereo) *stereo = NULL;
    return 0;
 }}
Window XmbufCreateStereoWindow(Display *dpy, Window parent, int x, int y,
                               unsigned int width, unsigned int height,
                               unsigned int border_width, int depth,
                               unsigned int class, Visual *visual,
                               unsigned long mask, XSetWindowAttributes *attr,
                               Multibuffer *left, Multibuffer *right)
{__unsafe { 
    (void)dpy; (void)parent; (void)x; (void)y; (void)width; (void)height;
    (void)border_width; (void)depth; (void)class; (void)visual; (void)mask; (void)attr;
    if (left) *left = None;
    if (right) *right = None;
    return None;
 }}
void XmbufClearBufferArea(Display *dpy, Multibuffer b, int x, int y,
                          unsigned int width, unsigned int height, Bool exposures)
{__unsafe {  (void)dpy; (void)b; (void)x; (void)y; (void)width; (void)height; (void)exposures;  }}

/* MIT-SUNDRY-NONSTANDARD and XSecurity. */
Bool   XMITMiscQueryExtension(Display *dpy, int *e, int *r)
{__unsafe {  (void)dpy; if (e) *e = 0; if (r) *r = 0; return False;  }}
Status XMITMiscSetBugMode(Display *dpy, int on) {__unsafe {  (void)dpy; (void)on; return 0;  }}
Bool   XMITMiscGetBugMode(Display *dpy) {__unsafe {  (void)dpy; return False;  }}

Status XSecurityQueryExtension(Display *dpy, int *e, int *r)
{__unsafe {  (void)dpy; if (e) *e = 0; if (r) *r = 0; return 0;  }}
Xauth *XSecurityAllocXauth(void) {__unsafe {  return NULL;  }}
Status XSecurityRevokeAuthorization(Display *dpy, XSecurityAuthorization id)
{__unsafe {  (void)dpy; (void)id; return 0;  }}
void   XSecurityFreeXauth(Xauth *a) {__unsafe {  (void)a;  }}
Xauth *XSecurityGenerateAuthorization(Display *dpy, Xauth *auth,
                                      unsigned long mask,
                                      XSecurityAuthorizationAttributes *attributes,
                                      XSecurityAuthorization *auth_id_return)
{__unsafe { 
    (void)dpy; (void)auth; (void)mask; (void)attributes;
    if (auth_id_return) *auth_id_return = 0;
    return NULL;
 }}

/* In-process Sync fences. */
XSyncFence XSyncCreateFence(Display *dpy, Drawable d, Bool initially_triggered)
{__unsafe { 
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
 }}

Status XSyncDestroyFence(Display *dpy, XSyncFence fence)
{__unsafe { 
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence **__single pp = ((MwSyncFence **__single)(&sync_fences)); *pp; pp = &(*pp)->next) {
        if ((*pp)->dpy == dpy && (*pp)->id == fence) {
            MwSyncFence *__single f = ((MwSyncFence *__single)(*pp));
            *pp = f->next;
            free(f);
            ok = 1;
            break;
        }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
 }}

Status XSyncQueryFence(Display *dpy, XSyncFence fence, Bool *triggered)
{__unsafe { 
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
 }}

Status XSyncAwaitFence(Display *dpy, const XSyncFence *f, int n)
{__unsafe {  (void)dpy; (void)f; (void)n; return 1;  }}

Status XSyncTriggerFence(Display *dpy, XSyncFence fence)
{__unsafe { 
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *__single f = ((MwSyncFence *__single)(sync_fences)); f; f = f->next) {
        if (f->dpy == dpy && f->id == fence) { f->triggered = True; ok = 1; break; }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
 }}

Status XSyncResetFence(Display *dpy, XSyncFence fence)
{__unsafe { 
    Status ok = 0;
    pthread_mutex_lock(&sync_lock);
    for (MwSyncFence *__single f = ((MwSyncFence *__single)(sync_fences)); f; f = f->next) {
        if (f->dpy == dpy && f->id == fence) { f->triggered = False; ok = 1; break; }
    }
    pthread_mutex_unlock(&sync_lock);
    return ok;
 }}
Status XSyncSetPriority(Display *dpy, XID id, int priority)
{__unsafe {  (void)dpy; (void)id; (void)priority; return 0;  }}
/* Every client has the default priority, 0. */
Status XSyncGetPriority(Display *dpy, XID id, int *priority)
{__unsafe {  (void)dpy; (void)id; if (priority) *priority = 0; return 1;  }}

/* -------------------------------------------- Generic Event Extension */

/* GenericEvents (XInput2) are delivered in-process; report GE exactly when
 * the extension table does, so the two queries agree. */
Bool XGEQueryExtension(Display *dpy, int *event_base, int *error_base)
{__unsafe { 
    int major;
    return XQueryExtension(dpy, "Generic Event Extension", &major,
                           event_base, error_base);
 }}

Bool XGEQueryVersion(Display *dpy, int *major, int *minor)
{__unsafe { 
    int ev, err;
    if (!XGEQueryExtension(dpy, &ev, &err)) return False;
    if (major) *major = 1;
    if (minor) *minor = 0;
    return True;
 }}

/* ------------------------------------- obsolete extensions, all absent */

/* Application groups, colormap utilisation, extended visual information, LBX
 * and the XTest-1 input synthesis predate any compositor: each reports its
 * extension missing and every request fails, as libXext does against a
 * server without them. */
Bool XagQueryVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return False;  }}
Status XagCreateEmbeddedApplicationGroup(Display *dpy, VisualID root_visual,
                                         Colormap cmap, unsigned long black,
                                         unsigned long white, XAppGroup *ret)
{__unsafe { 
    (void)dpy; (void)root_visual; (void)cmap; (void)black; (void)white;
    if (ret) *ret = None;
    return 0;
 }}
Status XagCreateNonembeddedApplicationGroup(Display *dpy, XAppGroup *ret)
{__unsafe {  (void)dpy; if (ret) *ret = None; return 0;  }}
Status XagDestroyApplicationGroup(Display *dpy, XAppGroup group)
{__unsafe {  (void)dpy; (void)group; return 0;  }}
Status XagGetApplicationGroupAttributes(Display *dpy, XAppGroup group, ...)
{__unsafe {  (void)dpy; (void)group; return 0;  }}
Status XagQueryApplicationGroup(Display *dpy, XID resource_base, XAppGroup *ret)
{__unsafe {  (void)dpy; (void)resource_base; if (ret) *ret = None; return 0;  }}
Status XagCreateAssociation(Display *dpy, Window *window_ret, void *system_window)
{__unsafe {  (void)dpy; (void)system_window; if (window_ret) *window_ret = None; return 0;  }}
Status XagDestroyAssociation(Display *dpy, Window window)
{__unsafe {  (void)dpy; (void)window; return 0;  }}

Bool XcupQueryVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return False;  }}
Status XcupGetReservedColormapEntries(Display *dpy, int screen, XColor **colors,
                                      int *ncolors)
{__unsafe {  (void)dpy; (void)screen; if (colors) *colors = NULL; if (ncolors) *ncolors = 0; return 0;  }}
Status XcupStoreColors(Display *dpy, Colormap cmap, XColor *colors, int ncolors)
{__unsafe {  (void)dpy; (void)cmap; (void)colors; (void)ncolors; return 0;  }}

Bool XeviQueryExtension(Display *dpy) {__unsafe {  (void)dpy; return False;  }}
Status XeviQueryVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return 0;  }}
Status XeviGetVisualInfo(Display *dpy, VisualID *query, int nquery,
                         ExtendedVisualInfo **info, int *ninfo)
{__unsafe { 
    (void)dpy; (void)query; (void)nquery;
    if (info) *info = NULL;
    if (ninfo) *ninfo = 0;
    return BadImplementation;
 }}

Bool XLbxQueryExtension(Display *dpy, int *request, int *event_base, int *error_base)
{__unsafe { 
    (void)dpy;
    if (request) *request = 0;
    if (event_base) *event_base = 0;
    if (error_base) *error_base = 0;
    return False;
 }}
Bool XLbxQueryVersion(Display *dpy, int *maj, int *min)
{__unsafe {  (void)dpy; if (maj) *maj = 0; if (min) *min = 0; return False;  }}
int XLbxGetEventBase(Display *dpy) {__unsafe {  (void)dpy; return -1;  }}

/* XTest-1 (not XTEST): every call returns -1, "extension not present". */
MW_EXPORT int XTestInputActionType = 0;
MW_EXPORT int XTestFakeAckType = 1;
int XTestFakeInput(Display *dpy, char *actions, int size, int ack)
{__unsafe {  (void)dpy; (void)actions; (void)size; (void)ack; return -1;  }}
int XTestGetInput(Display *dpy, int handling) {__unsafe {  (void)dpy; (void)handling; return -1;  }}
int XTestQueryInputSize(Display *dpy, unsigned long *size)
{__unsafe {  (void)dpy; if (size) *size = 0; return -1;  }}
int XTestPressKey(Display *dpy, int device, unsigned long delay,
                  unsigned int keycode, unsigned int action)
{__unsafe {  (void)dpy; (void)device; (void)delay; (void)keycode; (void)action; return -1;  }}
int XTestPressButton(Display *dpy, int device, unsigned long delay,
                     unsigned int button, unsigned int action)
{__unsafe {  (void)dpy; (void)device; (void)delay; (void)button; (void)action; return -1;  }}
int XTestMovePointer(Display *dpy, int device, unsigned long *delay, int *x,
                     int *y, unsigned int count)
{__unsafe {  (void)dpy; (void)device; (void)delay; (void)x; (void)y; (void)count; return -1;  }}
int XTestFlush(Display *dpy) {__unsafe {  (void)dpy; return -1;  }}
int XTestStopInput(Display *dpy) {__unsafe {  (void)dpy; return -1;  }}
int XTestReset(Display *dpy) {__unsafe {  (void)dpy; return -1;  }}
