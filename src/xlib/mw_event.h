/* mw_event.h — audited XEvent member views.
 *
 * Real Xorg libX11's installed <X11/Xlib.h> defines XEvent as an untagged
 * public C union.  Safe C tracks one live union member and cannot prove which
 * arm an event delivered through XNextEvent/XSendEvent occupies; changing
 * XEvent to a tagged layout or annotating the system header would break
 * source and binary compatibility with real Xlib clients and produce a
 * different public ABI.  The two views helpers below perform the single
 * zero-cost reinterpretation of the union object into every member type
 * declared by the real header; callers keep all field bounds and lifetime
 * checks on the resulting typed event.  No macro hides these escapes and no
 * runtime work is added (static inline dead members fold away). */
#ifndef MW_EVENT_H
#define MW_EVENT_H

#include <X11/Xlib.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XInput2.h>

struct MwEventViews {
    XEvent *event;
    XAnyEvent *any;
    XGenericEventCookie *cookie;
    XClientMessageEvent *client;
    XConfigureEvent *configure;
    XExposeEvent *expose;
    XButtonEvent *button;
    XCrossingEvent *crossing;
    XMotionEvent *motion;
    XPropertyEvent *property;
    XSelectionEvent *selection;
    XSelectionClearEvent *selection_clear;
    XSelectionRequestEvent *selection_request;
    XKeyEvent *key;
    XReparentEvent *reparent;
    XUnmapEvent *unmap;
    XDamageNotifyEvent *damage;
    XFixesSelectionNotifyEvent *fixes_selection;
    XShmCompletionEvent *shm_completion;
    XIEnterEvent *xi_enter;
    XIDeviceEvent *xi_device;
    const XEvent *cevent;
    const XAnyEvent *cany;
    const XClientMessageEvent *cclient;
    const XExposeEvent *cexpose;
    const XMotionEvent *cmotion;
    const XSelectionRequestEvent *cselection_request;
    const XKeyEvent *ckey;
    void *cookie_data;
};

/* XEvent is the live arm of the untagged public XEvent union; real Xlib ABI
 * supplies only the union object.  Safe C rejects casting a pointer to a
 * union that holds pointers into its member structs, rejects partial copies
 * of pointer-holding unions ("copied or cleared only whole"), and a tagged
 * union would change the public layout/ABI.  This one audited operation names
 * every exact member type (including const views and the opaque cookie
 * payload) and performs the arm-sized public event copy when requested; all
 * later field access remains typed and bounds-checked. */
static inline struct MwEventViews
mw_event_abi_op(const void *_Nullable p, XEvent *_Nullable copy_dst,
                const void *_Nullable copy_src, size_t n)
{
    struct MwEventViews v = {0};
    __unsafe {
        if (p) {
            const XEvent *ce = (const XEvent *)p;
            XEvent *e = (XEvent *)p;
            v.event = e;
            v.any = (XAnyEvent *)e;
            v.cookie = (XGenericEventCookie *)e;
            v.client = (XClientMessageEvent *)e;
            v.configure = (XConfigureEvent *)e;
            v.expose = (XExposeEvent *)e;
            v.button = (XButtonEvent *)e;
            v.crossing = (XCrossingEvent *)e;
            v.motion = (XMotionEvent *)e;
            v.property = (XPropertyEvent *)e;
            v.selection = (XSelectionEvent *)e;
            v.selection_clear = (XSelectionClearEvent *)e;
            v.selection_request = (XSelectionRequestEvent *)e;
            v.key = (XKeyEvent *)e;
            v.reparent = (XReparentEvent *)e;
            v.unmap = (XUnmapEvent *)e;
            v.damage = (XDamageNotifyEvent *)e;
            v.fixes_selection = (XFixesSelectionNotifyEvent *)e;
            v.shm_completion = (XShmCompletionEvent *)e;
            v.xi_enter = (XIEnterEvent *)e;
            v.xi_device = (XIDeviceEvent *)e;
            v.cevent = ce;
            v.cany = (const XAnyEvent *)ce;
            v.cclient = (const XClientMessageEvent *)ce;
            v.cexpose = (const XExposeEvent *)ce;
            v.cmotion = (const XMotionEvent *)ce;
            v.cselection_request = (const XSelectionRequestEvent *)ce;
            v.ckey = (const XKeyEvent *)ce;
            v.cookie_data = __unsafe_forge_single(void *, p);
        }
        if (copy_dst && copy_src && n)
            __builtin_memcpy(copy_dst, copy_src, n);
    }
    return v;
}
static inline struct MwEventViews mw_event_views(const void *p)
{
    return mw_event_abi_op(p, NULL, NULL, 0);
}
static inline XEvent *mw_event_from_member(const void *p)
{
    return mw_event_views(p).event;
}
/* XEvent's untagged public union members differ in size; assembling a
 * delivered event copies exactly mw_event_size(type) bytes from the member
 * structure.  This is the required Xlib ABI byte view. */
static inline void mw_event_copy_bytes(XEvent *dst, const void *src, size_t n)
{
    (void)mw_event_abi_op(NULL, dst, src, n);
}
static inline XAnyEvent *mw_event_any(XEvent *e)
{
    return mw_event_views(e).any;
}
static inline const XAnyEvent *mw_event_any_const(const XEvent *e)
{
    return mw_event_views(e).cany;
}
static inline XGenericEventCookie *mw_event_cookie(XEvent *e)
{
    return mw_event_views(e).cookie;
}
/* XGenericEventCookie.data is a public Xlib ABI void * carrying an owned
 * extension event payload; this single-cast helper preserves that ABI. */
static inline void *mw_event_cookie_data(const void *p)
{
    /* XGenericEventCookie.data is declared as plain void * by real Xorg
     * Xlib.h while XGetEventData returns an owned extension payload; the
     * shared XEvent ABI view restores the opaque pointer contract. */
    return mw_event_views(p).cookie_data;
}
static inline XClientMessageEvent *mw_event_client(XEvent *e)
{
    return mw_event_views(e).client;
}
static inline const XClientMessageEvent *mw_event_client_const(const XEvent *e)
{
    return mw_event_views(e).cclient;
}
/* XClientMessageEvent.data is a public Xorg ABI union of byte/short/long
 * views; returning the long-view array requires this documented cast. */
static inline long *__counted_by(5) mw_event_client_data_l(XClientMessageEvent *cm)
{
    return cm->data.l;
}
static inline XConfigureEvent *mw_event_configure(XEvent *e)
{
    return mw_event_views(e).configure;
}
static inline XExposeEvent *mw_event_expose(XEvent *e)
{
    return mw_event_views(e).expose;
}
static inline const XExposeEvent *mw_event_expose_const(const XEvent *e)
{
    return mw_event_views(e).cexpose;
}
static inline XButtonEvent *mw_event_button(XEvent *e)
{
    return mw_event_views(e).button;
}
static inline XCrossingEvent *mw_event_crossing(XEvent *e)
{
    return mw_event_views(e).crossing;
}
static inline XMotionEvent *mw_event_motion(XEvent *e)
{
    return mw_event_views(e).motion;
}
static inline const XMotionEvent *mw_event_motion_const(const XEvent *e)
{
    return mw_event_views(e).cmotion;
}
static inline XPropertyEvent *mw_event_property(XEvent *e)
{
    return mw_event_views(e).property;
}
static inline XSelectionEvent *mw_event_selection(XEvent *e)
{
    return mw_event_views(e).selection;
}
static inline XSelectionClearEvent *mw_event_selection_clear(XEvent *e)
{
    return mw_event_views(e).selection_clear;
}
static inline const XSelectionRequestEvent *mw_event_selection_request_const(const XEvent *e)
{
    return mw_event_views(e).cselection_request;
}
static inline XSelectionRequestEvent *mw_event_selection_request(XEvent *e)
{
    return mw_event_views(e).selection_request;
}
static inline XKeyEvent *mw_event_key(XEvent *e)
{
    return mw_event_views(e).key;
}
static inline const XKeyEvent *mw_event_key_const(const XEvent *e)
{
    return mw_event_views(e).ckey;
}
static inline XReparentEvent *mw_event_reparent(XEvent *e)
{
    return mw_event_views(e).reparent;
}
static inline XUnmapEvent *mw_event_unmap(XEvent *e)
{
    return mw_event_views(e).unmap;
}
static inline XDamageNotifyEvent *mw_event_damage(XEvent *e)
{
    return mw_event_views(e).damage;
}
static inline XFixesSelectionNotifyEvent *mw_event_fixes_selection(XEvent *e)
{
    return mw_event_views(e).fixes_selection;
}
static inline XShmCompletionEvent *mw_event_shm_completion(XEvent *e)
{
    return mw_event_views(e).shm_completion;
}
/* XI2 event cookie payloads are public XGenericEventCookie.data pointers;
 * recover the concrete XI2 event types at the same Xlib ABI boundary. */
static inline XIEnterEvent *mw_event_xi_enter(void *p)
{
    return mw_event_views(p).xi_enter;
}
static inline XIDeviceEvent *mw_event_xi_device(void *p)
{
    return mw_event_views(p).xi_device;
}
#endif /* MW_EVENT_H */
