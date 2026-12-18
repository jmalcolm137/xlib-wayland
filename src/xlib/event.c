/* event.c — XEvent queue, event retrieval, error delivery, synthetic events. */
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/shape.h>

#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xdamage.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

/* ------------------------------------------------------------ error handlers */

static _Atomic(XErrorHandler)   g_error_handler;
static _Atomic(XIOErrorHandler) g_io_handler;

/* XEvent is an untagged union; these accessors view the common header arm
 * through the audited union conversion so callsites stay checked. */
static int ev_type(const XEvent *e) { return MW_FORGE_PTR(const XAnyEvent *, e)->type; }
static Window ev_window(const XEvent *e) { return MW_FORGE_PTR(const XAnyEvent *, e)->window; }
static int ev_send_event(const XEvent *e) { return MW_FORGE_PTR(const XAnyEvent *, e)->send_event; }

void mw_set_error_handler(XErrorHandler h)
{
    atomic_store_explicit(&g_error_handler, h, memory_order_release);
 }
XErrorHandler mw_error_handler(void)
{
    return atomic_load_explicit(&g_error_handler, memory_order_acquire);
 }
void mw_set_io_error_handler(XIOErrorHandler h)
{
    atomic_store_explicit(&g_io_handler, h, memory_order_release);
 }
XIOErrorHandler mw_io_error_handler_get(void)
{
    return atomic_load_explicit(&g_io_handler, memory_order_acquire);
 }

int mw_io_error(Display *d, const char *__null_terminated _Nullable reason)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->closed = true;
    XIOErrorHandler h = mw_io_error_handler_get();
    if (h) return h(d);
    /* Match Xlib's default IO error behaviour: the connection is gone, so
     * continuing is not meaningful. */
    fprintf(stderr, "XIO: fatal IO error: %s (Motif/Wayland)\n",
            reason ? reason : "connection closed");
    exit(1);
 }

/* Typed view of the display's raw unchecked error-ring storage. */
static XErrorEvent *__single _Nullable errq_at(XDisplayImpl *dp, int i)
{
    if (!dp->errq || dp->errq_cap <= 0) return NULL;
    int idx = (i % dp->errq_cap + dp->errq_cap) % dp->errq_cap;
    return &dp->errq[idx];
}

/* Error delivery stores XErrorEvent records in the display's raw unchecked
 * error ring; filling the next slot and wrapping head/count stays audited. */
void mw_deliver_error(Display *d, int code, int request, int minor,
                      XID resource, int type)
{

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* Advance the request sequence number so NextRequest(d) captured before a
     * failing call (e.g. GDK's gdk_x11_display_error_trap_push) matches
     * XErrorEvent.serial. */
    dp->request++;
    dp->serial = dp->request;
    if (!mw_error_handler()) {
        char text[128] = "";
        XGetErrorText(d, code, text, sizeof text);
        fprintf(stderr, "X Error of failed request:  %s\n"
                        "  Major opcode of failed request:  %d\n"
                        "  Resource id in failed request:  %d\n",
                text, request, (int)resource);
        return;
    }
    if (!dp->errq) {
        XErrorEvent *eq = calloc(16, sizeof *eq);
        if (!eq) return;
        dp->errq_cap = 16;
        dp->errq = eq;
    }
    XErrorEvent *__single e = errq_at(dp, dp->errq_head + dp->errq_count);
    if (!e) return;
    memset(e, 0, sizeof *e);
    e->type = type ? type : 0;
    e->display = d;
    e->resourceid = resource;
    e->serial = dp->request;
    e->error_code = (unsigned char)code;
    e->request_code = (unsigned char)request;
    e->minor_code = (unsigned char)minor;
    if (dp->errq_count < dp->errq_cap) dp->errq_count++;
    else dp->errq_head = (dp->errq_head + 1) % dp->errq_cap;
    if (dp->syncing) mw_dispatch_errors(d);
 }

void mw_bad_resource(Display *d, int code, int request, XID resource)
{
    if (!d) return;
    mw_deliver_error(d, code, request, 0, resource, 0);
 }

void mw_bad_alloc(Display *d, int request)
{
    if (!d) return;
    mw_deliver_error(d, BadAlloc, request, 0, 0, 0);
 }

/* Update the epoll+timerfd wakeup multiplexer with the active clipboard fetch/
 * serve fds and the earliest clipboard or broker deadline. */
void mw_io_update_wake(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    uint64_t t = 0;
    if (dp->clip_fetch.active) t = dp->clip_fetch.deadline_ms;
    if (dp->clip_serve.active && (!t || dp->clip_serve.deadline_ms < t))
        t = dp->clip_serve.deadline_ms;
    uint64_t bt = mw_broker_deadline(d);
    if (bt && (!t || bt < t)) t = bt;
    int out = (dp->clip_serve.active && dp->clip_serve.pend &&
               dp->clip_serve.pend_off < dp->clip_serve.pend_len)
              ? dp->clip_serve.fd : -1;
    mw_wakeup_watch(dp, mw_clipboard_poll_fd(d), out, t);
 }

/* -------------------------------------------------------------- event queue */

static size_t mw_event_size(int type)
{
    switch (type) {
    case KeyPress: case KeyRelease:            return sizeof(XKeyEvent);
    case ButtonPress: case ButtonRelease:      return sizeof(XButtonEvent);
    case MotionNotify:                         return sizeof(XMotionEvent);
    case EnterNotify: case LeaveNotify:        return sizeof(XCrossingEvent);
    case FocusIn: case FocusOut:               return sizeof(XFocusChangeEvent);
    case KeymapNotify:                         return sizeof(XKeymapEvent);
    case Expose:                               return sizeof(XExposeEvent);
    case GraphicsExpose:                       return sizeof(XGraphicsExposeEvent);
    case NoExpose:                             return sizeof(XNoExposeEvent);
    case VisibilityNotify:                     return sizeof(XVisibilityEvent);
    case CreateNotify:                         return sizeof(XCreateWindowEvent);
    case DestroyNotify:                        return sizeof(XDestroyWindowEvent);
    case UnmapNotify:                          return sizeof(XUnmapEvent);
    case MapNotify:                            return sizeof(XMapEvent);
    case MapRequest:                           return sizeof(XMapRequestEvent);
    case ReparentNotify:                       return sizeof(XReparentEvent);
    case ConfigureNotify:                      return sizeof(XConfigureEvent);
    case ConfigureRequest:                     return sizeof(XConfigureRequestEvent);
    case GravityNotify:                        return sizeof(XGravityEvent);
    case ResizeRequest:                        return sizeof(XResizeRequestEvent);
    case CirculateNotify:                      return sizeof(XCirculateEvent);
    case CirculateRequest:                     return sizeof(XCirculateRequestEvent);
    case PropertyNotify:                       return sizeof(XPropertyEvent);
    case SelectionClear:                       return sizeof(XSelectionClearEvent);
    case SelectionRequest:                     return sizeof(XSelectionRequestEvent);
    case SelectionNotify:                      return sizeof(XSelectionEvent);
    case ColormapNotify:                       return sizeof(XColormapEvent);
    case ClientMessage:                        return sizeof(XClientMessageEvent);
    case MappingNotify:                        return sizeof(XMappingEvent);
    case GenericEvent:                         return sizeof(XGenericEventCookie);
    /* The XFIXES selection-notify event is larger than XAnyEvent; copy it in
     * full so its owner/selection/timestamp fields survive. */
    case MW_XFIXES_EVENT_BASE:                 return sizeof(XFixesSelectionNotifyEvent);
    case MW_XDAMAGE_EVENT_BASE:                return sizeof(XDamageNotifyEvent);
    case MW_XSHM_EVENT_BASE:                   return sizeof(XShmCompletionEvent);
    case MW_XSYNC_EVENT_BASE + XSyncCounterNotify:
                                               return sizeof(XSyncCounterNotifyEvent);
    case MW_XSYNC_EVENT_BASE + XSyncAlarmNotify:
                                               return sizeof(XSyncAlarmNotifyEvent);
    case 64 + ShapeNotify:                     return sizeof(XShapeEvent);
    default:                                   return sizeof(XAnyEvent);
    }
 }

/* The event queue is an unchecked XEvent union array on the display.  Growth,
 * indexed access and removal/rotation operate on that raw queue storage and
 * its cookie pointer bookkeeping in these audited helpers. */
/* Make room for one more event.  False only when memory runs out. */
static bool queue_reserve(XDisplayImpl *dp)
{
    if (!dp->queue) {
        XEvent *q = calloc(256, sizeof(XEvent));
        if (!q) return false;
        dp->queue = q;
        dp->qcap = 256;
    }
    if (dp->qcount < dp->qcap) return true;
    int ncap = dp->qcap * 2;
    XEvent *__bidi_indexable nq = calloc((size_t)ncap, sizeof(XEvent));
    if (!nq) return false;
    for (int i = 0; i < dp->qcount; i++)
        nq[i] = dp->queue[(dp->qhead + i) % dp->qcap];
    free(dp->queue);
    dp->qcap = ncap;
    dp->queue = nq;
    dp->qhead = 0;
    return true;
 }

static XEvent *queue_at(XDisplayImpl *dp, int i)
{
    if (!dp->queue || dp->qcap <= 0) abort();
    return &dp->queue[(dp->qhead + i) % dp->qcap];
 }

/* Copy out and remove the i-th queued event, keeping the rest in order and
 * QLength() (dp->qlen, read directly by the macro) in step. */
static void queue_take(XDisplayImpl *dp, int i, XEvent *out)
{
    /* As in libX11, a cookie's data is the client's only once claimed with
     * XGetEventData; data left unclaimed is freed when the next event is
     * taken (otherwise every XI2 event a client ignored leaked). */
    if (dp->cookie_unclaimed) {
        free(dp->cookie_unclaimed);
        dp->cookie_unclaimed = NULL;
    }
    *out = *queue_at(dp, i);
    XGenericEventCookie *oc = MW_FORGE_PTR(XGenericEventCookie *, out);
    if (out->type == GenericEvent && oc->data)
        dp->cookie_unclaimed = oc->data;
    for (int j = i; j > 0; j--)
        *queue_at(dp, j) = *queue_at(dp, j - 1);
    dp->qhead = (dp->qhead + 1) % dp->qcap;
    dp->qcount--;
    dp->qlen = dp->qcount;
}

/* Event delivery consumes XEvent union members (selection/property/cookie),
 * copies only the active member's size, and coalesces raw queued events. */
void mw_put_event(Display *d, XEvent *ev)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    XAnyEvent *ev_any = MW_FORGE_PTR(XAnyEvent *, ev);
    XSelectionEvent *ev_sel = MW_FORGE_PTR(XSelectionEvent *, ev);
    XPropertyEvent *ev_prop = MW_FORGE_PTR(XPropertyEvent *, ev);
    /* A SelectionNotify for our hidden clipboard window belongs to an
     * in-flight X->Wayland transfer; completing it consumes the event. */
    if (ev_any->type == SelectionNotify && mw_xdnd_notify(d, ev_sel))
        return;
    if (ev_any->type == SelectionNotify && dp->clip_window != None &&
        ev_sel->requestor == dp->clip_window &&
        mw_clipboard_serve_notify(d, ev_sel))
        return;
    /* Likewise, a SelectionNotify for the broker's proxy requestor window
     * belongs to a transfer we are servicing for another shim process. */
    if (ev_any->type == SelectionNotify &&
        mw_broker_serve_notify(d, ev_sel))
        return;
    /* A new INCR chunk on the clipboard bridge's requestor window. */
    if (ev_any->type == PropertyNotify && ev_prop->state == PropertyNewValue &&
        dp->clip_window != None && ev_prop->window == dp->clip_window)
        mw_clipboard_incr_notify(d, ev_prop->atom);
    static _Atomic long evtotal;
    static _Atomic long evcount[64];
    if (MW_TRACE()) {
        if ((unsigned)ev_any->type < 64) {
            _Atomic long *__single slot = &evcount[(unsigned)ev_any->type];
            atomic_fetch_add_explicit(slot, 1, memory_order_relaxed);
        }
        long tot = atomic_fetch_add_explicit(&evtotal, 1, memory_order_relaxed) + 1;
        if (tot % 20000 == 0) {
            fprintf(stderr, "MW: events total=%ld:", tot);
            for (int i = 0; i < 64; i++) {
                _Atomic long *__single slot = &evcount[i];
                long c = atomic_exchange_explicit(slot, 0, memory_order_relaxed);
                if (c) fprintf(stderr, " t%d=%ld", i, c);
            }
            fprintf(stderr, "\n");
        }
    }
    XEvent tmp;
    memset(&tmp, 0, sizeof tmp);
    size_t evsz = mw_event_size(ev_any->type);
    for (size_t i = 0; i < evsz; i++)
        *MW_AT(unsigned char, &tmp, i) = *MW_AT(const unsigned char, ev, i);
    XAnyEvent *tany = MW_FORGE_PTR(XAnyEvent *, &tmp);
    tany->display = d;
    /* Serials must increase monotonically: clients compare them.  In
     * particular libXt only believes a SelectionClear (and so stops treating
     * itself as the selection owner and forwards the paste to the real owner)
     * when the event's serial is at least the one it recorded; ours carried 0,
     * so Xt kept serving locally and the Wayland clipboard never arrived. */
    if (tany->serial == 0)
        tany->serial = ++dp->serial;

    /* Coalesce the notifications a resize produces.  A drag delivers a stream
     * of sizes; queueing a ConfigureNotify and an Expose for every one of them
     * made the client re-lay out and repaint its whole window that many times,
     * which is what kept the window busy for a second or two after the drag
     * ended.  Only the newest size matters, and one Expose covering the union
     * of the reported areas repaints the same thing. */
    if ((tany->type == ConfigureNotify || tany->type == Expose) &&
        !tany->send_event) {
        for (int i = 0; i < dp->qcount; i++) {
            XEvent *q = MW_AT(XEvent, dp->queue,
                              (size_t)((dp->qhead + i) % dp->qcap));
            XAnyEvent *qany = MW_FORGE_PTR(XAnyEvent *, q);
            if (qany->type != tany->type || qany->send_event)
                continue;
            if (tany->type == ConfigureNotify) {
                /* xany.window is the *event* window; a parent's
                 * SubstructureNotify copy of the same change is separate. */
                XConfigureEvent *qc = MW_FORGE_PTR(XConfigureEvent *, q);
                XConfigureEvent *tc = MW_FORGE_PTR(XConfigureEvent *, &tmp);
                if (qc->event != tc->event ||
                    qc->window != tc->window)
                    continue;
                /* Keep the serial the client may already have observed and
                 * take the latest geometry. */
                unsigned long serial = qc->serial;
                *q = tmp;
                MW_FORGE_PTR(XConfigureEvent *, q)->serial = serial;
            } else {
                XExposeEvent *qe = MW_FORGE_PTR(XExposeEvent *, q);
                XExposeEvent *te = MW_FORGE_PTR(XExposeEvent *, &tmp);
                if (qe->window != te->window) continue;
                /* Grow to the bounding box of both areas, and make it the
                 * last of its series so a client waiting for count == 0
                 * repaints. */
                int x1 = qe->x < te->x ? qe->x : te->x;
                int y1 = qe->y < te->y ? qe->y : te->y;
                int qx2 = qe->x + qe->width;
                int qy2 = qe->y + qe->height;
                int tx2 = te->x + te->width;
                int ty2 = te->y + te->height;
                qe->x = x1;
                qe->y = y1;
                qe->width = (qx2 > tx2 ? qx2 : tx2) - x1;
                qe->height = (qy2 > ty2 ? qy2 : ty2) - y1;
                qe->count = 0;
            }
            return;
        }
    }
    if (!queue_reserve(dp)) return;
    *MW_AT(XEvent, dp->queue,
           (size_t)((dp->qhead + dp->qcount) % dp->qcap)) = tmp;
    dp->qcount++;
    dp->qlen = dp->qcount;
}

/* For the extension libraries (libXext's ShmCompletion): queue an event. */
void mw_queue_event(Display *d, XEvent *ev)
{
    mw_put_event(d, ev);
 }

Time mw_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (Time)(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
 }

int mw_events_queued(Display *d, int mode)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (mode == QueuedAfterFlush) XFlush(d);
    if (mode != QueuedAlready) mw_process_events(d, false);
    return dp->qcount;
 }

int XPending(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    XFlush(d);
    mw_process_events(d, false);
    return dp->qcount;
 }

int XEventsQueued(Display *d, int mode)
{  return mw_events_queued(d, mode);  }

/* Pop the next entry from the display's raw XErrorEvent error ring. */
static XErrorEvent *__single _Nullable pop_error(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->errq_count <= 0) return NULL;
    XErrorEvent *__single e = errq_at(dp, dp->errq_head);
    if (!e) return NULL;
    dp->errq_head = (dp->errq_head + 1) % dp->errq_cap;
    dp->errq_count--;
    return e;
 }

/* Deliver any queued X errors to the error handler, as a synchronous Xlib call
 * (XSync) does. */
void mw_dispatch_errors(Display *d)
{

    XErrorHandler h = mw_error_handler();
    if (!h) return;
    for (XErrorEvent *_Nullable ee = pop_error(d); ee; ee = pop_error(d)) {
        XErrorEvent copy = *ee;
        h(d, &copy);
    }
 }

static bool pop_event(Display *d, XEvent *out)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->qcount <= 0) return false;
    queue_take(dp, 0, out);
    return true;
 }

static void ensure_event(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    while (dp->qcount == 0 && dp->errq_count == 0 && !dp->closed)
        mw_process_events(d, true);
 }

int XNextEvent(Display *d, XEvent *event)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (;;) {
        ensure_event(d);
        XErrorEvent *__single ee = ((XErrorEvent *__single)(pop_error(d)));
        if (ee) {
            XErrorEvent copy = *ee;
            XErrorHandler h = mw_error_handler();
            if (h) h(d, &copy);
            continue;
        }
        if (pop_event(d, event)) {
            if (MW_TRACE())
                fprintf(stderr, "MW: XNextEvent type=%d win=0x%lx send=%d (to GDK)\n",
                        ev_type(event), (unsigned long)ev_window(event),
                        ev_send_event(event));
            /* Xlib's XNextEvent returns 0, and clients loop on
             * `while (XNextEvent(dpy, &ev) == 0)` (rendercheck does). */
            return 0;
        }
        if (dp->closed) { memset(event, 0, sizeof *event); return 0; }
    }
 }

int XPeekEvent(Display *d, XEvent *event)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (;;) {
        ensure_event(d);
        XErrorEvent *__single ee = ((XErrorEvent *__single)(pop_error(d)));
        if (ee) {
            XErrorEvent copy = *ee;
            XErrorHandler h = mw_error_handler();
            if (h) h(d, &copy);
            continue;
        }
        if (dp->qcount > 0) { *event = *queue_at(dp, 0); return 1; }
        if (dp->closed) { memset(event, 0, sizeof *event); return 0; }
    }
 }

/* Reinserting at the queue head also transfers the GenericEvent cookie union
 * member's ownership between the caller and the raw queue slot. */
int XPutBackEvent(Display *d, XEvent *event)
{
    /* Straight to the head: unlike mw_put_event, no coalescing or transfer
     * hooks -- the client already received this event once. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!queue_reserve(dp)) return 0;
    int idx = (dp->qhead - 1 + dp->qcap) % dp->qcap;
    XEvent *slot = MW_AT(XEvent, dp->queue, idx);
    *slot = *event;
    /* Cookie data the client never claimed goes back to the queue (taking
     * the event again re-arms it); claimed data is the client's to free, so
     * the queued copy must not carry the pointer or it is freed twice. */
    XGenericEventCookie *evc = MW_FORGE_PTR(XGenericEventCookie *, event);
    if (event->type == GenericEvent && evc->data) {
        if (evc->data == dp->cookie_unclaimed)
            dp->cookie_unclaimed = NULL;
        else
            MW_FORGE_PTR(XGenericEventCookie *, slot)->data = NULL;
    }
    dp->qhead = idx;
    dp->qcount++;
    dp->qlen = dp->qcount;
    return 1;
}

/* ---------------------------------------------------------- event matching */

/* Mask matching reads the common XAnyEvent header and, for motion, the
 * XMotionEvent state arm of the legacy untagged XEvent union. */
static bool matches_mask(XEvent *e, long mask)
{
if (mask == 0) return false;          /* libX11: an empty mask matches nothing */
    /* Xlib answers mask-based requests through a type-to-mask table, because
     * the event type number is not the mask bit: a PropertyNotify is type 28
     * but is selected by PropertyChangeMask (bit 22).  Shifting the type only
     * coincided for a couple of events, and that stalled Motif's clipboard:
     * ClipboardGetCurrentTime() appends an empty property to the root window
     * and waits for the PropertyNotify, so XWindowEvent(root,
     * PropertyChangeMask) never matched the event XChangeProperty had just
     * delivered and Cut spun forever.  Table from libX11's evtomask.c. */
    static const long tbl[LASTEvent] = {
        [KeyPress]          = KeyPressMask,
        [KeyRelease]        = KeyReleaseMask,
        [ButtonPress]       = ButtonPressMask,
        [ButtonRelease]     = ButtonReleaseMask,
        [MotionNotify]      = PointerMotionMask | PointerMotionHintMask |
                              Button1MotionMask | Button2MotionMask |
                              Button3MotionMask | Button4MotionMask |
                              Button5MotionMask | ButtonMotionMask,
        [EnterNotify]       = EnterWindowMask,
        [LeaveNotify]       = LeaveWindowMask,
        [FocusIn]           = FocusChangeMask,
        [FocusOut]          = FocusChangeMask,
        [KeymapNotify]      = KeymapStateMask,
        [Expose]            = ExposureMask,
        [GraphicsExpose]    = ExposureMask,
        [NoExpose]          = ExposureMask,
        [VisibilityNotify]  = VisibilityChangeMask,
        [CreateNotify]      = SubstructureNotifyMask,
        [DestroyNotify]     = StructureNotifyMask | SubstructureNotifyMask,
        [UnmapNotify]       = StructureNotifyMask | SubstructureNotifyMask,
        [MapNotify]         = StructureNotifyMask | SubstructureNotifyMask,
        [MapRequest]        = SubstructureRedirectMask,
        [ReparentNotify]    = StructureNotifyMask | SubstructureNotifyMask,
        [ConfigureNotify]   = StructureNotifyMask | SubstructureNotifyMask,
        [ConfigureRequest]  = SubstructureRedirectMask,
        [GravityNotify]     = StructureNotifyMask | SubstructureNotifyMask,
        [ResizeRequest]     = ResizeRedirectMask,
        [CirculateNotify]   = StructureNotifyMask | SubstructureNotifyMask,
        [CirculateRequest]  = SubstructureRedirectMask,
        [PropertyNotify]    = PropertyChangeMask,
        [ColormapNotify]    = ColormapChangeMask,
    };
    const XAnyEvent *any = MW_FORGE_PTR(const XAnyEvent *, e);
    long m = (any->type > 0 && any->type < LASTEvent)
                 ? *MW_AT(const long, tbl, any->type) : 0;
    if (!(m & mask)) return false;
    /* A MotionNotify is also answered by a ButtonNMotionMask, but only when the
     * event's state reports that button held (libX11 masks it the same way). */
    if (any->type == MotionNotify) {
        const long all_pointers = PointerMotionMask | PointerMotionHintMask |
                                  ButtonMotionMask;
        const long all_buttons = Button1MotionMask | Button2MotionMask |
                                 Button3MotionMask | Button4MotionMask |
                                 Button5MotionMask;
        const XMotionEvent *me = MW_FORGE_PTR(const XMotionEvent *, e);
        if (!(mask & all_pointers) && !(mask & all_buttons & me->state))
            return false;
    }
    return true;
}

int XMaskEvent(Display *d, long mask, XEvent *event)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (;;) {
        ensure_event(d);
        for (int i = 0; i < dp->qcount; i++) {
            XEvent *e = queue_at(dp, i);
            if (matches_mask(e, mask)) {
                queue_take(dp, i, event);
                return 1;
            }
        }
        XErrorEvent *__single ee = ((XErrorEvent *__single)(pop_error(d)));
        if (ee) {
            XErrorEvent copy = *ee;
            XErrorHandler h = mw_error_handler();
            if (h) h(d, &copy);
            continue;
        }
        if (dp->closed) { memset(event, 0, sizeof *event); return 0; }
        mw_block_for_events(d);
    }
 }

int XCheckMaskEvent(Display *d, long mask, XEvent *event)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    mw_process_events(d, false);
    for (int i = 0; i < dp->qcount; i++) {
        XEvent *e = queue_at(dp, i);
        if (matches_mask(e, mask)) {
            queue_take(dp, i, event);
            return 1;
        }
    }
    return 0;
 }

static bool ev_is(XEvent *e, Window w, long mask, int type)
{
    if (type != 0 && ev_type(e) != type) return false;
    if (w != None && ev_window(e) != w) return false;
    if (mask && !matches_mask(e, mask)) return false;
    return true;
 }

static int take_first(Display *d, Window w, long mask, int type, XEvent *out)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (int i = 0; i < dp->qcount; i++) {
        XEvent *e = queue_at(dp, i);
        if (ev_is(e, w, mask, type)) {
            queue_take(dp, i, out);
            return 1;
        }
    }
    return 0;
 }

/* XInput2 delivers its events as "cookies": the event carries a small header
 * and XGetEventData() fetches the detail, XFreeEventData() releases it.  The
 * shim generates no generic events, so there is never anything to fetch, but
 * libXi resolves both symbols at load time and every client calls them for the
 * generic events it receives. */
/* XInput2 cookies expose their payload through the GenericEvent union arm;
 * checking and claiming that arm is kept at this audited union boundary. */
Bool XGetEventData(Display *d, XGenericEventCookie *cookie)
{
    if (!cookie || cookie->type != GenericEvent || !cookie->data) return False;
    /* Claimed: the client frees it with XFreeEventData.  Only the most
     * recently taken event's data can be claimed, as in libX11. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cookie_unclaimed != cookie->data) return False;
    dp->cookie_unclaimed = NULL;
    return True;
 }

void XFreeEventData(Display *d, XGenericEventCookie *cookie)
{
    (void)d;
    /* Only a cookie carries data; for any other event that word is some
     * other field. */
    if (!cookie || cookie->type != GenericEvent) return;
    free(cookie->data);
    cookie->data = NULL;
 }

int XWindowEvent(Display *d, Window w, long mask, XEvent *event)
{
    for (;;) {
        ensure_event(d);
        if (take_first(d, w, mask, 0, event)) return 1;
        XErrorEvent *__single ee = ((XErrorEvent *__single)(pop_error(d)));
        if (ee) {
            XErrorEvent copy = *ee;
            XErrorHandler h = mw_error_handler();
            if (h) h(d, &copy);
            continue;
        }
        if (MWD(d)->closed) { memset(event, 0, sizeof *event); return 0; }
        /* Nothing queued matches, but the queue may hold events for other
         * windows or masks.  ensure_event() only blocks on an empty queue, so
         * without this the loop spun at 100% CPU instead of waiting for the
         * event being asked for (Xlib leaves the other events queued). */
        mw_block_for_events(d);
    }
 }

int XCheckWindowEvent(Display *d, Window w, long mask, XEvent *event)
{
    mw_process_events(d, false);
    return take_first(d, w, mask, 0, event);
 }

int XCheckTypedWindowEvent(Display *d, Window w, int type, XEvent *event)
{
    mw_process_events(d, false);
    return take_first(d, w, 0, type, event);
 }

int XCheckTypedEvent(Display *d, int type, XEvent *event)
{
    mw_process_events(d, false);
    return take_first(d, None, 0, type, event);
 }

Bool XIfEvent(Display *d, XEvent *event, Bool (*pred)(Display *, XEvent *, XPointer), XPointer arg)
{
    for (;;) {
        ensure_event(d);
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        for (int i = 0; i < dp->qcount; i++) {
            XEvent *e = queue_at(dp, i);
            if (pred(d, e, arg)) {
                queue_take(dp, i, event);
                return True;
            }
        }
        XErrorEvent *__single ee = ((XErrorEvent *__single)(pop_error(d)));
        if (ee) {
            XErrorEvent copy = *ee;
            XErrorHandler h = mw_error_handler();
            if (h) h(d, &copy);
            continue;
        }
        if (dp->closed) return False;
        mw_block_for_events(d);
    }
 }

Bool XCheckIfEvent(Display *d, XEvent *event, Bool (*pred)(Display *, XEvent *, XPointer), XPointer arg)
{
    mw_process_events(d, false);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (int i = 0; i < dp->qcount; i++) {
        XEvent *e = queue_at(dp, i);
        if (pred(d, e, arg)) {
            queue_take(dp, i, event);
            return True;
        }
    }
    return False;
 }

Bool XPeekIfEvent(Display *d, XEvent *event, Bool (*pred)(Display *, XEvent *, XPointer), XPointer arg)
{
    for (;;) {
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        for (int i = 0; i < dp->qcount; i++) {
            XEvent *e = queue_at(dp, i);
            if (pred(d, e, arg)) { *event = *e; return True; }
        }
        if (dp->closed) return False;
        mw_block_for_events(d);
        if (dp->closed && dp->qcount == 0) return False;
    }
 }

/* Copying the caller's typed event into an XEvent union, assembling the
 * delivered event's common header, and inspecting ClientMessage arms all
 * require the legacy untagged-union access kept in this audited function. */
int XSendEvent(Display *d, Window w, Bool propagate, long event_mask, XEvent *event_in)
{
    /* The caller's event is not ours to modify (send_event is set on the
     * copy that is delivered). */
    unsigned int etype = MW_FORGE_PTR(const XAnyEvent *, event_in)->type & 0x7f;
    XEvent copy;
    memset(&copy, 0, sizeof copy);
    /* Callers pass the specific event structure, smaller than an XEvent;
     * copy only that type's size. */
    size_t evsz = mw_event_size((int)etype);
    for (size_t i = 0; i < evsz; i++)
        *MW_AT(unsigned char, &copy, i) = *MW_AT(const unsigned char, event_in, i);
    /* A cookie's data pointer is the sender's memory; the queue would free
     * it once the event is taken. */
    if (etype == GenericEvent)
        MW_FORGE_PTR(XGenericEventCookie *, &copy)->data = NULL;
    XEvent *event = &copy;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* PointerWindow and InputFocus name the window under the pointer and
     * the focus window -- or the pointer's window when it is inside the
     * focus window, as X defines InputFocus. */
    if (w == PointerWindow) {
        MwWindow *__single _Nullable pf = MW_FORGE_PTR(MwWindow *, dp->ptr_focus);
        w = pf ? pf->id : None;
    } else if (w == InputFocus) {
        MwWindow *__single _Nullable f = MW_FORGE_PTR(MwWindow *, dp->kbd_focus);
        MwWindow *__single _Nullable p = MW_FORGE_PTR(MwWindow *, dp->ptr_focus);
        MwWindow *__single _Nullable t = f;
        for (MwWindow *__single _Nullable a = p; f && a; a = MW_FORGE_PTR(MwWindow *, a->parent))
            if (a == f) { t = p; break; }
        w = t ? t->id : None;
    }
    MwWindow *__single _Nullable win = mw_window(d, w);
    if (MW_TRACE())
        fprintf(stderr, "MW: XSendEvent win=0x%lx prop=%d mask=0x%lx type=%d win_valid=%d\n",
                (unsigned long)w, propagate, event_mask,
                MW_FORGE_PTR(const XAnyEvent *, &copy)->type, win != NULL);
    if (!win) return 0;
    /* A window the DnD bridge created stands in for a client in another
     * process, so an event addressed to it has left this process: do not loop
     * it back to the sender.  Motif's drop receiver sends its
     * receiver-to-initiator messages (DROP_SITE_ENTER, DROP_FINISH, ...) to the
     * initiator's window; with that window here they came straight back and
     * Motif processed its own messages as an initiator, corrupting the drop
     * transfer (the dropped file list never got requested). */
    if (mw_dnd_owns_window(d, w)) return 1;
    /* Our synthetic XDND source window: the drop site's XdndStatus/XdndFinished
     * comes here; consume it rather than looping it back. */
    if (mw_xdnd_owns_window(d, w)) {
        if (etype == ClientMessage)
            mw_xdnd_client_message(d, MW_FORGE_PTR(XClientMessageEvent *, event));
        return 1;
    }
    /* A client asking the window manager to change a window state sends an
     * EWMH _NET_WM_STATE ClientMessage to the root window; we *are* the
     * window manager, so consume it and act on it rather than handing it
     * back to the client. */
    if (etype == ClientMessage && w == MWSCR(d)->root &&
        MW_FORGE_PTR(XClientMessageEvent *, event)->message_type ==
            mw_intern_atom(d, "_NET_WM_STATE", True)) {
        mw_wm_net_wm_state(d, MW_FORGE_PTR(XClientMessageEvent *, event));
        return 1;
    }
    /* Likewise _NET_WM_MOVERESIZE: a client-side-decorated window asks us to
     * start an interactive move/resize (this is how a Firefox title-bar drag
     * reaches the compositor). */
    if (etype == ClientMessage && w == MWSCR(d)->root &&
        MW_FORGE_PTR(XClientMessageEvent *, event)->message_type ==
            mw_intern_atom(d, "_NET_WM_MOVERESIZE", True)) {
        mw_wm_moveresize(d, MW_FORGE_PTR(XClientMessageEvent *, event));
        return 1;
    }
    XAnyEvent *any = MW_FORGE_PTR(XAnyEvent *, event);
    any->send_event = True;
    any->display = d;
    (void)propagate; (void)event_mask;
    /* Deliver unconditionally: this is an in-process server. */
    mw_put_event(d, event);
    return 1;
}

int XAllowEvents(Display *d, int mode, Time time)
{  (void)d; (void)mode; (void)time; return 1;  }

/* ------------------------------------------------------- synthetic events */

/* `event` is the window the notification is reported to: the window itself
 * (StructureNotify) or its parent (SubstructureNotify). */
/* Synthetic events are constructed in their typed struct then published as
 * XEvent; this is the audited XEvent union-assembly boundary. */
void mw_send_configure_notify_to(Display *d, MwWindow *win, Window event)
{

    XConfigureEvent ce;
    memset(&ce, 0, sizeof ce);
    ce.type = ConfigureNotify;
    ce.display = d;
    ce.event = event;
    ce.window = win->id;
    ce.x = win->x;
    ce.y = win->y;
    ce.width = win->w;
    ce.height = win->h;
    ce.border_width = win->border_width;
    ce.above = None;
    ce.override_redirect = win->override_redirect;
    ce.serial = MWD(d)->serial++;
    mw_put_event(d, MW_FORGE_PTR(XEvent *, &ce));
 }

void mw_send_configure_notify(Display *d, MwWindow *win)
{
    mw_send_configure_notify_to(d, win, win->id);
 }

/* Assemble an XClientMessageEvent (including its five-long data arm) and
 * publish it as the untagged XEvent union. */
void mw_send_client_message(Display *d, MwWindow *win, Atom type,
                            long d0, long d1, long d2, long d3, long d4)
{

    XClientMessageEvent cm;
    memset(&cm, 0, sizeof cm);
    cm.type = ClientMessage;
    cm.display = d;
    cm.window = win->id;
    cm.message_type = type;
    cm.format = 32;
    cm.data.l[0] = d0;
    cm.data.l[1] = d1;
    cm.data.l[2] = d2;
    cm.data.l[3] = d3;
    cm.data.l[4] = d4;
    cm.serial = MWD(d)->serial++;
    mw_put_event(d, MW_FORGE_PTR(XEvent *, &cm));
 }
