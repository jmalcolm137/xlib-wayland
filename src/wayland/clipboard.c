#define _GNU_SOURCE
/* clipboard.c — bridge between X selections and the Wayland data device.
 *
 * X clients (Motif, NEdit) use the CLIPBOARD selection.  Wayland clients
 * (mousepad, Konsole, LibreOffice) use wl_data_device.  This file connects the
 * two so text can be cut in one and pasted in the other:
 *
 *   X -> Wayland:  when an X client becomes the CLIPBOARD owner we create a
 *                  wl_data_source and set it as the compositor selection;
 *                  wl_data_source.send() pulls the bytes back out of the X
 *                  owner with XConvertSelection() (which must be asynchronous:
 *                  send() runs inside the owner's own event dispatch).
 *
 *   Wayland -> X:  we take the X CLIPBOARD selection ourselves while a Wayland
 *                  client owns the compositor clipboard, so X clients see an
 *                  owner; their XConvertSelection() is answered by fetching the
 *                  offer's bytes over a pipe and posting a SelectionNotify once
 *                  the transfer finishes.
 */
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"

#include <wayland-client.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>

#define CLIP_FETCH_TIMEOUT_MS 3000
#define CLIP_SERVE_TIMEOUT_MS 5000
#define CLIP_MAX_BYTES        ((size_t)64 << 20) /* cap incoming peer transfers */

/* The X toplevel whose surface this is, or NULL.  (There is no reverse map on
 * the toplevel; the object table is small enough to scan.) */
static MwWindow *drag_window_for_surface(Display *d, struct wl_surface *s)
{__unsafe {
    /* The object table is an internal open-addressed map whose entries are
     * still stored as _Unchecked in the display; scanning it is audited here. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->table || !s) return NULL;
    for (size_t i = 0; i < dp->table_cap; i++) {
        if (((MwEntry *__unsafe_indexable)(dp->table))[i].id &&
            ((MwEntry *__unsafe_indexable)(dp->table))[i].kind == MW_OBJ_WINDOW) {
            MwWindow *__single w = ((MwEntry *__unsafe_indexable)(dp->table))[i].obj;
            if (w && w->tl && w->tl->surface == s) return w;
        }
    }
    return NULL;
 }}

/* Wayland callbacks deliver void * user data; these restore the concrete
 * types this shim registered for them. */
__unsafe static Display *clip_display(void *data)
{
    return (Display *)data;
}

__unsafe static MwWlOffer *clip_offer_data(void *data)
{
    return (MwWlOffer *)data;
}

__unsafe static MwPrimOffer *clip_prim_offer_data(void *data)
{
    return (MwPrimOffer *)data;
}

/* The UTF-8 helpers return a freshly allocated, NUL-terminated C string;
 * handing that allocated buffer to a C-string return type crosses the
 * string-boundary annotation explicitly. */
__unsafe static char *__null_terminated clip_str_ret(char *__bidi_indexable p)
{
    return __unsafe_forge_null_terminated(char *, p);
}

/* Copy the suffix of a validated MIME prefix match. */
__unsafe static char *__null_terminated clip_strdup_suffix(
    const char *__null_terminated s, size_t off)
{
    const char *__unsafe_indexable p = (const char *__unsafe_indexable)s;
    return __unsafe_forge_null_terminated(char *, strdup((const char *)mw_forge((void *)__unsafe_forge_single(const void *, p + off))));
}

/* View a NUL-terminated text result as the byte buffer with known length
 * used by the selection transfer code. */
__unsafe static unsigned char *clip_str_bytes(const char *__null_terminated s,
                                              size_t n)
{
    return __unsafe_forge_bidi_indexable(unsigned char *, s, n);
}

/* X property data comes back as longs for format 32 (repacked here into
 * wire-order 32-bit words) or packed bytes for formats 8/16. */
__unsafe static void clip_prop_copy(unsigned char *__bidi_indexable dst,
                                    size_t dst_len,
                                    const unsigned char *src, int format,
                                    unsigned long n)
{
    if (format == 32) {
        const long *__unsafe_indexable s = (const long *__unsafe_indexable)src;
        for (unsigned long i = 0; i < n && (size_t)i * 4 + 4 <= dst_len; i++) {
            uint32_t v = (uint32_t)s[i];
            mw_memcpy(dst + (size_t)i * 4, &v, 4);
        }
    } else {
        size_t unit = format == 16 ? 2 : 1;
        if (n > dst_len / unit) n = (unsigned long)(dst_len / unit);
        const unsigned char *__unsafe_indexable s =
            (const unsigned char *__unsafe_indexable)src;
        for (size_t i = 0; i < (size_t)n * unit; i++) dst[i] = s[i];
    }
}

/* read(2) takes a raw pointer and separate length; this audited wrapper
 * carries the checked destination bounds. */
__unsafe static ssize_t clip_read_fd(int fd, unsigned char *__bidi_indexable buf,
                                     size_t len)
{
    return read(fd, buf, len);
}

/* Wayland protocol wrappers register type-erased listeners and void * callback
 * data; keep the registration cast at this audited boundary. */
#define CLIP_ADD_LISTENER(fn, ...) do { __unsafe { (void)fn(__VA_ARGS__); } } while (0)

/* CLIPBOARD is not one of the predefined atoms (those stop at WM_TRANSIENT_FOR),
 * so it has to be interned like any other name. */
static Atom clipboard_atom(Display *d)
{
    return mw_intern_atom(d, "CLIPBOARD", False);
 }

/* The hidden window used to own selections on behalf of Wayland and to receive
 * the property during X->Wayland transfers.  It is created on first use so that
 * clipboard support does not perturb the window ids an application sees. */
Window mw_clip_window(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->clip_window == None) {
        Window root = XDefaultRootWindow(d);
        dp->clip_window = XCreateSimpleWindow(d, root, 0, 0, 1, 1, 0, 0, 0);
    }
    return dp->clip_window;
 }

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
 }

/* ------------------------------------------------------------- encodings */

/* MIME types we are willing to take clipboard text from, best first. */
static const char *const mime_priority[] = {
    "text/plain;charset=utf-8",
    "UTF8_STRING",
    "text/plain;charset=UTF-8",
    "text/plain",
    "STRING",
    "TEXT",
    NULL
};

static int mime_rank(const char *__null_terminated m)
{
    for (int i = 0; mime_priority[i]; i++)
        if (strcasecmp(m, mime_priority[i]) == 0) return i;
    return -1;
 }

static bool mime_wants_utf8(const char *__null_terminated _Nullable m)
{
    if (!m) return true;
    if (strcasecmp(m, "UTF8_STRING") == 0) return true;
    if (strcasestr(m, "utf-8") || strcasestr(m, "utf8")) return true;
    return false;
 }

char *__null_terminated _Nullable mw_clipboard_to_utf8(
    const unsigned char *__counted_by_or_null(inlen) in,
    size_t inlen, size_t *_Nullable outlen)
{
    /* Each Latin-1 byte outside ASCII becomes a two-byte UTF-8 sequence. */
    if (inlen > (SIZE_MAX - 1) / 2) return NULL;
    char *__bidi_indexable out = malloc(inlen * 2 + 1);
    if (!out) return NULL;
    size_t o = 0;
    if (in) {
        for (size_t i = 0; i < inlen; i++)
            o += mw_utf8_put((unsigned char *)out + o, in[i]);
    }
    out[o] = 0;
    if (outlen) *outlen = o;
    return clip_str_ret(out);
 }

char *__null_terminated _Nullable mw_clipboard_from_utf8(
    const unsigned char *__counted_by_or_null(inlen) in,
    size_t inlen, size_t *_Nullable outlen)
{
    /* Decode valid UTF-8, substituting '?' for code points outside Latin-1.
     * Invalid or overlong bytes are preserved verbatim as Latin-1. */
    if (inlen == SIZE_MAX) return NULL;
    char *__bidi_indexable out = malloc(inlen + 1);
    if (!out) return NULL;
    size_t i = 0, o = 0;
    while (in && i < inlen) {
        size_t n = mw_utf8_seq_len(in + i, inlen - i);
        if (n == 0) {
            out[o++] = (char)in[i++];
            continue;
        }
        uint32_t cp;
        if (n == 1) cp = in[i];
        else if (n == 2) cp = ((uint32_t)(in[i] & 0x1Fu) << 6) | (in[i + 1] & 0x3Fu);
        else if (n == 3)
            cp = ((uint32_t)(in[i] & 0x0Fu) << 12) |
                 ((uint32_t)(in[i + 1] & 0x3Fu) << 6) | (in[i + 2] & 0x3Fu);
        else
            cp = ((uint32_t)(in[i] & 0x07u) << 18) |
                 ((uint32_t)(in[i + 1] & 0x3Fu) << 12) |
                 ((uint32_t)(in[i + 2] & 0x3Fu) << 6) | (in[i + 3] & 0x3Fu);
        i += n;
        out[o++] = cp < 0x100u ? (char)cp : '?';
    }
    out[o] = 0;
    if (outlen) *outlen = o;
    return clip_str_ret(out);
 }

static void sync_x_owner(Display *d);
static void sync_x_owner_primary(Display *d);

/* Non-text MIME types we advertise on behalf of an X selection owner, so a
 * Wayland peer can paste an image, a file list or HTML the owner can serve.
 * source_send() converts the matching X target; if the owner cannot serve it,
 * the peer simply receives nothing. */
static const char *const extra_mime[] = {
    "image/png",
    "image/jpeg",
    "image/bmp",
    "image/tiff",
    "image/x-xpixmap",
    "text/html",
    "text/uri-list",
    "application/x-color",
    NULL
};

static Atom a_targets(Display *d) {  return mw_intern_atom(d, "TARGETS", False);  }

typedef struct {
    Atom *__counted_by(cap) _Nullable list;
    int n, cap;
} ClipAtomList;

static void targets_add(Display *d, ClipAtomList *l, Atom a)
{
    (void)d;
    if (l->list)
        for (int i = 0; i < l->n; i++) if (l->list[i] == a) return;
    if (l->n == l->cap) {
        int c = l->cap ? l->cap * 2 : 8;
        Atom *nl = calloc((size_t)c, sizeof(Atom));
        if (!nl) return;
        if (l->list && l->n > 0)
            memcpy(nl, l->list, (size_t)l->n * sizeof(Atom));
        free(l->list);
        l->list = nl, l->cap = c;
    }
    if (!l->list) return;
    l->list[l->n] = a;
    l->n++;
 }

/* The X targets a Wayland offer can serve: every advertised MIME interned by
 * name, plus the text aliases when a text MIME is present. */
static Atom *_Nullable targets_from_mimes(
    Display *d, char *__null_terminated *__counted_by_or_null(nmimes) mimes,
    int nmimes, const char *__null_terminated _Nullable best, int *out_n)
{
    ClipAtomList l = { NULL, 0, 0 };
    bool text = best != NULL;
    if (mimes)
        for (int i = 0; i < nmimes; i++) {
            targets_add(d, &l, mw_intern_atom(d, mimes[i], False));
            if (mime_rank(mimes[i]) >= 0) text = true;
        }
    if (text) {
        targets_add(d, &l, mw_intern_atom(d, "UTF8_STRING", False));
        targets_add(d, &l, XA_STRING);
        targets_add(d, &l, mw_intern_atom(d, "TEXT", False));
        targets_add(d, &l, mw_intern_atom(d, "COMPOUND_TEXT", False));
    }
    *out_n = l.n;
    return l.list;
 }

/* Map an X target to an offered MIME.  *latin1 is set when the requestor wants
 * Latin-1 (X STRING/TEXT/COMPOUND_TEXT) rather than the offer's UTF-8. */
static const char *__null_terminated _Nullable mime_for_target(
    Display *d, char *__null_terminated *__counted_by_or_null(nmimes) mimes,
    int nmimes, const char *__null_terminated _Nullable best, Atom target,
    bool *latin1)
{
    *latin1 = false;
    const char *__null_terminated _Nullable name = mw_atom_name(d, target);
    if (!name) return NULL;

    if (mimes)
        for (int i = 0; i < nmimes; i++)
            if (strcasecmp(mimes[i], name) == 0)
                return mimes[i];

    bool is_utf8 = strcasecmp(name, "UTF8_STRING") == 0;
    bool is_latin1 = strcasecmp(name, "STRING") == 0 ||
                     strcasecmp(name, "TEXT") == 0 ||
                     strcasecmp(name, "COMPOUND_TEXT") == 0;
    if (!is_utf8 && !is_latin1) return NULL;

    if (is_utf8 && mimes)
        for (int i = 0; i < nmimes; i++)
            if (mime_wants_utf8(mimes[i])) return mimes[i];
    if (best) { *latin1 = is_latin1; return best; }
    if (mimes)
        for (int i = 0; i < nmimes; i++)
            if (mime_rank(mimes[i]) >= 0) {
                *latin1 = is_latin1;
                return mimes[i];
            }
    return NULL;
 }

/* ------------------------------------------- PRIMARY selection transport */

/* PRIMARY uses its own protocol (zwp_primary_selection_v1): the same shape as
 * the clipboard offer/source, but a different interface without drag-and-drop. */


static void prim_add(MwPrimOffer *o, const char *__null_terminated mime)
{
    if (o->mimes)
        for (int i = 0; i < o->nmimes; i++)
            if (strcasecmp(o->mimes[i], mime) == 0) return;
    if (o->nmimes == o->mimecap) {
        int cap = o->mimecap ? o->mimecap * 2 : 8;
        char *__null_terminated *n = calloc((size_t)cap, sizeof *n);
        if (!n) return;
        if (o->mimes && o->nmimes > 0)
            memcpy(n, o->mimes, (size_t)o->nmimes * sizeof *n);
        free(o->mimes);
        o->mimes = n, o->nmimes = o->nmimes;
        o->mimecap = cap;
    }
    if (!o->mimes) return;
    char *__null_terminated dup = strdup(mime);
    if (!dup) return;
    int n = o->nmimes;
    o->nmimes = n + 1, o->mimes = o->mimes;
    o->mimes[n] = dup;
 }

static void prim_offer_free(MwPrimOffer *o)
{
    if (!o) return;
    if (o->offer) zwp_primary_selection_offer_v1_destroy(o->offer);
    free(o->mime);
    if (o->mimes)
        for (int i = 0; i < o->nmimes; i++) free(o->mimes[i]);
    free(o->mimes);
    free(o);
 }

static void prim_offer_mime(void *data, struct zwp_primary_selection_offer_v1 *offer,
                            const char *__null_terminated mime)
{
    (void)offer;
    MwPrimOffer *__single o = clip_prim_offer_data(data);
    prim_add(o, mime);
    int r = mime_rank(mime);
    if (r >= 0 && r < (o->mime ? mime_rank(o->mime) : 1000)) {
        free(o->mime);
        o->mime = strdup(mime);
    }
    if (o->d && o == MWD(o->d)->primary_offer)
        sync_x_owner_primary(o->d);
 }

static const struct zwp_primary_selection_offer_v1_listener prim_offer_listener = {
    .offer = prim_offer_mime,
};

static void pd_data_offer(void *data, struct zwp_primary_selection_device_v1 *dd,
                          struct zwp_primary_selection_offer_v1 *id)
{
    (void)dd;
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwPrimOffer *__single o = ((MwPrimOffer *__single)(calloc(1, sizeof *o)));
    if (!o) return;
    o->offer = id;
    o->d = d;
    CLIP_ADD_LISTENER(zwp_primary_selection_offer_v1_add_listener, id,
                      &prim_offer_listener, o);
    prim_offer_free(dp->primary_pending);
    dp->primary_pending = o;
 }

static void pd_selection(void *data, struct zwp_primary_selection_device_v1 *dd,
                         struct zwp_primary_selection_offer_v1 *id)
{
    (void)dd;
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (id && dp->primary_pending && dp->primary_pending->offer == id) {
        prim_offer_free(dp->primary_offer);
        dp->primary_offer = dp->primary_pending;
        dp->primary_pending = NULL;
    } else {
        prim_offer_free(dp->primary_pending);
        dp->primary_pending = NULL;
        prim_offer_free(dp->primary_offer);
        dp->primary_offer = NULL;
    }
    sync_x_owner_primary(d);
 }

static const struct zwp_primary_selection_device_v1_listener primary_device_listener = {
    .data_offer = pd_data_offer,
    .selection = pd_selection,
};

/* ------------------------------------------------------------- wl offers */

static void offer_free(MwWlOffer *o)
{
    if (!o) return;
    if (o->offer) wl_data_offer_destroy(o->offer);
    free(o->mime);
    if (o->mimes)
        for (int i = 0; i < o->nmimes; i++) free(o->mimes[i]);
    free(o->mimes);
    free(o->motif_drag);
    free(o);
 }

/* Remember every MIME an offer advertises, so non-text targets can be matched
 * later (the `mime` field keeps only the best text type for the text paths). */
static void offer_add_mime(MwWlOffer *o, const char *__null_terminated mime)
{
    if (o->mimes)
        for (int i = 0; i < o->nmimes; i++)
            if (strcasecmp(o->mimes[i], mime) == 0) return;
    if (o->nmimes == o->mimecap) {
        int cap = o->mimecap ? o->mimecap * 2 : 8;
        char *__null_terminated *n = calloc((size_t)cap, sizeof *n);
        if (!n) return;
        if (o->mimes && o->nmimes > 0)
            memcpy(n, o->mimes, (size_t)o->nmimes * sizeof *n);
        free(o->mimes);
        o->mimes = n, o->nmimes = o->nmimes;
        o->mimecap = cap;
    }
    if (!o->mimes) return;
    char *__null_terminated dup = strdup(mime);
    if (!dup) return;
    int n = o->nmimes;
    o->nmimes = n + 1, o->mimes = o->mimes;
    o->mimes[n] = dup;
 }

/* Bridge payload advertised by another shim on a Motif drag: the initiator's
 * icc handle selection name and the targets it can serve, hex-encoded (see
 * xlib/dnd.c). */
#define MOTIF_DRAG_MIME_PREFIX "application/x-motif-drag;"

static void offer_mime(void *data, struct wl_data_offer *offer,
                       const char *__null_terminated mime)
{
    MwWlOffer *__single o = clip_offer_data(data);
    (void)offer;
    size_t pfx = strlen(MOTIF_DRAG_MIME_PREFIX);
    if (strncmp(mime, MOTIF_DRAG_MIME_PREFIX, pfx) == 0) {
        free(o->motif_drag);
        o->motif_drag = clip_strdup_suffix(mime, pfx);
        return;
    }
    offer_add_mime(o, mime);
    int r = mime_rank(mime);
    if (r >= 0 && r < (o->mime ? mime_rank(o->mime) : 1000)) {
        free(o->mime);
        o->mime = strdup(mime);
    }
    /* A compositor is permitted to send the selection before the MIME list, or
     * the selection may be non-text; re-evaluate ownership either way so X
     * clients see an owner they can paste from. */
    if (o->d && o == MWD(o->d)->wayland_offer)
        sync_x_owner(o->d);
 }

static void dnd_offer_source_actions(void *data, struct wl_data_offer *offer,
                                     uint32_t actions)
{
    (void)data; (void)offer; (void)actions;
    /* The source's allowed actions (v3).  We accept whatever it offers. */
 }

static void dnd_offer_action(void *data, struct wl_data_offer *offer,
                             uint32_t action)
{
    (void)offer;
    /* The action the compositor selected; finish() is only valid once there
     * is one. */
    MwWlOffer *__single o = clip_offer_data(data);
    if (o) o->action = action;
 }

/* The type to accept for a drag: the best text type, or -- for an XDND
 * target, which can take any type the source names -- the first offered. */
static const char *__null_terminated _Nullable drag_accept_mime(MwWlOffer *_Nullable o,
                                                               bool xdnd)
{
    if (!o) return NULL;
    if (o->mime) return o->mime;
    if (xdnd && o->nmimes > 0 && o->mimes) return o->mimes[0];
    return NULL;
 }

static void drag_accept(XDisplayImpl *dp, MwWlOffer *_Nullable o, bool xdnd)
{
    const char *__null_terminated _Nullable m = drag_accept_mime(o, xdnd);
    if (!o || !o->offer || !m) return;
    wl_data_offer_accept(o->offer, dp->drag_serial, m);
    o->accepted = true;
 }

/* Tell the source the drop is done (v3).  It is a protocol error without an
 * accepted type and a chosen action, so only then. */
static void drag_finish(MwWlOffer *_Nullable o)
{
    if (o && o->offer && o->accepted && o->action &&
        wl_data_offer_get_version(o->offer) >= 3)
        wl_data_offer_finish(o->offer);
 }

static const struct wl_data_offer_listener offer_listener = {
    .offer = offer_mime,
    /* v3 handlers must exist or libwayland aborts the client when a drag
     * offer arrives (River sends source_actions). */
    .source_actions = dnd_offer_source_actions,
    .action = dnd_offer_action,
};

/* ------------------------------------------------------------- wl source */

static MwWlSource *_Nullable source_find(Display *d, Atom selection)
{
    for (MwWlSource *s = MWD(d)->wl_sources; s; s = s->next)
        if (s->selection == selection) return s;
    return NULL;
 }

static MwWlSource *_Nullable source_by_wl(Display *d,
                                          struct wl_data_source *_Nullable proxy)
{
    for (MwWlSource *s = MWD(d)->wl_sources; s; s = s->next)
        if (s->data_source == proxy) return s;
    return NULL;
 }

static MwWlSource *_Nullable source_by_prim(
    Display *d, struct zwp_primary_selection_source_v1 *_Nullable proxy)
{
    for (MwWlSource *s = MWD(d)->wl_sources; s; s = s->next)
        if (s->primary_source == proxy) return s;
    return NULL;
 }

static void source_free(Display *d, MwWlSource *s)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->wl_sources == s) {
        dp->wl_sources = s->next;
    } else {
        MwWlSource *prev = dp->wl_sources;
        while (prev && prev->next != s) prev = prev->next;
        if (prev) prev->next = s->next;
    }
    if (s->data_source) wl_data_source_destroy(s->data_source);
    if (s->primary_source)
        zwp_primary_selection_source_v1_destroy(s->primary_source);
    free(s);
 }

static void source_offer(MwWlSource *s, const char *__null_terminated mime)
{
    if (s->primary_source)
        zwp_primary_selection_source_v1_offer(s->primary_source, mime);
    else if (s->data_source)
        wl_data_source_offer(s->data_source, mime);
 }

/* A peer asked a source of ours for `mime`.  XConvertSelection() cannot be
 * answered synchronously here (the X owner only handles the SelectionRequest on
 * its next trip round the event loop), so queue the transfer and finish it when
 * the owner's SelectionNotify arrives. */
/* Start serving `selection` as `mime` into `fd`: convert the X selection and
 * write the result as it arrives (mw_clipboard_serve_notify). */
static void serve_start(Display *d, Atom selection, const char *__null_terminated mime, int fd)
{
    MwClipServe *__single sv = ((MwClipServe *__single)(&MWD(d)->clip_serve));
    if (MW_TRACE())
        fprintf(stderr, "MW: clip serve start sel=%lu mime=%s fd=%d\n",
                (unsigned long)selection, mime, fd);
    sv->active = true;
    sv->fd = fd;
    sv->selection = selection;
    sv->property = mw_intern_atom(d, "MW_CLIP_DATA", False);
    if (mime_wants_utf8(mime)) {
        /* Prefer UTF8_STRING so non-Latin-1 Unicode survives X -> Wayland;
         * if the X owner refuses UTF8_STRING, mw_clipboard_serve_notify falls
         * back to XA_STRING with Latin-1 -> UTF-8 conversion. */
        sv->target = mw_intern_atom(d, "UTF8_STRING", False);
        sv->to_utf8 = false;
    } else if (mime_rank(mime) >= 0) {
        sv->target = XA_STRING;
        sv->to_utf8 = false;
    } else {
        /* Non-text: convert the X target atom named by the MIME itself. */
        sv->target = mw_intern_atom(d, mime, False);
        sv->to_utf8 = false;
    }
    sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;

    XConvertSelection(d, selection, sv->target, sv->property,
                      mw_clip_window(d), CurrentTime);
    wl_display_flush(MWD(d)->wl_display);
 }

static void source_handle_send(Display *d, MwWlSource *_Nullable s,
                               const char *__null_terminated mime, int32_t fd)
{
    if (!s) { close(fd); return; }

    MwClipServe *__single sv = ((MwClipServe *__single)(&MWD(d)->clip_serve));
    if (sv->active) {
        /* One at a time, but never drop a request: closing its pipe would
         * hand the peer an empty clipboard.  serve_end() starts the next. */
        int n = (int)(sizeof sv->queue / sizeof sv->queue[0]);
        char *__null_terminated copy =
            sv->nqueue < n ? strdup(mime) : NULL;
        if (!copy) { close(fd); return; }
        sv->queue[sv->nqueue].selection = s->selection;
        sv->queue[sv->nqueue].mime = copy;
        sv->queue[sv->nqueue].fd = fd;
        sv->nqueue++;
        if (MW_TRACE())
            fprintf(stderr, "MW: clip serve queued mime=%s (%d waiting)\n",
                    mime, sv->nqueue);
        return;
    }
    serve_start(d, s->selection, mime, fd);
 }

static void source_handle_cancel(Display *d, MwWlSource *_Nullable s)
{
    Atom sel = s ? s->selection : None;
    if (s) source_free(d, s);
    if (sel == mw_xdnd_selection(d)) mw_xdnd_source_done(d);
    /* Losing our source means some other client took the selection;
     * re-evaluate who should own the X selection(s). */
    sync_x_owner(d);
    sync_x_owner_primary(d);
 }

static void source_target(void *data, struct wl_data_source *src,
                          const char *__null_terminated mime)
{  (void)data; (void)src; (void)mime;  }

static void source_send(void *data, struct wl_data_source *src,
                        const char *__null_terminated mime, int32_t fd)
{
    Display *__single d = clip_display(data);
    source_handle_send(d, source_by_wl(d, src), mime, fd);
 }

static void source_cancelled(void *data, struct wl_data_source *src)
{
    Display *__single d = clip_display(data);
    source_handle_cancel(d, source_by_wl(d, src));
 }

static void source_drop(void *data, struct wl_data_source *src)
{  (void)data; (void)src;  }
static void source_finished(void *data, struct wl_data_source *src)
{
    Display *__single d = clip_display(data);
    MwWlSource *__single s = source_by_wl(d, src);
    if (s && s->selection == mw_xdnd_selection(d)) {
        mw_xdnd_source_done(d);
        /* The drag is over (no cancelled follows a finished drag): the
         * source is done with, and leaked otherwise -- one per drag. */
        source_free(d, s);
    }
 }
static void source_action(void *data, struct wl_data_source *src, uint32_t a)
{  (void)data; (void)src; (void)a;  }

static const struct wl_data_source_listener source_listener = {
    .target = source_target,
    .send = source_send,
    .cancelled = source_cancelled,
    .dnd_drop_performed = source_drop,
    .dnd_finished = source_finished,
    .action = source_action,
};

static void prim_source_send(void *data, struct zwp_primary_selection_source_v1 *src,
                             const char *__null_terminated mime, int32_t fd)
{
    Display *__single d = clip_display(data);
    source_handle_send(d, source_by_prim(d, src), mime, fd);
 }

static void prim_source_cancelled(void *data, struct zwp_primary_selection_source_v1 *src)
{
    Display *__single d = clip_display(data);
    source_handle_cancel(d, source_by_prim(d, src));
 }

static const struct zwp_primary_selection_source_v1_listener prim_source_listener = {
    .send = prim_source_send,
    .cancelled = prim_source_cancelled,
};

/* Create a Wayland data source carrying `selection`, using the same send
 * listener as the clipboard, and register it.  The XDND bridge uses this for an
 * X client's drag (which drives wl_data_device.start_drag, not a selection). */
struct wl_data_source *_Nullable mw_clipboard_make_source(Display *d,
                                                           Atom selection)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->dnd_mgr) return NULL;
    struct wl_data_source *__single src = wl_data_device_manager_create_data_source(dp->dnd_mgr);
    if (!src) return NULL;
    CLIP_ADD_LISTENER(wl_data_source_add_listener, src, &source_listener, d);
    MwWlSource *__single s = ((MwWlSource *__single)(calloc(1, sizeof *s)));
    if (!s) { wl_data_source_destroy(src); return NULL; }
    s->data_source = src;
    s->selection = selection;
    s->next = dp->wl_sources;
    dp->wl_sources = s;
    return src;
 }

void mw_clipboard_free_source(Display *d,
                              struct wl_data_source *_Nullable src)
{
    MwWlSource *__single s = source_by_wl(d, src);
    if (s) source_free(d, s);
    else if (src) wl_data_source_destroy(src);
 }

/* ----------------------------------------------------------- data device */

/* Make the X CLIPBOARD owner reflect who really owns the compositor clipboard.
 *
 * Motif decides whether to serve a paste from its own stored data or to ask
 * the selection owner by comparing the owner it recorded when it took the
 * selection against the real one (WeOwnSelection()).  So if we leave a stale X
 * owner in place, NEdit keeps pasting its own old text and never asks us --
 * which is exactly what happened after cutting in NEdit and then copying in a
 * Wayland application. */
static void sync_x_owner(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Atom clip = clipboard_atom(d);
    bool has_data = dp->wayland_offer &&
                    (dp->wayland_offer->mime || dp->wayland_offer->nmimes > 0);
    bool we_published = source_find(d, clip) != NULL;

    if (has_data && !we_published) {
        /* A Wayland client owns the compositor clipboard: X clients must see
         * us as the owner so their paste is routed through the bridge. */
        Window want = mw_clip_window(d);
        if (XGetSelectionOwner(d, clip) != want) {
            XSetSelectionOwner(d, clip, want, CurrentTime);
        }
        return;
    }

    /* We published an X client's selection (leave it alone), or the Wayland
     * clipboard is empty: if we are only proxying, give the selection up. */
    if (!we_published && dp->clip_window != None &&
        XGetSelectionOwner(d, clip) == dp->clip_window)
        XSetSelectionOwner(d, clip, None, CurrentTime);
 }

/* The same, for the X PRIMARY selection and the Wayland primary offer. */
static void sync_x_owner_primary(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    bool has_data = dp->primary_offer &&
                    (dp->primary_offer->mime || dp->primary_offer->nmimes > 0);
    bool we_published = source_find(d, XA_PRIMARY) != NULL;

    if (has_data && !we_published) {
        Window want = mw_clip_window(d);
        if (XGetSelectionOwner(d, XA_PRIMARY) != want)
            XSetSelectionOwner(d, XA_PRIMARY, want, CurrentTime);
        return;
    }
    if (!we_published && dp->clip_window != None &&
        XGetSelectionOwner(d, XA_PRIMARY) == dp->clip_window)
        XSetSelectionOwner(d, XA_PRIMARY, None, CurrentTime);
 }

static void dd_data_offer(void *data, struct wl_data_device *dd, struct wl_data_offer *id)
{ 
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    (void)dd;
    MwWlOffer *__single o = ((MwWlOffer *__single)(calloc(1, sizeof *o)));
    if (!o) { wl_data_offer_destroy(id); return; }
    o->offer = id;
    o->d = d;
    CLIP_ADD_LISTENER(wl_data_offer_add_listener, id, &offer_listener, o);
    /* selected offers are promoted in dd_selection(); anything left here when
     * the next offer arrives was not selected. */
    offer_free(dp->pending_offer);
    dp->pending_offer = o;
 }

static void dd_selection(void *data, struct wl_data_device *dd, struct wl_data_offer *id)
{ 
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    (void)dd;

    if (id && dp->pending_offer && dp->pending_offer->offer == id) {
        offer_free(dp->wayland_offer);
        dp->wayland_offer = dp->pending_offer;
        dp->pending_offer = NULL;
    } else {
        offer_free(dp->pending_offer);
        dp->pending_offer = NULL;
        offer_free(dp->wayland_offer);
        dp->wayland_offer = NULL;
    }

    /* Make X clients see an owner for the compositor clipboard so that a paste
     * request reaches us instead of nobody. */
    sync_x_owner(d);
 }

static void dd_enter(void *data, struct wl_data_device *dd, uint32_t serial,
                     struct wl_surface *s, wl_fixed_t x, wl_fixed_t y,
                     struct wl_data_offer *offer)
{ 
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    (void)dd;

    /* A drag (not a clipboard selection) entered one of our surfaces.  The
     * compositor sends data_offer first, so claim it from pending_offer. */
    MwWlOffer *__single o = ((MwWlOffer *__single)(NULL));
    if (offer) {
        if (dp->pending_offer && dp->pending_offer->offer == offer) {
            o = dp->pending_offer;
            dp->pending_offer = NULL;
        } else {
            o = calloc(1, sizeof *o);
            if (o) {
                o->offer = offer;
                o->d = d;
                CLIP_ADD_LISTENER(wl_data_offer_add_listener, offer,
                                  &offer_listener, o);
            }
        }
    }
    offer_free(dp->drag_offer);
    dp->drag_offer = o;
    dp->drag_serial = serial;
    dp->drag_surface = s;
    dp->drag_x = wl_fixed_to_double(x);
    dp->drag_y = wl_fixed_to_double(y);
    dp->drag_active = true;
    MwWindow *__single w = ((MwWindow *__single)(drag_window_for_surface(d, s)));
    dp->drag_window = w ? w->id : None;

    /* Tell the compositor which type we would take and that we are a copy
     * target, so it keeps sending motion and a drop.  An XDND window takes
     * non-text types too (image/png, text/uri-list ...). */
    const char *__null_terminated _Nullable motif_drag = o ? o->motif_drag : NULL;
    const char *__null_terminated _Nullable mime = o ? o->mime : NULL;
    bool xdnd_target = !motif_drag && mw_xdnd_aware(d, dp->drag_window);
    if (o) drag_accept(dp, o, xdnd_target);
    if (offer && wl_data_offer_get_version(offer) >= 3)
        wl_data_offer_set_actions(offer,
            WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
            WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE,
            WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    wl_display_flush(dp->wl_display);

    double fx = wl_fixed_to_double(x), fy = wl_fixed_to_double(y);
    dp->drag_xdnd = false;
    if (motif_drag) {
        mw_dnd_wl_enter(d, s, fx, fy, mime, motif_drag);
    } else if (mw_xdnd_aware(d, dp->drag_window)) {
        /* The X window under the drag accepts XDND; present the Wayland offer as
         * an XDND source to it. */
        dp->drag_xdnd = true;
        mw_xdnd_wl_enter(d, s, fx, fy);
    } else if (o) {
        mw_dnd_wl_enter(d, s, fx, fy, mime, motif_drag);
    }
 }

static void dd_leave(void *data, struct wl_data_device *dd)
{ 
    (void)dd;
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->drag_active) return;
    dp->drag_active = false;
    dp->drag_surface = NULL;
    dp->drag_window = None;
    offer_free(dp->drag_offer);
    dp->drag_offer = NULL;
    if (dp->drag_xdnd) {
        if (!(dp->clip_fetch.active && dp->clip_fetch.is_dnd))
            mw_xdnd_wl_leave(d);
        dp->drag_xdnd = false;
    } else if (!(dp->clip_fetch.active && dp->clip_fetch.is_dnd)) {
        mw_dnd_wl_leave(d);
    }
 }

static void dd_motion(void *data, struct wl_data_device *dd, uint32_t time,
                      wl_fixed_t x, wl_fixed_t y)
{ 
    (void)dd; (void)time;
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->drag_active) return;
    dp->drag_x = wl_fixed_to_double(x);
    dp->drag_y = wl_fixed_to_double(y);
    drag_accept(dp, dp->drag_offer, dp->drag_xdnd);
    if (dp->drag_xdnd)
        mw_xdnd_wl_motion(d, dp->drag_x, dp->drag_y);
    else
        mw_dnd_wl_motion(d, dp->drag_x, dp->drag_y);
 }

static void dd_drop(void *data, struct wl_data_device *dd)
{ 
    (void)dd;
    Display *__single d = clip_display(data);
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));

    /* A Motif-to-Motif drag carries no data over Wayland: the transfer is the
     * initiator's icc handle selection, relayed between the two processes by
     * the selection broker.  Just start the drop at the site. */
    if (dp->drag_offer && dp->drag_offer->motif_drag) {
        mw_dnd_wl_drop(d, NULL, 0);
        drag_finish(dp->drag_offer);
        wl_display_flush(dp->wl_display);
        return;
    }

    /* XDND: fetch the dropped bytes now, before the Wayland offer is torn down
     * with the drag, and tell the target it may drop once they are in hand. */
    if (dp->drag_xdnd) {
        MwWlOffer *__single o = ((MwWlOffer *__single)(dp->drag_offer));
        const char *__null_terminated _Nullable m = drag_accept_mime(o, true);
        if (!m || dp->clip_fetch.active || !o || !o->offer) {
            mw_xdnd_wl_drop(d);
            return;
        }
        int fds[2];
        if (pipe(fds) != 0) { mw_xdnd_wl_drop(d); return; }
        fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        wl_data_offer_receive(o->offer, m, fds[1]);
        close(fds[1]);
        /* Without finish a v3 source treats the drop as cancelled (a MOVE
         * source keeps its data, and some abort the transfer). */
        drag_finish(o);
        wl_display_flush(dp->wl_display);

        MwClipFetch *__single f = ((MwClipFetch *__single)(&dp->clip_fetch));
        f->active = true;
        f->is_dnd = true;
        f->latin1 = false;
        f->xdnd = true;
        f->fd = fds[0];
        f->data = NULL;
        f->len = f->cap = 0;
        f->selection = None;
        f->target = None;
        f->property = None;
        f->requestor = None;
        f->time = CurrentTime;
        f->deadline_ms = now_ms() + CLIP_FETCH_TIMEOUT_MS;
        mw_io_update_wake(d);
        return;
    }

    if (!dp->drag_active || !dp->drag_offer || !dp->drag_offer->mime) {
        drag_finish(dp->drag_offer);
        dd_leave(data, dd);
        return;
    }

    /* Fetch the dropped bytes on a pipe, exactly as a clipboard paste does. */
    if (dp->clip_fetch.active) { dd_leave(data, dd); return; }
    int fds[2];
    if (pipe(fds) != 0) { dd_leave(data, dd); return; }
    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);

    wl_data_offer_receive(dp->drag_offer->offer, dp->drag_offer->mime, fds[1]);
    close(fds[1]);
    drag_finish(dp->drag_offer);
    wl_display_flush(dp->wl_display);

    MwClipFetch *__single f = ((MwClipFetch *__single)(&dp->clip_fetch));
    f->active = true;
    f->is_dnd = true;
    f->latin1 = false;
    f->fd = fds[0];
    f->data = NULL;
    f->len = f->cap = 0;
    f->selection = None;
    f->target = None;
    f->property = None;
    f->requestor = None;
    f->time = CurrentTime;
    f->deadline_ms = now_ms() + CLIP_FETCH_TIMEOUT_MS;
    mw_io_update_wake(d);
 }

static const struct wl_data_device_listener device_listener = {
    .data_offer = dd_data_offer,
    .enter = dd_enter,
    .leave = dd_leave,
    .motion = dd_motion,
    .drop = dd_drop,
    .selection = dd_selection,
};

/* -------------------------------------------------------------- lifecycle */

void mw_clipboard_init(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->clip_fetch.fd = -1;
    dp->clip_fetch.is_dnd = false;
    dp->clip_serve.fd = -1;

    if (dp->dnd_mgr && dp->wl_seat && !dp->data_device) {
        dp->data_device = wl_data_device_manager_get_data_device(dp->dnd_mgr, dp->wl_seat);
        if (dp->data_device)
            CLIP_ADD_LISTENER(wl_data_device_add_listener, dp->data_device,
                              &device_listener, d);
    }
    if (dp->primary_mgr && dp->wl_seat && !dp->primary_device) {
        dp->primary_device = zwp_primary_selection_device_manager_v1_get_device(
                                 dp->primary_mgr, dp->wl_seat);
        if (dp->primary_device)
            CLIP_ADD_LISTENER(zwp_primary_selection_device_v1_add_listener,
                              dp->primary_device,
                              &primary_device_listener, d);
    }
    mw_dnd_init(d);
 }

void mw_clipboard_fini(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->clip_fetch.active) {
        if (dp->clip_fetch.fd >= 0) close(dp->clip_fetch.fd);
        free(dp->clip_fetch.data);
        dp->clip_fetch.active = false;
        dp->clip_fetch.fd = -1;
    }
    if (dp->clip_serve.active) {
        if (dp->clip_serve.fd >= 0) close(dp->clip_serve.fd);
        dp->clip_serve.active = false;
        dp->clip_serve.fd = -1;
    }
    free(dp->clip_serve.pend);
    dp->clip_serve.pend = NULL;
    dp->clip_serve.pend_len = dp->clip_serve.pend_off = dp->clip_serve.pend_cap = 0;
    for (int i = 0; i < dp->clip_serve.nqueue; i++) {
        close(dp->clip_serve.queue[i].fd);
        free(dp->clip_serve.queue[i].mime);
    }
    dp->clip_serve.nqueue = 0;
    offer_free(dp->wayland_offer);
    offer_free(dp->pending_offer);
    offer_free(dp->drag_offer);
    dp->wayland_offer = dp->pending_offer = dp->drag_offer = NULL;
    prim_offer_free(dp->primary_offer);
    prim_offer_free(dp->primary_pending);
    dp->primary_offer = dp->primary_pending = NULL;
    while (dp->wl_sources)
        source_free(d, dp->wl_sources);
    if (dp->primary_device) {
        zwp_primary_selection_device_v1_destroy(dp->primary_device);
        dp->primary_device = NULL;
    }
    if (dp->data_device) { wl_data_device_destroy(dp->data_device); dp->data_device = NULL; }
 }

/* -------------------------------------------------------------- polling */

int mw_clipboard_poll_fd(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->clip_fetch.active && dp->clip_fetch.fd >= 0) return dp->clip_fetch.fd;
    return -1;
 }

static void fetch_finish(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipFetch *__single f = ((MwClipFetch *__single)(&dp->clip_fetch));

    unsigned char *out = f->data;
    size_t outlen = f->len;
    char *__null_terminated _Nullable conv = NULL;
    Atom type = f->target;

    if (f->is_dnd) {
        /* A dropped drag: hand the bytes to the Motif DnD bridge, or stash them
         * for the XDND target to convert. */
        if (f->fd >= 0) close(f->fd);
        f->fd = -1;
        if (f->xdnd) mw_xdnd_store_drop(d, out, outlen);
        else         mw_dnd_wl_drop(d, out, outlen);
        free(f->data);
        f->data = NULL, f->cap = 0;
        f->len = 0;
        f->active = false;
        f->is_dnd = false;
        f->xdnd = false;
        return;
    }

    if (f->latin1) {
        /* The offer's bytes are UTF-8; the requestor asked for STRING/TEXT. */
        conv = mw_clipboard_from_utf8(f->data, f->len, &outlen);
        out = clip_str_bytes(conv ? conv : "", outlen);
    }

    if (f->fd >= 0) close(f->fd);
    f->fd = -1;

    if (out && outlen > 0)
        XChangeProperty(d, f->requestor, f->property, type, 8,
                        PropModeReplace, out, (int)outlen);

    mw_send_selection_notify(d, f->requestor, f->selection, f->target,
                             (out && outlen > 0) ? f->property : None, f->time);

    free(conv);
    free(f->data);
    f->data = NULL, f->cap = 0;
    f->len = 0;
    f->active = false;
 }

static void serve_end(XDisplayImpl *dp)
{
    MwClipServe *__single sv = ((MwClipServe *__single)(&dp->clip_serve));
    if (MW_TRACE())
        fprintf(stderr, "MW: clip serve end fd=%d written=%zu/%zu\n",
                sv->fd, sv->pend_off, sv->pend_len);
    if (sv->fd >= 0) close(sv->fd);
    sv->fd = -1;
    free(sv->pend);
    sv->pend = NULL, sv->pend_cap = 0;
    sv->pend_len = sv->pend_off = 0;
    sv->incr = false;
    sv->incr_prop = None;
    sv->active = false;
    if (sv->nqueue > 0) {
        Atom sel = sv->queue[0].selection;
        char *__null_terminated _Nullable mime = sv->queue[0].mime;
        int fd = sv->queue[0].fd;
        sv->nqueue--;
        for (int i = 0; i < sv->nqueue; i++)
            sv->queue[i] = sv->queue[i + 1];
        sv->queue[sv->nqueue].mime = NULL;
        if (mime) serve_start((Display *)dp, sel, mime, fd);
        else close(fd);
        free(mime);
    }
 }

/* Queue converted bytes behind whatever is still waiting to be written. */
static void serve_append(MwClipServe *sv,
                         const unsigned char *__counted_by_or_null(n) b, size_t n)
{
    if (!n) return;
    if (!b) return;
    if (sv->pend && sv->pend_off > 0) {
        size_t rem = sv->pend_len - sv->pend_off;
        if (rem > 0) memmove(sv->pend, sv->pend + sv->pend_off, rem);
        sv->pend_len = rem;
        sv->pend_off = 0;
    }
    if (sv->pend_len + n > sv->pend_cap) {
        /* A peer that never drains its pipe must not grow this without
         * bound while the X owner keeps feeding INCR chunks. */
        if (n > CLIP_MAX_BYTES || sv->pend_len > CLIP_MAX_BYTES - n) return;
        size_t ncap = sv->pend_cap ? sv->pend_cap * 2 : 4096;
        while (ncap < sv->pend_len + n) ncap *= 2;
        if (ncap > CLIP_MAX_BYTES) ncap = CLIP_MAX_BYTES;
        unsigned char *nb = realloc(sv->pend, ncap);
        if (!nb) return;
        sv->pend = nb, sv->pend_cap = ncap;
    }
    if (!sv->pend) return;
    memcpy(sv->pend + sv->pend_len, b, n);
    sv->pend_len += n;
 }

/* Write what the peer's pipe will take now; the rest waits for the next
 * pump (the wakeup thread watches the fd for POLLOUT). */
static void serve_flush(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipServe *__single sv = ((MwClipServe *__single)(&dp->clip_serve));
    if (!sv->active || !sv->pend) return;
    while (sv->pend_off < sv->pend_len) {
        ssize_t n = mw_write_some(sv->fd, sv->pend + sv->pend_off,
                                  sv->pend_len - sv->pend_off);
        if (n < 0) { serve_end(dp); return; }        /* the peer went away */
        if (n == 0) return;                           /* not ready: later */
        sv->pend_off += (size_t)n;
        sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;   /* progressing */
    }
    if (!sv->incr) serve_end(dp);      /* INCR: more chunks may follow */
 }

void mw_clipboard_handle_ready(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipFetch *__single f = ((MwClipFetch *__single)(&dp->clip_fetch));

    if (f->active) {
        for (;;) {
            if (f->len >= CLIP_MAX_BYTES) { fetch_finish(d); break; }
            size_t room = CLIP_MAX_BYTES - f->len;
            size_t chunk = room < 65536 ? room : 65536;
            if (f->len + chunk > f->cap) {
                size_t ncap = f->cap ? f->cap * 2 : 65536;
                if (ncap < f->len + chunk) ncap = f->len + chunk;
                if (ncap > CLIP_MAX_BYTES) ncap = CLIP_MAX_BYTES;
                unsigned char *nd = realloc(f->data, ncap);
                if (!nd) { fetch_finish(d); break; }
                f->data = nd, f->cap = ncap;
            }
            if (!f->data) { fetch_finish(d); break; }
            ssize_t n = clip_read_fd(f->fd, f->data + f->len, chunk);
            if (n > 0) { f->len += (size_t)n; continue; }
            if (n == 0) { fetch_finish(d); break; }              /* EOF */
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (now_ms() >= f->deadline_ms) fetch_finish(d);
                break;
            }
            fetch_finish(d);                                      /* error */
            break;
        }
    }

    /* Keep writing a serve's queued bytes; a stale serve (the X owner never
     * answered, or the peer stopped reading) must not leak the pipe. */
    serve_flush(d);
    if (dp->clip_serve.active && now_ms() >= dp->clip_serve.deadline_ms) {
        if (MW_TRACE())
            fprintf(stderr, "MW: clip serve timed out\n");
        serve_end(dp);
    }
    mw_io_update_wake(d);
 }

/* ----------------------------------------------------- Wayland -> X serve */

static bool make_nb_pipe(int fds[2])
{
    if (pipe(fds) != 0) return false;
    fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
    fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    return true;
 }

static void start_clip_fetch(Display *d, int read_fd, bool is_dnd, bool latin1,
                             Atom selection, Atom target, Atom prop,
                             Window requestor, Time time)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipFetch *__single f = ((MwClipFetch *__single)(&dp->clip_fetch));
    f->active = true;
    f->is_dnd = is_dnd;
    f->latin1 = latin1;
    f->fd = read_fd;
    f->data = NULL, f->cap = 0;
    f->len = 0;
    f->selection = selection;
    f->target = target;
    f->property = prop;
    f->requestor = requestor;
    f->time = time;
    f->deadline_ms = now_ms() + CLIP_FETCH_TIMEOUT_MS;
    mw_io_update_wake(d);
 }

/* Serve an X PRIMARY convert from the current Wayland primary offer. */
static bool prim_xconvert(Display *d, Atom target, Atom property,
                          Window requestor, Time time)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwPrimOffer *__single o = ((MwPrimOffer *__single)(dp->primary_offer));
    if (!o || (!o->mime && o->nmimes == 0) || !o->offer) return false;
    if (dp->primary_device == NULL) return false;

    Atom prop = property == None ? target : property;

    if (target == a_targets(d)) {
        int n = 0;
        Atom *list = targets_from_mimes(d, o->mimes, o->nmimes, o->mime, &n);
        XChangeProperty(d, requestor, prop, XA_ATOM, 32, PropModeReplace,
                        (const unsigned char *)list, n);
        free(list);
        mw_send_selection_notify(d, requestor, XA_PRIMARY, target, prop, time);
        return true;
    }

    if (dp->clip_fetch.active) return false;

    bool latin1 = false;
    const char *__null_terminated _Nullable m =
        mime_for_target(d, o->mimes, o->nmimes, o->mime, target, &latin1);
    if (!m) return false;

    int fds[2];
    if (!make_nb_pipe(fds)) return false;

    zwp_primary_selection_offer_v1_receive(o->offer, m, fds[1]);
    close(fds[1]);
    wl_display_flush(dp->wl_display);

    start_clip_fetch(d, fds[0], false, latin1, XA_PRIMARY, target, prop,
                     requestor, time);
    return true;
 }

bool mw_clipboard_xconvert(Display *d, Atom selection, Atom target,
                           Atom property, Window requestor, Time time)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (selection == XA_PRIMARY)
        return prim_xconvert(d, target, property, requestor, time);

    MwWlOffer *__single o = ((MwWlOffer *__single)(dp->wayland_offer));
    if (selection != clipboard_atom(d)) return false;
    if (!o || (!o->mime && o->nmimes == 0) || !o->offer) return false;
    if (dp->data_device == NULL) return false;

    Atom prop = property == None ? target : property;

    /* TARGETS: answer from the offer's MIME list; nothing to fetch. */
    if (target == a_targets(d)) {
        int n = 0;
        Atom *list = targets_from_mimes(d, o->mimes, o->nmimes, o->mime, &n);
        XChangeProperty(d, requestor, prop, XA_ATOM, 32, PropModeReplace,
                        (const unsigned char *)list, n);
        free(list);
        mw_send_selection_notify(d, requestor, selection, target, prop, time);
        return true;
    }

    if (dp->clip_fetch.active) return false;

    bool latin1 = false;
    const char *__null_terminated _Nullable m =
        mime_for_target(d, o->mimes, o->nmimes, o->mime, target, &latin1);
    if (!m) return false;

    int fds[2];
    if (!make_nb_pipe(fds)) return false;

    /* The compositor hands the write end to the source and we read the data.
     * receive() takes ownership of the fd, so we must not close it ourselves. */
    wl_data_offer_receive(o->offer, m, fds[1]);
    close(fds[1]);
    wl_display_flush(dp->wl_display);

    start_clip_fetch(d, fds[0], false, latin1, selection, target, prop,
                     requestor, time);
    return true;
 }

/* ----------------------------------------------------- X -> Wayland serve */

bool mw_clipboard_serve_notify(Display *d, XSelectionEvent *se)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipServe *__single sv = ((MwClipServe *__single)(&dp->clip_serve));
    if (!sv->active || dp->clip_window == None ||
        se->requestor != dp->clip_window) return false;

    if (se->property == None) {
        /* If the X owner refused UTF8_STRING (e.g. legacy Motif), fall back to
         * XA_STRING and convert Latin-1 to UTF-8. */
        Atom utf8 = mw_intern_atom(d, "UTF8_STRING", True);
        if (utf8 != None && sv->target == utf8) {
            sv->target = XA_STRING;
            sv->to_utf8 = true;
            sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;
            XConvertSelection(d, sv->selection, XA_STRING, sv->property,
                              mw_clip_window(d), CurrentTime);
            return true;
        }
    }

    Atom type = None;
    int format = 0;
    unsigned long n = 0, ba = 0;
    unsigned char *__single _Nullable data = NULL;
    if (se->property != None)
        XGetWindowProperty(d, dp->clip_window, se->property, 0, 0x7fffffff, True,
                           AnyPropertyType, &type, &format, &n, &ba, &data);
    if (MW_TRACE())
        fprintf(stderr, "MW: clip serve notify target=%lu property=%lu type=%lu "
                "format=%d n=%lu\n", (unsigned long)se->target,
                (unsigned long)se->property, (unsigned long)type, format, n);

    if (data && sv->fd >= 0) {
        /* The property's bytes: format-32 data comes back from
         * XGetWindowProperty as longs and goes out as 32-bit words; an INCR
         * reply (a size announcement, not the data) is not forwarded. */
        Atom incr = mw_intern_atom(d, "INCR", False);
        unsigned char *__bidi_indexable bytes = NULL;
        size_t blen = 0;
        if (type == incr) {
            /* The owner will send the data in chunks: watch for them (the
             * property we just deleted asks for the first). */
            blen = 0;
            sv->incr = true;
            sv->incr_prop = se->property;
            sv->incr_format = 8;
            MwWindow *__single cw = ((MwWindow *__single)(mw_window(d, dp->clip_window)));
            if (cw) cw->event_mask |= PropertyChangeMask;
            sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;
        } else {
            blen = n * (format == 32 ? 4 : format == 16 ? 2 : 1);
            bytes = malloc(blen + 1);
            if (bytes) {
                clip_prop_copy(bytes, blen, data, format, n);
                bytes[blen] = 0;
            } else {
                blen = 0;
            }
        }
        if (sv->to_utf8 && format == 8 && blen && bytes) {
            size_t olen = 0;
            char *__null_terminated _Nullable enc =
                mw_clipboard_to_utf8(bytes, blen, &olen);
            free(bytes);
            bytes = enc ? clip_str_bytes(enc, olen) : NULL;
            blen = enc ? olen : 0;
        }
        if (bytes && blen) {
            free(sv->pend);
            sv->pend = bytes, sv->pend_cap = blen + 1;
            sv->pend_len = blen;
            sv->pend_off = 0;
            sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;
        } else {
            free(bytes);
        }
    }
    if (data) free(data);
    if (sv->pend) {
        serve_flush(d);            /* as much as fits now, the rest later */
        mw_io_update_wake(d);
    } else if (sv->incr) {
        mw_io_update_wake(d);      /* chunks arrive as PropertyNotify */
    } else {
        serve_end(dp);
    }
    return true;
 }

/* An INCR chunk: append it and delete the property, which asks the owner
 * for the next; a zero-length chunk ends the transfer. */
void mw_clipboard_incr_notify(Display *d, Atom property)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwClipServe *__single sv = ((MwClipServe *__single)(&dp->clip_serve));
    if (!sv->active || !sv->incr || property != sv->incr_prop) return;
    Atom type = None;
    int format = 0;
    unsigned long n = 0, ba = 0;
    unsigned char *__single _Nullable data = NULL;
    XGetWindowProperty(d, dp->clip_window, property, 0, 0x7fffffff, True,
                       AnyPropertyType, &type, &format, &n, &ba, &data);
    sv->deadline_ms = now_ms() + CLIP_SERVE_TIMEOUT_MS;
    if (n == 0) {                          /* the end */
        if (data) free(data);
        sv->incr = false;
        if (sv->pend && sv->pend_off < sv->pend_len) serve_flush(d);
        else serve_end(dp);
        mw_io_update_wake(d);
        return;
    }
    size_t blen = format == 32 ? n * 4 : format == 16 ? n * 2 : n;
    unsigned char *__bidi_indexable bytes = malloc(blen ? blen : 1);
    if (!bytes) {
        if (data) free(data);
        serve_end(dp);
        mw_io_update_wake(d);
        return;
    }
    if (data) clip_prop_copy(bytes, blen, data, format, n);
    const unsigned char *b = bytes;
    if (sv->to_utf8 && format == 8) {
        size_t olen = 0;
        char *__null_terminated _Nullable enc =
            mw_clipboard_to_utf8(bytes, blen, &olen);   /* per byte: chunk-safe */
        if (enc) serve_append(sv, clip_str_bytes(enc, olen), olen);
        free(enc);
    } else {
        serve_append(sv, b, blen);
    }
    free(bytes);
    if (data) free(data);
    serve_flush(d);
    mw_io_update_wake(d);
 }

/* ----------------------------------------------- X ownership -> Wayland */

void mw_clipboard_owner_changed(Display *d, Atom selection, Window owner)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    bool is_prim = (selection == XA_PRIMARY);
    if (!is_prim && selection != clipboard_atom(d)) return;
    if (dp->clip_window != None && owner == dp->clip_window)
        return;   /* our own proxy ownership */
    if (is_prim) {
        if (!dp->primary_mgr || !dp->primary_device) return;
    } else {
        if (!dp->data_device || !dp->dnd_mgr) return;
    }

    /* Drop any previous source for this selection. */
    MwWlSource *__single old = source_find(d, selection);
    if (old) source_free(d, old);

    if (owner == None) {
        if (is_prim) sync_x_owner_primary(d); else sync_x_owner(d);
        return;
    }

    MwWlSource *__single s = ((MwWlSource *__single)(calloc(1, sizeof *s)));
    if (!s) return;
    s->selection = selection;
    if (is_prim) {
        s->primary_source = zwp_primary_selection_device_manager_v1_create_source(dp->primary_mgr);
        if (!s->primary_source) { free(s); return; }
        CLIP_ADD_LISTENER(zwp_primary_selection_source_v1_add_listener,
                          s->primary_source, &prim_source_listener, d);
    } else {
        s->data_source = wl_data_device_manager_create_data_source(dp->dnd_mgr);
        if (!s->data_source) { free(s); return; }
        CLIP_ADD_LISTENER(wl_data_source_add_listener, s->data_source,
                          &source_listener, d);
    }
    for (int i = 0; mime_priority[i]; i++) source_offer(s, mime_priority[i]);
    /* Non-text types too: source_send() converts the matching X target, and an
     * owner that cannot serve one simply yields nothing. */
    for (int i = 0; extra_mime[i]; i++) source_offer(s, extra_mime[i]);
    s->next = dp->wl_sources;
    dp->wl_sources = s;

    /* set_selection() is only honoured with a serial from recent input; the
     * user has just selected or pressed the paste shortcut. */
    if (is_prim && s->primary_source)
        zwp_primary_selection_device_v1_set_selection(dp->primary_device,
                                                      s->primary_source,
                                                      dp->last_input_serial);
    else if (s->data_source)
        wl_data_device_set_selection(dp->data_device, s->data_source,
                                     dp->last_input_serial);
    wl_display_flush(dp->wl_display);
    if (is_prim) sync_x_owner_primary(d); else sync_x_owner(d);
 }
