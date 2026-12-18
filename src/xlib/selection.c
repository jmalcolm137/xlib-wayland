/* selection.c — selections, cut buffers, and inter-client transfer stubs. */
#include "mw_safe.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* XEvent is an untagged union; constructing selection events by member and
 * enqueueing the union is the audited ABI-assembly boundary. */
static void sel_post_clear(Display *d, Window old, Atom selection,
                                    Time time)
{
    XSelectionClearEvent ce;
    memset(&ce, 0, sizeof ce);
    ce.type = SelectionClear;
    ce.display = d;
    ce.window = old;
    ce.selection = selection;
    ce.time = time;
    mw_put_event(d, MW_FORGE_PTR(XEvent *, &ce));
}

static void sel_post_notify(Display *d, Atom selection, Atom target,
                                     Window requestor, Time time)
{
    XSelectionEvent se;
    memset(&se, 0, sizeof se);
    se.type = SelectionNotify;
    se.display = d;
    se.requestor = requestor;
    se.selection = selection;
    se.target = target;
    se.property = None;
    se.time = time;
    mw_put_event(d, MW_FORGE_PTR(XEvent *, &se));
}

static void sel_post_request(Display *d, Window owner,
                                      Window requestor, Atom selection,
                                      Atom target, Atom property, Time time)
{
    XSelectionRequestEvent re;
    memset(&re, 0, sizeof re);
    re.type = SelectionRequest;
    re.display = d;
    re.owner = owner;
    re.requestor = requestor;
    re.selection = selection;
    re.target = target;
    re.property = property == None ? target : property;
    re.time = time;
    mw_put_event(d, MW_FORGE_PTR(XEvent *, &re));
}

void mw_init_selection(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->selections = NULL;
    for (int i = 0; i < 8; i++) {
        dp->cutbuf[i] = NULL;
        dp->cutbuf_len[i] = 0;
    }
 }

void mw_fini_selection(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwSelection *s = dp->selections;
    while (s) { MwSelection *n = s->next; free(s); s = n; }
    dp->selections = NULL;
 }

static MwSelection *_Nullable find_sel(Display *d, Atom selection)
{
    for (MwSelection *s = MWD(d)->selections; s; s = s->next)
        if (s->selection == selection) return s;
    return NULL;
 }

int XSetSelectionOwner(Display *d, Atom selection, Window owner, Time time)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwSelection *s = find_sel(d, selection);
    if (!s) {
        s = calloc(1, sizeof *s);
        if (!s) return 0;
        s->selection = selection;
        s->next = dp->selections;
        dp->selections = s;
    }
    Window old = s->owner;
    s->owner = owner;
    s->time = time;
    mw_clipboard_owner_changed(d, selection, owner);
    mw_broker_owner_changed(d, selection, owner);
    mw_dnd_selection_changed(d, selection, owner);
    mw_xdnd_selection_changed(d, selection, owner);
    mw_xfixes_selection_notify(d, selection, owner, time);
    if (old != None && old != owner) {
        MwWindow *__single w = ((MwWindow *__single)(mw_window(d, old)));
        if (w) sel_post_clear(d, old, selection, time);
    }
    return 1;
 }

/* X resets a selection's owner to None when the owner window is destroyed;
 * the bridges are told as for any ownership change, but no SelectionClear is
 * sent (there is no window left to receive it). */
void mw_selection_owner_destroyed(Display *d, Window w)
{
    for (MwSelection *s = MWD(d)->selections; s; s = s->next) {
        if (s->owner != w) continue;
        s->owner = None;
        mw_clipboard_owner_changed(d, s->selection, None);
        mw_broker_owner_changed(d, s->selection, None);
        mw_dnd_selection_changed(d, s->selection, None);
        mw_xdnd_selection_changed(d, s->selection, None);
        mw_xfixes_selection_event(d, s->selection, None, mw_now(),
                                  1 /* XFixesSelectionWindowDestroyNotify */);
    }
 }

Window XGetSelectionOwner(Display *d, Atom selection)
{
    MwSelection *s = find_sel(d, selection);
    return s ? s->owner : None;
 }

int XConvertSelection(Display *d, Atom selection, Atom target, Atom property,
                      Window requestor, Time time)
{
    MwSelection *s = find_sel(d, selection);
    Window owner = s ? s->owner : None;

    if (MW_TRACE()) {
        const char *__null_terminated _Nullable sn = mw_atom_name(d, selection);
        if (sn && strncmp(sn, "_MOTIF_ATOM_", 12) == 0) {
            const char *__null_terminated _Nullable tn = mw_atom_name(d, target);
            fprintf(stderr, "MW: XConvertSelection %s target=%s owner=0x%lx\n",
                    sn, tn ? tn : "?", (unsigned long)owner);
        }
    }

    if (owner == None || owner == MWD(d)->clip_window) {
        if (owner == None &&
            mw_broker_convert(d, selection, target, property, requestor, time))
            return 1;
        if (mw_clipboard_xconvert(d, selection, target, property, requestor, time))
            return 1;
        sel_post_notify(d, selection, target, requestor, time);
        return 1;
    }
    if (owner != None && mw_dnd_owns_window(d, owner) &&
        mw_dnd_xconvert(d, selection, target, property, requestor, time))
        return 1;
    if (owner != None && mw_xdnd_owns_window(d, owner) &&
        mw_xdnd_xconvert(d, selection, target, property, requestor, time))
        return 1;
    MwWindow *__single owner_win = ((MwWindow *__single)(mw_window(d, owner)));
    if (!owner_win) return 0;
    sel_post_request(d, owner, requestor, selection, target, property, time);
    return 1;
 }

/* ----------------------------------------------------------- cut buffers */

int XStoreBytes(Display *d, _Xconst char *__null_terminated _Nullable bytes,
                int nbytes)
{
    return XStoreBuffer(d, bytes, nbytes, 0);
 }

int XStoreBuffer(Display *d, _Xconst char *__null_terminated _Nullable bytes,
                 int nbytes, int buffer)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (buffer < 0 || buffer > 7) return 0;
    free(dp->cutbuf[buffer]);
    if (nbytes < 0) nbytes = bytes ? (int)strlen(bytes) : 0;
    if (!bytes) nbytes = 0;
    unsigned char *__bidi_indexable buf = malloc((size_t)nbytes + 1);
    if (!buf) { dp->cutbuf_len[buffer] = 0; dp->cutbuf[buffer] = NULL; return 0; }
    if (bytes && nbytes > 0) {
        const char *__bidi_indexable bp = __null_terminated_to_indexable(bytes);
        if (nbytes > 0)
            memcpy(buf, bp, (size_t)nbytes);
    }
    buf[nbytes] = 0;
    dp->cutbuf[buffer] = buf;
    dp->cutbuf_len[buffer] = (size_t)nbytes;
    return 1;
 }

char *_Nullable XFetchBytes(Display *d, int *_Nullable nbytes)
{
    return XFetchBuffer(d, nbytes, 0);
 }

char *_Nullable XFetchBuffer(Display *d, int *_Nullable nbytes, int buffer)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (buffer < 0 || buffer > 7) { if (nbytes) *nbytes = 0; return NULL; }
    unsigned char *src = dp->cutbuf[buffer];
    if (!src) { if (nbytes) *nbytes = 0; return NULL; }
    if (nbytes) *nbytes = (int)dp->cutbuf_len[buffer];
    char *__single _Nullable out = malloc(dp->cutbuf_len[buffer] + 1);
    if (!out) { if (nbytes) *nbytes = 0; return NULL; }
    /* Cut buffers are raw unchecked byte storage with a separate length. */
    size_t n = dp->cutbuf_len[buffer] + 1;
    for (size_t i = 0; i < n; i++)
        *MW_AT(char, out, i) = (char)*MW_AT(const unsigned char, src, i);
    return out;
 }

int XRotateBuffers(Display *d, int rotate)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (rotate == 0) return 1;
    rotate = ((rotate % 8) + 8) % 8;
    unsigned char *_Nullable buf[8];
    size_t len[8];
    for (int i = 0; i < 8; i++) {
        buf[i] = dp->cutbuf[i];
        len[i] = dp->cutbuf_len[i];
    }
    for (int i = 0; i < 8; i++) {
        dp->cutbuf[(i + rotate) % 8] = buf[i];
        dp->cutbuf_len[(i + rotate) % 8] = len[i];
    }
    return 1;
 }
