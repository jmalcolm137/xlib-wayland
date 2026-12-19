/* test_internal.c — unit tests that reach into the shim's internals
 * (internal.h): the event queue, window destruction, keymap updates and the
 * wire helpers that extension libraries call.  Needs a compositor (run by
 * `meson test` through tests/with-compositor.sh). */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"
#include "xlibint_decls.h"
#include "utf8.h"

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <wayland-cursor.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <pthread.h>
#include <time.h>

#include "harness.h"

int _XRead32(Display *d, long *data, long len);

static Bool any_event(Display *d, XEvent *e, XPointer a)
{
 (void)d; (void)e; (void)a; return True;
 }
static const XAnyEvent *ev_any(const XEvent *e)
{
    return mw_event_any_const(e);
}
static XClientMessageEvent *ev_client(XEvent *e)
{
    return mw_event_client(e);
}
static XExposeEvent *ev_expose(XEvent *e)
{
    return mw_event_expose(e);
}
static XConfigureEvent *ev_configure(XEvent *e)
{
    return mw_event_configure(e);
}
static XCrossingEvent *ev_crossing(XEvent *e)
{
    return mw_event_crossing(e);
}
/* Legacy XPointer callback closures use the public Xlib XPointer callback ABI. */
static XPointer xptr_word(uintptr_t v)
{
    __unsafe { return __unsafe_forge_single(XPointer, (void *)v); }
}
/* Generated Wayland listener function pointers expect a nonnull opaque proxy
 * pointer; these direct callback invocations only exercise the event body and
 * never dereference it, so the legacy zero token restores that argument type. */
static struct zwp_text_input_v3 *__single ti_stub(void)
{
    __unsafe {
        return __unsafe_forge_single(struct zwp_text_input_v3 *, (void *)0);
    }
}
/* XModifierKeymap stores its raw KeyCode array in the public Xlib struct;
 * restore the bounded view after computing its checked element count. */
static KeyCode *__bidi_indexable modifier_keys(XModifierKeymap *mm)
{
    size_t n = (size_t)mm->max_keypermod * 8;
    (void)n;
    __unsafe {
        return __unsafe_forge_bidi_indexable(KeyCode *, mm->modifiermap, n);
    }
}

static bool contains_raw(const char *__null_terminated _Nullable s,
                         const char *__null_terminated _Nullable needle)
{
    if (!s || !needle) return false;
    const char *__bidi_indexable sv = __null_terminated_to_indexable(s);
    const char *__bidi_indexable nv = __null_terminated_to_indexable(needle);
    size_t nlen = 0;
    while (nv[nlen] != 0) nlen++;
    for (size_t i = 0;; i++) {
        char c = sv[i];
        if (c == 0) return false;
        bool match = true;
        for (size_t j = 0; j < nlen; j++)
            if (sv[i + j] != nv[j]) {
                match = false;
                break;
            }
        if (match) return true;
    }
}

static void drain(Display *d)
{
    XEvent ev;
    XSync(d, False);
    while (XCheckIfEvent(d, &ev, any_event, NULL)) {}
}

static void put_client_message(Display *d, Window w, long tag)
{
    XClientMessageEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.type = ClientMessage;
    ev.window = w;
    ev.format = 32;
    ev.data.l[0] = tag;
    mw_put_event(d, mw_event_from_member(&ev));
}

static void put_expose(Display *d, Window w, int x, int y, int wd, int ht,
                       int count, Bool send)
{
    XExposeEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.type = Expose;
    ev.window = w;
    ev.x = x; ev.y = y;
    ev.width = wd; ev.height = ht;
    ev.count = count;
    ev.send_event = send;
    mw_put_event(d, mw_event_from_member(&ev));
}

static Bool is_tag(Display *d, XEvent *e, XPointer a)
{
    (void)d;
    return ev_any(e)->type == ClientMessage &&
           mw_event_client_const(e)->data.l[0] == (long)a;
}

/* QLength() reads dp->qlen directly; every way of taking an event out of the
 * queue has to keep it equal to the real count. */
static void check_queue_length(Display *d, Window w)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    drain(d);
    for (long i = 0; i < 6; i++) put_client_message(d, w, i);
    CHECK(dp->qlen == 6);
    XEvent ev;
    CHECK(XCheckIfEvent(d, &ev, is_tag, xptr_word(3)) &&
          ev_client(&ev)->data.l[0] == 3);
    CHECK(dp->qlen == 5 && dp->qcount == 5);
    CHECK(XCheckTypedEvent(d, ClientMessage, &ev) &&
          ev_client(&ev)->data.l[0] == 0);
    CHECK(dp->qlen == 4);
    CHECK(XCheckTypedWindowEvent(d, w, ClientMessage, &ev));
    CHECK(dp->qlen == 3);
    CHECK(XIfEvent(d, &ev, is_tag, xptr_word(5)) &&
          ev_client(&ev)->data.l[0] == 5);
    CHECK(dp->qlen == 2);
    /* The remaining order is preserved: 2, 4. */
    XNextEvent(d, &ev);
    CHECK(ev_client(&ev)->data.l[0] == 2 && dp->qlen == 1);
    XNextEvent(d, &ev);
    CHECK(ev_client(&ev)->data.l[0] == 4 && dp->qlen == 0);

    /* A mask of 0 matches nothing (libX11), so it must not take events. */
    put_client_message(d, w, 9);
    put_expose(d, w, 0, 0, 1, 1, 0, False);
    CHECK(!XCheckMaskEvent(d, 0, &ev));
    CHECK(XCheckMaskEvent(d, ExposureMask, &ev) &&
          ev_any(&ev)->type == Expose);
    CHECK(dp->qlen == 1);
    drain(d);
}

/* XPutBackEvent on a full queue: the event goes to the head exactly once. */
static void check_put_back(Display *d, Window w)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    drain(d);
    int cap = dp->qcap;
    for (long i = 0; i < cap; i++) put_client_message(d, w, i);
    CHECK(dp->qcount == cap);
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    XClientMessageEvent *cm = ev_client(&ev);
    cm->type = ClientMessage;
    cm->window = w;
    cm->data.l[0] = -1;
    XPutBackEvent(d, &ev);
    CHECK(dp->qcount == cap + 1 && dp->qlen == cap + 1);
    XNextEvent(d, &ev);
    CHECK(ev_client(&ev)->data.l[0] == -1);
    int dup = 0, n = 0;
    long last = -1;
    bool ordered = true;
    while (XCheckIfEvent(d, &ev, any_event, NULL)) {
        if (ev_any(&ev)->type != ClientMessage) continue;
        long tag = ev_client(&ev)->data.l[0];
        if (tag == -1) dup++;
        if (tag != last + 1) ordered = false;
        last = tag;
        n++;
    }
    CHECK(dup == 0 && n == cap && ordered);
}

/* Expose coalescing must keep every area: the merged event covers the union
 * (bounding box) of what was queued.  Exposes sent by a client are not
 * merged. */
static void check_expose_coalescing(Display *d, Window w)
{
    drain(d);
    put_expose(d, w, 0, 0, 10, 10, 1, False);
    put_expose(d, w, 50, 60, 10, 10, 0, False);   /* disjoint, same size */
    put_expose(d, w, 5, 5, 2, 2, 0, False);       /* smaller, inside */
    XEvent ev;
    int n = 0;
    while (XCheckTypedWindowEvent(d, w, Expose, &ev)) {
        n++;
        XExposeEvent *xe = ev_expose(&ev);
        CHECK(xe->x == 0 && xe->y == 0);
        CHECK(xe->width == 60 && xe->height == 70);
        CHECK(xe->count == 0);
    }
    CHECK(n == 1);

    put_expose(d, w, 0, 0, 10, 10, 0, True);
    put_expose(d, w, 20, 20, 10, 10, 0, True);
    n = 0;
    while (XCheckTypedWindowEvent(d, w, Expose, &ev)) n++;
    CHECK(n == 2);
}

/* A parent selecting SubstructureNotify gets its own copy of a child's
 * ConfigureNotify (event = parent); it must not be merged into the child's. */
static void check_configure_notify(Display *d, Window root)
{
    Window p = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window c = XCreateSimpleWindow(d, p, 0, 0, 10, 10, 0, 0, 0);
    XSelectInput(d, p, SubstructureNotifyMask);
    XSelectInput(d, c, StructureNotifyMask);
    drain(d);
    XMoveResizeWindow(d, c, 3, 4, 20, 30);
    XMoveResizeWindow(d, c, 5, 6, 25, 35);
    XEvent ev;
    int to_parent = 0, to_child = 0;
    while (XCheckTypedEvent(d, ConfigureNotify, &ev)) {
        XConfigureEvent *xc = ev_configure(&ev);
        CHECK(xc->window == c);
        if (xc->event == p) to_parent++;
        if (xc->event == c) to_child++;
        CHECK(xc->width == 25 && xc->x == 5);
    }
    CHECK(to_parent == 1 && to_child == 1);
    XDestroyWindow(d, p);
    drain(d);
}

static void check_window_tree(Display *d, Window root)
{

    /* Destroying the root is a no-op in X. */
    XDestroyWindow(d, root);
    CHECK(mw_window(d, root) != NULL);

    /* A mapped window under an unmapped parent is IsUnviewable. */
    Window p = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window c = XCreateSimpleWindow(d, p, 10, 20, 30, 30, 0, 0, 0);
    XMapWindow(d, c);
    XWindowAttributes wa;
    XGetWindowAttributes(d, c, &wa);
    CHECK(wa.map_state == IsUnviewable);
    XGetWindowAttributes(d, p, &wa);
    CHECK(wa.map_state == IsUnmapped);
    /* ... and viewable once the parent is mapped too (the root, which is
     * never mapped itself, must not make everything look unviewable). */
    XMapWindow(d, p);
    XGetWindowAttributes(d, c, &wa);
    CHECK(wa.map_state == IsViewable);
    XGetWindowAttributes(d, p, &wa);
    CHECK(wa.map_state == IsViewable);
    XGetWindowAttributes(d, root, &wa);
    CHECK(wa.map_state == IsViewable);
    XUnmapWindow(d, p);

    /* XTranslateCoordinates names the child of dest under the point. */
    int dx, dy; Window child = 0;
    CHECK(XTranslateCoordinates(d, p, p, 15, 25, &dx, &dy, &child));
    CHECK(dx == 15 && dy == 25 && child == c);
    CHECK(XTranslateCoordinates(d, p, p, 90, 90, &dx, &dy, &child));
    CHECK(child == None);

    /* Destroying a selection owner gives the selection up. */
    Atom sel = XInternAtom(d, "MW_TEST_SELECTION", False);
    XSetSelectionOwner(d, sel, c, CurrentTime);
    CHECK(XGetSelectionOwner(d, sel) == c);

    /* A popup anchored to a window must not keep pointing at it. */
    Window menu = XCreateSimpleWindow(d, root, 0, 0, 10, 10, 0, 0, 0);
    MwWindow *__single _Nullable mw = mw_window(d, menu);
    if (!mw) return;
    mw->popup_parent = mw_window(d, p);

    XDestroyWindow(d, p);
    CHECK(XGetSelectionOwner(d, sel) == None);
    CHECK(mw->popup_parent == NULL);
    XDestroyWindow(d, menu);
    drain(d);
 }

/* XSetInputFocus reports the change with FocusOut / FocusIn. */
static void check_focus_events(Display *d, Window root)
{
    Window top = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window a = XCreateSimpleWindow(d, top, 0, 0, 10, 10, 0, 0, 0);
    Window b = XCreateSimpleWindow(d, top, 20, 0, 10, 10, 0, 0, 0);
    XSelectInput(d, a, FocusChangeMask);
    XSelectInput(d, b, FocusChangeMask);
    XMapSubwindows(d, top);
    XMapWindow(d, top);
    XSetInputFocus(d, a, RevertToParent, CurrentTime);
    drain(d);
    XSetInputFocus(d, b, RevertToParent, CurrentTime);
    XEvent ev;
    CHECK(XCheckTypedWindowEvent(d, a, FocusOut, &ev));
    CHECK(XCheckTypedWindowEvent(d, b, FocusIn, &ev));
    Window f; int rev;
    XGetInputFocus(d, &f, &rev);
    CHECK(f == b);
    XDestroyWindow(d, top);
    drain(d);
}

/* _XRead32's length is in wire bytes (libXi/libXrandr pass nCrtcs << 2); the
 * buffer holds len/4 longs.  It used to write len longs. */
static void check_read32(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    uint32_t wire[3] = { 1, 0xfffffffeu, 0x12345678 };
    unsigned char *__bidi_indexable wirebuf = malloc(sizeof wire);
    if (!wirebuf) return;
    memcpy(wirebuf, wire, sizeof wire);
    dp->xi2_data_len = sizeof wire;
    dp->xi2_data = wirebuf;
    dp->xi2_data_off = 0;
    long out[5] = { 0, 0, 0, 0x5a5a, 0x5a5a };
    _XRead32(d, out, 12);
    CHECK(out[0] == 1 && out[1] == -2 && out[2] == 0x12345678);
    CHECK(out[3] == 0x5a5a && out[4] == 0x5a5a);
    CHECK(dp->xi2_data == NULL);
 }

/* XISelectEvents' window is a CARD32 on the wire. */
static void check_xi2_select(Display *d, Window w)
{

    unsigned char req[20];
    memset(req, 0xee, sizeof req);           /* garbage around the fields */
    req[0] = 131;                            /* MW_XI_OPCODE */
    req[1] = 46;                             /* X_XISelectEvents */
    uint32_t w32 = (uint32_t)w;
    memcpy(&req[4], &w32, 4);
    unsigned short num = 1, dev = 0, words = 1;
    memcpy(&req[8], &num, 2);
    memcpy(&req[12], &dev, 2);
    memcpy(&req[14], &words, 2);
    memset(&req[16], 0, 4);
    req[16] = 1u << 4;                       /* XI_ButtonPress = 4 */
    mw_xi2_request(d, req, sizeof req);
    CHECK(mw_xi2_selected(d, w, 4));
    CHECK(!mw_xi2_selected(d, w, 5));
 }

static void check_buttons(void)
{

    CHECK(mw_wl_button_to_x(0x110) == 1);    /* BTN_LEFT */
    CHECK(mw_wl_button_to_x(0x112) == 2);    /* BTN_MIDDLE */
    CHECK(mw_wl_button_to_x(0x111) == 3);    /* BTN_RIGHT */
    CHECK(mw_wl_button_to_x(0x113) == 8);    /* BTN_SIDE: past the wheel */
    CHECK(mw_wl_button_to_x(0x114) == 9);    /* BTN_EXTRA */
    CHECK(mw_wl_button_to_x(0x100) == 0);    /* BTN_0: not a mouse button */
 }

static int keymap_fd(const char *layout)
{
    struct xkb_context *__single _Nullable ctx =
        ((struct xkb_context *__single _Nullable)(xkb_context_new(XKB_CONTEXT_NO_FLAGS)));
    if (!ctx) return -1;
    struct xkb_rule_names names = { .rules = "evdev", .model = "pc105",
                                    .layout = layout };
    struct xkb_keymap *__single _Nullable km =
        ((struct xkb_keymap *__single _Nullable)(xkb_keymap_new_from_names(ctx, &names, 0)));
    if (!km) { xkb_context_unref(ctx); return -1; }
    char *__single _Nullable raw =
        xkb_keymap_get_as_string(km, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!raw) { xkb_keymap_unref(km); xkb_context_unref(ctx); return -1; }
    const char *__null_terminated str = mw_xlib_cstr(raw);
    int fd = memfd_create("mw-keymap", MFD_CLOEXEC);
    size_t len = strlen(str) + 1;
    const char *__bidi_indexable wbuf = __null_terminated_to_indexable(str);
    if (fd >= 0 && write(fd, wbuf, len) != (ssize_t)len) { close(fd); fd = -1; }
    free(raw);
    xkb_keymap_unref(km);
    xkb_context_unref(ctx);
    return fd;
}

static void check_keymap(Display *d, Window w)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* A keymap that fails to compile leaves the working one in place (it used
     * to leave xkb_state pointing at the freed keymap). */
    struct xkb_keymap *__single before = ((struct xkb_keymap *__single)(dp->xkb_keymap));
    struct xkb_state *__single before_state = ((struct xkb_state *__single)(dp->xkb_state));
    int bad = memfd_create("mw-bad-keymap", MFD_CLOEXEC);
    const char junk[] = "this is not a keymap";
    CHECK(write(bad, junk, sizeof junk) == (ssize_t)sizeof junk);
    mw_keymap_init_fd(d, bad, sizeof junk, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1);
    close(bad);
    CHECK(dp->xkb_keymap == before && dp->xkb_state == before_state);

    /* A French keymap: é is a Latin-1 keysym. */
    int fd = keymap_fd("fr");
    if (fd < 0) { NOTE("no 'fr' layout; skipping keymap checks"); return; }
    off_t size = lseek(fd, 0, SEEK_END);
    mw_keymap_init_fd(d, fd, (uint32_t)size, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1);
    close(fd);
    CHECK(dp->xkb_keymap != before);

    /* The modifier map follows the new keymap (it used to keep the one built
     * from the default keymap at XOpenDisplay). */
    XModifierKeymap *__single mm = ((XModifierKeymap *__single)(XGetModifierMapping(d)));
    CHECK(mm != NULL);
    if (mm) {
        KeyCode ctrl = XKeysymToKeycode(d, XK_Control_L);
        bool found = false;
        KeyCode *__bidi_indexable mk = modifier_keys(mm);
        for (int i = 0; i < mm->max_keypermod; i++)
            if (mk[ControlMapIndex * mm->max_keypermod + i] == ctrl)
                found = true;
        CHECK(found);
        XFreeModifiermap(mm);
    }

    KeyCode kc = XKeysymToKeycode(d, XK_eacute);
    CHECK(kc != 0);
    if (kc) {
        XKeyEvent ke;
        memset(&ke, 0, sizeof ke);
        ke.type = KeyPress; ke.display = d; ke.window = w; ke.keycode = kc;
        char buf[8]; KeySym ks; Status st;
        /* XLookupString is Latin-1 ... */
        int n = XLookupString(&ke, buf, sizeof buf, &ks, NULL);
        CHECK(n == 1 && (unsigned char)buf[0] == 0xe9 && ks == XK_eacute);
        /* ... Xutf8LookupString must hand back UTF-8. */
        n = Xutf8LookupString(NULL, &ke, buf, sizeof buf, &ks, &st);
        CHECK(n == 2 && (unsigned char)buf[0] == 0xc3 &&
              (unsigned char)buf[1] == 0xa9 && st == XLookupBoth);
        wchar_t wb[2];
        n = XwcLookupString(NULL, &ke, wb, 2, &ks, &st);
        CHECK(n == 1 && wb[0] == 0xe9);
    }

    /* XkbGetMap walks every keycode up to 255; a KeyCode loop counter used
     * to wrap and never finish.  alarm() turns a hang into a failure. */
    alarm(10);
    XkbDescPtr xkb = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
    alarm(0);
    CHECK(xkb != NULL);
    if (xkb) {
        CHECK(xkb->max_key_code == 255 && xkb->min_key_code >= 8);
        XkbFreeKeyboard(xkb, 0, True);
    }
}

static void check_input_matching(Display *d, Window w)
{

    /* Passive grab modifiers: exact key modifiers, locks ignored. */
    CHECK(mw_grab_mods_match(ControlMask, ControlMask));
    CHECK(!mw_grab_mods_match(ControlMask, 0));
    CHECK(!mw_grab_mods_match(0, ControlMask));
    CHECK(mw_grab_mods_match(ControlMask, ControlMask | LockMask | Mod2Mask));
    CHECK(!mw_grab_mods_match(ControlMask, ControlMask | ShiftMask));
    CHECK(mw_grab_mods_match(AnyModifier, ShiftMask | Mod1Mask));
    CHECK(mw_grab_mods_match(0, Button1Mask));       /* buttons are not mods */

    /* Motion selection. */
    CHECK(mw_motion_selected(PointerMotionMask, 0));
    CHECK(!mw_motion_selected(ButtonMotionMask, 0));
    CHECK(mw_motion_selected(ButtonMotionMask, Button2Mask));
    CHECK(mw_motion_selected(Button1MotionMask, Button1Mask));
    CHECK(!mw_motion_selected(Button1MotionMask, Button3Mask));
    CHECK(!mw_motion_selected(ButtonPressMask, Button1Mask));

    /* Grabbing the same combination twice keeps one entry, and ungrabbing
     * honours the modifiers. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int before = 0;
    for (MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs)); g; g = g->next) before++;
    XGrabButton(d, Button1, ControlMask, w, False, ButtonPressMask,
                GrabModeAsync, GrabModeAsync, None, None);
    XGrabButton(d, Button1, ControlMask, w, False, ButtonPressMask,
                GrabModeAsync, GrabModeAsync, None, None);
    XGrabButton(d, Button1, ShiftMask, w, False, ButtonPressMask,
                GrabModeAsync, GrabModeAsync, None, None);
    int n = 0;
    for (MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs)); g; g = g->next) n++;
    CHECK(n == before + 2);
    XUngrabButton(d, Button1, ShiftMask, w);
    n = 0;
    bool ctrl_left = false;
    for (MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs)); g; g = g->next) {
        n++;
        if (g->window == w && g->modifiers == ControlMask) ctrl_left = true;
    }
    CHECK(n == before + 1 && ctrl_left);
    XUngrabButton(d, AnyButton, AnyModifier, w);
    n = 0;
    for (MwBtnGrab *__single g = ((MwBtnGrab *__single)(dp->btn_grabs)); g; g = g->next) n++;
    CHECK(n == before);
 }

/* Event propagation: the first ancestor that selected the event, unless a
 * window on the way blocks it with do_not_propagate_mask. */
static void check_propagation(Display *d, Window root)
{

    Window top = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window mid = XCreateSimpleWindow(d, top, 10, 10, 80, 80, 0, 0, 0);
    Window leaf = XCreateSimpleWindow(d, mid, 5, 5, 20, 20, 0, 0, 0);
    MwWindow *__single _Nullable t = mw_window(d, top), *m = mw_window(d, mid), *l = mw_window(d, leaf);
    if (!t || !m || !l) return;
    XSelectInput(d, top, ButtonPressMask | KeyPressMask);
    XSelectInput(d, mid, Button1MotionMask);
    Window sub = 1;
    CHECK(mw_propagate(l, ButtonPressMask, 0, &sub) == t && sub == mid);
    CHECK(mw_propagate(t, ButtonPressMask, 0, &sub) == t && sub == None);
    /* Motion: Button1MotionMask on mid applies only with button 1 held. */
    long motion = PointerMotionMask | ButtonMotionMask | Button1MotionMask |
                  Button2MotionMask | Button3MotionMask | Button4MotionMask |
                  Button5MotionMask;
    CHECK(mw_propagate(l, motion, Button1Mask, &sub) == m && sub == leaf);
    CHECK(mw_propagate(l, motion, 0, &sub) == NULL);
    /* do_not_propagate on mid stops the press there. */
    XSetWindowAttributes a;
    a.do_not_propagate_mask = ButtonPressMask;
    XChangeWindowAttributes(d, mid, CWDontPropagate, &a);
    CHECK(mw_propagate(l, ButtonPressMask, 0, &sub) == NULL);
    CHECK(mw_propagate(l, KeyPressMask, 0, &sub) == t);
    XDestroyWindow(d, top);
    drain(d);
 }

typedef struct { int type; Window w; int detail; Window sub; } Cross;
static int collect_crossings(Display *d, Cross *__counted_by(max) out, int max)
{
    int n = 0;
    XEvent ev;
    while (n < max && XCheckIfEvent(d, &ev, any_event, NULL)) {
        int type = ev_any(&ev)->type;
        if (type != EnterNotify && type != LeaveNotify) continue;
        XCrossingEvent *ce = ev_crossing(&ev);
        Cross *dst = &out[n];
        dst->type = type;
        dst->w = ce->window;
        dst->detail = ce->detail;
        dst->sub = ce->subwindow;
        n++;
    }
    return n;
}

/* Crossing events go to the windows that selected them, never to an
 * ancestor by propagation, with X's details for the windows in between. */
static void check_crossings(Display *d, Window root)
{
    Window top = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window a = XCreateSimpleWindow(d, top, 0, 0, 40, 40, 0, 0, 0);
    Window a1 = XCreateSimpleWindow(d, a, 5, 5, 10, 10, 0, 0, 0);
    Window b = XCreateSimpleWindow(d, top, 50, 0, 40, 40, 0, 0, 0);
    long cm = EnterWindowMask | LeaveWindowMask;
    XSelectInput(d, top, cm);
    XSelectInput(d, a, cm);
    XSelectInput(d, a1, cm);
    /* b does not select crossings: nothing may reach top on its behalf. */
    MwWindow *__single T = ((MwWindow *__single)(mw_window(d, top))), *A = mw_window(d, a),
             *A1 = mw_window(d, a1), *B = mw_window(d, b);
    mw_pointer_move_to(d, A);
    drain(d);

    Cross c[8];
    /* Into an inferior: a gets Leave(Inferior, subwindow a1), a1 Enter(Ancestor). */
    mw_pointer_move_to(d, A1);
    int n = collect_crossings(d, c, 8);
    CHECK(n == 2);
    if (n == 2) {
        CHECK(c[0].type == LeaveNotify && c[0].w == a && c[0].detail == NotifyInferior &&
              c[0].sub == a1);
        CHECK(c[1].type == EnterNotify && c[1].w == a1 && c[1].detail == NotifyAncestor);
    }

    /* Across to a sibling's subtree: a1 Leave(Nonlinear), a Leave
     * (NonlinearVirtual); b selected nothing, and top (the common ancestor)
     * gets nothing. */
    mw_pointer_move_to(d, B);
    n = collect_crossings(d, c, 8);
    CHECK(n == 2);
    if (n == 2) {
        CHECK(c[0].type == LeaveNotify && c[0].w == a1 && c[0].detail == NotifyNonlinear);
        CHECK(c[1].type == LeaveNotify && c[1].w == a && c[1].detail == NotifyNonlinearVirtual);
    }

    /* Out to the parent: b would get Leave(Ancestor) (not selected), top
     * Enter(Inferior). */
    mw_pointer_move_to(d, T);
    n = collect_crossings(d, c, 8);
    CHECK(n == 1 && c[0].type == EnterNotify && c[0].w == top &&
          c[0].detail == NotifyInferior && c[0].sub == b);
    (void)A1;

    /* XI2 gets one Enter for the window entered -- not one more for each
     * virtual crossing of the windows in between (an XI2-selecting ancestor
     * used to receive them all). */
    unsigned char req[20];
    memset(req, 0, sizeof req);
    req[0] = 131;
    req[1] = 46;
    uint32_t w32 = (uint32_t)top;
    for (size_t i = 0; i < 4; i++)
        req[4 + i] = (unsigned char)(w32 >> (8 * i));
    unsigned short one = 1;
    for (size_t i = 0; i < 2; i++) {
        req[8 + i] = (unsigned char)(one >> (8 * i));
        req[14 + i] = (unsigned char)(one >> (8 * i));
    }
    req[16] = 1u << 7;                        /* XI_Enter */
    mw_xi2_request(d, req, sizeof req);
    mw_pointer_move_to(d, NULL);
    drain(d);
    mw_pointer_move_to(d, A1);
    int xi_enters = 0;
    XEvent ev;
    while (XCheckTypedEvent(d, GenericEvent, &ev)) {
        xi_enters++;
        XGenericEventCookie *cookie = mw_event_cookie(&ev);
        if (xi_enters == 1 && XGetEventData(d, cookie))
            XFreeEventData(d, cookie);   /* the others are freed for us */
    }
    CHECK(xi_enters == 1);
    mw_pointer_move_to(d, NULL);
    XDestroyWindow(d, top);
    drain(d);
}

static void check_xim(Display *d, Window w)
{
    XIM im = XOpenIM(d, NULL, NULL, NULL);
    CHECK(im != NULL);
    if (!im) return;
    XIC ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                       XNClientWindow, w, XNFocusWindow, w, NULL);
    CHECK(ic != NULL);
    if (!ic) { XCloseIM(im); return; }

    /* A nested list in XGetICValues names places to fill; it used to be
     * applied as values, overwriting the IC with the caller's pointers. */
    XIMStyle style = 0;
    Window client = 0;
    XVaNestedList __single nl = XVaCreateNestedList(0, XNInputStyle, &style,
                                           XNClientWindow, &client, NULL);
    CHECK(XGetICValues(ic, XNVaNestedList, nl, NULL) == NULL);
    XFree(nl);
    CHECK(style == (XIMPreeditNothing | XIMStatusNothing) && client == w);
    Window again = 0;
    XGetICValues(ic, XNClientWindow, &again, NULL);
    CHECK(again == w);

    /* Text input: events take effect at done, delete before commit, and
     * delete_surrounding's byte counts become characters (BackSpaces). */
    XWindowAttributes wa;
    XGetWindowAttributes(d, w, &wa);
    XSelectInput(d, w, wa.your_event_mask | KeyPressMask);
    XSetICFocus(ic);
    XSetInputFocus(d, w, RevertToParent, CurrentTime);
    drain(d);
    const struct zwp_text_input_v3_listener *__single l = mw_xim_text_input_listener();
    KeyCode bs = XKeysymToKeycode(d, XK_BackSpace);
    XEvent ev;
    char buf[64];
    KeySym ks;
    Status st;
    l->commit_string(mw_wl_cb_data_display(d), ti_stub(), "h\xc3\xa9");                  /* "hé" */
    CHECK(MWD(d)->qlen == 0);                                   /* not before done */
    l->done(mw_wl_cb_data_display(d), ti_stub(), 1);
    CHECK(XCheckTypedWindowEvent(d, w, KeyPress, &ev) &&
          mw_event_key_const(&ev)->keycode == 0);
    int n = Xutf8LookupString(ic, mw_event_key(&ev),
                              buf, sizeof buf, &ks, &st);
    CHECK(n == 3 && buf[0] == 'h' && (unsigned char)buf[1] == 0xc3 &&
          (unsigned char)buf[2] == 0xa9);
    drain(d);
    /* Replace the é (2 bytes, one character) with e. */
    l->commit_string(mw_wl_cb_data_display(d), ti_stub(), "e");
    l->delete_surrounding_text(mw_wl_cb_data_display(d), ti_stub(), 2, 0);
    l->done(mw_wl_cb_data_display(d), ti_stub(), 2);
    int backs = 0, commits = 0, order_ok = 1;
    while (XCheckMaskEvent(d, KeyPressMask, &ev)) {
        KeyCode kc = mw_event_key_const(&ev)->keycode;
        if (kc == bs) { backs++; if (commits) order_ok = 0; }
        else if (kc == 0) {
            commits++;
            n = Xutf8LookupString(ic, mw_event_key(&ev),
                                  buf, sizeof buf, &ks, &st);
            CHECK(n == 1 && buf[0] == 'e');
        }
    }
    CHECK(backs == 1 && commits == 1 && order_ok);
    /* Beyond what was committed here, a byte counts as a character. */
    l->delete_surrounding_text(mw_wl_cb_data_display(d), ti_stub(), 4, 0);       /* "he" + 2 unknown */
    l->done(mw_wl_cb_data_display(d), ti_stub(), 3);
    backs = 0;
    while (XCheckMaskEvent(d, KeyPressMask, &ev))
        if (mw_event_key_const(&ev)->keycode == bs) backs++;
    CHECK(backs == 4);
    drain(d);
    XSelectInput(d, w, wa.your_event_mask);

    /* Closing the IM destroys its ICs and detaches text input. */
    XCloseIM(im);
    CHECK(MWD(d)->text_input_ic == 0);
}

/* Reloading the cursor theme (XcursorSetDefaultSize/SetTheme, which GDK
 * calls on an XSETTINGS change) frees the old theme's wl_cursors; existing
 * cursors must be re-resolved, not left pointing into it. */
static void check_cursor_reload(Display *d)
{

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Cursor c = XCreateFontCursor(d, XC_xterm);
    MwCursor *__single mc = ((MwCursor *__single)(mw_cursor(d, c)));
    CHECK(mc != NULL);
    mw_cursor_size_set(d, 32);
    if (mc) {
        struct wl_cursor *__single now = ((struct wl_cursor *__single)(dp->cursor_theme
            ? wl_cursor_theme_get_cursor(dp->cursor_theme, "xterm") : NULL));
        CHECK(mc->wl == now);
    }
    XFreeCursor(d, c);
    mw_cursor_size_set(d, 24);
 }

/* A runtime output-scale change must reallocate the toplevel's buffers
 * before the next frame wraps them at the new scale (AddressSanitizer
 * catches the overflow if it does not). */
static void check_scale_change(Display *d, Window root)
{

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Window w = XCreateSimpleWindow(d, root, 0, 0, 120, 80, 0, 0, 0xffffff);
    XSelectInput(d, w, ExposureMask);
    XMapWindow(d, w);
    XEvent ev;
    for (int i = 0; i < 50 && !XCheckTypedWindowEvent(d, w, Expose, &ev); i++)
        XSync(d, False);
    MwWindow *__single mw = ((MwWindow *__single)(mw_window(d, w)));
    CHECK(mw && mw->tl);
    GC gc = XCreateGC(d, w, 0, NULL);
    XFillRectangle(d, w, gc, 0, 0, 120, 80);
    XSync(d, False);
    mw_flush_damage(d);
    int before = dp->output_scale;
    dp->output_scale = 3;
    if (mw && mw->tl) {
        mw_window_damage(mw);
        mw_toplevel_render(mw->tl);
        CHECK(mw->tl->buf_scale == 3);
    }
    dp->output_scale = before;
    if (mw && mw->tl) {
        mw_window_damage(mw);
        mw_toplevel_render(mw->tl);
    }
    XFreeGC(d, gc);
    XDestroyWindow(d, w);
    drain(d);
 }

/* Writing to a Wayland peer's pipe: a closed reader must not kill the
 * client with SIGPIPE, and a reader that never reads must not hang it. */
static void check_write_all(void)
{

    int p[2];
    CHECK(pipe(p) == 0);
    close(p[0]);
    char buf[16] = "hello";
    CHECK(mw_write_all(p[1], buf, sizeof buf, 1000) == -1);   /* still alive */
    sigset_t pend;
    sigpending(&pend);
    CHECK(!sigismember(&pend, SIGPIPE));     /* consumed, not left pending */
    close(p[1]);

    CHECK(pipe(p) == 0);
    size_t big = 1 << 20;                    /* far more than a pipe holds */
    char *__single data = calloc(1, big);
    if (!data) return;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    CHECK(mw_write_all(p[1], data, big, 200) == -1);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    CHECK(ms < 2000);
    /* The descriptor's blocking mode is left as it was. */
    CHECK(!(fcntl(p[1], F_GETFL) & O_NONBLOCK));
    close(p[0]); close(p[1]);

    CHECK(pipe(p) == 0);
    CHECK(mw_write_all(p[1], "abc", 3, 1000) == 0);
    char r[4] = { 0 };
    CHECK(read(p[0], r, 3) == 3 && !strcmp(r, "abc"));
    close(p[0]); close(p[1]);
    free(data);
 }

static bool conn_ready(Display *d, int ms)
{
    return mw_wait_readable(MWD(d)->fd, ms);
}

/* Let compositor traffic settle so the fd starts out quiet. */
static bool settle(Display *d)
{
for (int i = 0; i < 20; i++) {
        XSync(d, False);
        mw_wakeup_drain(MWD(d));
        if (!conn_ready(d, 50)) return true;
    }
    return false;
}

/* The fd Xt selects on (ConnectionNumber) must wake for a paste's data and
 * for a transfer's timeout -- and a ready fd nobody reads must be signalled
 * once, not in a loop. */
static void check_wakeup(Display *d)
{
XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->wake.running) { NOTE("no wakeup multiplexer"); return; }
    CHECK(dp->fd == dp->wake.epfd);
    int p[2];
    CHECK(pipe(p) == 0);
    mw_wakeup_watch(dp, p[0], -1, 0);
    CHECK(settle(d));
    CHECK(write(p[1], "x", 1) == 1);
    CHECK(conn_ready(d, 1000));

    /* Unwatching stops readiness immediately; closing a watched fd must not
     * cause spurious wakeups either (epoll auto-removes closed fds). */
    mw_wakeup_watch(dp, -1, -1, 0);
    CHECK(settle(d));
    mw_wakeup_watch(dp, -1, -1, mw_now() + 100);
    CHECK(conn_ready(d, 1000));
    mw_wakeup_watch(dp, -1, -1, 0);
    mw_wakeup_drain(dp);
    CHECK(!conn_ready(d, 30));

    /* Closing a watched fd before unwatching must remain clean. */
    mw_wakeup_watch(dp, p[0], -1, 0);
    close(p[0]); close(p[1]);
    CHECK(!conn_ready(d, 30));
    mw_wakeup_watch(dp, -1, -1, 0);
}

/* A serve to a peer that has not read yet is queued and written as the pipe
 * drains -- on the event loop, so a reader in the same thread (a drag
 * between two of our own windows) gets everything, without a stall. */
static void check_async_serve(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int p[2];
    CHECK(pipe(p) == 0);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    size_t total = 1 << 20;
    unsigned char *__single data = malloc(total);
    if (!data) { close(p[0]); close(p[1]); return; }
    unsigned char *__bidi_indexable dv = mw_xlib_bytes_mut(data, total);
    for (size_t i = 0; i < total; i++)
        dv[i] = (unsigned char)(i * 7);
    MwClipServe *__single sv = ((MwClipServe *__single)(&dp->clip_serve));
    CHECK(!sv->active);
    sv->active = true;
    sv->fd = p[1];
    sv->pend = data, sv->pend_cap = total;
    sv->pend_len = total;
    sv->pend_off = 0;
    sv->deadline_ms = mw_now() + 5000;
    size_t got = 0;
    bool same = true;
    unsigned char buf[65536];
    uint64_t t0 = mw_now();
    while (got < total && mw_now() - t0 < 3000) {
        mw_clipboard_handle_ready(d);              /* writes what fits */
        ssize_t n;
        while ((n = read(p[0], buf, sizeof buf)) > 0) {
            for (ssize_t i = 0; i < n; i++)
                if (buf[i] != (unsigned char)((got + (size_t)i) * 7)) same = false;
            got += (size_t)n;
        }
    }
    CHECK(got == total && same);
    CHECK(mw_now() - t0 < 2000);
    CHECK(!sv->active && sv->pend == NULL);       /* finished, fd closed */
    close(p[0]);
}

/* With SIGPIPE blocked by the application, the EPIPE's SIGPIPE stays
 * pending for it, as a plain write would leave it. */
static void check_sigpipe_blocked(void)
{

    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &set, &old);
    int p[2];
    CHECK(pipe(p) == 0);
    close(p[0]);
    CHECK(mw_write_some(p[1], "x", 1) == -1);
    sigset_t pend;
    sigpending(&pend);
    CHECK(sigismember(&pend, SIGPIPE));
    struct timespec zero = { 0, 0 };
    sigtimedwait(&set, NULL, &zero);
    close(p[1]);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
 }

static void write_text(const char *path, const char *text)
{

    FILE *__single f = ((FILE *__single)(fopen(path, "w")));
    if (f) { fputs(text, f); fclose(f); }
 }

/* The shared property store is input from other processes: malformed
 * records are rejected (a wrapped size used to overflow the reader), values
 * are served on the root only, with the usual offset/length/type rules, and
 * an append republishes the whole property. */
static void check_shared_store(Display *d, Window w)
{
    char dir[256], path[300];
    CHECK(mw_runtime_dir(dir, sizeof dir));
    snprintf(path, sizeof path, "%s/smprops", dir);
    MwSavedEnv env;
    mw_env_set(&env, "XLIB_WAYLAND_SHARE_PROPERTIES", "MW_SHARED_");
    write_text(path,
        "MW_SHARED_BIG\tSTRING\t32\t4611686018427387905\t00000000\n"
        "MW_SHARED_ODD\tSTRING\t7\t3\t616263\n"
        "MW_SHARED_SHORT\tSTRING\t8\t5\t616263\n"
        "MW_SHARED_OK\tSTRING\t8\t5\t68656c6c6f\n");
    Window root = XDefaultRootWindow(d);
    Atom at; int af; unsigned long ni, ba;
    unsigned char *__single _Nullable data = NULL;
    const char *bad[] = { "MW_SHARED_BIG", "MW_SHARED_ODD", "MW_SHARED_SHORT" };
    for (int i = 0; i < 3; i++) {
        XGetWindowProperty(d, root, XInternAtom(d, bad[i], False), 0, 100, False,
                           AnyPropertyType, &at, &af, &ni, &ba, &data);
        CHECK(at == None && ni == 0 && data == NULL);
        XFree(data); data = NULL;
    }
    Atom ok = XInternAtom(d, "MW_SHARED_OK", False);
    XGetWindowProperty(d, root, ok, 0, 100, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    bool hello = data && ni >= 5;
    static const char hello_want[] = "hello";
    if (hello && data) {
        const unsigned char *__bidi_indexable hv = mw_xlib_text_bytes(data, ni);
        for (int i = 0; i < 5; i++)
            if (hv[i] != (unsigned char)hello_want[i])
                hello = false;
    }
    CHECK(at == XA_STRING && ni == 5 && hello);
    XFree(data); data = NULL;
    /* offset/length and type apply as to a local property */
    XGetWindowProperty(d, root, ok, 1, 1, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 1 && ba == 0 && data && mw_xlib_text_bytes(data, 1)[0] == 'o');
    XFree(data); data = NULL;
    XGetWindowProperty(d, root, ok, 0, 100, False, XA_ATOM,
                       &at, &af, &ni, &ba, &data);
    CHECK(ni == 0 && data == NULL && at == XA_STRING && ba == 5);
    /* not on an ordinary window */
    XGetWindowProperty(d, w, ok, 0, 100, False, AnyPropertyType,
                       &at, &af, &ni, &ba, &data);
    CHECK(at == None && data == NULL);

    /* An append publishes the merged value. */
    Atom ap = XInternAtom(d, "MW_SHARED_APPEND", False);
    XChangeProperty(d, root, ap, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"ab", 2);
    XChangeProperty(d, root, ap, XA_STRING, 8, PropModeAppend,
                    (const unsigned char *)"cd", 2);
    FILE *__single f = fopen(path, "r");
    char buf[4096] = "";
    size_t got = 0;
    if (f) { got = fread(buf, 1, sizeof buf - 1, f); buf[got] = 0; fclose(f); }
    static const char append_want[] = "MW_SHARED_APPEND\tSTRING\t8\t4\t61626364";
    size_t want_len = sizeof append_want - 1;
    bool found = false;
    for (size_t i = 0; i + want_len <= got && !found; i++) {
        bool match = true;
        for (size_t j = 0; j < want_len; j++)
            if (buf[i + j] != append_want[j]) { match = false; break; }
        if (match) found = true;
    }
    CHECK(found);
    mw_env_restore(&env);
    unlink(path);

    /* A runtime directory open to others is not used. */
    chmod(dir, 0755);
    CHECK(!mw_runtime_dir(dir, sizeof dir));
    chmod(dir, 0700);
    CHECK(mw_runtime_dir(dir, sizeof dir));
}

/* Extension event numbers are distinct and below 128 (bit 7 of a type is
 * the send_event flag). */
static void check_extension_numbers(void)
{

    int ev[] = { MW_XFIXES_EVENT_BASE, MW_XFIXES_EVENT_BASE + 1,
                 MW_XDAMAGE_EVENT_BASE, MW_XSHM_EVENT_BASE,
                 MW_XSYNC_EVENT_BASE, MW_XSYNC_EVENT_BASE + 1,
                 64 /* SHAPE */, 90, 91 /* RANDR */ };
    int n = (int)(sizeof ev / sizeof ev[0]);
    for (int i = 0; i < n; i++) {
        CHECK(ev[i] >= LASTEvent && ev[i] < 128);
        for (int j = i + 1; j < n; j++) CHECK(ev[i] != ev[j]);
        CHECK(ev[i] < 70 || ev[i] > 86);      /* XInput's range */
    }
    CHECK(MW_XDAMAGE_ERROR_BASE != MW_XSYNC_ERROR_BASE);
 }

static bool dp_compose(Display *d) {
 return MWD(d)->xkb_compose_state != NULL;
 }

static void load_layout(Display *d, const char *layout)
{

    int fd = keymap_fd(layout);
    if (fd < 0) return;
    off_t size = lseek(fd, 0, SEEK_END);
    mw_keymap_init_fd(d, fd, (uint32_t)size, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1);
    close(fd);
 }

static int lookup(Display *d, Window w, KeyCode kc, unsigned int state, int type,
                  char *__counted_by(n) buf, int n, KeySym *ks)
{

    XKeyEvent ke;
    memset(&ke, 0, sizeof ke);
    ke.type = type; ke.display = d; ke.window = w; ke.keycode = kc;
    ke.state = state;
    ke.serial = ++MWD(d)->serial;
    int r = XLookupString(&ke, buf, n, ks, NULL);
    if (r >= 0 && r < n) buf[r] = 0;
    return r;
 }

/* The keysym comes from the key's type and the full modifier state, as on
 * X: Caps Lock, Num Lock and AltGr choose levels too (only Shift did). */
static void check_key_levels(Display *d, Window w)
{
char buf[16];
    KeySym ks;
    load_layout(d, "us");
    KeyCode a = XKeysymToKeycode(d, XK_a);
    CHECK(lookup(d, w, a, LockMask, KeyPress, buf, sizeof buf, &ks) == 1 &&
          ks == XK_A && buf[0] == 'A');
    CHECK(lookup(d, w, a, LockMask | ShiftMask, KeyPress, buf, sizeof buf, &ks) == 1 &&
          ks == XK_a);
    KeyCode kp1 = XKeysymToKeycode(d, XK_KP_End);
    CHECK(kp1 != 0);
    CHECK(lookup(d, w, kp1, 0, KeyPress, buf, sizeof buf, &ks) == 0 && ks == XK_KP_End);
    CHECK(lookup(d, w, kp1, Mod2Mask, KeyPress, buf, sizeof buf, &ks) == 1 &&
          ks == XK_KP_1 && buf[0] == '1');

    load_layout(d, "de");
    KeyCode q = XKeysymToKeycode(d, XK_q);
    CHECK(q != 0);
    CHECK(lookup(d, w, q, Mod5Mask, KeyPress, buf, sizeof buf, &ks) == 1 &&
          ks == XK_at && buf[0] == '@');
    /* The core keysym table has the AltGr level where Xorg puts it:
     * G1L1 G1L2 G2L1 G2L2 G1L3 ... */
    int per = 0;
    KeySym *__single _Nullable map = XGetKeyboardMapping(d, q, 1, &per);
    const long *__bidi_indexable mv =
        map ? mw_xlib_long_view(map, (size_t)per) : NULL;
    CHECK(map && per >= 6 && mv &&
          (KeySym)mv[0] == XK_q && (KeySym)mv[1] == XK_Q &&
          (KeySym)mv[4] == XK_at);
    XFree(map);
    /* The deprecated entry point is still part of the ABI clients use. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    CHECK(XKeycodeToKeysym(d, q, 4) == XK_at && XKeycodeToKeysym(d, q, 1) == XK_Q);
#pragma GCC diagnostic pop

    /* The XkbLookupKeySym and XkbTranslateKeyCode (GTK) paths agree. */
    KeySym xs = 0;
    unsigned int consumed = 0;
    XkbLookupKeySym(d, q, Mod5Mask, &consumed, &xs);
    CHECK(xs == XK_at && (consumed & Mod5Mask));
    XkbDescPtr desc = XkbGetMap(d, XkbAllClientInfoMask, XkbUseCoreKbd);
    xs = 0;
    CHECK(desc && XkbTranslateKeyCode(desc, q, Mod5Mask, &consumed, &xs) &&
          xs == XK_at);
    if (desc) XkbFreeKeyboard(desc, 0, True);

    /* Compose is fed key presses only, once each: Xt looks a key release up
     * too, and a dead key's release used to complete the sequence. */
    if (dp_compose(d)) {
        load_layout(d, "fr");
        KeyCode dead = XKeysymToKeycode(d, XK_dead_circumflex);
        KeyCode e = XKeysymToKeycode(d, XK_e);
        if (dead && e) {
            CHECK(lookup(d, w, dead, 0, KeyPress, buf, sizeof buf, &ks) == 0);
            CHECK(lookup(d, w, dead, 0, KeyRelease, buf, sizeof buf, &ks) == 0);
            int n = lookup(d, w, e, 0, KeyPress, buf, sizeof buf, &ks);
            CHECK(n == 2 && (unsigned char)buf[0] == 0xc3 &&
                  (unsigned char)buf[1] == 0xaa);          /* ê in UTF-8 */
        }
    } else {
        NOTE("no compose table; skipping the compose check");
    }
    load_layout(d, "us");
}

static void check_case_and_modifiers(void)
{
    KeySym lo, up;
    XConvertCase(XK_agrave, &lo, &up);
    CHECK(lo == XK_agrave && up == XK_Agrave);
    XConvertCase(XK_Cyrillic_IE, &lo, &up);
    CHECK(lo == XK_Cyrillic_ie && up == XK_Cyrillic_IE);
    XConvertCase(0x1000101, &lo, &up);            /* U+0101 a-macron */
    CHECK(up == 0x1000100);
    /* XSetLocaleModifiers: NULL queries, "" takes $XMODIFIERS. */
    MwSavedEnv env;
    mw_env_set(&env, "XMODIFIERS", "@im=test");
    char *__single _Nullable m = XSetLocaleModifiers("");
    CHECK(m && contains_raw(m ? mw_xlib_cstr(m) : NULL, "im=test"));
    m = XSetLocaleModifiers(NULL);
    CHECK(m && contains_raw(m ? mw_xlib_cstr(m) : NULL, "im=test"));
    m = XSetLocaleModifiers("@im=other");
    CHECK(m && contains_raw(m ? mw_xlib_cstr(m) : NULL, "im=other"));
    m = XSetLocaleModifiers(NULL);
    CHECK(m && contains_raw(m ? mw_xlib_cstr(m) : NULL, "im=other"));
    mw_env_restore(&env);
}

/* A raster-op shape is rasterised a band at a time: a line across a huge
 * (HiDPI) drawable used to allocate a coverage mask of its whole bounding
 * box -- tens of megabytes for one rubber-band diagonal. */
static void check_rop_bands(Display *d, Window root)
{

    Pixmap pm = XCreatePixmap(d, root, 3000, 2000, 24);
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, 0x123456);
    XFillRectangle(d, pm, gc, 0, 0, 3000, 2000);
    XSetFunction(d, gc, GXxor);
    XSetForeground(d, gc, 0xffffff);
    mw_rop_mask_peak = 0;
    XDrawLine(d, pm, gc, 0, 0, 2999, 1999);
    CHECK(mw_rop_mask_peak > 0 && mw_rop_mask_peak <= 3000u * 128u);
    /* Every row of the line is drawn (no gaps at band edges), and drawing
     * it again restores everything. */
    XImage *__single im = ((XImage *__single)(XGetImage(d, pm, 0, 0, 3000, 2000, AllPlanes, ZPixmap)));
    int rows = 0;
    for (int y = 0; im && y < 2000; y++) {
        int hit = 0;
        for (int x = 0; x < 3000 && !hit; x++)
            hit = (XGetPixel(im, x, y) & 0xffffff) == 0xedcba9;
        rows += hit;
    }
    CHECK(rows == 2000);
    if (im) XDestroyImage(im);
    XDrawLine(d, pm, gc, 0, 0, 2999, 1999);
    im = XGetImage(d, pm, 0, 0, 3000, 2000, AllPlanes, ZPixmap);
    int left = 0;
    for (int y = 0; im && y < 2000; y++)
        for (int x = 0; x < 3000; x++)
            left += (XGetPixel(im, x, y) & 0xffffff) != 0x123456;
    CHECK(left == 0);
    if (im) XDestroyImage(im);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
 }

static int last_error;
static int on_error(Display *d, XErrorEvent *e) {
 (void)d; last_error = e->error_code; return 0;
 }

static void check_core_odds(Display *d, Window root)
{
XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Window top = XCreateSimpleWindow(d, root, 0, 0, 100, 100, 0, 0, 0);
    Window kid = XCreateSimpleWindow(d, top, 10, 10, 20, 20, 0, 0, 0);
    drain(d);

    /* XSendEvent to InputFocus / PointerWindow reaches those windows, and
     * the caller's event is not modified. */
    XSetInputFocus(d, kid, RevertToParent, CurrentTime);
    drain(d);
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    XClientMessageEvent *ce = ev_client(&ev);
    ce->type = ClientMessage;
    ce->format = 32;
    ce->window = 0;
    CHECK(XSendEvent(d, InputFocus, False, NoEventMask, &ev));
    CHECK(ce->send_event == False);
    XEvent got;
    CHECK(XCheckTypedEvent(d, ClientMessage, &got) && ev_client(&got)->send_event);
    mw_pointer_move_to(d, mw_window(d, top));
    drain(d);
    CHECK(XSendEvent(d, PointerWindow, False, NoEventMask, &ev));
    CHECK(XCheckTypedEvent(d, ClientMessage, &got));
    /* Callers pass the specific event structure, smaller than an XEvent;
     * only that much is read (ASan caught a whole-XEvent copy). */
    XClientMessageEvent *__single _Nullable small = malloc(sizeof *small);
    if (small) {
        memset(small, 0, sizeof *small);
        small->type = ClientMessage; small->format = 32; small->window = top;
        small->data.l[0] = 42;
        CHECK(XSendEvent(d, top, False, NoEventMask, mw_event_from_member(small)));
        CHECK(XCheckTypedEvent(d, ClientMessage, &got) && ev_client(&got)->data.l[0] == 42);
        free(small);
    }
    mw_pointer_move_to(d, NULL);

    /* XSync(True) discards the queue; XNextRequest only looks. */
    put_client_message(d, top, 1);
    XSync(d, True);
    CHECK(dp->qlen == 0 && dp->qcount == 0);
    unsigned long r1 = XNextRequest(d), r2 = XNextRequest(d);
    CHECK(r1 == r2);

    /* Reparenting a window into its own descendant is BadMatch (it used to
     * make a cycle, and the tree walks looped forever). */
    XErrorHandler old = XSetErrorHandler(on_error);
    last_error = 0;
    XReparentWindow(d, top, kid, 0, 0);
    XSync(d, False);
    CHECK(last_error == BadMatch);
    MwWindow *__single _Nullable kid_w = mw_window(d, kid);
    MwWindow *__single _Nullable top_w = mw_window(d, top);
    CHECK(kid_w && top_w && kid_w->parent == top_w);

    /* XClearArea is clipped to the window: an area outside it exposes
     * nothing (a negative width used to be sent as an Expose). */
    XSelectInput(d, top, ExposureMask);
    XMapWindow(d, top);
    drain(d);
    XClearArea(d, top, 150, 0, 0, 0, True);
    CHECK(!XCheckTypedWindowEvent(d, top, Expose, &got));
    XClearArea(d, top, 90, 90, 20, 20, True);
    CHECK(XCheckTypedWindowEvent(d, top, Expose, &got) &&
          ev_expose(&got)->width == 10 && ev_expose(&got)->height == 10);

    /* Unmapping the grab window releases the grab, as X does when a grab
     * window becomes unviewable. */
    XGrabPointer(d, kid, False, ButtonPressMask, GrabModeAsync, GrabModeAsync,
                 None, None, CurrentTime);
    CHECK(dp->ptr_grab_active);
    XUnmapWindow(d, top);
    CHECK(!dp->ptr_grab_active && dp->ptr_grab_window == NULL);
    XSetErrorHandler(old);
    XDestroyWindow(d, top);
    drain(d);
}

static void check_round6(Display *d)
{
    /* O(1) backward-shift mw_unregister stress test. */
    enum { N = 1024 };
    XID ids[N];
    MwColormap dummy[N];
    memset(dummy, 0, sizeof dummy);
    for (int i = 0; i < N; i++) {
        ids[i] = mw_alloc_id(d);
        dummy[i].id = ids[i];
        mw_register_colormap(d, ids[i], &dummy[i]);
    }
    for (int i = 0; i < N; i += 2)
        mw_unregister(d, ids[i]);
    for (int i = 0; i < N; i++) {
        MwColormap *__single _Nullable p = mw_lookup_colormap(d, ids[i]);
        if ((i & 1) == 0) CHECK(p == NULL);
        else              CHECK(p == &dummy[i]);
    }
    for (int i = 1; i < N; i += 2)
        mw_unregister(d, ids[i]);

    /* _XDeqAsyncHandler must unlink the node (prevents stack UAF). */
    extern int _XDeqAsyncHandler(Display *, void *);
    struct AsyncNode { uintptr_t next, fn, data; };
    struct AsyncNode *__single _Nullable h1 = calloc(1, sizeof *h1);
    struct AsyncNode *__single _Nullable h2 = calloc(1, sizeof *h2);
    if (h1 && h2) {
        h2->next = (uintptr_t)h1;
        MWD(d)->async_handlers = h2;
        CHECK(_XDeqAsyncHandler(d, h1) == 1);
        CHECK(MWD(d)->async_handlers == h2 && h2->next == 0);
        CHECK(_XDeqAsyncHandler(d, h2) == 1);
        CHECK(MWD(d)->async_handlers == NULL);
    }
    free(h1);
    free(h2);

    /* XGetIMValues single-allocation packing (verified by LSan). */
    XIM im = XOpenIM(d, NULL, NULL, NULL);
    if (im) {
        XIMStyles *__single _Nullable st = NULL;
        CHECK(XGetIMValues(im, XNQueryInputStyle, &st, NULL) == NULL && st != NULL);
        free(st);
        CHECK(XLocaleOfIM(im) != NULL);
        XCloseIM(im);
    }
}

/* The helper runs as separate processes that append to `path`: read it until
 * every string in `want` is there (or 2 s pass), rather than sleeping a fixed
 * time and hoping they have all run. */
static void read_log_until(const char *__null_terminated path _Noescape,
                           char *__counted_by(n) buf, size_t n,
                           const char *const *__counted_by(nwant) want,
                           size_t nwant)
{
    for (int tries = 0; tries < 200; tries++) {
        buf[0] = 0;
        FILE *__single _Nullable f = fopen(path, "r");
        if (f) {
            size_t got = fread(buf, 1, n - 1, f);
            buf[got] = 0;
            fclose(f);
        }
        bool all = true;
        for (size_t i = 0; i < nwant; i++) {
            const char *const w = want[i];
            if (!w) break;
            if (!contains_raw(mw_xlib_cstr(buf), w)) {
                all = false;
                break;
            }
        }
        if (all) return;
        usleep(10 * 1000);
    }
}

static void check_motif_hints(Display *d, Window root)
{
char dir[] = "/tmp/mw-mwm-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(0); return; }

    char helper[256], logf[256];
    snprintf(helper, sizeof helper, "%s/helper.sh", dir);
    snprintf(logf, sizeof logf, "%s/calls.log", dir);
    FILE *__single f = ((FILE *__single)(fopen(helper, "w")));
    if (!f) { rmdir(dir); CHECK(0); return; }
    fprintf(f, "#!/bin/sh\nprintf '%%s\\n' \"$*\" >> '%s'\n", logf);
    fclose(f);
    chmod(helper, 0755);

    MwSavedEnv env;
    mw_env_set(&env, "CDE_MOTIF_HELPER", helper);

    Window w = XCreateSimpleWindow(d, root, 0, 0, 120, 80, 0, 0, 0);
    XStoreName(d, w, "MotifHintTest");
    Atom motif = XInternAtom(d, "_MOTIF_WM_HINTS", False);

    /* Case 1: border only (no title, menu, min, max). */
    long hints1[5] = { 2 /* MWM_HINTS_DECORATIONS */, 0, 2 /* MWM_DECOR_BORDER */, 0, 0 };
    XChangeProperty(d, w, motif, motif, 32, PropModeReplace,
                    (unsigned char *)hints1, 5);
    XMapWindow(d, w);
    XSync(d, False);
    MwWindow *__single _Nullable mw = mw_window(d, w);
    if (!mw) return;
    CHECK(mw->tl && !mw->tl->undecorated);
    mw_apply_motif_functions(d, mw);

    char buf[2048];
    static const char *const want1[] = { "cde-decor-notitle", "cde-decor-nomenu",
                                         "cde-func-min", "cde-func-max", NULL };
    read_log_until(logf, buf, sizeof buf, want1,
                   sizeof want1 / sizeof want1[0]);
    CHECK(!contains_raw(mw_xlib_cstr(buf), "cde-decor-noborder"));
    CHECK(contains_raw(mw_xlib_cstr(buf), "cde-decor-notitle"));
    CHECK(contains_raw(mw_xlib_cstr(buf), "cde-decor-nomenu"));
    CHECK(contains_raw(mw_xlib_cstr(buf), "cde-func-min"));
    CHECK(contains_raw(mw_xlib_cstr(buf), "cde-func-max"));

    /* Case 2: MWM_DECOR_ALL | MWM_DECOR_BORDER -> hide only border, restore rest. */
    unlink(logf);
    long hints2[5] = { 2, 0, 1 | 2 /* MWM_DECOR_ALL | MWM_DECOR_BORDER */, 0, 0 };
    XChangeProperty(d, w, motif, motif, 32, PropModeReplace,
                    (unsigned char *)hints2, 5);
    static const char *const want2[] = { "decor -a default", "cde-decor-noborder",
                                         NULL };
    read_log_until(logf, buf, sizeof buf, want2,
                   sizeof want2 / sizeof want2[0]);
    CHECK(contains_raw(mw_xlib_cstr(buf), "decor -a default"));
    CHECK(contains_raw(mw_xlib_cstr(buf), "cde-decor-noborder"));
    CHECK(!contains_raw(mw_xlib_cstr(buf), "cde-decor-notitle"));

    /* Case 3: decorations == 0 -> undecorated. */
    long hints3[5] = { 2, 0, 0, 0, 0 };
    XChangeProperty(d, w, motif, motif, 32, PropModeReplace,
                    (unsigned char *)hints3, 5);
    CHECK(mw->tl && mw->tl->undecorated);

    /* Case 4: MWM_FUNC_ALL | MWM_FUNC_MOVE -> mw_motif_no_move() is true. */
    long hints4[5] = { 1 /* MWM_HINTS_FUNCTIONS */,
                       1 | 4 /* MWM_FUNC_ALL | MWM_FUNC_MOVE */, 0, 0, 0 };
    XChangeProperty(d, w, motif, motif, 32, PropModeReplace,
                    (unsigned char *)hints4, 5);
    CHECK(mw_motif_no_move(d, w));

    mw_env_restore(&env);
    XDestroyWindow(d, w);
    unlink(logf);
    unlink(helper);
    rmdir(dir);
}

static Bool expose_for(Display *d, XEvent *e, XPointer a)
{
    (void)d;
    return ev_any(e)->type == Expose &&
           mw_event_expose_const(e)->window ==
               (Window)mw_xlib_long_view(a, 1)[0];
}

/* As on X: a window mapped inside an unmapped parent is not viewable and gets
 * no Expose; mapping the parent exposes it.  (Exposing it at its own map, and
 * not at the parent's, left Motif-style menu items unpainted.) */
static void check_expose_on_viewable(Display *d, Window root)
{
    Window top = XCreateSimpleWindow(d, root, 0, 0, 120, 120, 0, 0, 0xffffff);
    XMapWindow(d, top);
    Window parent = XCreateSimpleWindow(d, top, 10, 10, 80, 80, 0, 0, 0xffffff);
    Window child = XCreateSimpleWindow(d, parent, 5, 5, 20, 20, 0, 0, 0xffffff);
    XSelectInput(d, child, ExposureMask);
    drain(d);
    XEvent ev;
    XMapWindow(d, child);
    XSync(d, False);
    CHECK(!XCheckIfEvent(d, &ev, expose_for, xptr_word((uintptr_t)&child)));
    XMapWindow(d, parent);
    XSync(d, False);
    CHECK(XCheckIfEvent(d, &ev, expose_for, xptr_word((uintptr_t)&child)));
    XDestroyWindow(d, top);
    drain(d);
}

static Bool key_event(Display *d, XEvent *e, XPointer a)
{
 (void)d; (void)a; return e->type == KeyPress;
 }

/* A passive key grab activates on the focus window or an ancestor of it --
 * or on a descendant of the focus window that contains the pointer, which is
 * how Motif's menu accelerators (grabbed on the XmMainWindow, with the focus
 * on the shell) receive Ctrl+Z. */
static void check_key_grab_inside_focus(Display *d, Window root)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Window shell = XCreateSimpleWindow(d, root, 0, 0, 200, 200, 0, 0, 0xffffff);
    Window mainw = XCreateSimpleWindow(d, shell, 0, 0, 200, 200, 0, 0, 0xffffff);
    Window text = XCreateSimpleWindow(d, mainw, 10, 10, 100, 30, 0, 0, 0xffffff);
    XSelectInput(d, mainw, KeyPressMask);
    XSelectInput(d, text, KeyPressMask);
    XMapWindow(d, text);
    XMapWindow(d, mainw);
    XMapWindow(d, shell);
    XSync(d, False);
    drain(d);
    KeyCode kc = XKeysymToKeycode(d, XK_z);
    XGrabKey(d, kc, AnyModifier, mainw, True, GrabModeAsync, GrabModeAsync);

    MwWindow *__single _Nullable save_kbd = dp->kbd_focus;
    MwWindow *__single _Nullable save_ptr = dp->ptr_focus;
    XEvent ev;
    dp->kbd_focus = mw_window(d, shell);
    dp->ptr_focus = mw_window(d, text);          /* pointer over the text */
    mw_key_send(d, kc, True);
    mw_key_send(d, kc, False);
    CHECK(XCheckIfEvent(d, &ev, key_event, NULL) &&
          mw_event_key_const(&ev)->window == mainw);
    drain(d);

    dp->ptr_focus = NULL;                        /* pointer elsewhere */
    mw_key_send(d, kc, True);
    mw_key_send(d, kc, False);
    CHECK(!XCheckIfEvent(d, &ev, key_event, NULL) ||
          mw_event_key_const(&ev)->window != mainw);
    drain(d);

    dp->kbd_focus = save_kbd;
    dp->ptr_focus = save_ptr;
    XUngrabKey(d, kc, AnyModifier, mainw);
    XDestroyWindow(d, shell);
    drain(d);
}

static void check_phase4_consolidation(Display *d, Window root)
{
    /* Shared UTF-8 helpers (utf8.h). */
    unsigned char ub[16];
    unsigned char *__bidi_indexable ubp = ub;
    size_t n = 0;
    n += mw_utf8_put(ubp + n, 'A');
    n += mw_utf8_put(ubp + n, 0x00E9u);    /* é */
    n += mw_utf8_put(ubp + n, 0x20ACu);    /* € */
    n += mw_utf8_put(ubp + n, 0x1F600u);   /* 😀 */
    n += mw_utf8_put(ubp + n, 0xD800u);    /* surrogate -> U+FFFD */
    CHECK(n == 1 + 2 + 3 + 4 + 3);
    const unsigned char *__bidi_indexable p = ubp;
    const unsigned char *__bidi_indexable end = ubp + n;
    CHECK(mw_utf8_next(&p, end) == 'A');
    CHECK(mw_utf8_next(&p, end) == 0x00E9u);
    CHECK(mw_utf8_next(&p, end) == 0x20ACu);
    CHECK(mw_utf8_next(&p, end) == 0x1F600u);
    CHECK(mw_utf8_next(&p, end) == 0xFFFDu);
    CHECK(p == end);

    /* Shared hex codec. */
    const unsigned char raw[3] = { 0x0a, 0xbc, 0xef };
    char hx[16];
    unsigned char dec[4] = { 0 };
    mw_hex_encode(raw, 3, hx);
    CHECK(strcmp(hx, "0abcef") == 0);
    CHECK(mw_hex_decode(hx, dec, sizeof dec) == 3);
    CHECK(dec[0] == raw[0] && dec[1] == raw[1] && dec[2] == raw[2]);

    /* Shared array growth helper. */
    int *__single arr = ((int *__single)(NULL));
    size_t cap = 0;
    void *__single _Nullable slot = arr;
    CHECK(mw_grow(&slot, &cap, 5, sizeof *arr) &&
          cap >= 5 && slot != NULL);
    CHECK(mw_grow(&slot, &cap, 40, sizeof *arr) && cap >= 40);
    free(slot);

    /* Shared property fetch helper. */
    Atom pa = XInternAtom(d, "_MW_PROP_GET_TEST", False);
    XChangeProperty(d, root, pa, XA_STRING, 8, PropModeReplace,
                    (const unsigned char *)"ok", 2);
    unsigned long ni = 0;
    unsigned char *__single _Nullable pv =
        mw_prop_get(d, root, pa, XA_STRING, 8, &ni);
    CHECK(pv != NULL && ni == 2 &&
          mw_xlib_text_bytes(pv, ni)[0] == 'o' &&
          mw_xlib_text_bytes(pv, ni)[1] == 'k');
    XFree(pv);
    CHECK(mw_prop_get(d, root, pa, XA_STRING, 32, &ni) == NULL);
    XDeleteProperty(d, root, pa);

    /* Extension list lookup. */
    XExtData e1 = { 10, NULL, NULL, NULL }, e2 = { 20, NULL, NULL, NULL };
    XExtData *__single _Nullable elist = NULL;
    XAddToExtensionList(&elist, &e1);
    XAddToExtensionList(&elist, &e2);
    CHECK(XFindOnExtensionList(&elist, 10) == &e1);
    CHECK(XFindOnExtensionList(&elist, 20) == &e2);
    CHECK(XFindOnExtensionList(&elist, 99) == NULL);

    /* Real X error delivery + unknown extension opcode BadRequest. */
    XErrorHandler prev = XSetErrorHandler(on_error);
    last_error = 0;
    XWindowAttributes wa;
    CHECK(XGetWindowAttributes(d, (Window)0xdeadbeefUL, &wa) == 0);
    XSync(d, False);
    CHECK(last_error == BadWindow);

    last_error = 0;
    Atom at; int af; unsigned long ba; unsigned char *__single data = ((unsigned char *__single)(NULL));
    CHECK(XGetWindowProperty(d, (Window)0xdeadbeefUL, pa, 0, 1, False,
                             AnyPropertyType, &at, &af, &ni, &ba, &data) == BadWindow);
    XSync(d, False);
    CHECK(last_error == BadWindow);

    last_error = 0;
    Window rr = None, pr = None, *__single ch = NULL; unsigned int nc = 0;
    CHECK(XQueryTree(d, (Window)0xdeadbeefUL, &rr, &pr, &ch, &nc) == 0);
    XSync(d, False);
    CHECK(last_error == BadWindow);

    last_error = 0;
    int gx, gy; unsigned int gw, gh, gbw, gd;
    CHECK(XGetGeometry(d, (Drawable)0xdeadbeefUL, &rr, &gx, &gy, &gw, &gh, &gbw, &gd) == 0);
    XSync(d, False);
    CHECK(last_error == BadDrawable);

    last_error = 0;
    unsigned char bad_req[4] = { 250, 1, 1, 0 };
    CHECK(!mw_ext_dispatch_request(d, bad_req, sizeof bad_req, 1));
    XSync(d, False);
    CHECK(last_error == BadRequest);
    XSetErrorHandler(prev);

    /* Threading: XInitThreads + recursive XLockDisplay/XUnlockDisplay + Xrm. */
    CHECK(XInitThreads() != 0);
    XLockDisplay(d);
    XLockDisplay(d);
    XUnlockDisplay(d);
    XUnlockDisplay(d);
    XrmQuark q1 = XrmStringToQuark("mw_phase4_quark");
    XrmQuark q2 = XrmStringToQuark("mw_phase4_quark");
    CHECK(q1 != NULLQUARK && q1 == q2);
    const char *q1s = XrmQuarkToString(q1);
    CHECK(q1s && strcmp(q1s, "mw_phase4_quark") == 0);
}

typedef struct {
    Display *_Unchecked _Nullable d;
    int      id;
    int      ok;
} ThreadTestArg;
static ThreadTestArg thread_test_args[4];
struct ThreadToken { int index; };
static struct ThreadToken thread_tokens[4];

/* pthread_create passes an untyped void* context; the pointerless token
 * addresses are compared without forging them back into a typed pointer. */
static int thread_token_index(void *arg)
{
    for (int i = 0; i < 4; i++)
        if (arg == (void *)&thread_tokens[i])
            return i;
    return -1;
}

static void *_Nullable thread_stress_fn(void *arg)
{
    int idx = thread_token_index(arg);
    if (idx < 0) return NULL;
    ThreadTestArg *__single a = &thread_test_args[idx];
    Display *__single _Nullable d = a->d;
    if (!d) { a->ok = 0; return NULL; }
    Colormap cmap = XDefaultColormap(d, XDefaultScreen(d));
    int ok = 1;
    for (int i = 0; i < 200; i++) {
        XLockDisplay(d);
        XColor col;
        if (!XParseColor(d, cmap, "steelblue", &col) ||
            (col.red >> 8) != 70 || (col.green >> 8) != 130 || (col.blue >> 8) != 180)
            ok = 0;
        XUnlockDisplay(d);

        char qname[64];
        snprintf(qname, sizeof qname, "mw_mt_quark_%d_%d", a->id, i % 16);
        char *__single _Nullable qcopy = malloc(64);
        if (!qcopy) { ok = 0; continue; }
        char *__bidi_indexable qv = mw_xlib_chars_mut(qcopy, 64);
        size_t qlen = 0;
        while (qname[qlen]) {
            qv[qlen] = qname[qlen];
            qlen++;
        }
        qv[qlen] = 0;
        char *__null_terminated qterm = mw_xlib_cstr(qcopy);
        XrmQuark q = XrmStringToQuark(qterm);
        char *__single _Nullable qstr_raw = XrmQuarkToString(q);
        bool same = q != NULLQUARK && qstr_raw != NULL;
        if (same && qstr_raw) {
            const char *__null_terminated qs = mw_xlib_cstr(qstr_raw);
            const char *__bidi_indexable qsv =
                __null_terminated_to_indexable(qs);
            for (size_t j = 0; same; j++) {
                char ca = qsv[j];
                char cb = qname[j];
                if (ca != cb) same = false;
                if (ca == 0) break;
            }
        }
        free(qcopy);
        if (!same) ok = 0;
    }
    a->ok = ok;
    return NULL;
}

static uint32_t test_u32_at(const unsigned char *__single _Nullable data,
                            unsigned long len, unsigned long off)
{
    if (!data || off > len || len - off < 4) return 0;
    const unsigned char *__bidi_indexable dv = mw_xlib_text_bytes(data, len);
    unsigned char tmp[4];
    for (size_t i = 0; i < 4; i++)
        tmp[i] = dv[off + i];
    uint32_t v;
    memcpy(&v, tmp, sizeof v);
    return v;
}

static long test_long_at(const unsigned char *__single _Nullable data,
                         unsigned long nitems, unsigned long i)
{
    if (!data || i >= nitems || nitems > SIZE_MAX / sizeof(long)) return 0;
    size_t bytes = (size_t)nitems * sizeof(long);
    size_t off = (size_t)i * sizeof(long);
    const unsigned char *__bidi_indexable dv = mw_xlib_text_bytes(data, bytes);
    unsigned char tmp[sizeof(long)];
    for (size_t j = 0; j < sizeof(long); j++)
        tmp[j] = dv[off + j];
    long v;
    memcpy(&v, tmp, sizeof v);
    return v;
}

static void check_hardening_coverage(Display *d, Window root)
{
    /* 1. CDE workspace state file + synthetic WM window + EWMH _NET_SUPPORTED. */
    char ws_path[256];
    snprintf(ws_path, sizeof ws_path, "%s/mw-test-wsm-XXXXXX", mw_tmpdir());
    int wfd = mkstemp(ws_path);
    CHECK(wfd >= 0);
    if (wfd >= 0) {
        const char ws_data[] = "names=alpha,beta,gamma\ncurrent=1\n";
        CHECK(write(wfd, ws_data, sizeof ws_data - 1) ==
              (ssize_t)(sizeof ws_data - 1));
        close(wfd);
        MwSavedEnv env_wsm;
        mw_env_set(&env_wsm, "CDE_WSM_STATE", ws_path);

        Atom mwm_info = XInternAtom(d, "_MOTIF_WM_INFO", False);
        Atom type = None; int fmt = 0;
        unsigned long n = 0, after = 0;
        unsigned char *__single data = ((unsigned char *__single)(NULL));
        CHECK(XGetWindowProperty(d, root, mwm_info, 0, 2, False, AnyPropertyType,
                                 &type, &fmt, &n, &after, &data) == Success);
        CHECK(data != NULL && fmt == 32 && n >= 2);
        Window wm_win = None;
        if (data && n >= 2)
            wm_win = (Window)test_long_at(data, n, 1);
        XFree(data);
        CHECK(wm_win != None);

        if (wm_win != None) {
            Atom ws_list = XInternAtom(d, "_DT_WORKSPACE_LIST", False);
            Atom ws_cur  = XInternAtom(d, "_DT_WORKSPACE_CURRENT", False);
            data = NULL; n = 0;
            CHECK(XGetWindowProperty(d, wm_win, ws_list, 0, 16, False, XA_ATOM,
                                     &type, &fmt, &n, &after, &data) == Success);
            CHECK(data != NULL && fmt == 32 && n == 3);
            Atom beta = XInternAtom(d, "beta", True);
            CHECK(beta != None);
            XFree(data);

            data = NULL; n = 0;
            CHECK(XGetWindowProperty(d, wm_win, ws_cur, 0, 4, False, XA_ATOM,
                                     &type, &fmt, &n, &after, &data) == Success);
            CHECK(data != NULL && fmt == 32 && n == 1 &&
                  (Atom)test_long_at(data, n, 0) == beta);
            XFree(data);
        }

        Atom net_sup = XInternAtom(d, "_NET_SUPPORTED", True);
        Atom net_name = XInternAtom(d, "_NET_WM_NAME", True);
        Atom net_state = XInternAtom(d, "_NET_WM_STATE", True);
        data = NULL; n = 0;
        CHECK(net_sup != None && net_name != None && net_state != None);
        CHECK(XGetWindowProperty(d, root, net_sup, 0, 32, False, XA_ATOM,
                                 &type, &fmt, &n, &after, &data) == Success);
        bool has_name = false, has_state = false;
        for (unsigned long i = 0; data && i < n; i++) {
            Atom a = (Atom)test_long_at(data, n, i);
            if (a == net_name) has_name = true;
            if (a == net_state) has_state = true;
        }
        CHECK(data != NULL && n >= 8 && has_name && has_state);
        XFree(data);

        mw_env_restore(&env_wsm);
        unlink(ws_path);
    }

    /* 2. XSETTINGS config file parsing & _XSETTINGS_SETTINGS publication. */
    char xs_path[256];
    snprintf(xs_path, sizeof xs_path, "%s/mw-test-xsettings-XXXXXX", mw_tmpdir());
    int xfd = mkstemp(xs_path);
    CHECK(xfd >= 0);
    if (xfd >= 0) {
        const char xs_data[] = "Net/ThemeName = TestTheme\nXft/DPI = 98304\n";
        CHECK(write(xfd, xs_data, sizeof xs_data - 1) ==
              (ssize_t)(sizeof xs_data - 1));
        close(xfd);
        MwSavedEnv env_xs;
        mw_env_set(&env_xs, "XLIB_WAYLAND_XSETTINGS", xs_path);
        mw_xsettings_fini(d);
        mw_xsettings_init(d);

        Atom xs_sel  = XInternAtom(d, "_XSETTINGS_S0", False);
        Atom xs_prop = XInternAtom(d, "_XSETTINGS_SETTINGS", False);
        Window owner = XGetSelectionOwner(d, xs_sel);
        CHECK(owner != None);
        if (owner != None) {
            Atom type = None; int fmt = 0;
            unsigned long n = 0, after = 0;
            unsigned char *__single data = ((unsigned char *__single)(NULL));
            CHECK(XGetWindowProperty(d, owner, xs_prop, 0, 1024, False, AnyPropertyType,
                                     &type, &fmt, &n, &after, &data) == Success);
            CHECK(data != NULL && fmt == 8 && n > 20);
            uint32_t xs_serial = 0, xs_count = 0;
            if (data && n >= 12) {
                xs_serial = test_u32_at(data, n, 4);
                xs_count = test_u32_at(data, n, 8);
            }
            CHECK(xs_serial >= 1 && xs_count == 2);
            bool has_theme = false, has_dpi = false;
            uint32_t want_dpi = 98304u;
            const char theme_needle[] = "TestTheme";
            for (unsigned long i = 0; data && i + 9 <= n; i++) {
                bool match = true;
                const unsigned char *__bidi_indexable xv =
                    mw_xlib_text_bytes(data, n);
                for (size_t j = 0; j < 9; j++)
                    if (xv[i + j] != (unsigned char)theme_needle[j])
                        match = false;
                if (match) has_theme = true;
            }
            for (unsigned long i = 12; data && i + 4 <= n; i++) {
                uint32_t v = test_u32_at(data, n, i);
                if (v == want_dpi) { has_dpi = true; break; }
            }
            CHECK(has_theme && has_dpi);
            XFree(data);
        }
        mw_env_restore(&env_xs);
        unlink(xs_path);
    }

    /* 3. Shared session-manager properties (smprops.c) publish/lookup round-trip. */
    {
        MwSavedEnv env_sm;
        mw_env_set(&env_sm, "XLIB_WAYLAND_SHARE_PROPERTIES", "MW_TEST_SM_");
        Atom a = XInternAtom(d, "MW_TEST_SM_FOO", False);
        const unsigned char val[] = "hello";
        mw_smprop_publish(d, a, XA_STRING, 8, val, 5);
        Atom st = None; int sf = 0; unsigned long sn = 0;
        unsigned char *__single _Nullable sd = NULL;
        CHECK(mw_smprop_lookup(d, a, &st, &sf, &sn, &sd));
        bool sd_ok = false;
        if (sd) {
            const unsigned char *__bidi_indexable sdv =
                mw_xlib_text_bytes(sd, sn);
            sd_ok = sn == 5 && sdv[0] == 'h' && sdv[1] == 'e' &&
                    sdv[2] == 'l' && sdv[3] == 'l' && sdv[4] == 'o';
        }
        CHECK(st == XA_STRING && sf == 8 && sn == 5 && sd_ok);
        free(sd);
        mw_env_restore(&env_sm);
    }

    /* 4. X resources loading (xresources.c) via XENVIRONMENT. */
    char xr_path[256];
    snprintf(xr_path, sizeof xr_path, "%s/mw-test-xres-XXXXXX", mw_tmpdir());
    int rfd = mkstemp(xr_path);
    CHECK(rfd >= 0);
    if (rfd >= 0) {
        const char xr_data[] = "MwTestApp.greeting: value42\n";
        CHECK(write(rfd, xr_data, sizeof xr_data - 1) ==
              (ssize_t)(sizeof xr_data - 1));
        close(rfd);
        MwSavedEnv env_xr;
        mw_env_set(&env_xr, "XENVIRONMENT", xr_path);
        mw_load_resources(d);
        char *__single _Nullable raw_rms = XResourceManagerString(d);
        CHECK(raw_rms != NULL);
        if (raw_rms) {
            const char *__null_terminated rms = mw_xlib_cstr(raw_rms);
            CHECK(strstr(rms, "value42") != NULL);
        }
        mw_env_restore(&env_xr);
        unlink(xr_path);
    }

    /* 5. UTF-8 helper: valid multibyte + overlong rejection. */
    {
        const unsigned char e_acute[] = { 0xc3, 0xa9 };
        const unsigned char *__bidi_indexable p = e_acute;
        const unsigned char *__bidi_indexable end = e_acute + 2;
        CHECK(mw_utf8_next(&p, end) == 0xe9 && p == end);
        const unsigned char euro[] = { 0xe2, 0x82, 0xac };
        p = euro;
        end = euro + 3;
        CHECK(mw_utf8_next(&p, end) == 0x20ac && p == end);
        const unsigned char overlong2[] = { 0xc0, 0x80 };
        CHECK(mw_utf8_seq_len(overlong2, 2) == 0);
        p = overlong2;
        end = overlong2 + 2;
        CHECK(mw_utf8_next(&p, end) == 0xFFFDu);
        const unsigned char overlong3[] = { 0xe0, 0x80, 0x80 };
        CHECK(mw_utf8_seq_len(overlong3, 3) == 0);
        p = overlong3;
        end = overlong3 + 3;
        CHECK(mw_utf8_next(&p, end) == 0xFFFDu);
    }

    /* 6. Expanded X error delivery (window.c / drawing.c). */
    {
        XErrorHandler prev = XSetErrorHandler(on_error);
        last_error = 0;
        CHECK(XMapWindow(d, (Window)0xdeadbeefUL) == 0);
        XSync(d, False);
        CHECK(last_error == BadWindow);

        last_error = 0;
        CHECK(XResizeWindow(d, (Window)0xdeadbeefUL, 10, 10) == 0);
        XSync(d, False);
        CHECK(last_error == BadWindow);

        last_error = 0;
        CHECK(XSetInputFocus(d, (Window)0xdeadbeefUL, RevertToParent, CurrentTime) == 0);
        XSync(d, False);
        CHECK(last_error == BadWindow);

        last_error = 0;
        CHECK(XChangeGC(d, NULL, 0, NULL) == 0);
        XSync(d, False);
        CHECK(last_error == BadGC);
        XSetErrorHandler(prev);
    }

    /* 7. Multi-threaded stress test (XLockDisplay + XParseColor + Xrm). */
    {
        pthread_t th[4];
        for (int i = 0; i < 4; i++) {
            ThreadTestArg *a = &thread_test_args[i];
            a->d = d;
            a->id = i;
            a->ok = 0;
            thread_tokens[i].index = i;
            CHECK(pthread_create(&th[i], NULL, thread_stress_fn,
                                 (void *)&thread_tokens[i]) == 0);
        }
        for (int i = 0; i < 4; i++) {
            pthread_join(th[i], NULL);
            CHECK(thread_test_args[i].ok == 1);
        }
    }
}

static void check_xlibint_and_dnd(Display *d, Window root)
{
XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* Xlib wire helpers: _XAllocID, _XAllocIDs, _XAllocScratch,
     * _XSetLastRequestRead, _XGetHostname, _XReadPad, _XEatData* */
    XID id0 = _XAllocID(d);
    XID ids[3] = { 0, 0, 0 };
    _XAllocIDs(d, ids, 3);
    CHECK(id0 != None && ids[0] != None && ids[1] != ids[0] && ids[2] != ids[1]);

    char *__single _Nullable sc = _XAllocScratch(d, 64);
    CHECK(sc != NULL);
    CHECK(_XAllocScratch(d, (256UL << 20) + 1) == NULL);

    _XSetLastRequestRead(d, 4242);
    CHECK(XLastKnownRequestProcessed(d) == 4242);

    char host[64] = { 0 };
    _XGetHostname(host, (int)sizeof host);
    CHECK(host[0] != '\0');

    /* _XReadPad advances past 4-byte alignment padding; _XEatData* skips bytes */
    static const unsigned char fake_src[16] = {
        'A', 'B', 'C', 0xee,   /* 3-byte string + 1 pad byte */
        'D', 'E', 'F', 'G',    /* 4 bytes to eat via _XEatDataWords(1) */
        'H', 'I', 'J', 'K',    /* 4 bytes to eat via _XEatData(4) */
        'Z', 'Z', 'Z', 'Z'     /* trailing sentinel */
    };
    unsigned char *__bidi_indexable fake_reply = malloc(sizeof fake_src);
    if (!fake_reply) return;
    memcpy(fake_reply, fake_src, sizeof fake_src);
    dp->xi2_data_len = sizeof fake_src;
    dp->xi2_data = fake_reply;
    dp->xi2_data_off = 0;
    char out3[4] = { 0 };
    _XReadPad(d, out3, 3);
    CHECK(out3[0] == 'A' && out3[1] == 'B' && out3[2] == 'C' &&
          dp->xi2_data_off == 4);
    _XEatDataWords(d, 1);
    CHECK(dp->xi2_data_off == 8);
    _XEatData(d, 4);
    CHECK(dp->xi2_data_off == 12);
    char tail[4] = { 0 };
    _XRead(d, tail, 4);
    CHECK(tail[0] == 'Z' && tail[1] == 'Z' && tail[2] == 'Z' &&
          tail[3] == 'Z' && dp->xi2_data == NULL);

    /* Motif DnD bridge (dnd.c): register a Motif drop site and drive
     * enter -> motion -> drop -> leave without requiring libXm. */
    Window site = XCreateSimpleWindow(d, root, 0, 0, 120, 120, 0, 0, 0);
    XMapWindow(d, site);
    XSync(d, False);
    Atom recv_info = XInternAtom(d, "_MOTIF_DRAG_RECEIVER_INFO", False);
    unsigned char rinfo[16] = { 'l', 0, 5 /* DYNAMIC */, 0 };
    XChangeProperty(d, site, recv_info, recv_info, 8, PropModeReplace, rinfo, 16);
    MwWindow *__single sw = ((MwWindow *__single)(mw_window(d, site)));
    if (sw && sw->tl && sw->tl->surface) {
        XSync(d, True); /* clear prior events */
        dp->drag_window = site;
        mw_dnd_wl_enter(d, sw->tl->surface, 20.0, 25.0, "text/plain;charset=utf-8", NULL);
        mw_dnd_wl_motion(d, 30.0, 35.0);
        mw_dnd_wl_drop(d, (const unsigned char *)"hello-dnd", 9);
        mw_dnd_wl_leave(d);
        dp->drag_window = None;

        Atom dnd_msg = XInternAtom(d, "_MOTIF_DRAG_AND_DROP_MESSAGE", False);
        int got_msgs = 0;
        while (XPending(d) > 0) {
            XEvent ev;
            XNextEvent(d, &ev);
            if (ev_any(&ev)->type == ClientMessage &&
                mw_event_client_const(&ev)->message_type == dnd_msg)
                got_msgs++;
        }
        CHECK(got_msgs >= 2);
    }
    XDestroyWindow(d, site);
}

int main(void)
{
    check_write_all();
    check_case_and_modifiers();
    check_extension_numbers();
    check_sigpipe_blocked();
    check_buttons();

    Display *__single _Nullable d = XOpenDisplay(NULL);
    if (!d)
        return mw_no_display();
    Window root = XDefaultRootWindow(d);
    Window w = XCreateSimpleWindow(d, root, 0, 0, 50, 50, 0, 0, 0);

    check_queue_length(d, w);
    check_put_back(d, w);
    check_expose_coalescing(d, w);
    check_configure_notify(d, root);
    check_window_tree(d, root);
    check_focus_events(d, root);
    check_read32(d);
    check_xi2_select(d, w);
    check_input_matching(d, w);
    check_propagation(d, root);
    check_crossings(d, root);
    check_xim(d, w);
    check_cursor_reload(d);
    check_scale_change(d, root);
    check_wakeup(d);
    check_async_serve(d);
    check_shared_store(d, w);
    check_core_odds(d, root);
    check_rop_bands(d, root);
    check_keymap(d, w);
    check_key_levels(d, w);
    check_round6(d);
    check_motif_hints(d, root);
    check_expose_on_viewable(d, root);
    check_key_grab_inside_focus(d, root);
    check_phase4_consolidation(d, root);
    check_hardening_coverage(d, root);
    check_xlibint_and_dnd(d, root);

    XDestroyWindow(d, w);
    XCloseDisplay(d);

    return mw_test_done();
}
