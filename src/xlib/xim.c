/* xim.c — X Input Method, bridged to the Wayland input-method protocol.
 *
 * There is no XIM wire protocol here (there is no X server and no separate XIM
 * server process).  We implement the *client-visible* XIM contract directly and
 * make the input method itself the compositor's: a single zwp_text_input_v3
 * object per display receives preedit_string/commit_string from whatever IME is
 * running on the compositor (ibus, fcitx5, ...), and this file turns those into
 * the XIM callbacks and XmbLookupString results the toolkit expects.
 *
 * Style support:
 *   XIMPreeditPosition    the shim draws the composing string itself, over the
 *                         spot location the client supplies (over-the-spot).
 *                         This is Motif's default (OverTheSpot).
 *   XIMPreeditCallbacks   the client draws it: we invoke XNPreeditStart/Draw/
 *                         Caret/Done.  This is what GTK2's im-xim wants.
 *   XIMPreeditNothing     no preedit display; commit only.
 *   XIMPreeditNone        no input method at all.
 *
 * Commit delivery follows libX11: a commit is attached to a synthetic KeyPress
 * with keycode 0 pushed onto the event queue.  The client calls XFilterEvent
 * (returns False), then XmbLookupString, which returns the queued UTF-8 text
 * with status XLookupChars.  Consumed keys never reach the client at all --
 * the compositor routes them to the IME and only forwards what it declines.
 */
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"
#include "xlibint_decls.h"
#include <locale.h>

#include <X11/keysym.h>

#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <strings.h>
#include <langinfo.h>
#include <stdbool.h>
#include <stdint.h>

/* The nested-list layout produced by XVaCreateNestedList (src/xlib/xtcompat.c)
 * and by Motif's VaCopy.  Kept in sync with that file. */
typedef struct { char *__null_terminated _Nullable name; long value; } MwArg;

/* Xlib.h defines the individual style bits but not the field masks. */
#ifndef XIM_PREEDIT_MASK
#define XIM_PREEDIT_MASK 0x00ffL
#endif
#ifndef XIM_STATUS_MASK
#define XIM_STATUS_MASK 0xff00L
#endif

/* XIM attribute names are string literals, not pointer identities. */
#define KEYEQ(a, b) (strcmp((a), (b)) == 0)

struct _XIC;

struct _XIM {
    Display     *_Nullable display;
    XIMCallback *_Nullable destroy_cb;   /* from XSetIMValues(XNDestroyCallback) */
    struct _XIC *_Nullable ics;          /* the IM's input contexts (XCloseIM frees them) */
};

struct _XIC {
    struct _XIM *_Nullable im;
    Window       client;
    Window       focus;
    XIMStyle     input_style;

    /* Preedit/status callbacks the client registered (borrowed). */
    XIMCallback *_Nullable preedit_start, *_Nullable preedit_done, *_Nullable preedit_draw, *_Nullable preedit_caret;
    XIMCallback *_Nullable status_start, *_Nullable status_done, *_Nullable status_draw;
    XIMCallback *_Nullable string_conversion;

    /* Over-the-spot attributes. */
    XPoint        spot;
    bool          have_spot;
    XFontSet      _Nullable preedit_font, status_font;
    unsigned long preedit_fg, preedit_bg;
    unsigned long status_fg, status_bg;
    bool          have_preedit_fg, have_preedit_bg;
    bool          have_status_fg, have_status_bg;
    int           line_space;
    XRectangle    preedit_area, status_area;
    bool          have_preedit_area, have_status_area;
    XIMResetState reset_state;
    XIMPreeditState preedit_state;

    /* Current preedit, UTF-8. */
    char         *__null_terminated _Nullable preedit;
    int           preedit_len;      /* bytes */
    int           preedit_chars;    /* code points */
    int           preedit_cursor;   /* code points */
    bool          preedit_active;

    /* Committed-but-unread text (FIFO). */
    char        **_Unchecked _Nullable commits;
    int           ncommits, commit_cap;

    /* text_input_v3 events are double-buffered: they take effect together
     * at `done`, in the order delete-surrounding, commit, preedit. */
    struct {
        bool      preedit_set;
        char     *__null_terminated _Nullable preedit;
        int32_t   cbegin, cend;
        char     *__null_terminated _Nullable commit;
        uint32_t  before, after;        /* bytes */
    } pend;

    /* The tail of the text committed so far (UTF-8): what the IM's byte
     * counts in delete_surrounding_text most likely refer to. */
    char          history[256];
    int           history_len;

    MwToplevel   *_Nullable tl;               /* toplevel the IC lives in, if known */
    struct _XIC  *_Nullable next_ic;          /* in im->ics */
};

/* Wayland text-input callbacks deliver type-erased void * user data for the
 * display; restore the concrete type at this audited callback boundary. */
__unsafe static Display *xim_display(void *data)
{
    return (Display *)data;
}

/* Wayland protocol listener registration takes type-erased callback data. */
#define XIM_ADD_LISTENER(fn, ...) do { __unsafe { (void)fn(__VA_ARGS__); } } while (0)

/* Restores the NUL-terminated contract for strdup'd XIM strings. */
__unsafe static char *__null_terminated _Nullable xim_strdup(const char *__null_terminated _Nullable p)
{
    return p ? __unsafe_forge_null_terminated(char *, strdup(p)) : NULL;
}
/* Raw/C-string strdup variant for Wayland callback text pointers. */
__unsafe static char *__null_terminated _Nullable xim_strdup_raw(const char *p)
{
    return p ? __unsafe_forge_null_terminated(char *, strdup(p)) : NULL;
}

/* XIM attribute lists pack typed pointers into legacy long values. */
/* Legacy attribute pointer packed into long. */
__unsafe static XIMCallback *xim_cb_ptr(long v) { return __unsafe_forge_single(XIMCallback *, (void *)(uintptr_t)v); }
/* Legacy attribute pointer packed into long. */
__unsafe static XFontSet xim_fontset(long v) { return __unsafe_forge_single(XFontSet, (void *)(uintptr_t)v); }
/* Legacy attribute pointer packed into long. */
__unsafe static const XPoint *xim_point_ptr(long v) { return __unsafe_forge_single(const XPoint *, (void *)(uintptr_t)v); }
/* Legacy attribute pointer packed into long. */
__unsafe static const XRectangle *xim_rect_ptr(long v) { return __unsafe_forge_single(const XRectangle *, (void *)(uintptr_t)v); }
/* Legacy attribute pointer packed into long. */
__unsafe static const MwArg *xim_arg_list(long v) { return __unsafe_forge_single(const MwArg *, (void *)(uintptr_t)v); }
/* Advances a sentinel-terminated legacy MwArg array. */
__unsafe static const MwArg *xim_arg_next(const MwArg *a)
{
    return __unsafe_forge_single(const MwArg *, ((const MwArg *__unsafe_indexable)a) + 1);
}
/* Stores a typed getter result through the legacy raw output pointer. */
__unsafe static void xim_out_value(void *__single out, const void *__single src, size_t n)
{
    memcpy(out, src, n);
}
/* Legacy attribute pointer packed into long. */
__unsafe static void *xim_value_ptr(long v) { return __unsafe_forge_single(void *, (void *)(uintptr_t)v); }
/* XIM callbacks pass an XIC-shaped pointer as the public XIM handle. */
__unsafe static XIM xim_ic_as_im(struct _XIC *ic) { return __unsafe_forge_single(XIM, (void *)ic); }

/* Display's active text-input IC is stored as a type-erased void * slot. */
__unsafe static struct _XIC *xim_display_ic(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return (struct _XIC *)dp->text_input_ic;
}

/* Stores the display's active text-input IC in its type-erased void * slot. */
__unsafe static void xim_set_display_ic(Display *d, struct _XIC *_Nullable ic)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->text_input_ic = ic;
}

/* Frees the caller-owned committed-string FIFO entries and array. */
__unsafe static void xim_commit_free_all(struct _XIC *ic)
{
    for (int i = 0; i < ic->ncommits; i++)
        free(((char **__unsafe_indexable)(ic->commits))[i]);
    free(ic->commits);
    ic->commits = NULL;
    ic->ncommits = ic->commit_cap = 0;
}
/* Invokes an XIM callback through its legacy XIMProc/XPointer ABI; extra is
 * the optional client data pointer (often NULL). */
__unsafe static void xim_cb_call(XIMProc fn, XIM im, XPointer data,
                                 void *_Nullable extra)
{
    if (fn) fn(im, data, (XPointer)extra);
}

/* ------------------------------------------------------------- utf-8 helpers */

/* Counts UTF-8 code points by raw C-string byte scan. */
static int utf8_count(const char *__null_terminated _Nullable s)
{
    if (!s) return 0;
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    int n = 0;
    for (size_t i = 0; si[i]; i++)
        if (((unsigned char)si[i] & 0xC0) != 0x80) n++;
    return n;
 }

/* Counts UTF-8 code points in a raw byte prefix. */
static int utf8_byte_to_char(const char *__null_terminated s, int bytes)
{
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    int c = 0;
    for (int i = 0; i < bytes && si[i]; i++)
        if (((unsigned char)si[i] & 0xC0) != 0x80) c++;
    return c;
 }

/* Walk up to the window that owns a toplevel (a child has parent set; only a
 * top-level window carries ->tl). */
static MwToplevel *_Nullable window_toplevel(MwWindow *_Nullable w)
{
    MwWindow *__single cur = ((MwWindow *__single)(w));
    while (cur && !cur->tl) cur = cur->parent;
    return cur ? cur->tl : NULL;
 }

/* --------------------------------------------------------- nested-list apply */

static void ic_apply_preedit(struct _XIC *ic, const char *__null_terminated key, long value)
{
    if (KEYEQ(key, XNPreeditStartCallback))
        ic->preedit_start = xim_cb_ptr(value);
    else if (KEYEQ(key, XNPreeditDoneCallback))
        ic->preedit_done = xim_cb_ptr(value);
    else if (KEYEQ(key, XNPreeditDrawCallback))
        ic->preedit_draw = xim_cb_ptr(value);
    else if (KEYEQ(key, XNPreeditCaretCallback))
        ic->preedit_caret = xim_cb_ptr(value);
    else if (KEYEQ(key, XNStringConversionCallback))
        ic->string_conversion = xim_cb_ptr(value);
    else if (KEYEQ(key, XNSpotLocation)) {
        if (value) { const XPoint *p = xim_point_ptr(value); if (p) ic->spot = *p; ic->have_spot = true; }
    } else if (KEYEQ(key, XNFontSet))
        ic->preedit_font = xim_fontset(value);
    else if (KEYEQ(key, XNForeground)) {
        ic->preedit_fg = (unsigned long)value; ic->have_preedit_fg = true;
    } else if (KEYEQ(key, XNBackground)) {
        ic->preedit_bg = (unsigned long)value; ic->have_preedit_bg = true;
    } else if (KEYEQ(key, XNLineSpace))
        ic->line_space = (int)value;
    else if (KEYEQ(key, XNArea)) {
        if (value) { const XRectangle *r = xim_rect_ptr(value); if (r) ic->preedit_area = *r; ic->have_preedit_area = true; }
    } else if (KEYEQ(key, XNPreeditState))
        ic->preedit_state = (XIMPreeditState)value;
 }

static void ic_apply_status(struct _XIC *ic, const char *__null_terminated key, long value)
{
    if (KEYEQ(key, XNStatusStartCallback))
        ic->status_start = xim_cb_ptr(value);
    else if (KEYEQ(key, XNStatusDoneCallback))
        ic->status_done = xim_cb_ptr(value);
    else if (KEYEQ(key, XNStatusDrawCallback))
        ic->status_draw = xim_cb_ptr(value);
    else if (KEYEQ(key, XNForeground)) {
        ic->status_fg = (unsigned long)value; ic->have_status_fg = true;
    } else if (KEYEQ(key, XNBackground)) {
        ic->status_bg = (unsigned long)value; ic->have_status_bg = true;
    } else if (KEYEQ(key, XNFontSet))
        ic->status_font = xim_fontset(value);
    else if (KEYEQ(key, XNArea)) {
        if (value) { const XRectangle *r = xim_rect_ptr(value); if (r) ic->status_area = *r; ic->have_status_area = true; }
    }
 }

/* Walks a legacy sentinel-terminated MwArg array to apply nested attributes. */
static void ic_apply_list(struct _XIC *ic, const MwArg *list, int context);

static void ic_apply(struct _XIC *ic, const char *__null_terminated key, long value, int context)
{
    if (context == 1) { ic_apply_preedit(ic, key, value); return; }
    if (context == 2) { ic_apply_status(ic, key, value); return; }

    if (KEYEQ(key, XNInputStyle)) {
        ic->input_style = (XIMStyle)value;
        if ((ic->input_style & XIM_PREEDIT_MASK) == 0)
            ic->input_style |= XIMPreeditCallbacks;
        if ((ic->input_style & XIM_STATUS_MASK) == 0)
            ic->input_style |= XIMStatusNothing;
    } else if (KEYEQ(key, XNClientWindow)) {
        ic->client = (Window)value;
        if (value && ic->im && ic->im->display)
            ic->tl = window_toplevel(mw_window(ic->im->display, ic->client));
    } else if (KEYEQ(key, XNFocusWindow)) {
        ic->focus = (Window)value;
        if (value && ic->im && ic->im->display)
            ic->tl = window_toplevel(mw_window(ic->im->display, ic->focus));
    } else if (KEYEQ(key, XNPreeditAttributes)) {
        if (value) ic_apply_list(ic, xim_arg_list(value), 1);
    } else if (KEYEQ(key, XNStatusAttributes)) {
        if (value) ic_apply_list(ic, xim_arg_list(value), 2);
    } else if (KEYEQ(key, XNVaNestedList)) {
        if (value) ic_apply_list(ic, xim_arg_list(value), 0);
    } else if (KEYEQ(key, XNResetState)) {
        ic->reset_state = (XIMResetState)value;
    }
 }

/* The top-level IC attributes XSetICValues accepts (the preedit and status
 * ones arrive inside their nested lists). */
static bool ic_key_known(const char *__null_terminated key)
{
    static const char *const known[] = {
        XNInputStyle, XNClientWindow, XNFocusWindow, XNPreeditAttributes,
        XNStatusAttributes, XNVaNestedList, XNResetState, XNFilterEvents,
        XNResourceName, XNResourceClass, XNGeometryCallback,
        XNDestroyCallback, XNStringConversion, XNStringConversionCallback,
        XNHotKey, XNHotKeyState, XNPreeditState, NULL
    };
    for (size_t i = 0; known[i]; i++)
        if (KEYEQ(key, known[i])) return true;
    return false;
 }

static void ic_apply_list(struct _XIC *ic, const MwArg *list, int context)
{
    for (const MwArg *it = list; it && it->name; it = xim_arg_next(it))
        ic_apply(ic, it->name, it->value, context);
 }

/* ------------------------------------------------- XGetICValues nested fills */

/* Walks a legacy nested attribute list to fill preedit output values through
 * legacy raw pointers. */
static void ic_fill_preedit(struct _XIC *ic, const MwArg *list)
{
    for (const MwArg *it = list; it && it->name; it = xim_arg_next(it)) {
        void *__single out = xim_value_ptr(it->value);
        if (!out) continue;
        if (KEYEQ(it->name, XNPreeditState)) {
            XIMPreeditState v = ic->preedit_active ? XIMPreeditEnable
                                                    : XIMPreeditDisable;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNSpotLocation)) {
            XPoint *__single p = ((XPoint *__single)(malloc(sizeof *p)));
            if (p) *p = ic->spot;
            xim_out_value(out, &p, sizeof p);
        } else if (KEYEQ(it->name, XNForeground)) {
            unsigned long v = ic->have_preedit_fg ? ic->preedit_fg : 0;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNBackground)) {
            unsigned long v = ic->have_preedit_bg ? ic->preedit_bg : 0;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNFontSet)) {
            XFontSet v = ic->preedit_font;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNLineSpace)) {
            int v = ic->line_space;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNArea)) {
            XRectangle *__single r = ((XRectangle *__single)(malloc(sizeof *r)));
            if (r) *r = ic->preedit_area;
            xim_out_value(out, &r, sizeof r);
        }
    }
 }

/* Walks a legacy nested attribute list to fill status output values through
 * legacy raw pointers. */
static void ic_fill_status(struct _XIC *ic, const MwArg *list)
{
    for (const MwArg *it = list; it && it->name; it = xim_arg_next(it)) {
        void *__single out = xim_value_ptr(it->value);
        if (!out) continue;
        if (KEYEQ(it->name, XNArea)) {
            XRectangle *__single r = ((XRectangle *__single)(malloc(sizeof *r)));
            if (r) *r = ic->status_area;
            xim_out_value(out, &r, sizeof r);
        } else if (KEYEQ(it->name, XNForeground)) {
            unsigned long v = ic->have_status_fg ? ic->status_fg : 0;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNBackground)) {
            unsigned long v = ic->have_status_bg ? ic->status_bg : 0;
            xim_out_value(out, &v, sizeof v);
        } else if (KEYEQ(it->name, XNFontSet)) {
            XFontSet v = ic->status_font;
            xim_out_value(out, &v, sizeof v);
        }
    }
 }

/* --------------------------------------------------- preedit callback invokes */

/* XIMProc is declared with an XIM first argument, but every toolkit casts a
 * function that really takes the XIC; pointer identity is what matters. */
static void call_preedit_start(struct _XIC *ic)
{
    if (ic->preedit_start && ic->preedit_start->callback)
        xim_cb_call(ic->preedit_start->callback, xim_ic_as_im(ic),
                    ic->preedit_start->client_data, NULL);
 }

static void call_preedit_done(struct _XIC *ic)
{
    if (ic->preedit_done && ic->preedit_done->callback)
        xim_cb_call(ic->preedit_done->callback, xim_ic_as_im(ic),
                    ic->preedit_done->client_data, NULL);
 }

/* Packs XIMText/XIMFeedback and invokes the preedit draw callback through
 * the legacy XIM callback ABI. */
static void call_preedit_draw(struct _XIC *ic, const char *text,
                              int caret_chars, int old_chars)
{__unsafe { 
    if (!ic->preedit_draw || !ic->preedit_draw->callback) return;
    int chars = text ? utf8_count(text) : 0;
    XIMText xt;
    XIMFeedback *__single fb = ((XIMFeedback *__single)(NULL));
    mw_memset(&xt, 0, sizeof xt);
    if (chars > 0) {
        fb = calloc((size_t)chars, sizeof *fb);
        if (fb) {
            xt.length = (unsigned short)chars;
            xt.feedback = fb;
            xt.encoding_is_wchar = False;
            xt.string.multi_byte = mw_cstr(text);
        } else {
            chars = 0;
        }
    }
    XIMPreeditDrawCallbackStruct d;
    mw_memset(&d, 0, sizeof d);
    d.caret = caret_chars;
    d.chg_first = 0;
    d.chg_length = old_chars;
    d.text = chars > 0 ? &xt : NULL;
    ic->preedit_draw->callback((XIM)ic, ic->preedit_draw->client_data, (XPointer)&d);
    free(fb);
 }}

/* Packs the caret callback struct and invokes the preedit caret callback. */
static void call_preedit_caret(struct _XIC *ic, int pos)
{
    if (!ic->preedit_caret || !ic->preedit_caret->callback) return;
    XIMPreeditCaretCallbackStruct c = {0};
    c.position = pos;
    c.direction = XIMAbsolutePosition;
    c.style = XIMIsPrimary;
    xim_cb_call(ic->preedit_caret->callback, xim_ic_as_im(ic),
                ic->preedit_caret->client_data, &c);
 }

/* --------------------------------------------------------------- text-input */

/* Queues the committed string in the raw pointer FIFO and delivers a
 * synthetic keycode-0 KeyPress through the untagged XEvent union. */
static void ti_commit_event(Display *d, struct _XIC *ic, const char *text)
{__unsafe { 
    if (!text || !*text) return;
    char *__single copy = mw_cstr(mw_strdup(text));
    if (!copy) return;
    if (ic->ncommits == ic->commit_cap) {
        size_t cap = (size_t)ic->commit_cap;
        if (!MW_GROW(ic->commits, cap, cap + 1)) { free(copy); return; }
        ic->commit_cap = (int)cap;
    }
    ((char * *__unsafe_indexable)(ic->commits))[ic->ncommits++] = copy;

    /* libX11 delivers a commit as a synthetic KeyPress with keycode 0; the
     * client's XFilterEvent sees it (False) and XmbLookupString returns the
     * text.  Deliver it to the focused window so the widget's IM filter runs. */
    Window win = ic->focus ? ic->focus : ic->client;
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, win)));
    if (!w) return;
    XKeyEvent ke;
    mw_memset(&ke, 0, sizeof ke);
    ke.type = KeyPress;
    ke.display = d;
    ke.window = win;
    ke.root = MWSCR(d)->root;
    ke.subwindow = None;
    ke.time = mw_now();
    ke.same_screen = True;
    ke.keycode = 0;
    ke.state = 0;
    mw_put_event(d, (XEvent *)&ke);
 }}

static void ic_pend_clear(struct _XIC *ic)
{
    free(ic->pend.preedit);
    free(ic->pend.commit);
    ic->pend.preedit = NULL;
    ic->pend.commit = NULL;
    ic->pend.preedit_set = false;
    ic->pend.cbegin = ic->pend.cend = 0;
    ic->pend.before = ic->pend.after = 0;
 }

static void set_preedit(struct _XIC *ic, const char *__null_terminated _Nullable text,
                        int cbegin, int cend)
{
    (void)cend;
    int chars = text ? utf8_count(text) : 0;
    if (chars == 0) {
        if (!ic->preedit_active) return;
        int old = ic->preedit_chars;
        ic->preedit_active = false;
        free(ic->preedit);
        ic->preedit = NULL;
        ic->preedit_len = ic->preedit_chars = ic->preedit_cursor = 0;
        call_preedit_draw(ic, NULL, 0, old);
        call_preedit_done(ic);
        return;
    }
    const char *__null_terminated s = text ? text : "";
    if (!ic->preedit_active) {
        ic->preedit_active = true;
        call_preedit_start(ic);
    }
    int old = ic->preedit_chars;
    free(ic->preedit);
    ic->preedit = xim_strdup(s);
    if (!ic->preedit) {
        ic->preedit_len = ic->preedit_chars = ic->preedit_cursor = 0;
        return;
    }
    ic->preedit_len = (int)strlen(s);
    ic->preedit_chars = chars;
    int caret = (cbegin < 0) ? chars : utf8_byte_to_char(s, cbegin);
    if (caret > chars) caret = chars;
    ic->preedit_cursor = caret;
    call_preedit_draw(ic, ic->preedit, caret, old);
    call_preedit_caret(ic, caret);
    if ((ic->input_style & XIM_PREEDIT_MASK) == XIMPreeditPosition && ic->tl)
        mw_toplevel_damage(ic->tl);
 }

static bool ic_has_spot(const struct _XIC *ic)
{
    return ic && (ic->input_style & XIM_PREEDIT_MASK) == XIMPreeditPosition;
 }

/* Frame-local top-left of the IC's spot.  Returns false when there is nowhere
 * to put it. */
static bool spot_frame_xy(Display *d, const struct _XIC *ic, int *fx, int *fy)
{
    if (!ic || !ic->tl) return false;
    MwWindow *__single cw = ((MwWindow *__single)(mw_window(d, ic->focus ? ic->focus : ic->client)));
    if (!cw) return false;
    MwWindow *__single tw = ((MwWindow *__single)(ic->tl->win));
    if (!tw) return false;
    int wx, wy, tx, ty;
    mw_window_origin(cw, &wx, &wy);
    mw_window_origin(tw, &tx, &ty);
    *fx = wx - tx + ic->spot.x;
    *fy = wy - ty + ic->tl->tb_h + ic->spot.y;
    return true;
 }

static void send_cursor_rect(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct _XIC *__single ic = xim_display_ic(d);
    if (!dp->text_input || !ic) return;
    int x = 0, y = 0, w = 1, h = 1;
    if (ic->have_spot) {
        int fx, fy;
        if (spot_frame_xy(d, ic, &fx, &fy)) { x = fx; y = fy; }
    }
    zwp_text_input_v3_set_cursor_rectangle(dp->text_input, x, y, w, h);
 }

static void ti_enable(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->text_input) return;
    if (MW_TRACE()) fprintf(stderr, "MW: XIM ti_enable\n");
    zwp_text_input_v3_enable(dp->text_input);
    zwp_text_input_v3_set_content_type(dp->text_input,
                                       ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE,
                                       ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
    send_cursor_rect(d);
    zwp_text_input_v3_commit(dp->text_input);
    dp->text_input_entered = false;
 }

static void ti_disable(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->text_input) return;
    zwp_text_input_v3_disable(dp->text_input);
    zwp_text_input_v3_commit(dp->text_input);
    dp->text_input_entered = false;
 }

static void ti_enter(void *data, struct zwp_text_input_v3 *ti, struct wl_surface *s)
{
    (void)ti; (void)s;
    Display *__single d = xim_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->text_input_entered = true;
    if (MW_TRACE()) fprintf(stderr, "MW: XIM ti_enter\n");
    if (dp->text_input) {
        zwp_text_input_v3_set_content_type(dp->text_input,
                                           ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE,
                                           ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
        send_cursor_rect(d);
        zwp_text_input_v3_commit(dp->text_input);
    }
 }

static void ti_leave(void *data, struct zwp_text_input_v3 *ti, struct wl_surface *s)
{
    (void)ti; (void)s;
    Display *__single d = xim_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->text_input_entered = false;
    struct _XIC *__single ic = xim_display_ic(d);
    if (ic) {
        set_preedit(ic, NULL, 0, 0);
        ic_pend_clear(ic);
        ic->history_len = 0;
    }
 }

static void ti_preedit_string(void *data, struct zwp_text_input_v3 *ti,
                              const char *text, int32_t cursor_begin,
                              int32_t cursor_end)
{
    (void)ti;
    Display *__single d = xim_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    free(ic->pend.preedit);
    ic->pend.preedit = text ? xim_strdup_raw(text) : NULL;
    ic->pend.preedit_set = true;
    ic->pend.cbegin = cursor_begin;
    ic->pend.cend = cursor_end;
 }

static void ti_commit_string(void *data, struct zwp_text_input_v3 *ti,
                             const char *text)
{
    (void)ti;
    Display *__single d = xim_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    free(ic->pend.commit);
    ic->pend.commit = text ? xim_strdup_raw(text) : NULL;
 }

static void ti_delete_surrounding_text(void *data, struct zwp_text_input_v3 *ti,
                                       uint32_t before_length, uint32_t after_length)
{
#define MW_XIM_DELETE_MAX 4096u
    (void)ti;
    Display *__single d = xim_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    if (before_length > MW_XIM_DELETE_MAX) before_length = MW_XIM_DELETE_MAX;
    if (after_length > MW_XIM_DELETE_MAX) after_length = MW_XIM_DELETE_MAX;
    ic->pend.before = before_length;
    ic->pend.after = after_length;
 }

static void history_append(struct _XIC *ic, const char *__null_terminated text)
{
    int n = (int)strlen(text), cap = (int)sizeof ic->history;
    const char *__bidi_indexable ti = __null_terminated_to_indexable(text);
    const char *__bidi_indexable use = ti;
    int use_n = n;
    if (n >= cap) {
        for (int i = n - cap; i < n; i++)
            if (((unsigned char)ti[i] & 0xC0) != 0x80) {
                use = ti + i;
                use_n = n - i;
                break;
            }
        ic->history_len = 0;
    }
    if (ic->history_len + use_n > cap) {
        int drop = ic->history_len + use_n - cap;
        while (drop < ic->history_len &&
               ((unsigned char)ic->history[drop] & 0xC0) == 0x80) drop++;
        memmove(ic->history, &ic->history[drop], (size_t)(ic->history_len - drop));
        ic->history_len -= drop;
    }
    memcpy(&ic->history[ic->history_len], use, (size_t)use_n);
    ic->history_len += use_n;
 }

/* How many characters the last `bytes` bytes before the cursor hold.  The
 * text committed through us is all we know of; beyond it a byte counts as a
 * character (the common case of ASCII the user typed). */
static uint32_t chars_before(struct _XIC *ic, uint32_t bytes)
{
    uint32_t known = bytes < (uint32_t)ic->history_len ? bytes : (uint32_t)ic->history_len;
    int start = ic->history_len - (int)known;
    uint32_t chars = 0;
    for (int i = start; i < ic->history_len; i++)
        if (((unsigned char)ic->history[i] & 0xC0) != 0x80) chars++;
    ic->history_len = start;
    return chars + (bytes - known);
 }

static void send_keys(Display *d, KeySym ks, uint32_t count)
{
    KeyCode kc = XKeysymToKeycode(d, ks);
    if (!kc) return;
    for (uint32_t i = 0; i < count; i++) {
        mw_key_send(d, kc, True);
        mw_key_send(d, kc, False);
    }
 }

/* Apply the events since the last done, in the order the protocol gives:
 * the preedit goes, surrounding text is deleted, the commit is inserted and
 * then the new preedit shown. */
static void ti_done(void *data, struct zwp_text_input_v3 *ti, uint32_t serial)
{
    (void)ti; (void)serial;
    Display *__single d = xim_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    if (ic->pend.before || ic->pend.after || ic->pend.commit)
        set_preedit(ic, NULL, 0, 0);
    if (ic->pend.before || ic->pend.after) {
        uint32_t back = chars_before(ic, ic->pend.before);
        if (MW_TRACE())
            fprintf(stderr, "MW: XIM delete_surrounding before=%u (%u chars) after=%u\n",
                    ic->pend.before, back, ic->pend.after);
        send_keys(d, XK_BackSpace, back);
        send_keys(d, XK_Delete, ic->pend.after);
    }
    if (ic->pend.commit && *ic->pend.commit) {
        if (MW_TRACE())
            fprintf(stderr, "MW: XIM commit '%s'\n", ic->pend.commit);
        history_append(ic, ic->pend.commit);
        ti_commit_event(d, ic, ic->pend.commit);
    }
    if (ic->pend.preedit_set)
        set_preedit(ic, ic->pend.preedit, ic->pend.cbegin, ic->pend.cend);
    ic_pend_clear(ic);
 }

static const struct zwp_text_input_v3_listener ti_listener = {
    .enter = ti_enter,
    .leave = ti_leave,
    .preedit_string = ti_preedit_string,
    .commit_string = ti_commit_string,
    .delete_surrounding_text = ti_delete_surrounding_text,
    .done = ti_done,
};

/* For the tests, which have no input method to drive it. */
const struct zwp_text_input_v3_listener *mw_xim_text_input_listener(void)
{
    return &ti_listener;
 }

static void text_input_ensure(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->text_input || !dp->text_input_mgr || !dp->wl_seat) return;
    dp->text_input = zwp_text_input_manager_v3_get_text_input(dp->text_input_mgr,
                                                              dp->wl_seat);
    if (dp->text_input) {
        XIM_ADD_LISTENER(zwp_text_input_v3_add_listener, dp->text_input, &ti_listener, d);
        if (MW_TRACE()) fprintf(stderr, "MW: XIM text_input created\n");
    }
 }

void mw_xim_init(Display *d) { (void)d; }

/* --------------------------------------------------------------- XIM / XIC */

XIM XOpenIM(Display *d, XrmDatabase db, char *res_name, char *res_class)
{
    (void)db; (void)res_name; (void)res_class;
    struct _XIM *__single im = ((struct _XIM *__single)(calloc(1, sizeof *im)));
    if (!im) return NULL;
    im->display = d;
    return im;
 }

/* As in libX11, closing an IM destroys its input contexts: they would keep
 * text input enabled and point at the freed IM. */
Status XCloseIM(XIM im)
{
    if (!im) return 1;
    while (im->ics) {
        XIC xic = im->ics;
        XDestroyIC(xic);
    }
    if (im->destroy_cb && im->destroy_cb->callback)
        xim_cb_call(im->destroy_cb->callback, im, im->destroy_cb->client_data, NULL);
    free(im);
    return 1;
 }

/* Accessors the toolkit layers need.  libXaw dereferences XDisplayOfIM()
 * directly (via Xt), so its absence was a hard undefined-symbol failure for
 * every libXaw client -- xterm included. */
Display *_Nullable XDisplayOfIM(XIM im) { return im ? im->display : NULL; }
/* Returns the locale string from setlocale; the legacy const/mutable string
 * cast stays at this audited boundary. */
/* Returns the locale string from setlocale; the legacy const/mutable string
 * cast stays at this audited boundary. */
char *XLocaleOfIM(XIM im)
{__unsafe {
    (void)im;
    const char *__single loc = mw_cstr(setlocale(LC_CTYPE, NULL));
    return (char *)(loc ? loc : "C");
 }}
/* Pack XIMStyles and its array into a single allocation so the caller's
 * single XFree() frees everything without leaking. */
/* Packs XIMStyles and its inline style array into one caller-freed block. */
static XIMStyles *_Nullable query_styles(void)
{
    struct { XIMStyles s; XIMStyle list[4]; } *buf = malloc(sizeof *buf);
    if (!buf) return NULL;
    buf->list[0] = XIMPreeditPosition  | XIMStatusNothing;
    buf->list[1] = XIMPreeditCallbacks | XIMStatusCallbacks;
    buf->list[2] = XIMPreeditNothing   | XIMStatusNothing;
    buf->list[3] = XIMPreeditNone      | XIMStatusNone;
    buf->s.count_styles = 4;
    buf->s.supported_styles = buf->list;
    return &buf->s;
 }

/* Packs XIMValuesList and its inline string data into one caller-freed block. */
static XIMValuesList *_Nullable query_values_list(void)
{
    static const char *const names[] = {
        XNInputStyle, XNClientWindow, XNFocusWindow, XNFilterEvents,
        XNStatusAttributes, XNPreeditAttributes, XNSpotLocation,
        XNFontSet, XNForeground, XNBackground, XNLineSpace,
        XNPreeditState, XNResetState,
    };
    enum { N = (int)(sizeof names / sizeof names[0]) };
    size_t total = 0;
    for (int i = 0; i < N; i++) total += strlen(names[i]) + 1;
    struct { XIMValuesList vl; char *vals[N]; char storage[256]; } *buf =
        malloc(sizeof *buf);
    if (!buf) return NULL;
    if (total > sizeof buf->storage) { free(buf); return NULL; }
    size_t off = 0;
    for (int i = 0; i < N; i++) {
        size_t len = strlen(names[i]) + 1;
        memcpy(&buf->storage[off],
               __null_terminated_to_indexable(names[i]), len);
        buf->vals[i] = &buf->storage[off];
        off += len;
    }
    buf->vl.count_values = (unsigned short)N;
    buf->vl.supported_values = buf->vals;
    return &buf->vl;
 }

/* Legacy varargs XIM getter; va_list pointer extraction and XIM pointer
 * forging stay in this audited ABI boundary. */
char *XGetIMValues(XIM im, ...)
{__unsafe { 
    if (!im) return (char *)"no input method";
    va_list ap;
    va_start(ap, im);
    const char *__single key;
    while ((key = __unsafe_forge_single(const char *, va_arg(ap, const char *))) != NULL) {
        if (KEYEQ(key, XNQueryInputStyle)) {
            XIMStyles **__single out = __unsafe_forge_single(XIMStyles **, va_arg(ap, XIMStyles **));
            if (out) *out = query_styles();
        } else if (KEYEQ(key, XNQueryIMValuesList) ||
                   KEYEQ(key, XNQueryICValuesList)) {
            XIMValuesList **__single out = __unsafe_forge_single(XIMValuesList **, va_arg(ap, XIMValuesList **));
            if (out) *out = query_values_list();
        } else {
            (void)va_arg(ap, void *);
        }
    }
    va_end(ap);
    return NULL;
 }}

/* Legacy varargs XIM setter; va_list pointer extraction and callback
 * storage stay in this audited ABI boundary. */
char *XSetIMValues(XIM im, ...)
{__unsafe { 
    if (!im) return (char *)"no input method";
    va_list ap;
    va_start(ap, im);
    const char *__single key;
    while ((key = __unsafe_forge_single(const char *, va_arg(ap, const char *))) != NULL) {
        void *__single value = __unsafe_forge_single(void *, va_arg(ap, void *));
        if (KEYEQ(key, XNDestroyCallback))
            im->destroy_cb = __unsafe_forge_single(XIMCallback *, (void *)(uintptr_t)value);
    }
    va_end(ap);
    return NULL;
 }}

/* Legacy varargs IC constructor; va_list attribute extraction and raw
 * pointer ABI stay in this audited boundary. */
XIC XCreateIC(XIM im, ...)
{__unsafe { 
    struct _XIC *__single ic = ((struct _XIC *__single)(calloc(1, sizeof *ic)));
    if (!ic) return NULL;
    ic->im = im ? im : NULL;
    ic->input_style = XIMPreeditCallbacks | XIMStatusNothing;
    ic->reset_state = XIMInitialState;
    ic->preedit_state = XIMPreeditUnKnown;

    va_list ap;
    va_start(ap, im);
    const char *__single key;
    while ((key = __unsafe_forge_single(const char *, va_arg(ap, const char *))) != NULL) {
        long value = va_arg(ap, long);
        ic_apply(ic, key, value, 0);
    }
    va_end(ap);

    if (!ic->client && ic->focus) ic->client = ic->focus;
    if (ic->im) {
        ic->next_ic = ic->im->ics;
        ic->im->ics = ic;
    }
    return ic;
 }}

static void ic_clear_preedit(struct _XIC *ic)
{
    if (ic->preedit_active) {
        ic->preedit_active = false;
        call_preedit_done(ic);
    }
    free(ic->preedit);
    ic->preedit = NULL;
    ic->preedit_len = ic->preedit_chars = ic->preedit_cursor = 0;
 }

void XDestroyIC(XIC xic)
{
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    if (!ic) return;
    Display *__single d = (ic->im && ic->im->display) ? ic->im->display : NULL;
    if (d && xim_display_ic(d) == ic) {
        ti_disable(d);
        xim_set_display_ic(d, NULL);
    }
    ic_clear_preedit(ic);
    if (ic->im) {
        struct _XIC *__single prev = NULL;
        struct _XIC *__single cur = ic->im->ics;
        while (cur) {
            if (cur == ic) {
                if (prev) prev->next_ic = cur->next_ic;
                else ic->im->ics = cur->next_ic;
                break;
            }
            prev = cur;
            cur = cur->next_ic;
        }
    }
    xim_commit_free_all(ic);
    ic_pend_clear(ic);
    free(ic);
 }

/* One XGetICValues item: `value` is where to store the attribute.  A nested
 * list is a list of more items to fill (not values to apply). */
/* Legacy IC attribute getter writing through raw void* outputs and walking
 * nested MwArg lists. */
static char *ic_get(struct _XIC *ic, const char *key, void *value)
{__unsafe { 
    if (!value) return NULL;
    if (KEYEQ(key, XNInputStyle))
        *(XIMStyle *)value = ic->input_style;
    else if (KEYEQ(key, XNClientWindow))
        *(Window *)value = ic->client;
    else if (KEYEQ(key, XNFocusWindow))
        *(Window *)value = ic->focus;
    else if (KEYEQ(key, XNFilterEvents))
        *(unsigned long *)value = 0;
    else if (KEYEQ(key, XNResetState))
        *(XIMResetState *)value = ic->reset_state;
    else if (KEYEQ(key, XNPreeditAttributes))
        ic_fill_preedit(ic, (const MwArg *)value);
    else if (KEYEQ(key, XNStatusAttributes))
        ic_fill_status(ic, (const MwArg *)value);
    else if (KEYEQ(key, XNVaNestedList)) {
        for (const MwArg *__single l = ((const MwArg *__single)(value)); l->name; ({ const MwArg * __mw_old = (l); (l) = ((const MwArg *)mw_forge((( (const MwArg *__unsafe_indexable)(l)) + (1)))); __mw_old; })) {
            char *__single bad = mw_cstr(ic_get(ic, l->name, __unsafe_forge_single(void *, (void *)(uintptr_t)l->value)));
            if (bad) return bad;
        }
    } else if (!ic_key_known(key)) {
        return mw_cstr(key);
    }
    return NULL;
 }}

/* Legacy varargs IC getter; va_list pointer extraction stays audited. */
char *XGetICValues(XIC xic, ...)
{__unsafe { 
    if (!xic) return (char *)"no input context";
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    va_list ap;
    va_start(ap, xic);
    const char *__single key;
    char *__single bad = mw_cstr(NULL);
    while ((key = __unsafe_forge_single(const char *, va_arg(ap, const char *))) != NULL) {
        bad = ic_get(ic, key, __unsafe_forge_single(void *, va_arg(ap, void *)));
        if (bad) break;
    }
    va_end(ap);
    return bad;
 }}

/* Legacy varargs IC setter; va_list attribute extraction stays audited. */
char *XSetICValues(XIC xic, ...)
{__unsafe { 
    if (!xic) return (char *)"no input context";
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    va_list ap;
    va_start(ap, xic);
    const char *__single key;
    char *__single bad = mw_cstr(NULL);
    while ((key = __unsafe_forge_single(const char *, va_arg(ap, const char *))) != NULL) {
        long value = va_arg(ap, long);
        /* As libX11: stop at the first attribute that is not understood and
         * return its name; NULL means every one was applied. */
        if (!ic_key_known(key)) { bad = (char *)key; break; }
        ic_apply(ic, key, value, 0);
    }
    va_end(ap);
    /* The spot may have moved: refresh the IME's cursor rectangle. */
    if (ic->im && MWD(ic->im->display)->text_input_ic == ic) {
        text_input_ensure(ic->im->display);
        send_cursor_rect(ic->im->display);
        if (MWD(ic->im->display)->text_input)
            zwp_text_input_v3_commit(MWD(ic->im->display)->text_input);
    }
    return bad;
 }}

void XSetICFocus(XIC xic)
{
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    if (!ic || !ic->im || !ic->im->display) return;
    Display *__single d = ic->im->display;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, ic->focus ? ic->focus : ic->client)));
    ic->tl = w ? window_toplevel(w) : NULL;

    struct _XIC *__single cur = xim_display_ic(d);
    if (cur && cur != ic)
        ti_disable(d);
    ic->history_len = 0;
    xim_set_display_ic(d, ic);
    text_input_ensure(d);
    if (dp->text_input)
        ti_enable(d);
    if (MW_TRACE())
        fprintf(stderr, "MW: XIM focus in ic=%p tl=%p ti=%p\n",
                (void *)ic, (void *)ic->tl, (void *)dp->text_input);
 }

void XUnsetICFocus(XIC xic)
{
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    if (!ic || !ic->im || !ic->im->display) return;
    Display *__single d = ic->im->display;
    if (xim_display_ic(d) == ic) {
        ti_disable(d);
        xim_set_display_ic(d, NULL);
    }
    set_preedit(ic, NULL, 0, 0);
    ic->tl = NULL;
 }

XIM _Nullable XIMOfIC(XIC ic) { return ic ? ic->im : NULL; }

/* -------------------------------------------------------- input filtering */

/* Event filters registered through libX11's internal _XRegisterFilterBy*
 * (used by XIM servers such as ibus-x11), consulted by XFilterEvent as in
 * libX11: newest first, and the first one matching the window and either the
 * event's mask or its type range decides. */
typedef Bool (*MwFilterFunc)(Display *, Window, XEvent *, XPointer);
typedef struct MwFilter {
    struct MwFilter *_Nullable next;
    Display *_Nullable display;
    Window window;
    unsigned long mask;
    int start_type, end_type;
    MwFilterFunc _Nullable func;
    XPointer _Nullable data;
} MwFilter;

static MwFilter *_Nullable filters;
static pthread_mutex_t filters_lock = PTHREAD_MUTEX_INITIALIZER;

static void filter_add(Display *d, Window w, unsigned long mask, int start,
                       int end, MwFilterFunc func, XPointer data)
{
    MwFilter *__single f = ((MwFilter *__single)(calloc(1, sizeof *f)));
    if (!f) return;
    f->display = d;
    f->window = w;
    f->mask = mask;
    f->start_type = start;
    f->end_type = end;
    f->func = func;
    f->data = data;
    f->next = NULL;
    pthread_mutex_lock(&filters_lock);
    f->next = filters;
    filters = f;
    pthread_mutex_unlock(&filters_lock);
 }

MW_EXPORT void _XRegisterFilterByMask(Display *d, Window w, unsigned long mask,
                                      MwFilterFunc func, XPointer data)
{  filter_add(d, w, mask, 0, -1, func, data);  }

MW_EXPORT void _XRegisterFilterByType(Display *d, Window w, int start_type,
                                      int end_type, MwFilterFunc func,
                                      XPointer data)
{  filter_add(d, w, 0, start_type, end_type, func, data);  }

MW_EXPORT void _XUnregisterFilter(Display *d, Window w, MwFilterFunc func,
                                  XPointer data)
{
    pthread_mutex_lock(&filters_lock);
    MwFilter *__single prev = NULL;
    MwFilter *__single f = ((MwFilter *__single)(filters));
    while (f) {
        MwFilter *__single next = ((MwFilter *__single)(f->next));
        if (f->display == d && f->window == w && f->func == func && f->data == data) {
            if (prev) prev->next = next;
            else filters = next;
            free(f);
        } else {
            prev = f;
        }
        f = next;
    }
    pthread_mutex_unlock(&filters_lock);
 }

void mw_xim_fini(Display *d)
{
    pthread_mutex_lock(&filters_lock);
    MwFilter *__single prev = NULL;
    MwFilter *__single f = ((MwFilter *__single)(filters));
    while (f) {
        MwFilter *__single next = ((MwFilter *__single)(f->next));
        if (f->display == d) {
            if (prev) prev->next = next;
            else filters = next;
            free(f);
        } else {
            prev = f;
        }
        f = next;
    }
    pthread_mutex_unlock(&filters_lock);
 }

static unsigned long event_to_mask(int type)
{
    switch (type) {
    case KeyPress:         return KeyPressMask;
    case KeyRelease:       return KeyReleaseMask;
    case ButtonPress:      return ButtonPressMask;
    case ButtonRelease:    return ButtonReleaseMask;
    case MotionNotify:     return PointerMotionMask | PointerMotionHintMask |
                                  Button1MotionMask | Button2MotionMask |
                                  Button3MotionMask | Button4MotionMask |
                                  Button5MotionMask | ButtonMotionMask;
    case EnterNotify:      return EnterWindowMask;
    case LeaveNotify:      return LeaveWindowMask;
    case FocusIn:
    case FocusOut:         return FocusChangeMask;
    case KeymapNotify:     return KeymapStateMask;
    case Expose:           return ExposureMask;
    case VisibilityNotify: return VisibilityChangeMask;
    case CreateNotify:     return SubstructureNotifyMask;
    case DestroyNotify:
    case UnmapNotify:
    case MapNotify:
    case ReparentNotify:
    case ConfigureNotify:
    case GravityNotify:
    case CirculateNotify:  return StructureNotifyMask | SubstructureNotifyMask;
    case MapRequest:
    case ConfigureRequest:
    case CirculateRequest: return SubstructureRedirectMask;
    case ResizeRequest:    return ResizeRedirectMask;
    case PropertyNotify:   return PropertyChangeMask;
    case ColormapNotify:   return ColormapChangeMask;
    default:               return 0;
    }
 }

/* Reads XEvent type/window/display from the untagged XEvent union and
 * invokes a registered legacy filter callback. */
Bool XFilterEvent(XEvent *event, Window w)
{__unsafe { 
    /* Keys the IME consumes never reach this process: the compositor routes
     * them to the input method and forwards only what it declines.  A commit
     * (and every ordinary key) must therefore pass through untouched; the
     * commit synthesised in ti_commit_event() is read by XmbLookupString().
     * Only explicitly registered filters can claim an event. */
    if (!event) return False;
    Window win = w ? w : event->xany.window;
    unsigned long mask = event_to_mask(event->type);
    MwFilter match = { 0 };
    pthread_mutex_lock(&filters_lock);
    for (MwFilter *__single f = ((MwFilter *__single)(filters)); f; f = f->next) {
        if (f->display == event->xany.display && f->window == win &&
            ((mask & f->mask) ||
             (event->type >= f->start_type && event->type <= f->end_type))) {
            match = *f;
            break;
        }
    }
    pthread_mutex_unlock(&filters_lock);
    /* Called unlocked: a filter may register or remove filters. */
    return match.func ? match.func(event->xany.display, match.window, event,
                                   match.data) : False;
 }}
/* ------------------------------------------------------ string lookup / reset */

/* XLookupString yields Latin-1 for keysyms 0xA0-0xFF (é, ü, £ ...); the
 * multibyte entry points must hand those back in the locale's encoding. */
/* Reads nl_langinfo(CODESET) through the legacy C-string helper. */
static bool locale_is_utf8(void)
{

    const char *cs = nl_langinfo(CODESET);
    return cs && (strcasecmp(cs, "UTF-8") == 0 || strcasecmp(cs, "utf8") == 0);
 }
/* Legacy key-event bytes and commit FIFO conversion; indexes raw commit and
 * retry buffers and reads XKeyEvent fields directly. */
static int im_lookup(struct _XIC *ic, XKeyEvent *event, char *_Nullable buffer,
                     int nbytes, KeySym *_Nullable keysym, Status *_Nullable status,
                     bool utf8)
{__unsafe { 
    if (keysym) *keysym = NoSymbol;

    /* A synthetic keycode-0 KeyPress carries a queued IME commit. */
    if (event && event->type == KeyPress && event->keycode == 0 &&
        ic && ic->ncommits > 0) {
        const char *s = ((char * *__unsafe_indexable)(ic->commits))[0];
        int len = (int)strlen(s);
        /* As in libX11 no NUL is written, so exactly len bytes suffice; on
         * overflow the commit stays queued for the retry. */
        if (!buffer || nbytes < len) {
            if (status) *status = XBufferOverflow;
            return len;
        }
        mw_memcpy(buffer, s, (size_t)len);
        free(((char * *__unsafe_indexable)(ic->commits))[0]);
        memmove(((char **)mw_forge(&((char * *__unsafe_indexable)(ic->commits))[0])), ((char **)mw_forge(&((char * *__unsafe_indexable)(ic->commits))[1])),
                (size_t)(ic->ncommits - 1) * sizeof *ic->commits);
        ic->ncommits--;
        if (status) *status = XLookupChars;
        if (MW_TRACE())
            fprintf(stderr, "MW: XmbLookupString commit n=%d\n", len);
        return len;
    }

    if (!event || event->type != KeyPress) {
        if (status) *status = XLookupNone;
        return 0;
    }
    /* A client that gets XBufferOverflow asks again for the same event with
     * a bigger buffer.  Looking the key up again would feed the compose state
     * a second time (a dead-key é came back as a bare e), so the result of an
     * overflowed lookup is kept for that one event. */
    static __thread struct {
        bool valid, utf8;
        Display *_Unchecked _Nullable d;
        unsigned long serial;
        Time time;
        unsigned int keycode;
        int n;
        KeySym ks;
        char buf[64];
    } retry;
    KeySym ks = NoSymbol;
    char tmp[64];
    int n;
    if (retry.valid && retry.d == event->display && retry.serial == event->serial &&
        retry.time == event->time && retry.keycode == event->keycode &&
        retry.utf8 == utf8) {
        n = retry.n;
        ks = retry.ks;
        mw_memcpy(tmp, retry.buf, sizeof tmp);
    } else {
        n = XLookupString(event, tmp, (int)sizeof tmp, &ks, NULL);
        if (utf8 && n == 1 && (unsigned char)((char *__unsafe_indexable)(tmp))[0] >= 0x80) {
            unsigned char c = (unsigned char)((char *__unsafe_indexable)(tmp))[0];
            n = (int)mw_utf8_put((unsigned char *)tmp, c);
        }
    }
    retry.valid = false;
    if (keysym) *keysym = ks;
    if (n > 0 && (!buffer || nbytes < n)) {
        retry.valid = true;
        retry.utf8 = utf8;
        retry.d = event->display;
        retry.serial = event->serial;
        retry.time = event->time;
        retry.keycode = event->keycode;
        retry.n = n;
        retry.ks = ks;
        mw_memcpy(retry.buf, tmp, sizeof tmp);
        if (status) *status = XBufferOverflow;
        return n;
    }
    if (n > 0) mw_memcpy(buffer, tmp, (size_t)n);
    if (status)
        *status = n > 0 ? (ks != NoSymbol ? XLookupBoth : XLookupChars)
                        : (ks != NoSymbol ? XLookupKeySym : XLookupNone);
    if (MW_TRACE())
        fprintf(stderr, "MW: XmbLookupString kc=%u n=%d sym=0x%lx status=%d\n",
                event->keycode, n, (unsigned long)ks, status ? *status : 0);
    return n;
 }}

/* Legacy XmbLookupString buffer ABI forwarding to the audited lookup. */
int XmbLookupString(XIC ic, XKeyEvent *event, char *_Nullable buffer, int nbytes,
                    KeySym *_Nullable keysym, Status *_Nullable status)
{
    return im_lookup(ic, event, buffer, nbytes, keysym, status,
                     locale_is_utf8());
 }

/* Legacy Xutf8LookupString buffer ABI forwarding to the audited lookup. */
int Xutf8LookupString(XIC ic, XKeyEvent *event, char *_Nullable buffer, int nbytes,
                      KeySym *_Nullable keysym, Status *_Nullable status)
{
    return im_lookup(ic, event, buffer, nbytes, keysym, status, true);
 }

/* Decodes one UTF-8 code point with raw input pointer arithmetic. */
static int utf8_decode(const unsigned char *__sized_by(len) s, int len, uint32_t *cp)
{
    const unsigned char *__single p = ((const unsigned char *__single)(s));
    *cp = mw_utf8_next(&p, s + len);
    return (int)(p - s);
 }

/* Legacy wide-character lookup converts commits through raw UTF-8 buffers
 * and raw pointer offsets. */
int XwcLookupString(XIC ic, XKeyEvent *event, wchar_t *buffer, int nchars,
                    KeySym *keysym, Status *status)
{__unsafe { 
    /* Commits can be arbitrarily long: size the UTF-8 buffer from what the
     * lookup reports rather than truncating (or overrunning) a fixed one. */
    struct _XIC *__single xic = ((struct _XIC *__single)(ic));
    if (event && event->type == KeyPress && event->keycode == 0 &&
        xic && xic->ncommits > 0) {
        /* Check the size before the commit is dequeued, so the caller can
         * retry with a larger buffer. */
        const char *s = ((char * *__unsafe_indexable)(xic->commits))[0];
        int len = (int)strlen(s), count = 0;
        for (int i = 0; i < len; count++) {
            uint32_t cp;
            i += utf8_decode(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)((const unsigned char *)s)) + (i)))), len - i, &cp);
        }
        if (!buffer || count > nchars) {
            if (keysym) *keysym = NoSymbol;
            if (status) *status = XBufferOverflow;
            return count;
        }
    }

    char stackbuf[256], *mb = stackbuf;
    Status st = XLookupNone;
    int n = Xutf8LookupString(ic, event, mb, (int)sizeof stackbuf, keysym, &st);
    if (st == XBufferOverflow) {
        mb = malloc((size_t)n);
        if (!mb) { if (status) *status = XLookupNone; return 0; }
        n = Xutf8LookupString(ic, event, mb, n, keysym, &st);
    }
    if (st != XLookupChars && st != XLookupBoth) {
        if (mb != stackbuf) free(mb);
        if (status) *status = st;
        return 0;
    }
    int count = 0;
    for (int i = 0; i < n; count++) {
        uint32_t cp;
        i += utf8_decode(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)((const unsigned char *)mb)) + (i)))), n - i, &cp);
    }
    if (!buffer || count > nchars) {
        if (mb != stackbuf) free(mb);
        if (status) *status = XBufferOverflow;
        return count;
    }
    int k = 0;
    for (int i = 0; i < n; k++) {
        uint32_t cp;
        i += utf8_decode(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)((const unsigned char *)mb)) + (i)))), n - i, &cp);
        ((wchar_t *__unsafe_indexable)(buffer))[k] = (wchar_t)cp;
    }
    if (mb != stackbuf) free(mb);
    if (status) *status = st;
    return count;
 }}

/* Xlib's contract: reset the IC and return the string it had preedited (which
 * the caller frees with XFree).  The preedit becomes committed text; the
 * Wayland IME is reset by a disable/enable cycle. */
/* Resets the IC and allocates the caller-owned preedit string copy through
 * the legacy raw string contract. */
char *XmbResetIC(XIC xic)
{
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    if (!ic) return mw_strdup("");
    char *__single out = NULL;
    if (ic->preedit_active && ic->preedit && ic->preedit[0])
        out = mw_strdup(ic->preedit);
    ic_clear_preedit(ic);
    if (ic->im && ic->im->display) {
        Display *__single d = ((Display *__single)(ic->im->display));
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        if (dp->text_input_ic == ic && dp->text_input) {
            ti_disable(d);
            ti_enable(d);
        }
    }
    return out ? out : mw_strdup("");
 }

char *Xutf8ResetIC(XIC ic) { return XmbResetIC(ic); }

/* Converts the reset multibyte string to a caller-owned wide string using
 * raw mb/wchar allocation and mbstowcs. */
wchar_t *XwcResetIC(XIC ic)
{__unsafe {
    char *__single mb = mw_cstr(XmbResetIC(ic));
    if (!mb) return NULL;
    size_t n = mbstowcs(NULL, mb, 0);
    if (n == (size_t)-1) {
        free(mb);
        return calloc(1, sizeof(wchar_t));
    }
    wchar_t *__single w = ((wchar_t *__single)(calloc(n + 1, sizeof *w)));
    if (w) mbstowcs(w, mb, n + 1);
    free(mb);
    return w;
 }}
Bool XRegisterIMInstantiateCallback(Display *d, XrmDatabase db, char *res,
                                    char *cls, XIDProc callback, XPointer client)
{
    (void)d; (void)db; (void)res; (void)cls; (void)callback; (void)client;
    return True;
 }

Bool XUnregisterIMInstantiateCallback(Display *d, XrmDatabase db, char *res,
                                      char *cls, XIDProc callback, XPointer client)
{
    (void)d; (void)db; (void)res; (void)cls; (void)callback; (void)client;
    return True;
 }

/* ----------------------------------------------------- over-the-spot overlay */

/* Called from mw_toplevel_render() after the window tree has been composited,
 * so a Position-style preedit is painted on top of the client's own drawing
 * and survives every repaint (it is redrawn on each composite). */
/* Paints the over-the-spot preedit overlay through raw font/canvas byte
 * buffers and legacy XFontSet handles. */
void mw_xim_overlay(Display *d, MwToplevel *tl)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic || !tl || tl->is_popup) return;
    if (!ic->preedit_active || !ic->preedit || !((char *__unsafe_indexable)(ic->preedit))[0]) return;
    if (!ic_has_spot(ic)) return;
    if (ic->tl && ic->tl != tl) return;
    if (!ic->have_spot) return;

    int x, y;
    if (!spot_frame_xy(d, ic, &x, &y)) return;

    MwFont *__single f = ((MwFont *__single)(NULL));
    if (ic->preedit_font) {
        MwXFont *__single xf = ((MwXFont *__single)((MwXFont *)ic->preedit_font));
        f = xf->rfont;
    }
    if (!f) {
        MwXFont *__single df = ((MwXFont *__single)(mw_default_font(d)));
        f = df ? df->rfont : NULL;
    }
    if (!f) return;

    int asc = mw_font_ascent(f);
    int desc = mw_font_descent(f);
    int tw = mw_font_text_width_utf8(f, __null_terminated_to_indexable(ic->preedit), ic->preedit_len);
    int th = asc + desc;
    if (tw < 1) tw = 1;

    uint32_t fg = ic->have_preedit_fg ? (0xff000000u | (ic->preedit_fg & 0xffffffu))
                                      : 0xff000000u;
    uint32_t bg = ic->have_preedit_bg ? (0xff000000u | (ic->preedit_bg & 0xffffffu))
                                      : 0xfffff0c0u;

    MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_begin(tl->frame, NULL, 0, 0, 0)));
    if (!c) return;
    mw_set_operator(c, GXcopy);
    mw_set_source_argb(c, bg);
    mw_rect(c, x, y - asc, tw + 2, th);
    mw_fill_path(c);
    /* Underline the composition, as XIM preedit usually is. */
    mw_set_source_argb(c, fg);
    mw_rect(c, x, y + desc - 1, tw + 2, 1);
    mw_fill_path(c);
    mw_show_utf8(c, f, __null_terminated_to_indexable(ic->preedit), ic->preedit_len, x + 1, y);
    mw_canvas_end(c);
 }}
