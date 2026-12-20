/* xlibint_decls.h — prototypes for XlibInt and macro-shadowed ABI entry points
 * that stock <X11/Xlib.h> / <X11/Xutil.h> either omit or define as macros.
 *
 * Included by the translation units that define these symbols so the codebase
 * builds cleanly under -Wmissing-prototypes.
 */
#ifndef MW_XLIBINT_DECLS_H
#define MW_XLIBINT_DECLS_H

#include <stddef.h>
#include <X11/Xlib.h>

#pragma GCC visibility push(default)

/* Display I/O & request buffer (xlibint.c) */
int           _XFlush(Display *d);
void          _XFlushGCCache(Display *d, GC gc);
int           _XSend(Display *d, _Xconst char *data, long size);
char         *__sized_by_or_null(len) _Nullable
_XGetRequest(Display *d, unsigned char type, size_t len);
int           _XReply(Display *d, void *__sized_by_or_null(32) rep, int extra, Bool discard);
int           _XRead(Display *d, char *__sized_by_or_null(size) data, long size);
int           _XRead32(Display *d, long *data, long len);
int           _XReadPad(Display *d, char *__sized_by_or_null(size) data, long size);
void          _XEatData(Display *d, unsigned long n);
void          _XEatDataWords(Display *d, unsigned long n);
void          _XSetLastRequestRead(Display *d, unsigned long seq);
char         *_Nullable _XAllocScratch(Display *d, unsigned long nbytes);
char         *_Nullable _XAllocTemp(Display *d, int nbytes);
void          _XFreeTemp(Display *d, char *buf, int nbytes);
int           _XGetBitsPerPixel(Display *d, int depth);
int           _XGetScanlinePad(Display *d, int depth);
Visual       *_Nullable _XVIDtoVisual(Display *d, VisualID vid);
void          _XInitImageFuncPtrs(XImage *image);
int           _XReadEvents(Display *d);
struct MwAsyncHandler;
int           _XDeqAsyncHandler(Display *d, struct MwAsyncHandler *handler);
Bool          _XAsyncErrorHandler(Display *d, void *rep, char *buf, int len,
                                  XPointer data);
char         *_Nullable _XGetAsyncReply(Display *d, char *replbuf, void *rep, char *buf,
                              int len, int extra, Bool discard);
void          _XGetAsyncData(Display *d, char *__sized_by_or_null(datalen) data,
                             char *__sized_by_or_null(bufsz) buf, int bufsz,
                             int skip, int datalen, int discardtotal);
int           _XData32(Display *d, void *src, long len);
int           _XCopyToArg(void *src, void *dst, unsigned int n);
unsigned long _XAllocID(Display *d);
void          _XAllocIDs(Display *d, XID *__counted_by_or_null(count) ids, int count);
void          _XProcessWindowAttributes(Display *d, void *v,
                                        unsigned long mask, void *attr);
int           _XGetWindowAttributes(Display *d, Window w,
                                    XWindowAttributes *attr);
Screen       *_XScreenOfWindow(Display *d, Window w);
Bool          _XTranslateKeySym(Display *d, KeySym ks, unsigned int mods,
                                char *buf, int *n);
KeySym        _XTranslateKey(Display *d, KeyCode kc, unsigned int mods);
void          _XUpdateGCCache(Display *d, GC gc, unsigned long mask,
                              void *attr);
void          _XSetClipRectangles(Display *d, GC gc, int x, int y,
                                  XRectangle *r, int n, int ord);
int           _XSetImage(XImage *src, XImage *dst, int sx, int sy, int dx,
                         int dy, int w, int h, Bool flip);

/* Wire/cookie event & error hooks (xlibint.c) */
int           _XEventToWire(Display *d, XEvent *re, void *event);
int           _XWireToEvent(Display *d, XEvent *re, void *event);
Bool          _XIsEventCookie(Display *d, XEvent *ev);
void          _XStoreEventCookie(Display *d, XEvent *ev);
Bool          _XFetchEventCookie(Display *d, void *ge);
Bool          _XCopyEventCookie(Display *d, void *a, void *b);
void          _XFreeEventCookies(Display *d);
void          _XUnknownWireEvent(Display *d, XEvent *re, void *event);
void          _XUnknownNativeEvent(Display *d, XEvent *re, void *event);
void          _XUnknownCopyEventCookie(Display *d, XEvent *a, void *b);
Bool          _XUnknownWireEventCookie(Display *d, XEvent *a, void *b);
int           _XDefaultError(Display *d, XErrorEvent *e);
int           _XDefaultIOError(Display *d);
void          _XDefaultIOErrorExit(Display *d, void *user);
void          _XDefaultWireError(Display *d, XErrorEvent *e, void *rep);
int           _XError(Display *d, const unsigned char *__sized_by_or_null(32) rep);
int           _XIOError(Display *d);
void          _XFreeDisplayStructure(Display *d);
void          _XGetHostname(char *__sized_by_or_null(len) buf, int len);

/* Extension hooks (xlibint.c, extension.c) */
void         *_Nullable XESetCreateGC(Display *d, int ext, void *p);
void         *_Nullable XESetCopyGC(Display *d, int ext, void *p);
void         *_Nullable XESetFreeGC(Display *d, int ext, void *p);
void         *_Nullable XESetFlushGC(Display *d, int ext, void *p);
void         *_Nullable XESetCreateFont(Display *d, int ext, void *p);
void         *_Nullable XESetFreeFont(Display *d, int ext, void *p);
void         *_Nullable XESetError(Display *d, int ext, void *p);
void         *_Nullable XESetErrorString(Display *d, int ext, void *p);
void         *_Nullable XESetEventToWire(Display *d, int ext, void *p);
void         *_Nullable XESetWireToEvent(Display *d, int ext, void *p);
void         *_Nullable XESetWireToError(Display *d, int ext, void *p);
void         *_Nullable XESetBeforeFlush(Display *d, int ext, void *p);
void         *_Nullable XESetPrintErrorValues(Display *d, int ext, void *p);
void         *_Nullable XESetCopyEventCookie(Display *d, int ext, void *p);
void         *_Nullable XESetWireToEventCookie(Display *d, int ext, void *p);
int         (*XESetCloseDisplay(Display *d, int extension,
                                int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *);

/* XKB / keymap ABI entry points (keymap.c, xkb.c) */
int           XkbLookupKeySym(Display *d, KeyCode kc, unsigned int state,
                              unsigned int *state_out, KeySym *sym);
int           XkbLookupKeyBinding(Display *d, KeySym ks, unsigned int st,
                                  char *buf, int n, int *nret);
unsigned int  KeySymToUcs4(KeySym keysym);
Bool          XkbTranslateKey(Display *dpy, KeyCode key, unsigned int mods,
                              unsigned int *mods_rtrn, KeySym *keysym_rtrn);

/* Event filter registration (xim.c) */
typedef Bool (*MwXFilterFunc)(Display *, Window, XEvent *, XPointer _Nullable);
void          _XRegisterFilterByMask(Display *d, Window w, unsigned long mask,
                                     MwXFilterFunc func,
                                     XPointer _Nullable data);
void          _XRegisterFilterByType(Display *d, Window w, int start_type,
                                     int end_type, MwXFilterFunc func,
                                     XPointer _Nullable data);
void          _XUnregisterFilter(Display *d, Window w, MwXFilterFunc func,
                                 XPointer _Nullable data);

#pragma GCC visibility pop

#endif /* MW_XLIBINT_DECLS_H */
