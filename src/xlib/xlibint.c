/* xlibint.c — the internal Xlib ABI that ecosystem libraries depend on.
 *
 * Because we install as libX11.so.6, libraries built against the real Xlib
 * (libXext, libXrender, libXft, libcairo's xlib backend) bind to us and
 * require XlibInt symbols.  We implement them over our own model.  Extensions
 * we do not support (XRender, SHM, XKB, XIM-proto, Xcms, locale converters)
 * will find working-enough stubs; the paths used by this project do not call
 * them, and where we do implement an extension (SHAPE, RandR) we shadow the
 * ecosystem implementation with our own symbols.
 */
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>
#include "xlibint_decls.h"

#include <stdint.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

#pragma GCC visibility push(default)

/* ------------------------------------------------------------ data syms */

int      _Xdebug = 0;
void    *_Nullable _XHeadOfDisplayList = NULL;
int      _Xglobal_lock = 0;
int      _Xi18n_lock = 0;
XErrorHandler   _Nullable _XErrorFunction = NULL;
XIOErrorHandler _Nullable _XIOErrorFunction = NULL;
void   (*_Nullable _XLockMutex_fn)(void *) = NULL;
void   (*_Nullable _XUnlockMutex_fn)(void *) = NULL;
void   *(*_Nullable _XCreateMutex_fn)(void) = NULL;
void   (*_Nullable _XFreeMutex_fn)(void *) = NULL;
unsigned long (*_Nullable _Xthread_self_fn)(void) = NULL;
void   (*_Nullable _XInitDisplayLock_fn)(Display *) = NULL;
int    (*_Nullable _XFreeDisplayLock_fn)(Display *) = NULL;
const char *xlocaledir = "/usr/share/X11/locale";

/* --------------------------------------------------------- display I/O */

#define MW_OUTBUF_MAX ((size_t)256 << 20)

int _XFlush(Display *d) { mw_render_drain(d); XFlush(d); return 1; }
void _XFlushGCCache(Display *d, GC gc) { (void)d; (void)gc; }

/*
 * Xlib's Display ABI exposes the output request buffer as raw pointers with
 * no Safe C bounds (other libraries write into it through Xlibint.h).  Keep
 * the buffer grow/advance arithmetic in these audited helpers; request size
 * validation and dispatch stay checked in the callers.
 */
static char *__bidi_indexable _Nullable outbuf_grow(Display *d,
                                                    XDisplayImpl *dp,
                                                    size_t need)
{
    char *_Unchecked _Nullable buffer = dp->buffer;
    char *_Unchecked _Nullable bufptr = dp->bufptr;
    char *_Unchecked _Nullable bufmax = dp->bufmax;
    if (!buffer) return NULL;
    size_t used = (bufptr && (uintptr_t)bufptr >= (uintptr_t)buffer)
        ? (size_t)((uintptr_t)bufptr - (uintptr_t)buffer) : 0;
    size_t cap = (bufmax && (uintptr_t)bufmax >= (uintptr_t)buffer)
        ? (size_t)((uintptr_t)bufmax - (uintptr_t)buffer) : 0;
    size_t avail = (bufptr && bufmax &&
                    (uintptr_t)bufmax > (uintptr_t)bufptr)
        ? (size_t)((uintptr_t)bufmax - (uintptr_t)bufptr) : 0;
    if (avail >= need && used <= cap) {
        char *__bidi_indexable view = (char *)mw_xlib_bytes_mut(buffer, cap);
        return view + used;
    }
    mw_render_drain(d);
    buffer = dp->buffer;
    bufptr = dp->bufptr;
    bufmax = dp->bufmax;
    if (!buffer || !bufptr) return NULL;
    used = (uintptr_t)bufptr >= (uintptr_t)buffer
        ? (size_t)((uintptr_t)bufptr - (uintptr_t)buffer) : 0;
    size_t last_off = 0;
    if (dp->last_req && (uintptr_t)dp->last_req >= (uintptr_t)buffer)
        last_off = (size_t)((uintptr_t)dp->last_req - (uintptr_t)buffer);
    ptrdiff_t xi2_off = -1;
    if (dp->xi2_req && bufmax &&
        (uintptr_t)dp->xi2_req >= (uintptr_t)buffer &&
        (uintptr_t)dp->xi2_req <= (uintptr_t)bufmax)
        xi2_off = (ptrdiff_t)((uintptr_t)dp->xi2_req - (uintptr_t)buffer);
    if (need > MW_OUTBUF_MAX || used > MW_OUTBUF_MAX) return NULL;
    size_t ncap = used + need + (1u << 16);
    char *__bidi_indexable nb = malloc(ncap);
    if (!nb) return NULL;
    if (used) {
        char *__bidi_indexable old = (char *)mw_xlib_bytes_mut(buffer, used);
        memcpy(nb, old, used);
    }
    free(buffer);
    dp->buffer = nb;
    dp->bufptr = nb + used;
    dp->bufmax = nb + ncap;
    dp->last_req = nb + last_off;
    if (xi2_off >= 0) {
        unsigned char *__bidi_indexable ub = mw_xlib_bytes_mut(nb, ncap);
        _Set(dp->xi2_req, dp->xi2_req_len, ub + (size_t)xi2_off,
             dp->xi2_req_len);
    }
    return nb + used;
}

static int outbuf_append(Display *d, XDisplayImpl *dp,
                         const char *data, size_t size)
{
    char *__bidi_indexable p = outbuf_grow(d, dp, size);
    if (!p) return 0;
    if (data && size > 0) {
        const unsigned char *__bidi_indexable dv =
            mw_xlib_text_bytes((const void *)data, size);
        for (size_t i = 0; i < size; i++) p[i] = (char)dv[i];
    }
    dp->bufptr = p + size;
    return 1;
}

static char *__bidi_indexable _Nullable
outbuf_begin_request(Display *d, XDisplayImpl *dp,
                     unsigned char type, size_t len)
{
    char *__bidi_indexable req = outbuf_grow(d, dp, len);
    if (!req) return NULL;
    dp->bufptr = req + len;
    dp->last_req = req;
    for (size_t i = 0; i < len; i++) req[i] = 0;
    req[0] = (char)type;
    unsigned int w = (unsigned int)(len >> 2);
    req[2] = (char)(w & 0xff);
    req[3] = (char)((w >> 8) & 0xff);
    return req;
}

int _XSend(Display *d, _Xconst char *data, long size)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char *__single buffer = dp->buffer;
    if (!buffer) return 1;
    if (data && data == buffer) {
        /* Flushing the output buffer: dispatch its requests, then reset. */
        mw_render_drain(d);
        return 1;
    }
    if (!data || size <= 0) return 1;
    /* An overflow append (Xlibint.h's Data()): the bytes belong to the request
     * whose header is already in the buffer, so keep the stream contiguous
     * instead of dropping them. */
    (void)outbuf_append(d, dp, data, (size_t)size);
    return 1;
}

char *__sized_by_or_null(len) _Nullable
_XGetRequest(Display *d, unsigned char type, size_t len)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* The 16-bit length field caps a core request at 256 KiB; a larger (or
     * sub-header) length would be truncated on the wire and desynchronise
     * mw_render_drain's walk of the buffer. */
    if (len < 4 || len > 0xffffu * 4u) return NULL;
    size_t rlen = (len + 3) & ~(size_t)3;
    if (!dp->buffer) return NULL;

    char *__bidi_indexable req_buf = outbuf_begin_request(d, dp, type, rlen);
    if (!req_buf) return NULL;
    char *__single req = dp->last_req;
    if (!req) return NULL;

    dp->request++;
    if (dp->serial < dp->request) dp->serial = dp->request;
    if (req == dp->buffer) dp->buf_first_req = dp->request;

    /* The caller fills this buffer with the request and _XReply then answers
     * it; remember it so an extension request can be synthesised (xi2.c). */
    mw_xi2_forget_request(d);
    char *__bidi_indexable view = (char *)mw_xlib_bytes_mut(req, len);
    _Set(dp->xi2_req, dp->xi2_req_len, (unsigned char *)view, (int)rlen);
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: _XGetRequest type=%d len=%zu\n", type, rlen);
    return view;
}

int _XReply(Display *d, void *__sized_by_or_null(32) rep, int extra, Bool discard)
{
    (void)extra; (void)discard;
    /* Dispatch the buffered request(s); the last, if it wants a reply, is
     * answered through the unified extension table before returning failure. */
    mw_render_drain(d);
    if (mw_ext_reply(d, rep)) {
        /* libXi calls _XReply with `extra` words for replies whose fixed struct
         * extends past the 32-byte xReply header (for example the 56-byte
         * xXIQueryPointerReply).  Copy those words from the pending payload
         * into the caller's struct, leaving any further payload (such as the
         * button mask) for the subsequent _XRead. */
        if (rep && extra > 0) {
            size_t extra_bytes = (size_t)extra * 4;
            if (extra_bytes / 4 == (size_t)extra) {
                unsigned char *__bidi_indexable rv =
                    mw_xlib_bytes_mut(rep, 32 + extra_bytes);
                char *__bidi_indexable dst = (char *)(rv + 32);
                if (mw_ext_read(d, (char *)dst, extra_bytes) < 0)
                    memset(dst, 0, extra_bytes);
            }
        }
        return 1;
    }
    /* A reply is 32 bytes.  Zeroing sizeof(long)*8 (64) instead overwrote the
     * caller's stack whenever it passed the usual `xReply rep;`. */
    if (rep) memset(rep, 0, 32);
    mw_dispatch_errors(d);
    return 0;
}

int _XRead(Display *d, char *__sized_by_or_null(size) data, long size)
{
    if (data && size > 0) {
        if (mw_ext_read(d, data, (size_t)size) < 0)
            memset(data, 0, (size_t)size);
    }
    return (int)size;
}

/* As in libX11, len is the number of 32-bit wire bytes; the caller's buffer
 * holds len/4 longs.  Read the packed words into the front of it, then widen
 * from the end backwards so no word is overwritten before it is read. */
int _XRead32(Display *d, long *data, long len)
{
    if (data && len > 0) {
        size_t n = (size_t)len / 4;
        if (mw_ext_read(d, (char *)data, n * 4) < 0)
            memset(data, 0, n * 4);
        unsigned char *__bidi_indexable bv =
            mw_xlib_bytes_mut(data, n * sizeof(long));
        long *__bidi_indexable lv = mw_xlib_long_mut(data, n);
        for (size_t i = n; i-- > 0; ) {
            unsigned char tmp[4];
            for (size_t j = 0; j < sizeof tmp; j++)
                tmp[j] = bv[i * 4 + j];
            uint32_t v;
            memcpy(&v, tmp, sizeof v);
            lv[i] = (long)(int32_t)v;
        }
    }
    return (int)len;
}

int _XReadPad(Display *d, char *__sized_by_or_null(size) data, long size)
{
    if (size <= 0) return 0;
    if (data) {
        if (mw_ext_read(d, data, (size_t)size) < 0)
            memset(data, 0, (size_t)size);
    } else {
        _XEatData(d, (unsigned long)size);
    }
    size_t pad = (4 - ((size_t)size & 3)) & 3;
    if (pad) {
        char sink[4];
        (void)mw_ext_read(d, sink, pad);
    }
    return (int)size;
}

void _XEatData(Display *d, unsigned long n)
{
    char sink[64];
    while (n > 0) {
        size_t chunk = n > sizeof sink ? sizeof sink : (size_t)n;
        if (mw_ext_read(d, sink, chunk) < 0) break;
        n -= chunk;
    }
}

void _XEatDataWords(Display *d, unsigned long n)
{ _XEatData(d, n * 4UL); }

void _XSetLastRequestRead(Display *d, unsigned long seq)
{ MWD(d)->last_request_read = seq; }

char *_Nullable _XAllocScratch(Display *d, unsigned long nbytes)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp) return NULL;
    if (nbytes > MW_OUTBUF_MAX) return NULL;
    if (nbytes > dp->scratch_length) {
        char *__single _Nullable nb = calloc(1, nbytes + 64);
        if (!nb) return NULL;
        free(dp->scratch_buffer);
        dp->scratch_buffer = nb;
        dp->scratch_length = nbytes + 64;
    } else if (dp->scratch_buffer && nbytes > 0) {
        memset(dp->scratch_buffer, 0, nbytes);
    }
    return dp->scratch_buffer;
}

char *_Nullable _XAllocTemp(Display *d, int nbytes)
{
    (void)d;
    if (nbytes <= 0) return NULL;
    return calloc(1, (size_t)nbytes);
}
void _XFreeTemp(Display *d, char *buf, int nbytes) { (void)d; (void)nbytes; free(buf); }

int _XGetBitsPerPixel(Display *d, int depth)
{ (void)d; return depth <= 8 ? 8 : depth <= 16 ? 16 : 32; }

int _XGetScanlinePad(Display *d, int depth)
{ (void)d; (void)depth; return 32; }

Visual *_Nullable _XVIDtoVisual(Display *d, VisualID vid)
{
    if (vid == MWD(d)->visual.visualid) return &MWD(d)->visual;
    /* libXrender resolves the visual ids in its QueryPictFormats reply through
     * this and then matches the returned Visual* against the one it is asked
     * about, so the depth-32 ARGB visual has to be recognised too. */
    if (vid == MWD(d)->visual32.visualid) return &MWD(d)->visual32;
    return NULL;
}

void _XInitImageFuncPtrs(XImage *image) { (void)image; }

int _XReadEvents(Display *d) { mw_process_events(d, false); return 1; }

int _XDeqAsyncHandler(Display *d, MwAsyncHandler *handler)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp || !handler) return 0;
    MwAsyncHandler *__single _Nullable cur = dp->async_handlers;
    MwAsyncHandler *__single _Nullable prev = NULL;
    MwAsyncHandler *__single target = handler;
    while (cur) {
        if (cur == target) {
            if (prev) prev->next = cur->next;
            else dp->async_handlers = cur->next;
            return 1;
        }
        prev = cur;
        cur = cur->next;
    }
    return 0;
}

/* No wire replies arrive here, so an async error handler never matches one.
 * libglvnd's libGLX imports this (and is linked BIND_NOW). */
Bool _XAsyncErrorHandler(Display *d, void *rep, char *buf, int len,
                         XPointer data)
{
    (void)d; (void)rep; (void)buf; (void)len; (void)data;
    return False;
}
/* Copy a synthesised reply into the caller's buffer, the way Xlib does when it
 * reads one off the wire: the fixed 32-byte reply, then any extra words.  The
 * async handler libXrender registers for QueryVersion calls this and then
 * reads the version fields, so returning without copying left it with garbage
 * (varies run to run) and Xft fell back to a source picture that does not
 * draw. */
/* Copies the fixed 32-byte reply prefix plus a caller-selected number of
 * extra words into a buffer whose ABI size is not tied to those parameters. */
char *_Nullable _XGetAsyncReply(Display *d, char *replbuf, void *rep, char *buf,
                      int len, int extra, Bool discard)
{
    (void)d; (void)discard;
    if (!replbuf) return NULL;
    size_t extra_bytes = extra > 0 ? (size_t)extra * 4 : 0;
    if (extra > 0 && extra_bytes / 4 != (size_t)extra) return replbuf;
    size_t total = 32 + extra_bytes;
    char *__bidi_indexable out = (char *)mw_xlib_bytes_mut(replbuf, total);
    if (rep) {
        const unsigned char *__bidi_indexable rv =
            mw_xlib_text_bytes(rep, 32);
        for (size_t i = 0; i < 32; i++) out[i] = (char)rv[i];
    } else {
        for (size_t i = 0; i < 32; i++) out[i] = 0;
    }
    if (extra > 0) {
        size_t want = extra_bytes;
        size_t have = (buf && len > 0) ? (size_t)len : 0;
        if (have > want) have = want;
        const unsigned char *__bidi_indexable bv =
            (buf && len > 0) ? mw_xlib_text_bytes(buf, (size_t)len) : NULL;
        for (size_t i = 0; i < have; i++)
            out[32 + i] = bv ? (char)bv[i] : 0;
        for (size_t i = have; i < want; i++)
            out[32 + i] = 0;
    }
    return replbuf;
}

/* Xlib's asynchronous-reply machinery, resolved by libXtst and therefore by
 * every program that links it (xdpyinfo among them).  The reference version
 * reads further reply bytes off the wire; there is no wire here, so the bytes
 * the caller already holds in buf are all there are and anything the
 * connection would have supplied reads as zero. */
void _XGetAsyncData(Display *d, char *__sized_by_or_null(datalen) data,
                    char *__sized_by_or_null(bufsz) buf, int bufsz, int skip,
                    int datalen, int discardtotal)
{
    (void)d; (void)discardtotal;
    if (!data || datalen <= 0) return;
    if (skip < 0) skip = 0;
    int avail = 0;
    const char *src = NULL;
    if (buf && bufsz > skip) {
        avail = bufsz - skip;
        src = buf + skip;
    }
    int n = (datalen < avail) ? datalen : avail;
    if (n > 0 && src) memcpy(data, src, (size_t)n);
    if (datalen > n) memset(data + n, 0, (size_t)(datalen - n));
}

/* This build of libXrender calls _XData32 with a byte count (its value lists
 * are gathered into `long` slots, four significant bytes each), to complete a
 * request whose header was reserved by _XGetRequest.  Append the low 32 bits
 * of each value; the raw request buffer and untyped source keep this in an
 * audited unsafe block. */
int _XData32(Display *d, void *src, long len)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    long nvals = len / 4;
    if (!src || nvals <= 0) return 0;
    if ((size_t)nvals > SIZE_MAX / 4) return 0;
    size_t bytes = (size_t)nvals * 4;
    char *__bidi_indexable p = outbuf_grow(d, dp, bytes);
    if (!p) return 0;
    const long *__bidi_indexable s = mw_xlib_long_view(src, (size_t)nvals);
    for (long i = 0; i < nvals; i++) {
        uint32_t v = (uint32_t)s[i];
        unsigned char tmp[4];
        memcpy(tmp, &v, sizeof tmp);
        for (size_t j = 0; j < sizeof tmp; j++)
            p[(size_t)i * 4 + j] = (char)tmp[j];
    }
    dp->bufptr = p + bytes;
    return 0;
}

int _XCopyToArg(void *src, void *dst, unsigned int n) { (void)src; (void)dst; (void)n; return 0; }
unsigned long _XAllocID(Display *d) { return mw_alloc_id(d); }
void _XAllocIDs(Display *d, XID *__counted_by_or_null(count) ids, int count)
{ if (!ids) return; for (int i = 0; i < count; i++) ids[i] = mw_alloc_id(d); }
void _XProcessWindowAttributes(Display *d, void *v, unsigned long mask, void *attr)
{ (void)d; (void)v; (void)mask; (void)attr; }
int _XGetWindowAttributes(Display *d, Window w, XWindowAttributes *attr)
{ return XGetWindowAttributes(d, w, attr); }
Screen *_XScreenOfWindow(Display *d, Window w) { (void)w; return MWSCR(d); }
Bool _XTranslateKeySym(Display *d, KeySym ks, unsigned int mods, char *buf, int *n)
{ (void)d; (void)ks; (void)mods; (void)buf; if (n) *n = 0; return False; }
KeySym _XTranslateKey(Display *d, KeyCode kc, unsigned int mods)
{ return mw_keysym_for_state(d, kc, mods); }
void _XUpdateGCCache(Display *d, GC gc, unsigned long mask, void *attr)
{ (void)d; (void)gc; (void)mask; (void)attr; }
void _XSetClipRectangles(Display *d, GC gc, int x, int y, XRectangle *r, int n, int ord)
{ XSetClipRectangles(d, gc, x, y, r, n, ord); }
int _XSetImage(XImage *src, XImage *dst, int sx, int sy, int dx, int dy,
               int w, int h, Bool flip)
{ (void)src; (void)dst; (void)sx; (void)sy; (void)dx; (void)dy; (void)w; (void)h; (void)flip; return 1; }

/* Events you never sent: benign defaults. */
int  _XEventToWire(Display *d, XEvent *re, void *event)
{ (void)d; (void)re; (void)event; return 1; }
int  _XWireToEvent(Display *d, XEvent *re, void *event)
{ (void)d; (void)re; (void)event; return 1; }
Bool _XIsEventCookie(Display *d, XEvent *ev) { (void)d; (void)ev; return False; }
void _XStoreEventCookie(Display *d, XEvent *ev) { (void)d; (void)ev; }
Bool _XFetchEventCookie(Display *d, void *ge) { (void)d; (void)ge; return False; }
Bool _XCopyEventCookie(Display *d, void *a, void *b) { (void)d; (void)a; (void)b; return False; }
void _XFreeEventCookies(Display *d) { (void)d; }
void _XUnknownWireEvent(Display *d, XEvent *re, void *event) { (void)d; (void)re; (void)event; }
void _XUnknownNativeEvent(Display *d, XEvent *re, void *event) { (void)d; (void)re; (void)event; }
void _XUnknownCopyEventCookie(Display *d, XEvent *a, void *b) { (void)d; (void)a; (void)b; }
Bool _XUnknownWireEventCookie(Display *d, XEvent *a, void *b) { (void)d; (void)a; (void)b; return False; }

/* Error handlers. */
int _XDefaultError(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
int _XDefaultIOError(Display *d) { (void)d; return 1; }
void _XDefaultIOErrorExit(Display *d, void *user) { (void)d; (void)user; }
void _XDefaultWireError(Display *d, XErrorEvent *e, void *rep)
{ (void)d; (void)e; (void)rep; }
int _XError(Display *d, const unsigned char *__sized_by_or_null(32) rep)
{
    if (!d || !rep) return 0;
    /* Wire xError layout (Xproto.h): [0]=type, [1]=errorCode, [2..3]=seq,
     * [4..7]=resourceID, [8..9]=minorCode, [10]=majorCode. */
    int code = rep[1];
    uint32_t res = 0;
    uint16_t minor = 0;
    memcpy(&res, rep + 4, sizeof res);
    memcpy(&minor, rep + 8, sizeof minor);
    int major = rep[10];
    mw_deliver_error(d, code, major, minor, (XID)res, rep[0]);
    mw_dispatch_errors(d);
    return 0;
}
int _XIOError(Display *d) { return mw_io_error(d, "io error"); }

/* Display lifecycle internals. */
void _XFreeDisplayStructure(Display *d) { (void)d; }
void _XGetHostname(char *__sized_by_or_null(len) buf, int len)
{ if (buf && len > 0) { gethostname(buf, (size_t)len); buf[len - 1] = 0; } }

/* --------------------------------------------------- extension hooks */

void *_Nullable XESetCreateGC(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetCopyGC(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetFreeGC(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetFlushGC(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetCreateFont(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetFreeFont(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetError(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetErrorString(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetEventToWire(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetWireToEvent(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetWireToError(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetBeforeFlush(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetPrintErrorValues(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetCopyEventCookie(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }
void *_Nullable XESetWireToEventCookie(Display *d, int ext, void *p) { (void)d; (void)ext; (void)p; return NULL; }

/* ------------------------------------------------------- threading
 *
 * Threading contract: XInitThreads() enables the per-display recursive mutex
 * used by XLockDisplay() / XUnlockDisplay(), and global tables (Xrm quarks,
 * RGB colour database, FreeType init, error handlers) are thread-safe.
 * Public Xlib entry points do NOT implicitly acquire display_lock, so
 * multi-threaded callers sharing a Display* must bracket calls with
 * XLockDisplay() / XUnlockDisplay().
 */

static _Atomic int g_threads_enabled;

Status XInitThreads(void)
{
    atomic_store_explicit(&g_threads_enabled, 1, memory_order_release);
    return 1;
}

Status XFreeThreads(void) { return 1; }

void XLockDisplay(Display *d)
{
    if (!d || !atomic_load_explicit(&g_threads_enabled, memory_order_acquire)) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->display_lock_inited)
        pthread_mutex_lock(&dp->display_lock);
}

void XUnlockDisplay(Display *d)
{
    if (!d || !atomic_load_explicit(&g_threads_enabled, memory_order_acquire)) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->display_lock_inited)
        pthread_mutex_unlock(&dp->display_lock);
}

/* ------------------------------------------------------- public tail */

#ifdef __SAFE_C__
/* Safe C's types-file contract declares XFree's parameter const void* so
 * pointer-bearing returned structs can be freed without an escape; the
 * symbol and calling convention are identical to the stock Xlib prototype. */
int XFree(const void *data)
#else
int XFree(void *data)
#endif
{
    free((void *)(uintptr_t)data);
    return 1;
}

int XStoreName(Display *d, Window w, _Xconst char *name)
{
    return XChangeProperty(d, w, XA_WM_NAME, XA_STRING, 8, PropModeReplace,
                           (const unsigned char *)__null_terminated_to_indexable(name),
                           name ? (int)strlen(name) : 0);
}

#pragma GCC visibility pop
