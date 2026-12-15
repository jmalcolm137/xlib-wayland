/* keyboard.c — wl_keyboard events, key focus, grabs and auto-repeat. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/file.h>

/* ---------------------------------------------------------- keyboard */

static void kbd_keymap(void *data, struct wl_keyboard *kbd, uint32_t format,
                       int32_t fd, uint32_t size)
{__unsafe { 
    (void)kbd;
    Display *__single d = ((Display *__single)(data));
    mw_keymap_init_fd(d, fd, size, format);
    close(fd);
 }}

static void kbd_enter(void *data, struct wl_keyboard *kbd, uint32_t serial,
                      struct wl_surface *surface, struct wl_array *keys)
{__unsafe { 
    (void)kbd; (void)serial; (void)keys;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single w = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    if (MW_TRACE())
        fprintf(stderr, "MW: kbd_enter surface->win=%lx explicit=%d\n",
                w ? w->id : 0UL, dp->focus_explicit);
    /* The compositor focuses the popup surface for the duration of its
     * xdg_popup grab (KWin does).  X keeps the input focus on the application
     * toplevel and never puts it on an override-redirect menu, so ignore the
     * enter: following it made Firefox's app menu see a focus change and hide
     * itself the instant it opened. */
    if (mw_input_is_transient_popup(w) &&
        (!dp->kbd_focus || !mw_input_same_toplevel(dp->kbd_focus, w))) {
        if (MW_TRACE())
            fprintf(stderr, "MW: kbd_enter popup 0x%lx ignored (focus stays 0x%lx)\n",
                    w->id, dp->kbd_focus ? dp->kbd_focus->id : 0UL);
        return;
    }
    if (w) {
        /* Work out which window inside the surface that just took the
         * keyboard should hold the X focus.  The existing kbd_focus is only
         * kept when it is still inside that surface -- usually the same
         * window.  If it belongs to a different toplevel (the main editor
         * while a dialog has just been focused) it must NOT be reused:
         * Motif updates its internal focus from the FocusIn we deliver, so
         * sending FocusIn to the old window left typing going to the main
         * window and dialog text fields could never be focused.
         *
         * The focus is the surface's own window, never the deepest window
         * under the pointer: the pointer may be resting on a child that takes
         * no keyboard input at all (xterm's scrollbar), and X never moves the
         * input focus just because the pointer is somewhere. */
        MwWindow *__single deep;
        if (dp->kbd_focus && mw_input_same_toplevel(dp->kbd_focus, w)) {
            deep = dp->kbd_focus;
        } else {
            dp->focus_explicit = false;   /* that explicit focus was elsewhere */
            deep = w;
        }
        if (!dp->focus_explicit)
            dp->kbd_focus = deep;
        /* XI2 focus event (9 = FocusIn), driven by the XI selection rather than
         * the core FocusChangeMask. */
        mw_xi2_crossing(d, deep->id, 9, NotifyNormal, NotifyNonlinear, 3, 3, 1,
                        dp->ptr_x, dp->ptr_y, mw_now());
        if (deep->event_mask & FocusChangeMask) {
            XFocusChangeEvent fe;
            mw_memset(&fe, 0, sizeof fe);
            fe.type = FocusIn; fe.display = d; fe.window = deep->id;
            fe.mode = NotifyNormal; fe.detail = NotifyNonlinear;
            mw_put_event(d, (XEvent *)&fe);
        }
        /* X follows a FocusIn with a KeymapNotify for windows that selected
         * KeymapStateMask; xev prints one and clients use it to resynchronise
         * modifier state that was missed while unfocused. */
        if (deep->event_mask & KeymapStateMask) {
            XKeymapEvent ke;
            mw_memset(&ke, 0, sizeof ke);
            ke.type = KeymapNotify;
            ke.display = d;
            ke.window = deep->id;
            mw_put_event(d, (XEvent *)&ke);
        }
    }
 }}

static void repeat_notify(Display *d);

static void kbd_leave(void *data, struct wl_keyboard *kbd, uint32_t serial,
                      struct wl_surface *surface)
{__unsafe { 
    (void)kbd; (void)serial;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single w = ((MwWindow *__single)(mw_input_window_for_surface(d, surface)));
    /* No release follows a leave, so a key held while focus moves (Alt-Tab,
     * Enter opening a dialog) would otherwise repeat forever. */
    if (dp->repeat.key) {
        dp->repeat.key = 0;
        repeat_notify(d);
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: kbd_leave surface->win=%lx kbd_focus=%lx\n",
                w ? w->id : 0UL, dp->kbd_focus ? dp->kbd_focus->id : 0UL);
    /* Only focus out the window this surface actually owns.  When focus moves
     * from one toplevel to another the compositor may deliver leave(A) after
     * the FocusIn we already emitted synchronously for B; acting on it aimed a
     * FocusOut at B and deactivated the window that had just taken focus (the
     * gtester keys-events subtest failed exactly this way when it ran after
     * another subtest). */
    if (!w || (dp->kbd_focus && !mw_input_same_toplevel(dp->kbd_focus, w)))
        return;
    /* Focus is moving into an open menu popup of this toplevel, not leaving
     * the application: X keeps the toplevel focused, so report nothing. */
    if (mw_input_focus_moving_into_popup(d, w)) {
        if (MW_TRACE())
            fprintf(stderr, "MW: kbd_leave 0x%lx suppressed (menu open)\n", w->id);
        return;
    }
    if (dp->kbd_focus && (dp->kbd_focus->event_mask & FocusChangeMask)) {
        XFocusChangeEvent fe;
        mw_memset(&fe, 0, sizeof fe);
        fe.type = FocusOut; fe.display = d; fe.window = dp->kbd_focus->id;
        fe.mode = NotifyNormal; fe.detail = NotifyNonlinear;
        mw_put_event(d, (XEvent *)&fe);
    }
    /* XI2 focus event (10 = FocusOut). */
    if (dp->kbd_focus)
        mw_xi2_crossing(d, dp->kbd_focus->id, 10, NotifyNormal, NotifyNonlinear,
                        3, 3, 0, dp->ptr_x, dp->ptr_y, mw_now());
 }}

/* Build one key event for `kc` and deliver it to the focused window (or to a
 * passive grab that matches).  Shared by real key events and auto-repeat. */
static void deliver_key(Display *d, KeyCode kc, int type)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    XKeyEvent ke;
    mw_memset(&ke, 0, sizeof ke);
    ke.display = d;
    ke.serial = dp->serial++;
    ke.send_event = False;
    ke.root = MWSCR(d)->root;
    ke.subwindow = None;
    ke.time = mw_now();
    ke.x = dp->ptr_x; ke.y = dp->ptr_y;
    /* Root coordinates add the origin of the toplevel under the pointer
     * (ptr_x/y are relative to it), as XQueryPointer does. */
    {
        int tx = 0, ty = 0;
        if (dp->ptr_toplevel) mw_window_origin(dp->ptr_toplevel, &tx, &ty);
        ke.x_root = dp->ptr_x + tx; ke.y_root = dp->ptr_y + ty;
    }
    ke.same_screen = True;
    ke.keycode = kc;
    ke.state = mw_input_current_mods(d);
    ke.type = type;

    MwWindow *__single focus = ((MwWindow *__single)(dp->kbd_focus ? dp->kbd_focus : dp->ptr_focus));
    MwWindow *__single target = ((MwWindow *__single)(dp->kbd_grab_window));   /* XGrabKeyboard in effect */

    /* Passive keyboard grabs (XGrabKey / XtGrabKey).  Motif installs menu
     * accelerators this way: XtGrabKey on the top manager, where its
     * _XmRC_KeyboardInputHandler listens.  A matching key event must therefore
     * go to the grab window rather than to the focused widget.  Without this,
     * Ctrl+Z, Ctrl+A and the rest fell through to the text widget's
     * "<KeyPress>: self_insert()" translation -- undo did nothing and
     * select-all inserted an "a".  Mnemonics are registered with
     * needGrab=False, so ordinary typing is unaffected. */
    if (!target) {
        unsigned int mods = mw_input_current_mods(d) & ~LockMask;
        for (MwKeyGrab *__single g = ((MwKeyGrab *__single)(dp->key_grabs)); g; g = g->next) {
            if (g->keycode != AnyKey && g->keycode != kc) continue;
            if (!mw_grab_mods_match(g->modifiers, mods)) continue;
            MwWindow *__single gw = ((MwWindow *__single)(mw_window(d, g->window)));
            if (!gw || !focus) continue;
            /* X activates a passive key grab when its window is the focus
             * window or an ancestor of it -- or a descendant of the focus
             * window that contains the pointer.  Motif's accelerators need
             * the second rule: they are grabbed on the XmMainWindow while
             * the focus is on the application shell around it, so without
             * it Ctrl+Z fell through to the text widget as a control
             * character. */
            if (mw_input_is_ancestor(gw, focus) ||
                (mw_input_is_ancestor(focus, gw) && dp->ptr_focus &&
                 mw_input_is_ancestor(gw, dp->ptr_focus))) {
                target = gw;
                break;
            }
        }
    }
    /* Otherwise the X rule: the event starts at the window under the pointer
     * if that is inside the focus window, else at the focus window, and
     * propagates up to the first window that selected it. */
    MwWindow *__single source = ((MwWindow *__single)(target));
    if (!target) {
        source = focus;
        if (focus && dp->ptr_focus && mw_input_is_ancestor(focus, dp->ptr_focus))
            source = dp->ptr_focus;
        Window sub = None;
        target = mw_propagate(source, type == KeyPress ? KeyPressMask
                                                       : KeyReleaseMask,
                              ke.state, &sub);
        ke.subwindow = sub;
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: kbd_key kc=%u %s state=0x%x focus=%lx target=%lx mask=%lx\n", kc,
                type == KeyPress ? "press" : "rel", ke.state,
                focus ? focus->id : 0UL,
                target ? target->id : 0UL,
                target ? (unsigned long)target->event_mask : 0UL);
    if (target) {
        int wx, wy;
        mw_input_origin_rel(target, &wx, &wy);
        ke.x = dp->ptr_x - wx;
        ke.y = dp->ptr_y - wy;
        ke.window = target->id;
        mw_put_event(d, (XEvent *)&ke);
    }
    /* XI2 keyboard event (2/3 = KeyPress/Release; device 3 is the master
     * keyboard); XI2 does its own propagation from the source window. */
    if (source) {
        int wx, wy;
        mw_input_origin_rel(source, &wx, &wy);
        mw_xi2_event(d, source->id, type == KeyPress ? 2 : 3, kc, 3, 3,
                     dp->ptr_x - wx, dp->ptr_y - wy, ke.time);
    }
 }}

/* Public wrapper: synthesise a key press/release to the focused window.  The
 * XIM bridge uses it to realise text-input delete_surrounding_text, which XIM
 * itself has no message for. */
void mw_key_send(Display *d, KeyCode kc, bool press)
{__unsafe { 
    if (!kc) return;
    deliver_key(d, kc, press ? KeyPress : KeyRelease);
 }}

/* Mirror the repeat deadline to the wakeup helper so it can wake the client's
 * select() exactly when a repeat is due, rather than waiting for unrelated
 * traffic on the Wayland connection (see src/wayland/wakeup.c). */
static void repeat_notify(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    mw_wakeup_set(dp, dp->repeat.key && dp->repeat.rate > 0, dp->repeat.next_ms);
 }}

/* ---- shared auto-repeat state ---------------------------------------- */

/* CDE's Style Manager (dtstyle, Keyboard module) turns auto-repeat on and off
 * with XAutoRepeatOn/Off and XChangeKeyboardControl(KBAutoRepeatMode).  In CDE
 * that is a property of the whole X server, so every client has to see it, but
 * the shim gives each client its own server.  Share the setting through a file
 * in the runtime directory, like the atom table, and read it live so a change
 * made in the Style Manager reaches already-running clients.  A missing file
 * (or no runtime directory) means the default, repeat on. */
static bool kbd_state_path(char *path, size_t sz)
{__unsafe { 
    const char *__single p = mw_cstr(mw_secure_getenv("XLIB_WAYLAND_KEYBOARD"));
    if (p && *p) {
        int n = snprintf(path, sz, "%s", p);
        return n > 0 && (size_t)n < sz;
    }
    const char *__single rt = mw_cstr(mw_secure_getenv("XDG_RUNTIME_DIR"));
    if (!rt || ((const char *__unsafe_indexable)(rt))[0] != '/') return false;     /* must be absolute (XDG spec) */
    int n = snprintf(path, sz, "%s/xlib-wayland-keyboard", rt);
    return n > 0 && (size_t)n < sz;
 }}

int mw_keyboard_autorepeat_mode(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    uint64_t now = mw_now_ms();
    if (dp->repeat.auto_check_ms && now - dp->repeat.auto_check_ms < 500)
        return dp->repeat.auto_mode;
    dp->repeat.auto_check_ms = now ? now : 1;
    char path[1024];
    int mode = AutoRepeatModeOn;   /* default when there is no shared state */
    if (kbd_state_path(path, sizeof path)) {
        int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
        if (fd >= 0) {
            char *__single buf = mw_cstr(mw_state_read(fd, 64, NULL));
            flock(fd, LOCK_UN);
            close(fd);
            if (buf) {
                mode = strncmp(buf, "off", 3) == 0
                    ? AutoRepeatModeOff : AutoRepeatModeOn;
                free(buf);
            }
        }
    }
    dp->repeat.auto_mode = mode;
    return mode;
 }}

void mw_keyboard_set_autorepeat(Display *d, int mode)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (mode == AutoRepeatModeDefault)
        mode = AutoRepeatModeOn;   /* there is no separate "server default" */
    dp->repeat.auto_mode = mode;
    dp->repeat.auto_check_ms = mw_now_ms();

    char path[1024];
    if (!kbd_state_path(path, sizeof path)) return;
    int fd = mw_state_open(path, O_WRONLY | O_CREAT, LOCK_EX);
    if (fd < 0) return;
    if (ftruncate(fd, 0) != 0) { /* best effort */ }
    lseek(fd, 0, SEEK_SET);
    const char *__single s = mw_cstr((mode == AutoRepeatModeOff) ? "off\n" : "on\n");
    if (write(fd, s, strlen(s)) < 0) { /* best effort */ }
    flock(fd, LOCK_UN);
    close(fd);
 }}

bool mw_autorepeat_enabled(Display *d)
{__unsafe { 
    return mw_keyboard_autorepeat_mode(d) != AutoRepeatModeOff;
 }}

/* Wayland leaves key repeat to the client: wl_keyboard.repeat_info supplies the
 * rate and delay, and the repeat events while a key is held have to be generated
 * here, from the event pump. */
void mw_kbd_repeat_pump(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->repeat.key || dp->repeat.rate <= 0) return;
    /* The Style Manager's auto-repeat toggle covers every client. */
    if (!mw_autorepeat_enabled(d)) {
        dp->repeat.key = 0;
        repeat_notify(d);
        return;
    }
    int period = 1000 / dp->repeat.rate;
    if (period < 1) period = 1;
    uint64_t now = mw_now();
    if (now < dp->repeat.next_ms) return;
    /* Deliver every repeat that has come due since the last visit.  libXt blocks
     * on the connection fd itself, so the pump only runs when something else
     * arrives on the Wayland connection and wakeups are irregular; the deadline
     * is absolute, so catching up here keeps the *average* rate right instead of
     * slipping a little on every wakeup.  Cap the burst so a long stall
     * (debugger, suspend) does not fling a page of characters.  The
     * release+press pair matches an X server with detectable autorepeat off,
     * which is what Motif's text widgets and xterm handle. */
    int burst = 0;
    while (now >= dp->repeat.next_ms && burst < 8) {
        deliver_key(d, dp->repeat.key, KeyRelease);
        deliver_key(d, dp->repeat.key, KeyPress);
        dp->repeat.next_ms += (uint64_t)period;
        burst++;
    }
    if (now >= dp->repeat.next_ms)          /* long stall: resynchronise */
        dp->repeat.next_ms = now + (uint64_t)period;
    repeat_notify(d);
 }}

/* Milliseconds until the next repeat is due, or -1 when none is pending.  The
 * event wait uses this as its timeout so a held key repeats while the client
 * sits idle in XNextEvent. */
int mw_kbd_repeat_timeout(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->repeat.key || dp->repeat.rate <= 0) return -1;
    if (!mw_autorepeat_enabled(d)) return -1;
    uint64_t now = mw_now();
    if (dp->repeat.next_ms <= now) return 0;
    uint64_t t = dp->repeat.next_ms - now;
    return t > 1000 ? 1000 : (int)t;
 }}

static void kbd_key(void *data, struct wl_keyboard *kbd, uint32_t serial,
                    uint32_t time, uint32_t key, uint32_t state)
{__unsafe { 
    (void)kbd; (void)serial; (void)time;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    KeyCode kc = (KeyCode)(key + 8);
    /* Protocol v10 adds a "repeated" state so a compositor may drive repeat
     * itself; that is still a press as far as X clients are concerned. */
    bool pressed = state != WL_KEYBOARD_KEY_STATE_RELEASED;
    bool ar = mw_autorepeat_enabled(d);

    /* Drop repeats the compositor generated while the session has auto-repeat
     * off (the Style Manager's Keyboard toggle). */
    if (state == WL_KEYBOARD_KEY_STATE_REPEATED && !ar) {
        dp->repeat.key = 0;
        repeat_notify(d);
        return;
    }

    deliver_key(d, kc, pressed ? KeyPress : KeyRelease);

    if (dp->xkb_state)
        xkb_state_update_key(dp->xkb_state, (xkb_keycode_t)kc,
                             pressed ? XKB_KEY_DOWN : XKB_KEY_UP);

    /* Track the held key so the pump can repeat it.  Modifiers never repeat,
     * if the session disabled auto-repeat we must not start one, and if the
     * compositor already sent a repeat we must not add our own. */
    if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        if (ar && !mw_keysym_to_modmask(d, mw_keycode_to_keysym(d, kc, 0))) {
            dp->repeat.key = kc;
            dp->repeat.next_ms = mw_now() + (uint64_t)dp->repeat.delay;
        } else {
            dp->repeat.key = 0;
        }
    } else if (state == WL_KEYBOARD_KEY_STATE_REPEATED) {
        dp->repeat.key = 0;   /* compositor is repeating this key for us */
    } else if (dp->repeat.key == kc) {
        dp->repeat.key = 0;
    }
    repeat_notify(d);
 }}

static void kbd_modifiers(void *data, struct wl_keyboard *kbd, uint32_t serial,
                          uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group)
{__unsafe { 
    (void)kbd; (void)serial;
    Display *__single d = ((Display *__single)(data));
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->xkb_state)
        xkb_state_update_mask(dp->xkb_state, dep, lat, lock, 0, 0, group);
 }}

static void kbd_repeat(void *data, struct wl_keyboard *kbd, int32_t rate, int32_t delay)
{__unsafe { 
    (void)kbd;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD((Display *)data)));
    int r  = rate  > 0 ? rate  : 0;
    int dl = delay > 0 ? delay : 0;
    /* Compositors tend to pick a longish initial delay (400-660ms), tuned for
     * their own repeat implementation.  The repeat is synthesised here, so cap
     * the delay to keep the first repeat prompt while still honouring shorter
     * compositor values.  MW_REPEAT_DELAY / MW_REPEAT_RATE override both. */
    if (dl > 200) dl = 200;
    const char *__single e = mw_cstr(mw_getenv("MW_REPEAT_DELAY"));
    if (e) { int v = mw_parse_int(e); if (v >= 0) dl = v; }
    e = mw_getenv("MW_REPEAT_RATE");
    if (e) { int v = mw_parse_int(e); if (v >  0) r  = v; }
    dp->repeat.rate  = r;
    dp->repeat.delay = dl;
    if (MW_TRACE())
        fprintf(stderr, "MW: repeat_info rate=%d delay=%d -> rate=%d delay=%d\n",
                rate, delay, dp->repeat.rate, dp->repeat.delay);
 }}

const struct wl_keyboard_listener mw_keyboard_listener = {
    .keymap = kbd_keymap,
    .enter = kbd_enter,
    .leave = kbd_leave,
    .key = kbd_key,
    .modifiers = kbd_modifiers,
    .repeat_info = kbd_repeat,
};

