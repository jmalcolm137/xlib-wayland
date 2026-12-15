/* selection.c — selections, cut buffers, and inter-client transfer stubs. */
#include "mw_safe.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void mw_init_selection(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->selections = NULL;
    for (int i = 0; i < 8; i++) { ((unsigned char * *__unsafe_indexable)(dp->cutbuf))[i] = NULL; ((size_t *__unsafe_indexable)(dp->cutbuf_len))[i] = 0; }
 }}

void mw_fini_selection(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwSelection *__single s = ((MwSelection *__single)(dp->selections));
    while (s) { MwSelection *__single n = ((MwSelection *__single)(s->next)); free(s); s = n; }
    dp->selections = NULL;
 }}

static MwSelection *find_sel(Display *d, Atom selection)
{__unsafe { 
    for (MwSelection *__single s = ((MwSelection *__single)(MWD(d)->selections)); s; s = s->next)
        if (s->selection == selection) return s;
    return NULL;
 }}

int XSetSelectionOwner(Display *d, Atom selection, Window owner, Time time)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwSelection *__single s = ((MwSelection *__single)(find_sel(d, selection)));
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
        if (w) {
            XSelectionClearEvent ce;
            mw_memset(&ce, 0, sizeof ce);
            ce.type = SelectionClear; ce.display = d; ce.window = old;
            ce.selection = selection; ce.time = time;
            mw_put_event(d, (XEvent *)&ce);
        }
    }
    return 1;
 }}

/* X resets a selection's owner to None when the owner window is destroyed;
 * the bridges are told as for any ownership change, but no SelectionClear is
 * sent (there is no window left to receive it). */
void mw_selection_owner_destroyed(Display *d, Window w)
{__unsafe { 
    for (MwSelection *__single s = ((MwSelection *__single)(MWD(d)->selections)); s; s = s->next) {
        if (s->owner != w) continue;
        s->owner = None;
        mw_clipboard_owner_changed(d, s->selection, None);
        mw_broker_owner_changed(d, s->selection, None);
        mw_dnd_selection_changed(d, s->selection, None);
        mw_xdnd_selection_changed(d, s->selection, None);
        mw_xfixes_selection_event(d, s->selection, None, mw_now(),
                                  1 /* XFixesSelectionWindowDestroyNotify */);
    }
 }}

Window XGetSelectionOwner(Display *d, Atom selection)
{__unsafe { 
    MwSelection *__single s = ((MwSelection *__single)(find_sel(d, selection)));
    return s ? s->owner : None;
 }}

int XConvertSelection(Display *d, Atom selection, Atom target, Atom property,
                      Window requestor, Time time)
{__unsafe { 
    MwSelection *__single s = ((MwSelection *__single)(find_sel(d, selection)));
    Window owner = s ? s->owner : None;

    if (MW_TRACE()) {
        const char *__single sn = mw_cstr(XGetAtomName(d, selection));
        if (sn && strncmp(sn, "_MOTIF_ATOM_", 12) == 0) {
            const char *__single tn = mw_cstr(XGetAtomName(d, target));
            fprintf(stderr, "MW: XConvertSelection %s target=%s owner=0x%lx\n",
                    sn, tn ? tn : "?", (unsigned long)owner);
            if (tn) XFree((char *)tn);
        }
        if (sn) XFree((char *)sn);
    }

    /* No X client owns it, or the owner is our proxy window standing in for
     * the compositor clipboard: serve the request from the Wayland offer. */
    if (owner == None || owner == MWD(d)->clip_window) {
        /* A shared selection may be owned by another shim process (e.g. the
         * colour server in dtsession); ask its broker for the transfer. */
        if (owner == None &&
            mw_broker_convert(d, selection, target, property, requestor, time))
            return 1;
        if (mw_clipboard_xconvert(d, selection, target, property, requestor, time))
            return 1;   /* SelectionNotify posted once the transfer completes */
        XSelectionEvent se;
        mw_memset(&se, 0, sizeof se);
        se.type = SelectionNotify; se.display = d; se.requestor = requestor;
        se.selection = selection; se.target = target; se.property = None;
        se.time = time;
        mw_put_event(d, (XEvent *)&se);
        return 1;
    }
    /* A Motif drag's icc handle, standing in for a remote initiator: serve the
     * dropped bytes to the drop site. */
    if (owner != None && mw_dnd_owns_window(d, owner) &&
        mw_dnd_xconvert(d, selection, target, property, requestor, time))
        return 1;
    /* Our synthetic XDND source window: the drop site converts XdndSelection. */
    if (owner != None && mw_xdnd_owns_window(d, owner) &&
        mw_xdnd_xconvert(d, selection, target, property, requestor, time))
        return 1;
    MwWindow *__single owner_win = ((MwWindow *__single)(mw_window(d, owner)));
    if (!owner_win) return 0;
    XSelectionRequestEvent re;
    mw_memset(&re, 0, sizeof re);
    re.type = SelectionRequest;
    re.display = d;
    re.owner = owner;
    re.requestor = requestor;
    re.selection = selection;
    re.target = target;
    re.property = property == None ? target : property;
    re.time = time;
    mw_put_event(d, (XEvent *)&re);
    return 1;
 }}

/* ----------------------------------------------------------- cut buffers */

int XStoreBytes(Display *d, _Xconst char *bytes, int nbytes)
{__unsafe {  return XStoreBuffer(d, bytes, nbytes, 0);  }}

int XStoreBuffer(Display *d, _Xconst char *bytes, int nbytes, int buffer)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (buffer < 0 || buffer > 7) return 0;
    free(((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer]);
    if (nbytes < 0) nbytes = bytes ? (int)strlen(bytes) : 0;
    if (!bytes) nbytes = 0;
    ((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer] = malloc((size_t)nbytes + 1);
    if (!((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer]) { ((size_t *__unsafe_indexable)(dp->cutbuf_len))[buffer] = 0; return 0; }
    if (bytes) mw_memcpy(((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer], bytes, nbytes);
    ((unsigned char *__unsafe_indexable)(((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer]))[nbytes] = 0;
    ((size_t *__unsafe_indexable)(dp->cutbuf_len))[buffer] = (size_t)nbytes;
    return 1;
 }}

char *XFetchBytes(Display *d, int *nbytes)
{__unsafe {  return XFetchBuffer(d, nbytes, 0);  }}

char *XFetchBuffer(Display *d, int *nbytes, int buffer)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (buffer < 0 || buffer > 7) { if (nbytes) *nbytes = 0; return NULL; }
    if (!((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer]) { if (nbytes) *nbytes = 0; return NULL; }
    if (nbytes) *nbytes = (int)((size_t *__unsafe_indexable)(dp->cutbuf_len))[buffer];
    char *out = malloc(((size_t *__unsafe_indexable)(dp->cutbuf_len))[buffer] + 1);
    if (!out) { if (nbytes) *nbytes = 0; return NULL; }
    mw_memcpy(out, ((unsigned char * *__unsafe_indexable)(dp->cutbuf))[buffer], ((size_t *__unsafe_indexable)(dp->cutbuf_len))[buffer] + 1);
    return out;
 }}

int XRotateBuffers(Display *d, int rotate)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (rotate == 0) return 1;
    rotate = ((rotate % 8) + 8) % 8;
    unsigned char *buf[8]; size_t len[8];
    for (int i = 0; i < 8; i++) { ((unsigned char * *__unsafe_indexable)(buf))[i] = ((unsigned char * *__unsafe_indexable)(dp->cutbuf))[i]; ((size_t *__unsafe_indexable)(len))[i] = ((size_t *__unsafe_indexable)(dp->cutbuf_len))[i]; }
    for (int i = 0; i < 8; i++) {
        ((unsigned char * *__unsafe_indexable)(dp->cutbuf))[(i + rotate) % 8] = ((unsigned char * *__unsafe_indexable)(buf))[i];
        ((size_t *__unsafe_indexable)(dp->cutbuf_len))[(i + rotate) % 8] = ((size_t *__unsafe_indexable)(len))[i];
    }
    return 1;
 }}
