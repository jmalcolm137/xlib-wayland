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


/* Wayland protocol listener registration takes type-erased callback data. */

/* Display's active text-input IC is stored as a typed private pointer in the
 * display struct (the struct _XIC definition stays local to xim.c). */
static struct _XIC *_Nullable xim_display_ic(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    return dp->text_input_ic;
}

static void xim_set_display_ic(Display *d, struct _XIC *_Nullable ic)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->text_input_ic = ic;
}

/* XIM attributes are passed through libX11's legacy variadic C ABI and long
 * attribute slots: real <X11/Xlib.h> stores XIMCallback*, XPoint*,
 * XRectangle*, XFontSet, nested-argument lists and void* client data in plain
 * "long" fields (XIMCrossingCallbackStruct, XNPreedit*, XNSpotLocation,
 * XNFontSet, ...).  Safe C has no integer-to-pointer representation for this
 * ABI and cannot inspect va_arg types; changing those public field types
 * would break Xlib/Xt ABI.  Each helper below restores exactly one declared
 * pointer type with a zero-cost bit-preserving retag; all dereferences remain
 * checked through the returned typed pointer. */
static XIMCallback *__single _Nullable xim_long_cb(long value)
{
    if (!value) return NULL;
    __unsafe {
        return __unsafe_forge_single(XIMCallback *,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
static const XPoint *__single _Nullable xim_long_point(long value)
{
    if (!value) return NULL;
    /* XIM attribute long slot carrying XPoint*; required Xlib XIM ABI, zero-cost. */
    __unsafe {
        return __unsafe_forge_single(const XPoint *,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
static const XRectangle *__single _Nullable xim_long_rect(long value)
{
    if (!value) return NULL;
    /* XIM attribute long slot carrying XRectangle*; required Xlib XIM ABI, zero-cost. */
    __unsafe {
        return __unsafe_forge_single(const XRectangle *,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
static XFontSet xim_long_fontset(long value)
{
    /* XIM attribute long slot carrying XFontSet; required Xlib XIM ABI, zero-cost. */
    __unsafe {
        return __unsafe_forge_single(XFontSet,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
static const MwArg *__single _Nullable xim_long_args(long value)
{
    if (!value) return NULL;
    /* XIM attribute long slot carrying nested MwArg list; required Xlib XIM ABI, zero-cost. */
    __unsafe {
        return __unsafe_forge_single(const MwArg *,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
static void *__single _Nullable xim_long_void(long value)
{
    if (!value) return NULL;
    /* XIM attribute long slot carrying opaque void* data; required Xlib XIM ABI, zero-cost. */
    __unsafe {
        return __unsafe_forge_single(void *,
            (void *)(uintptr_t)(unsigned long)value);
    }
}
/* XVaCreateNestedList/XIM nested attribute lists cross the public XIM/Xt ABI
 * as untyped void* or long words (the list has no count, only a NULL-name
 * sentinel).  Safe C cannot recover MwArg element type or element bounds from
 * those legacy signatures; these helpers restore the declared pointer view
 * after callers validate the sentinel/list, with zero runtime cost. */
static const MwArg *__single _Nullable xim_args_from_void(
    const void *__single _Nullable p)
{
    if (!p) return NULL;
    __unsafe { return (const MwArg *)p; }
}
/* Index into the externally supplied NULL-name-terminated MwArg list after
 * its caller has bounded the entry count; the Xt/XIM ABI supplies only a
 * pointer with no element count, so pointer arithmetic cannot be expressed
 * in Safe C without this single zero-cost element-view helper. */
static const MwArg *__single _Nullable xim_arg_at(
    const MwArg *__single _Nullable list, size_t i)
{
    if (!list) return NULL;
    __unsafe {
        return __unsafe_forge_single(const MwArg *,
            (void *)((uintptr_t)list + i * sizeof *list));
    }
}
/* XIMProc/XICProc are declared by real Xlib.h with an XIM argument, but Xorg
 * toolkits cast the callback to take the XIC* identity instead; Xlib passes
 * the same opaque handle in practice.  This required public XIM callback ABI
 * reinterpretation is zero-cost and cannot be made type-safe or changed
 * without breaking existing XIM clients. */
static XIM xim_im_from_ic(struct _XIC *ic)
{
    __unsafe { return (XIM)ic; }
}
/* Public XIM callback data and XGetIMValues use the Xlib XPointer opaque
 * token (char*), while callers carry typed pointers or NULL.  Real Xlib.h
 * fixes that token type; this zero-cost pointer retag is required by the
 * public XIM callback ABI and leaves all pointed-to checks intact. */
static XPointer xim_xpointer(const void *_Nullable p)
{
    __unsafe {
        return __unsafe_forge_single(XPointer,
            (void *)(uintptr_t)p);
    }
}
/* setlocale returns an untagged static C string; XLocaleOfIM exposes it as
 * the public Xlib char* ABI result. */
static char *__null_terminated _Nullable xim_locale_abi(void)
{
    char *__null_terminated _Nullable loc = mw_current_locale(LC_CTYPE);
    if (!loc) return mw_abi_cstr("C");
    return loc;
}
/* Reads the public XIMPreeditDrawCallbackStruct delivered in an XIM
 * callback's opaque XPointer call-data slot, whose XIMText union selects the
 * char* multi_byte arm.  Real Xlib.h declares call_data as XPointer and the
 * struct pointer as untyped, so Safe C cannot name that live payload without
 * this zero-cost XIM callback ABI boundary; it copies the preedit string into
 * the caller's checked buffer. */
bool mw_xim_preedit_text(XPointer call, char *__counted_by(cap) out, size_t cap)
{
    if (!call || !out || cap == 0) return false;
    const char *__null_terminated _Nullable s = NULL;
    __unsafe {
        const XIMPreeditDrawCallbackStruct *d =
            (const XIMPreeditDrawCallbackStruct *)(const void *)call;
        if (d->text && d->text->string.multi_byte)
            s = __unsafe_forge_null_terminated(const char *,
                                               d->text->string.multi_byte);
    }
    if (!s) return false;
    size_t n = strlen(s);
    if (n >= cap) n = cap - 1;
    const char *__bidi_indexable sv = __null_terminated_to_indexable(s);
    for (size_t i = 0; i < n; i++) out[i] = sv[i];
    out[n] = 0;
    return true;
}

/* XSetICValues passes preedit/status text through the public XIMText union;
 * its string members are char*, wchar_t* and XChar2b* with no active-member
 * tag in
 * real Xlib.h.  Storing the selected multi_byte arm requires this one
 * zero-cost union-member boundary; Safe C cannot prove the live arm otherwise
 * and changing the public union layout would break XIM ABI. */
static void xim_text_set_multibyte(XIMText *xt, char *s)
{
    __unsafe { xt->string.multi_byte = s; }
}
/* Legacy XGetIMValues/XSetICValues/XCreateIC varargs ABI: real Xlib.h
 * declares "..." with attribute names that determine each argument type and
 * terminating NULL, but Safe C cannot inspect va_arg types or counts.  These
 * helpers perform the single required zero-cost raw argument read for each
 * fixed XIM protocol slot; callers then use checked typed values. */
static const char *__null_terminated _Nullable xim_va_key(va_list *ap)
{
    const char *__null_terminated p = NULL;
    __unsafe {
        p = __unsafe_forge_single(const char *__null_terminated,
            (void *)va_arg(*ap, const char *));
    }
    return p;
}
static void *__single _Nullable xim_va_value(va_list *ap)
{
    void *__single p = NULL;
    /* XGetIMValues varargs void* value slot; Safe C cannot type va_arg, XIM ABI fixed. */
    __unsafe {
        p = __unsafe_forge_single(void *, (void *)va_arg(*ap, void *));
    }
    return p;
}
static XIMCallback *__single _Nullable xim_va_cb(va_list *ap)
{
    XIMCallback *__single p = NULL;
    /* XGetIMValues varargs XIMCallback* slot; Safe C cannot type va_arg, XIM ABI fixed. */
    __unsafe {
        p = __unsafe_forge_single(XIMCallback *,
            (void *)va_arg(*ap, XIMCallback *));
    }
    return p;
}
static XIMStyles *_Nullable *__single _Nullable xim_va_styles_out(va_list *ap)
{
    XIMStyles *_Nullable *__single p = NULL;
    /* XGetIMValues varargs XIMStyles** output slot; Safe C cannot type va_arg, XIM ABI fixed. */
    __unsafe {
        p = __unsafe_forge_single(XIMStyles *_Nullable *,
            (void *)va_arg(*ap, XIMStyles **));
    }
    return p;
}
static XIMValuesList *_Nullable *__single _Nullable xim_va_values_out(va_list *ap)
{
    XIMValuesList *_Nullable *__single p = NULL;
    /* XGetIMValues varargs XIMValuesList** output slot; Safe C cannot type va_arg, XIM ABI fixed. */
    __unsafe {
        p = __unsafe_forge_single(XIMValuesList *_Nullable *,
            (void *)va_arg(*ap, XIMValuesList **));
    }
    return p;
}
static void xim_va_discard(va_list *ap)
{
    /* Discards one varargs XPointer slot from public XIM attribute list; Safe C cannot type va_arg. */
    __unsafe { (void)va_arg(*ap, XPointer); }
}
static long xim_va_long(va_list *ap)
{
    long v = 0;
    /* Reads one varargs long XIM attribute value; Safe C cannot type va_arg, XIM ABI fixed. */
    __unsafe { v = va_arg(*ap, long); }
    return v;
}

/* Stores a typed getter result through the legacy raw output pointer. */
static void xim_out_value(void *__single out, const void *__single src, size_t n)
{
    memcpy(out, src, n);
}
/* Frees the caller-owned committed-string FIFO entries and array. */
static void xim_commit_free_all(struct _XIC *ic)
{
    if (ic->commits) {
        for (int i = 0; i < ic->ncommits; i++)
            free(ic->commits[i]);
    }
    free(ic->commits);
    ic->commits = NULL;
    ic->ncommits = ic->commit_cap = 0;
}
/* Invokes an XIM callback through its legacy XIMProc/XPointer ABI; extra is
 * the optional client data pointer (often NULL). */
static void xim_cb_call(XIMProc fn, XIM im, XPointer data,
                        XPointer _Nullable extra)
{
    if (fn) fn(im, data, xim_xpointer(extra));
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
        ic->preedit_start = xim_long_cb(value);
    else if (KEYEQ(key, XNPreeditDoneCallback))
        ic->preedit_done = xim_long_cb(value);
    else if (KEYEQ(key, XNPreeditDrawCallback))
        ic->preedit_draw = xim_long_cb(value);
    else if (KEYEQ(key, XNPreeditCaretCallback))
        ic->preedit_caret = xim_long_cb(value);
    else if (KEYEQ(key, XNStringConversionCallback))
        ic->string_conversion = xim_long_cb(value);
    else if (KEYEQ(key, XNSpotLocation)) {
        const XPoint *p = xim_long_point(value);
        if (p) ic->spot = *p;
        if (value) ic->have_spot = true;
    } else if (KEYEQ(key, XNFontSet))
        ic->preedit_font = xim_long_fontset(value);
    else if (KEYEQ(key, XNForeground)) {
        ic->preedit_fg = (unsigned long)value; ic->have_preedit_fg = true;
    } else if (KEYEQ(key, XNBackground)) {
        ic->preedit_bg = (unsigned long)value; ic->have_preedit_bg = true;
    } else if (KEYEQ(key, XNLineSpace))
        ic->line_space = (int)value;
    else if (KEYEQ(key, XNArea)) {
        const XRectangle *r = xim_long_rect(value);
        if (r) ic->preedit_area = *r;
        if (value) ic->have_preedit_area = true;
    } else if (KEYEQ(key, XNPreeditState))
        ic->preedit_state = (XIMPreeditState)value;
 }

static void ic_apply_status(struct _XIC *ic, const char *__null_terminated key, long value)
{
    if (KEYEQ(key, XNStatusStartCallback))
        ic->status_start = xim_long_cb(value);
    else if (KEYEQ(key, XNStatusDoneCallback))
        ic->status_done = xim_long_cb(value);
    else if (KEYEQ(key, XNStatusDrawCallback))
        ic->status_draw = xim_long_cb(value);
    else if (KEYEQ(key, XNForeground)) {
        ic->status_fg = (unsigned long)value; ic->have_status_fg = true;
    } else if (KEYEQ(key, XNBackground)) {
        ic->status_bg = (unsigned long)value; ic->have_status_bg = true;
    } else if (KEYEQ(key, XNFontSet))
        ic->status_font = xim_long_fontset(value);
    else if (KEYEQ(key, XNArea)) {
        const XRectangle *r = xim_long_rect(value);
        if (r) ic->status_area = *r;
        if (value) ic->have_status_area = true;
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
        const MwArg *list = xim_long_args(value);
        if (list) ic_apply_list(ic, list, 1);
    } else if (KEYEQ(key, XNStatusAttributes)) {
        const MwArg *list = xim_long_args(value);
        if (list) ic_apply_list(ic, list, 2);
    } else if (KEYEQ(key, XNVaNestedList)) {
        const MwArg *list = xim_long_args(value);
        if (list) ic_apply_list(ic, list, 0);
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
    for (size_t i = 0; ; i++) {
        const MwArg *it = xim_arg_at(list, i);
        if (!it || !it->name) break;
        ic_apply(ic, it->name, it->value, context);
    }
 }

/* ------------------------------------------------- XGetICValues nested fills */

/* Walks a legacy nested attribute list to fill preedit output values through
 * legacy raw pointers. */
static void ic_fill_preedit(struct _XIC *ic, const MwArg *list)
{
    for (size_t i = 0; ; i++) {
        const MwArg *it = xim_arg_at(list, i);
        if (!it || !it->name) break;
        void *__single out = xim_long_void(it->value);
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
    for (size_t i = 0; ; i++) {
        const MwArg *it = xim_arg_at(list, i);
        if (!it || !it->name) break;
        void *__single out = xim_long_void(it->value);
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
        xim_cb_call(ic->preedit_start->callback, xim_im_from_ic(ic),
                    ic->preedit_start->client_data, NULL);
 }

static void call_preedit_done(struct _XIC *ic)
{
    if (ic->preedit_done && ic->preedit_done->callback)
        xim_cb_call(ic->preedit_done->callback, xim_im_from_ic(ic),
                    ic->preedit_done->client_data, NULL);
 }

/* Packs XIMText/XIMFeedback and invokes the preedit draw callback through
 * the legacy XIM callback ABI. */
static void call_preedit_draw(struct _XIC *ic,
                              const char *__null_terminated _Nullable text,
                              int caret_chars, int old_chars)
{
    if (!ic->preedit_draw || !ic->preedit_draw->callback) return;
    int chars = text ? utf8_count(text) : 0;
    XIMText xt;
    XIMFeedback *__single _Nullable fb = NULL;
    memset(&xt, 0, sizeof xt);
    if (text && chars > 0) {
        fb = calloc((size_t)chars, sizeof *fb);
        if (fb) {
            xt.length = (unsigned short)chars;
            xt.feedback = fb;
            xt.encoding_is_wchar = False;
            char *copy = mw_cstr(text);
            if (copy) xim_text_set_multibyte(&xt, copy);
        } else {
            chars = 0;
        }
    }
    XIMPreeditDrawCallbackStruct d;
    memset(&d, 0, sizeof d);
    d.caret = caret_chars;
    d.chg_first = 0;
    d.chg_length = old_chars;
    d.text = chars > 0 ? &xt : NULL;
    ic->preedit_draw->callback(xim_im_from_ic(ic),
                               ic->preedit_draw->client_data,
                               xim_xpointer(&d));
    free(fb);
}

/* Packs the caret callback struct and invokes the preedit caret callback. */
static void call_preedit_caret(struct _XIC *ic, int pos)
{
    if (!ic->preedit_caret || !ic->preedit_caret->callback) return;
    XIMPreeditCaretCallbackStruct c = {0};
    c.position = pos;
    c.direction = XIMAbsolutePosition;
    c.style = XIMIsPrimary;
    xim_cb_call(ic->preedit_caret->callback, xim_im_from_ic(ic),
                ic->preedit_caret->client_data, xim_xpointer(&c));
 }

/* --------------------------------------------------------------- text-input */

/* Queues the committed string in the raw pointer FIFO and delivers a
 * synthetic keycode-0 KeyPress through the untagged XEvent union. */
static void ti_commit_event(Display *d, struct _XIC *ic,
                            const char *__null_terminated text)
{
    if (!text || !*text) return;
    char *__null_terminated copy = mw_strdup(text);
    if (!copy) return;
    if (ic->ncommits == ic->commit_cap) {
        size_t cap = (size_t)ic->commit_cap + 1;
        char *__null_terminated _Nullable *__bidi_indexable nb =
            calloc(cap, sizeof(char *));
        if (!nb) { free(copy); return; }
        if (ic->commits)
            for (int i = 0; i < ic->ncommits; i++)
                nb[i] = ic->commits[i];
        free(ic->commits);
        ic->commits = nb;
        ic->commit_cap = (int)cap;
    }
    if (!ic->commits) { free(copy); return; }
    ic->commits[(size_t)ic->ncommits++] = copy;

    /* libX11 delivers a commit as a synthetic KeyPress with keycode 0; the
     * client's XFilterEvent sees it (False) and XmbLookupString returns the
     * text.  Deliver it to the focused window so the widget's IM filter runs. */
    Window win = ic->focus ? ic->focus : ic->client;
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, win)));
    if (!w) return;
    XKeyEvent ke;
    memset(&ke, 0, sizeof ke);
    ke.type = KeyPress;
    ke.display = d;
    ke.window = win;
    ke.root = MWSCR(d)->root;
    ke.subwindow = None;
    ke.time = mw_now();
    ke.same_screen = True;
    ke.keycode = 0;
    ke.state = 0;
    mw_put_event(d, mw_event_from_member(&ke));
}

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
    ic->preedit = mw_strdup_term(s);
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
    Display *__single d = mw_wl_cb_display(data);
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
    Display *__single d = mw_wl_cb_display(data);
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
    Display *__single d = mw_wl_cb_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    free(ic->pend.preedit);
    ic->pend.preedit = text ? mw_strdup_term(text) : NULL;
    ic->pend.preedit_set = true;
    ic->pend.cbegin = cursor_begin;
    ic->pend.cend = cursor_end;
 }

static void ti_commit_string(void *data, struct zwp_text_input_v3 *ti,
                             const char *text)
{
    (void)ti;
    Display *__single d = mw_wl_cb_display(data);
    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic) return;
    free(ic->pend.commit);
    ic->pend.commit = text ? mw_strdup_term(text) : NULL;
 }

static void ti_delete_surrounding_text(void *data, struct zwp_text_input_v3 *ti,
                                       uint32_t before_length, uint32_t after_length)
{
#define MW_XIM_DELETE_MAX 4096u
    (void)ti;
    Display *__single d = mw_wl_cb_display(data);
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
    Display *__single d = mw_wl_cb_display(data);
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
        zwp_text_input_v3_add_listener(dp->text_input, &ti_listener, mw_wl_cb_data_display(d));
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
char *_Nullable XLocaleOfIM(XIM im)
{
    (void)im;
    return mw_abi_str(xim_locale_abi());
}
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
char *_Nullable XGetIMValues(XIM im, ...)
{
    if (!im) return mw_abi_str("no input method");
    va_list ap;
    va_start(ap, im);
    const char *__null_terminated key;
    while ((key = xim_va_key(&ap)) != NULL) {
        if (KEYEQ(key, XNQueryInputStyle)) {
            XIMStyles *_Nullable *__single out = xim_va_styles_out(&ap);
            if (out) *out = query_styles();
        } else if (KEYEQ(key, XNQueryIMValuesList) ||
                   KEYEQ(key, XNQueryICValuesList)) {
            XIMValuesList *_Nullable *__single out = xim_va_values_out(&ap);
            if (out) *out = query_values_list();
        } else {
            xim_va_discard(&ap);
        }
    }
    va_end(ap);
    return NULL;
}

/* Legacy varargs XIM setter; va_list pointer extraction and callback
 * storage stay in this audited ABI boundary. */
char *_Nullable XSetIMValues(XIM im, ...)
{
    if (!im) return mw_abi_str("no input method");
    va_list ap;
    va_start(ap, im);
    const char *__null_terminated key;
    while ((key = xim_va_key(&ap)) != NULL) {
        if (KEYEQ(key, XNDestroyCallback))
            im->destroy_cb = xim_va_cb(&ap);
        else
            xim_va_discard(&ap);
    }
    va_end(ap);
    return NULL;
}

/* Legacy varargs IC constructor; attribute extraction stays checked. */
XIC XCreateIC(XIM im, ...)
{
    struct _XIC *__single ic = calloc(1, sizeof *ic);
    if (!ic) return NULL;
    ic->im = im ? im : NULL;
    ic->input_style = XIMPreeditCallbacks | XIMStatusNothing;
    ic->reset_state = XIMInitialState;
    ic->preedit_state = XIMPreeditUnKnown;

    va_list ap;
    va_start(ap, im);
    const char *__null_terminated key;
    while ((key = xim_va_key(&ap)) != NULL) {
        long value = xim_va_long(&ap);
        ic_apply(ic, key, value, 0);
    }
    va_end(ap);

    if (!ic->client && ic->focus) ic->client = ic->focus;
    if (ic->im) {
        ic->next_ic = ic->im->ics;
        ic->im->ics = ic;
    }
    return ic;
}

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
static const char *__null_terminated _Nullable ic_get(
    struct _XIC *ic, const char *__null_terminated key,
    void *__single _Nullable value)
{
    if (!value) return NULL;
    if (KEYEQ(key, XNInputStyle)) {
        XIMStyle v = ic->input_style;
        xim_out_value(value, &v, sizeof v);
    } else if (KEYEQ(key, XNClientWindow)) {
        Window v = ic->client;
        xim_out_value(value, &v, sizeof v);
    } else if (KEYEQ(key, XNFocusWindow)) {
        Window v = ic->focus;
        xim_out_value(value, &v, sizeof v);
    } else if (KEYEQ(key, XNFilterEvents)) {
        unsigned long v = 0;
        xim_out_value(value, &v, sizeof v);
    } else if (KEYEQ(key, XNResetState)) {
        XIMResetState v = ic->reset_state;
        xim_out_value(value, &v, sizeof v);
    } else if (KEYEQ(key, XNPreeditAttributes)) {
        const MwArg *list = xim_args_from_void(value);
        if (list) ic_fill_preedit(ic, list);
    } else if (KEYEQ(key, XNStatusAttributes)) {
        const MwArg *list = xim_args_from_void(value);
        if (list) ic_fill_status(ic, list);
    }
    else if (KEYEQ(key, XNVaNestedList)) {
        const MwArg *list = xim_args_from_void(value);
        for (size_t i = 0; ; i++) {
            const MwArg *l = xim_arg_at(list, i);
            if (!l || !l->name) break;
            const char *bad = ic_get(ic, l->name, xim_long_void(l->value));
            if (bad) return bad;
        }
    } else if (!ic_key_known(key)) {
        return key;
    }
    return NULL;
}

/* Legacy varargs IC getter; va_list pointer extraction stays audited. */
char *XGetICValues(XIC xic, ...)
{
    if (!xic) return mw_abi_str("no input context");
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    va_list ap;
    va_start(ap, xic);
    const char *__null_terminated key;
    const char *__null_terminated _Nullable bad = NULL;
    while ((key = xim_va_key(&ap)) != NULL) {
        bad = ic_get(ic, key, xim_va_value(&ap));
        if (bad) break;
    }
    va_end(ap);
    return mw_abi_str(bad);
}

/* Legacy varargs IC setter; va_list attribute extraction stays checked. */
char *XSetICValues(XIC xic, ...)
{
    if (!xic) return mw_abi_str("no input context");
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    va_list ap;
    va_start(ap, xic);
    const char *__null_terminated key;
    const char *__null_terminated _Nullable bad = NULL;
    while ((key = xim_va_key(&ap)) != NULL) {
        long value = xim_va_long(&ap);
        /* As libX11: stop at the first attribute that is not understood and
         * return its name; NULL means every one was applied. */
        if (!ic_key_known(key)) { bad = key; break; }
        ic_apply(ic, key, value, 0);
    }
    va_end(ap);
    /* The spot may have moved: refresh the IME's cursor rectangle. */
    Display *__single _Nullable d = ic->im ? ic->im->display : NULL;
    if (d && xim_display_ic(d) == ic) {
        text_input_ensure(d);
        send_cursor_rect(d);
        if (MWD(d)->text_input)
            zwp_text_input_v3_commit(MWD(d)->text_input);
    }
    return mw_abi_str(bad);
}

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
typedef Bool (*MwFilterFunc)(Display *, Window, XEvent *, XPointer _Nullable);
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
                       int end, MwFilterFunc func, XPointer _Nullable data)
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
                                      MwFilterFunc func,
                                      XPointer _Nullable data)
{  filter_add(d, w, mask, 0, -1, func, data);  }

MW_EXPORT void _XRegisterFilterByType(Display *d, Window w, int start_type,
                                      int end_type, MwFilterFunc func,
                                      XPointer _Nullable data)
{  filter_add(d, w, 0, start_type, end_type, func, data);  }

MW_EXPORT void _XUnregisterFilter(Display *d, Window w, MwFilterFunc func,
                                  XPointer _Nullable data)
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
{
    /* Keys the IME consumes never reach this process: the compositor routes
     * them to the input method and forwards only what it declines.  A commit
     * (and every ordinary key) must therefore pass through untouched; the
     * commit synthesised in ti_commit_event() is read by XmbLookupString().
     * Only explicitly registered filters can claim an event. */
    if (!event) return False;
    const XAnyEvent *any = mw_event_any_const(event);
    Window win = w ? w : any->window;
    unsigned long mask = event_to_mask(any->type);
    MwFilter match = { 0 };
    pthread_mutex_lock(&filters_lock);
    for (MwFilter *__single f = ((MwFilter *__single)(filters)); f; f = f->next) {
        if (f->display == any->display && f->window == win &&
            ((mask & f->mask) ||
             (any->type >= f->start_type && any->type <= f->end_type))) {
            match = *f;
            break;
        }
    }
    pthread_mutex_unlock(&filters_lock);
    /* Called unlocked: a filter may register or remove filters. */
    return match.func ? match.func(any->display, match.window, event,
                                   match.data) : False;
}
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
{
    if (keysym) *keysym = NoSymbol;

    /* A synthetic keycode-0 KeyPress carries a queued IME commit. */
    if (event && event->type == KeyPress && event->keycode == 0 &&
        ic && ic->commits && ic->ncommits > 0) {
        char *__null_terminated _Nullable s = ic->commits[0];
        if (!s) return 0;
        int len = (int)strlen(s);
        /* As in libX11 no NUL is written, so exactly len bytes suffice; on
         * overflow the commit stays queued for the retry. */
        if (!buffer || nbytes < len) {
            if (status) *status = XBufferOverflow;
            return len;
        }
        if (len > 0) {
            char *__bidi_indexable bv = (char *)mw_xlib_bytes_mut(buffer, (size_t)nbytes);
            const char *__bidi_indexable sv = __null_terminated_to_indexable(s);
            for (int i = 0; i < len; i++) bv[i] = sv[i];
        }
        free(ic->commits[0]);
        for (int i = 0; i + 1 < ic->ncommits; i++)
            ic->commits[i] = ic->commits[i + 1];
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
        for (size_t i = 0; i < sizeof tmp; i++)
            tmp[i] = retry.buf[i];
    } else {
        n = XLookupString(event, tmp, (int)sizeof tmp, &ks, NULL);
        if (utf8 && n == 1 && (unsigned char)tmp[0] >= 0x80) {
            unsigned char c = (unsigned char)tmp[0];
            unsigned char *__bidi_indexable tv =
                mw_xlib_bytes_mut(tmp, sizeof tmp);
            n = (int)mw_utf8_put(tv, c);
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
        for (size_t i = 0; i < sizeof tmp; i++)
            retry.buf[i] = tmp[i];
        if (status) *status = XBufferOverflow;
        return n;
    }
    if (n > 0 && buffer) {
        char *__bidi_indexable bv = (char *)mw_xlib_bytes_mut(buffer, (size_t)nbytes);
        for (int i = 0; i < n; i++) bv[i] = tmp[i];
    }
    if (status)
        *status = n > 0 ? (ks != NoSymbol ? XLookupBoth : XLookupChars)
                        : (ks != NoSymbol ? XLookupKeySym : XLookupNone);
    if (MW_TRACE())
        fprintf(stderr, "MW: XmbLookupString kc=%u n=%d sym=0x%lx status=%d\n",
                event->keycode, n, (unsigned long)ks, status ? *status : 0);
    return n;
}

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

/* Decode one UTF-8 scalar from a bounded byte buffer at an offset. */
static int utf8_next_at(const char *__bidi_indexable _Nullable s,
                        int off, int len, uint32_t *cp)
{
    if (!s || off < 0 || off >= len) { *cp = 0; return 0; }
    unsigned char c = (unsigned char)s[off];
    if (c < 0x80) { *cp = c; return 1; }
    int n;
    uint32_t v;
    if (c >= 0xC2 && c <= 0xDF) { n = 2; v = c & 0x1Fu; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; v = c & 0x0Fu; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; v = c & 0x07u; }
    else { *cp = 0xFFFDu; return 1; }
    if (off + n > len) { *cp = 0xFFFDu; return 1; }
    for (int j = 1; j < n; j++) {
        unsigned char b = (unsigned char)s[off + j];
        if ((b & 0xC0u) != 0x80u) { *cp = 0xFFFDu; return 1; }
        v = (v << 6) | (b & 0x3Fu);
    }
    if ((n == 3 && (v < 0x800u || (v >= 0xD800u && v <= 0xDFFFu))) ||
        (n == 4 && (v < 0x10000u || v > 0x10FFFFu))) {
        *cp = 0xFFFDu;
        return 1;
    }
    *cp = v;
    return n;
}

/* Legacy wide-character lookup converts commits through raw UTF-8 buffers
 * and raw pointer offsets. */
int XwcLookupString(XIC ic, XKeyEvent *event, wchar_t *buffer, int nchars,
                    KeySym *keysym, Status *status)
{
    /* Commits can be arbitrarily long: size the UTF-8 buffer from what the
     * lookup reports rather than truncating (or overrunning) a fixed one. */
    struct _XIC *__single xic = ((struct _XIC *__single)(ic));
    if (event && event->type == KeyPress && event->keycode == 0 &&
        xic && xic->commits && xic->ncommits > 0) {
        /* Check the size before the commit is dequeued, so the caller can
         * retry with a larger buffer. */
        char *__null_terminated _Nullable s = xic->commits[0];
        if (!s) return 0;
        int len = (int)strlen(s), count = 0;
        const char *__bidi_indexable sb =
            __null_terminated_to_indexable(s);
        for (int i = 0; i < len; count++) {
            uint32_t cp;
            int adv = utf8_next_at(sb, i, len, &cp);
            if (adv <= 0) break;
            i += adv;
        }
        if (!buffer || count > nchars) {
            if (keysym) *keysym = NoSymbol;
            if (status) *status = XBufferOverflow;
            return count;
        }
    }

    char stackbuf[256];
    char *__single _Nullable mb = stackbuf;
    Status st = XLookupNone;
    int n = Xutf8LookupString(ic, event, mb, (int)sizeof stackbuf, keysym, &st);
    if (st == XBufferOverflow) {
        mb = malloc((size_t)n);
        if (!mb) { if (status) *status = XLookupNone; return 0; }
        n = Xutf8LookupString(ic, event, mb, n, keysym, &st);
    }
    if (st != XLookupChars && st != XLookupBoth) {
        if (mb && mb != stackbuf) free(mb);
        if (status) *status = st;
        return 0;
    }
    if (!mb) {
        if (status) *status = XLookupNone;
        return 0;
    }
    char *__bidi_indexable mbv = (char *)mw_xlib_bytes_mut(mb, (size_t)(n > 0 ? n : 0));
    int count = 0;
    for (int i = 0; i < n; count++) {
        uint32_t cp;
        int adv = utf8_next_at(mbv, i, n, &cp);
        if (adv <= 0) break;
        i += adv;
    }
    if (!buffer || count > nchars) {
        if (mb && mb != stackbuf) free(mb);
        if (status) *status = XBufferOverflow;
        return count;
    }
    wchar_t *__bidi_indexable wv =
        mw_xlib_wcs_mut(buffer, (size_t)(nchars > 0 ? nchars : 0));
    int k = 0;
    for (int i = 0; i < n; k++) {
        uint32_t cp;
        int adv = utf8_next_at(mbv, i, n, &cp);
        if (adv <= 0) break;
        i += adv;
        wv[k] = (wchar_t)cp;
    }
    if (mb && mb != stackbuf) free(mb);
    if (status) *status = st;
    return count;
}

/* Xlib's contract: reset the IC and return the string it had preedited (which
 * the caller frees with XFree).  The preedit becomes committed text; the
 * Wayland IME is reset by a disable/enable cycle. */
/* Resets the IC and allocates the caller-owned preedit string copy through
 * the legacy raw string contract. */
char *XmbResetIC(XIC xic)
{
    struct _XIC *__single ic = ((struct _XIC *__single)(xic));
    if (!ic) return mw_abi_str(mw_strdup(""));
    char *__single out = NULL;
    if (ic->preedit_active && ic->preedit && ic->preedit[0])
        out = mw_abi_str(mw_strdup(ic->preedit));
    ic_clear_preedit(ic);
    if (ic->im && ic->im->display) {
        Display *__single d = ((Display *__single)(ic->im->display));
        XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
        if (xim_display_ic(d) == ic && dp->text_input) {
            ti_disable(d);
            ti_enable(d);
        }
    }
    return out ? out : mw_abi_str(mw_strdup(""));
 }

char *Xutf8ResetIC(XIC ic) { return XmbResetIC(ic); }

/* Converts the reset multibyte string to a caller-owned wide string using
 * raw mb/wchar allocation and mbstowcs. */
wchar_t *_Nullable XwcResetIC(XIC ic)
{
    char *raw = XmbResetIC(ic);
    if (!raw) return NULL;
    char *__null_terminated mb = mw_xlib_cstr(raw);
    size_t n = mbstowcs(NULL, mb, 0);
    if (n == (size_t)-1) {
        free(mb);
        return calloc(1, sizeof(wchar_t));
    }
    wchar_t *__single _Nullable w = calloc(n + 1, sizeof *w);
    if (w) mbstowcs(w, mb, n + 1);
    free(mb);
    return w;
}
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
{

    struct _XIC *__single ic = xim_display_ic(d);
    if (!ic || !tl || tl->is_popup) return;
    const char *__null_terminated _Nullable pre = ic->preedit;
    if (!ic->preedit_active || !pre || !pre[0]) return;
    if (!ic_has_spot(ic)) return;
    if (ic->tl && ic->tl != tl) return;
    if (!ic->have_spot) return;

    int x, y;
    if (!spot_frame_xy(d, ic, &x, &y)) return;

    MwFont *__single f = ((MwFont *__single)(NULL));
    if (ic->preedit_font) {
        MwXFont *__single _Nullable xf = mw_fontset_xfont(ic->preedit_font);
        if (xf) f = xf->rfont;
    }
    if (!f) {
        MwXFont *__single df = ((MwXFont *__single)(mw_default_font(d)));
        f = df ? df->rfont : NULL;
    }
    if (!f) return;

    int asc = mw_font_ascent(f);
    int desc = mw_font_descent(f);
    int tw = mw_font_text_width_utf8(f, __null_terminated_to_indexable(pre), ic->preedit_len);
    int th = asc + desc;
    if (tw < 1) tw = 1;

    uint32_t fg = ic->have_preedit_fg ? (0xff000000u | (ic->preedit_fg & 0xffffffu))
                                      : 0xff000000u;
    uint32_t bg = ic->have_preedit_bg ? (0xff000000u | (ic->preedit_bg & 0xffffffu))
                                      : 0xfffff0c0u;

    if (!tl->frame) return;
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
    mw_show_utf8(c, f, __null_terminated_to_indexable(pre), ic->preedit_len, x + 1, y);
    mw_canvas_end(c);
 }
