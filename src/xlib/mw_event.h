/* mw_event.h — audited XEvent member views.
 *
 * Real Xorg libX11 defines XEvent as an untagged public union.  Safe C cannot
 * prove which union member is live, so taking the address of a member from an
 * XEvent storage object requires a cast through __unsafe.  Keeping XEvent as
 * the exact real-Xlib public ABI union is the only way to interoperate with
 * Xlib-ABI clients; each accessor below is the minimal, single-cast boundary
 * and every caller still keeps surrounding field accesses checked.
 */
#ifndef MW_EVENT_H
#define MW_EVENT_H

#include <X11/Xlib.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XInput2.h>

static inline XEvent *mw_event_from_member(const void *p)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XEvent *)p; }
}
/* XEvent's untagged public union members differ in size; assembling a
 * delivered event copies exactly mw_event_size(type) bytes from the member
 * structure.  This is the required Xlib ABI byte view. */
static inline void mw_event_copy_bytes(XEvent *dst, const void *src, size_t n)
{
    /* Public XEvent byte view required by libX11 ABI. */
    __unsafe { __builtin_memcpy(dst, src, n); }
}
static inline XAnyEvent *mw_event_any(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XAnyEvent *)e; }
}
static inline const XAnyEvent *mw_event_any_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XAnyEvent *)e; }
}
static inline XGenericEventCookie *mw_event_cookie(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XGenericEventCookie *)e; }
}
/* XGenericEventCookie.data is a public Xlib ABI void * carrying an owned
 * extension event payload; this single-cast helper preserves that ABI. */
static inline void *mw_event_cookie_data(const void *p)
{
    /* Public Xlib XGenericEventCookie.data void* ABI boundary. */
    __unsafe { return __unsafe_forge_single(void *, p); }
}
static inline XClientMessageEvent *mw_event_client(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XClientMessageEvent *)e; }
}
static inline const XClientMessageEvent *mw_event_client_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XClientMessageEvent *)e; }
}
/* XClientMessageEvent.data is a public Xorg ABI union of byte/short/long
 * views; returning the long-view array requires this documented cast. */
static inline long *__counted_by(5) mw_event_client_data_l(XClientMessageEvent *cm)
{
    return cm->data.l;
}
static inline XConfigureEvent *mw_event_configure(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XConfigureEvent *)e; }
}
static inline XExposeEvent *mw_event_expose(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XExposeEvent *)e; }
}
static inline const XExposeEvent *mw_event_expose_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XExposeEvent *)e; }
}
static inline XButtonEvent *mw_event_button(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XButtonEvent *)e; }
}
static inline XCrossingEvent *mw_event_crossing(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XCrossingEvent *)e; }
}
static inline XMotionEvent *mw_event_motion(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XMotionEvent *)e; }
}
static inline const XMotionEvent *mw_event_motion_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XMotionEvent *)e; }
}
static inline XPropertyEvent *mw_event_property(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XPropertyEvent *)e; }
}
static inline XSelectionEvent *mw_event_selection(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XSelectionEvent *)e; }
}
static inline XSelectionClearEvent *mw_event_selection_clear(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XSelectionClearEvent *)e; }
}
static inline const XSelectionRequestEvent *mw_event_selection_request_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XSelectionRequestEvent *)e; }
}
static inline XSelectionRequestEvent *mw_event_selection_request(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XSelectionRequestEvent *)e; }
}
static inline XKeyEvent *mw_event_key(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XKeyEvent *)e; }
}
static inline const XKeyEvent *mw_event_key_const(const XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (const XKeyEvent *)e; }
}
static inline XReparentEvent *mw_event_reparent(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XReparentEvent *)e; }
}
static inline XUnmapEvent *mw_event_unmap(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XUnmapEvent *)e; }
}
static inline XDamageNotifyEvent *mw_event_damage(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XDamageNotifyEvent *)e; }
}
static inline XFixesSelectionNotifyEvent *mw_event_fixes_selection(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XFixesSelectionNotifyEvent *)e; }
}
static inline XShmCompletionEvent *mw_event_shm_completion(XEvent *e)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XShmCompletionEvent *)e; }
}
/* XI2 event cookie payloads are public XGenericEventCookie.data pointers;
 * recover the concrete XI2 event types at the same Xlib ABI boundary. */
static inline XIEnterEvent *mw_event_xi_enter(void *p)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XIEnterEvent *)p; }
}
static inline XIDeviceEvent *mw_event_xi_device(void *p)
{
    /* Public XEvent member cast required by libX11 ABI. */
    __unsafe { return (XIDeviceEvent *)p; }
}
#endif /* MW_EVENT_H */
