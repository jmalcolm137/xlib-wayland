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

int _XFlush(Display *d) {__unsafe {  mw_render_drain(d); XFlush(d); return 1;  }}
void _XFlushGCCache(Display *d, GC gc) {__unsafe {  (void)d; (void)gc;  }}

static int outbuf_ensure(XDisplayImpl *dp, size_t extra)
{__unsafe { 
    char *__single buffer = dp->buffer;
    char *__single bufptr = dp->bufptr;
    char *__single bufmax = dp->bufmax;
    if (!buffer) return 0;
    if ((size_t)(bufmax - bufptr) >= extra) return 1;
    size_t used = (size_t)(bufptr - buffer);
    size_t last_off = dp->last_req ? (size_t)((char *)dp->last_req - buffer) : 0;
    ptrdiff_t xi2_off = -1;
    if (dp->xi2_req && (char *)dp->xi2_req >= buffer && (char *)dp->xi2_req <= bufmax)
        xi2_off = (char *)dp->xi2_req - buffer;
    /* No single request or Data() append legitimately needs more than this;
     * also keeps used + extra + slack from wrapping. */
    if (extra > MW_OUTBUF_MAX || used > MW_OUTBUF_MAX) return 0;
    size_t ncap = used + extra + (1u << 16);
    char *__single nb = mw_v(realloc(buffer, ncap));
    if (!nb) return 0;
    dp->last_req = ((char *)mw_forge((( (char *__unsafe_indexable)(nb)) + (last_off))));
    dp->buffer = nb;
    dp->bufptr = ((char *)mw_forge((( (char *__unsafe_indexable)(nb)) + (used))));
    dp->bufmax = ((char *)mw_forge((( (char *__unsafe_indexable)(nb)) + (ncap))));
    if (xi2_off >= 0) dp->xi2_req = (unsigned char *)(((char *)mw_forge((( (char *__unsafe_indexable)(nb)) + (xi2_off)))));
    return 1;
 }}

int _XSend(Display *d, _Xconst char *data, long size)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char *__single buffer = dp->buffer;
    if (!buffer) return 1;
    if (data && (char *)data == buffer) {
        /* Flushing the output buffer: dispatch its requests, then reset. */
        mw_render_drain(d);
        return 1;
    }
    if (!data || size <= 0) return 1;
    /* An overflow append (Xlibint.h's Data()): the bytes belong to the request
     * whose header is already in the buffer, so keep the stream contiguous
     * instead of dropping them. */
    if (!outbuf_ensure(dp, (size_t)size)) return 1;
    char *__single bufptr = dp->bufptr;
    mw_memcpy(bufptr, data, (size_t)size);
    dp->bufptr = ((char *)mw_forge((( (char *__unsafe_indexable)(bufptr)) + (size))));
    return 1;
 }}

char *_XGetRequest(Display *d, unsigned char type, size_t len)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    /* The 16-bit length field caps a core request at 256 KiB; a larger (or
     * sub-header) length would be truncated on the wire and desynchronise
     * mw_render_drain's walk of the buffer. */
    if (len < 4 || len > 0xffffu * 4u) return NULL;
    len = (len + 3) & ~(size_t)3;
    char *__single buffer = dp->buffer;        /* Xlib output buffer */
    char *__single bufptr = dp->bufptr;
    char *__single bufmax = dp->bufmax;
    if (!buffer) return NULL;

    if ((size_t)(bufmax - bufptr) < len) {
        /* Flush what is complete, then grow if a single request exceeds the
         * buffer (libXrender builds the whole request, including variable data,
         * inside the reservation). */
        mw_render_drain(d);
        if (!outbuf_ensure(dp, len)) return NULL;
        buffer = dp->buffer;
        bufptr = dp->bufptr;
    }

    dp->request++;
    if (dp->serial < dp->request) dp->serial = dp->request;
    if (bufptr == buffer) dp->buf_first_req = dp->request;

    char *__single req = mw_cstr(bufptr);
    dp->bufptr = ((char *)mw_forge((( (char *__unsafe_indexable)(req)) + (len))));
    dp->last_req = req;
    mw_memset(req, 0, len);
    ((char *__unsafe_indexable)(req))[0] = (char)type;
    unsigned int w = (unsigned int)(len >> 2);
    ((char *__unsafe_indexable)(req))[2] = (char)(w & 0xff);
    ((char *__unsafe_indexable)(req))[3] = (char)((w >> 8) & 0xff);

    /* The caller fills this buffer with the request and _XReply then answers
     * it; remember it so an extension request can be synthesised (xi2.c). */
    mw_xi2_forget_request(d);
    dp->xi2_req = (unsigned char *)req;
    dp->xi2_req_len = (int)len;
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: _XGetRequest type=%d len=%zu\n", type, len);
    return req;
 }}

int _XReply(Display *d, void *rep, int extra, Bool discard)
{__unsafe { 
    (void)extra; (void)discard;
    /* Dispatch the buffered request(s); the last, if it wants a reply, is
     * answered through the unified extension table before returning failure. */
    mw_render_drain(d);
    if (mw_ext_reply(d, rep)) return 1;
    /* A reply is 32 bytes.  Zeroing sizeof(long)*8 (64) instead overwrote the
     * caller's stack whenever it passed the usual `xReply rep;`. */
    if (rep) mw_memset(rep, 0, 32);
    mw_dispatch_errors(d);
    return 0;
 }}

int _XRead(Display *d, char *data, long size)
{__unsafe { 
    if (data && size > 0) {
        if (mw_ext_read(d, data, (size_t)size) < 0)
            mw_memset(data, 0, (size_t)size);
    }
    return (int)size;
 }}

/* As in libX11, len is the number of 32-bit wire bytes; the caller's buffer
 * holds len/4 longs.  Read the packed words into the front of it, then widen
 * from the end backwards so no word is overwritten before it is read. */
int _XRead32(Display *d, long *data, long len)
{__unsafe { 
    if (data && len > 0) {
        size_t n = (size_t)len / 4;
        uint32_t *__single w = ((uint32_t *__single)((uint32_t *)data));
        if (mw_ext_read(d, (char *)data, n * 4) < 0)
            mw_memset(data, 0, n * 4);
        for (size_t i = n; i-- > 0; )
            ((long *__unsafe_indexable)(data))[i] = (long)(int32_t)((uint32_t *__unsafe_indexable)(w))[i];
    }
    return (int)len;
 }}

int _XReadPad(Display *d, char *data, long size)
{__unsafe { 
    if (size <= 0) return 0;
    if (data) {
        if (mw_ext_read(d, data, (size_t)size) < 0)
            mw_memset(data, 0, (size_t)size);
    } else {
        _XEatData(d, (unsigned long)size);
    }
    size_t pad = (4 - ((size_t)size & 3)) & 3;
    if (pad) {
        char sink[4];
        (void)mw_ext_read(d, sink, pad);
    }
    return (int)size;
 }}

void _XEatData(Display *d, unsigned long n)
{__unsafe { 
    char sink[64];
    while (n > 0) {
        size_t chunk = n > sizeof sink ? sizeof sink : (size_t)n;
        if (mw_ext_read(d, sink, chunk) < 0) break;
        n -= chunk;
    }
 }}

void _XEatDataWords(Display *d, unsigned long n)
{__unsafe { 
    _XEatData(d, n * 4UL);
 }}

void _XSetLastRequestRead(Display *d, unsigned long seq)
{__unsafe {  MWD(d)->last_request_read = seq;  }}

char *_XAllocScratch(Display *d, unsigned long nbytes)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp) return NULL;
    if (nbytes > MW_OUTBUF_MAX) return NULL;
    if (nbytes > dp->scratch_length) {
        char *__single nb = mw_v(calloc(1, nbytes + 64));
        if (!nb) return NULL;
        free(dp->scratch_buffer);
        dp->scratch_buffer = nb;
        dp->scratch_length = nbytes + 64;
    } else if (dp->scratch_buffer && nbytes > 0) {
        mw_memset(dp->scratch_buffer, 0, nbytes);
    }
    return dp->scratch_buffer;
 }}

char *_XAllocTemp(Display *d, int nbytes)
{__unsafe { 
    (void)d;
    if (nbytes <= 0) return NULL;
    return calloc(1, (size_t)nbytes);
 }}
void _XFreeTemp(Display *d, char *buf, int nbytes) {__unsafe {  (void)d; (void)nbytes; free(buf);  }}

int _XGetBitsPerPixel(Display *d, int depth)
{__unsafe {  (void)d; return depth <= 8 ? 8 : depth <= 16 ? 16 : 32;  }}

int _XGetScanlinePad(Display *d, int depth)
{__unsafe {  (void)d; (void)depth; return 32;  }}

Visual *_XVIDtoVisual(Display *d, VisualID vid)
{__unsafe { 
    if (vid == MWD(d)->visual.visualid) return &MWD(d)->visual;
    /* libXrender resolves the visual ids in its QueryPictFormats reply through
     * this and then matches the returned Visual* against the one it is asked
     * about, so the depth-32 ARGB visual has to be recognised too. */
    if (vid == MWD(d)->visual32.visualid) return &MWD(d)->visual32;
    return NULL;
 }}

void _XInitImageFuncPtrs(XImage *image) {__unsafe {  (void)image;  }}

int _XReadEvents(Display *d) {__unsafe {  mw_process_events(d, false); return 1;  }}

typedef struct _MwAsyncLink {
    struct _MwAsyncLink *_Unchecked _Nullable next;
} MwAsyncLink;

int _XDeqAsyncHandler(Display *d, void *handler)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp || !handler) return 0;
    MwAsyncLink **__single pp = ((MwAsyncLink **__single)((MwAsyncLink **)&dp->async_handlers));
    while (*pp) {
        if (*pp == (MwAsyncLink *)handler) {
            *pp = (*pp)->next;
            return 1;
        }
        pp = &(*pp)->next;
    }
    return 0;
 }}

/* No wire replies arrive here, so an async error handler never matches one.
 * libglvnd's libGLX imports this (and is linked BIND_NOW). */
Bool _XAsyncErrorHandler(Display *d, void *rep, char *buf, int len,
                         XPointer data)
{__unsafe { 
    (void)d; (void)rep; (void)buf; (void)len; (void)data;
    return False;
 }}
/* Copy a synthesised reply into the caller's buffer, the way Xlib does when it
 * reads one off the wire: the fixed 32-byte reply, then any extra words.  The
 * async handler libXrender registers for QueryVersion calls this and then
 * reads the version fields, so returning without copying left it with garbage
 * (varies run to run) and Xft fell back to a source picture that does not
 * draw. */
char *_XGetAsyncReply(Display *d, char *replbuf, void *rep, char *buf,
                      int len, int extra, Bool discard)
{__unsafe { 
    (void)d; (void)discard;
    if (!replbuf) return NULL;
    if (rep) mw_memcpy(replbuf, rep, 32);
    else     mw_memset(replbuf, 0, 32);
    if (extra > 0) {
        /* Only `len` bytes of buf are real (callers here pass NULL/0); never
         * read past them, and zero what the wire would have supplied. */
        size_t want = (size_t)extra * 4;
        size_t have = (buf && len > 0) ? (size_t)len : 0;
        if (have > want) have = want;
        if (have) mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(replbuf)) + (32)))), buf, have);
        if (have < want) mw_memset(((char *)mw_forge((( (char *__unsafe_indexable)(((char *)mw_forge((( (char *__unsafe_indexable)(replbuf)) + (32)))))) + (have)))), 0, want - have);
    }
    return replbuf;
 }}

/* Xlib's asynchronous-reply machinery, resolved by libXtst and therefore by
 * every program that links it (xdpyinfo among them).  The reference version
 * reads further reply bytes off the wire; there is no wire here, so the bytes
 * the caller already holds in buf are all there are and anything the
 * connection would have supplied reads as zero. */
void _XGetAsyncData(Display *d, char *data, char *buf, int len, int skip,
                    int datalen, int discardtotal)
{__unsafe { 
    (void)d; (void)discardtotal;
    if (!data) return;
    if (!buf) len = 0;
    if (skip < 0) skip = 0;
    if (len < skip) len = skip;
    if (buf) (buf = ((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (skip)))));
    len -= skip;
    int n = (datalen < len) ? datalen : len;
    if (n > 0 && buf) mw_memcpy(data, buf, (size_t)n);
    if (datalen > n) mw_memset(((char *)mw_forge((( (char *__unsafe_indexable)(data)) + (n)))), 0, (size_t)(datalen - n));
 }}

int _XData32(Display *d, void *src, long len)
{__unsafe { 
    /* This build of libXrender calls _XData32 with a byte count (its value
     * lists are gathered into `long` slots, four significant bytes each), to
     * complete a request whose header was reserved by _XGetRequest.  Append
     * the low 32 bits of each value. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    long nvals = len / 4;
    if (!src || nvals <= 0) return 0;
    size_t bytes = (size_t)nvals * 4;
    if (!outbuf_ensure(dp, bytes)) return 0;
    char *__single bufptr = dp->bufptr;
    const long *__single s = ((const long *__single)((const long *)src));
    for (long i = 0; i < nvals; i++) {
        uint32_t v = (uint32_t)((const long *__unsafe_indexable)(s))[i];
        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(bufptr)) + ((size_t)i * 4)))), &v, 4);
    }
    dp->bufptr = ((char *)mw_forge((( (char *__unsafe_indexable)(bufptr)) + (bytes))));
    return 0;
 }}
int _XCopyToArg(void *src, void *dst, unsigned int n) {__unsafe {  (void)src; (void)dst; (void)n; return 0;  }}
unsigned long _XAllocID(Display *d) {__unsafe {  return mw_alloc_id(d);  }}
void _XAllocIDs(Display *d, XID *ids, int count)
{__unsafe {  if (!ids) return; for (int i = 0; i < count; i++) ((XID *__unsafe_indexable)(ids))[i] = mw_alloc_id(d);  }}
void _XProcessWindowAttributes(Display *d, void *v, unsigned long mask, void *attr)
{__unsafe {  (void)d; (void)v; (void)mask; (void)attr;  }}
int _XGetWindowAttributes(Display *d, Window w, void *attr)
{__unsafe {  return XGetWindowAttributes(d, w, (XWindowAttributes *)attr);  }}
Screen *_XScreenOfWindow(Display *d, Window w) {__unsafe {  (void)w; return MWSCR(d);  }}
Bool _XTranslateKeySym(Display *d, KeySym ks, unsigned int mods, char *buf, int *n)
{__unsafe {  (void)d; (void)ks; (void)mods; (void)buf; if (n) *n = 0; return False;  }}
KeySym _XTranslateKey(Display *d, KeyCode kc, unsigned int mods)
{__unsafe {  return mw_keysym_for_state(d, kc, mods);  }}
void _XUpdateGCCache(Display *d, GC gc, unsigned long mask, void *attr)
{__unsafe {  (void)d; (void)gc; (void)mask; (void)attr;  }}
void _XSetClipRectangles(Display *d, GC gc, int x, int y, void *r, int n, int ord)
{__unsafe {  XSetClipRectangles(d, gc, x, y, (XRectangle *)r, n, ord);  }}
int _XSetImage(XImage *src, XImage *dst, int sx, int sy, int dx, int dy,
               int w, int h, Bool flip)
{__unsafe {  (void)src; (void)dst; (void)sx; (void)sy; (void)dx; (void)dy; (void)w; (void)h; (void)flip; return 1;  }}

/* Events you never sent: benign defaults. */
int  _XEventToWire(Display *d, XEvent *re, void *event)
{__unsafe {  (void)d; (void)re; (void)event; return 1;  }}
int  _XWireToEvent(Display *d, XEvent *re, void *event)
{__unsafe {  (void)d; (void)re; (void)event; return 1;  }}
Bool _XIsEventCookie(Display *d, XEvent *ev) {__unsafe {  (void)d; (void)ev; return False;  }}
void _XStoreEventCookie(Display *d, XEvent *ev) {__unsafe {  (void)d; (void)ev;  }}
Bool _XFetchEventCookie(Display *d, void *ge) {__unsafe {  (void)d; (void)ge; return False;  }}
Bool _XCopyEventCookie(Display *d, void *a, void *b) {__unsafe {  (void)d; (void)a; (void)b; return False;  }}
void _XFreeEventCookies(Display *d) {__unsafe {  (void)d;  }}
void _XUnknownWireEvent(Display *d, XEvent *re, void *event) {__unsafe {  (void)d; (void)re; (void)event;  }}
void _XUnknownNativeEvent(Display *d, XEvent *re, void *event) {__unsafe {  (void)d; (void)re; (void)event;  }}
void _XUnknownCopyEventCookie(Display *d, XEvent *a, void *b) {__unsafe {  (void)d; (void)a; (void)b;  }}
Bool _XUnknownWireEventCookie(Display *d, XEvent *a, void *b) {__unsafe {  (void)d; (void)a; (void)b; return False;  }}

/* Error handlers. */
int _XDefaultError(Display *d, XErrorEvent *e) {__unsafe {  (void)d; (void)e; return 0;  }}
int _XDefaultIOError(Display *d) {__unsafe {  (void)d; return 1;  }}
void _XDefaultIOErrorExit(Display *d, void *user) {__unsafe {  (void)d; (void)user;  }}
void _XDefaultWireError(Display *d, XErrorEvent *e, void *rep)
{__unsafe {  (void)d; (void)e; (void)rep;  }}
int _XError(Display *d, void *rep)
{__unsafe { 
    if (!d || !rep) return 0;
    /* Wire xError layout (Xproto.h): [0]=type, [1]=errorCode, [2..3]=seq,
     * [4..7]=resourceID, [8..9]=minorCode, [10]=majorCode. */
    const unsigned char *__single b = ((const unsigned char *__single)((const unsigned char *)rep));
    int code = ((const unsigned char *__unsafe_indexable)(b))[1];
    uint32_t res = 0;
    uint16_t minor = 0;
    mw_memcpy(&res, ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(b)) + (4)))), sizeof res);
    mw_memcpy(&minor, ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(b)) + (8)))), sizeof minor);
    int major = ((const unsigned char *__unsafe_indexable)(b))[10];
    mw_deliver_error(d, code, major, minor, (XID)res, ((const unsigned char *__unsafe_indexable)(b))[0]);
    mw_dispatch_errors(d);
    return 0;
 }}
int _XIOError(Display *d) {__unsafe {  return mw_io_error(d, "io error");  }}

/* Display lifecycle internals. */
void _XFreeDisplayStructure(Display *d) {__unsafe {  (void)d;  }}
void _XGetHostname(char *buf, int len)
{__unsafe { 
    if (buf && len > 0) { gethostname(buf, (size_t)len); ((char *__unsafe_indexable)(buf))[len - 1] = 0; }
 }}

/* --------------------------------------------------- extension hooks */

void *XESetCreateGC(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetCopyGC(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetFreeGC(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetFlushGC(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetCreateFont(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetFreeFont(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetError(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetErrorString(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetEventToWire(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetWireToEvent(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetWireToError(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetBeforeFlush(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetPrintErrorValues(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetCopyEventCookie(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}
void *XESetWireToEventCookie(Display *d, int ext, void *p) {__unsafe {  (void)d; (void)ext; (void)p; return NULL;  }}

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
{__unsafe { 
    atomic_store_explicit(&g_threads_enabled, 1, memory_order_release);
    return 1;
 }}

Status XFreeThreads(void) {__unsafe {  return 1;  }}

void XLockDisplay(Display *d)
{__unsafe { 
    if (!d || !atomic_load_explicit(&g_threads_enabled, memory_order_acquire)) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->display_lock_inited)
        pthread_mutex_lock(&dp->display_lock);
 }}

void XUnlockDisplay(Display *d)
{__unsafe { 
    if (!d || !atomic_load_explicit(&g_threads_enabled, memory_order_acquire)) return;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->display_lock_inited)
        pthread_mutex_unlock(&dp->display_lock);
 }}

/* ------------------------------------------------------- public tail */

int XFree(void *data)
{__unsafe { 
    free(data);
    return 1;
 }}

int XStoreName(Display *d, Window w, _Xconst char *name)
{__unsafe { 
    return XChangeProperty(d, w, XA_WM_NAME, XA_STRING, 8, PropModeReplace,
                           (const unsigned char *)__null_terminated_to_indexable(name),
                           name ? (int)strlen(name) : 0);
 }}

int XInitImage(XImage *image) {__unsafe {  (void)image; return 1;  }}

#pragma GCC visibility pop
