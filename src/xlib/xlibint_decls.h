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
char         *_XGetRequest(Display *d, unsigned char type, size_t len);
int           _XReply(Display *d, void *rep, int extra, Bool discard);
int           _XRead(Display *d, char *data, long size);
int           _XRead32(Display *d, long *data, long len);
int           _XReadPad(Display *d, char *data, long size);
void          _XEatData(Display *d, unsigned long n);
void          _XEatDataWords(Display *d, unsigned long n);
void          _XSetLastRequestRead(Display *d, unsigned long seq);
char         *_XAllocScratch(Display *d, unsigned long nbytes);
char         *_XAllocTemp(Display *d, int nbytes);
void          _XFreeTemp(Display *d, char *buf, int nbytes);
int           _XGetBitsPerPixel(Display *d, int depth);
int           _XGetScanlinePad(Display *d, int depth);
Visual       *_XVIDtoVisual(Display *d, VisualID vid);
void          _XInitImageFuncPtrs(XImage *image);
int           _XReadEvents(Display *d);
int           _XDeqAsyncHandler(Display *d, void *handler);
Bool          _XAsyncErrorHandler(Display *d, void *rep, char *buf, int len,
                                  XPointer data);
char         *_XGetAsyncReply(Display *d, char *replbuf, void *rep, char *buf,
                              int len, int extra, Bool discard);
void          _XGetAsyncData(Display *d, char *data, char *buf, int len,
                             int skip, int datalen, int discardtotal);
int           _XData32(Display *d, void *src, long len);
int           _XCopyToArg(void *src, void *dst, unsigned int n);
unsigned long _XAllocID(Display *d);
void          _XAllocIDs(Display *d, XID *ids, int count);
void          _XProcessWindowAttributes(Display *d, void *v,
                                        unsigned long mask, void *attr);
int           _XGetWindowAttributes(Display *d, Window w, void *attr);
Screen       *_XScreenOfWindow(Display *d, Window w);
Bool          _XTranslateKeySym(Display *d, KeySym ks, unsigned int mods,
                                char *buf, int *n);
KeySym        _XTranslateKey(Display *d, KeyCode kc, unsigned int mods);
void          _XUpdateGCCache(Display *d, GC gc, unsigned long mask,
                              void *attr);
void          _XSetClipRectangles(Display *d, GC gc, int x, int y, void *r,
                                  int n, int ord);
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
int           _XError(Display *d, void *rep);
int           _XIOError(Display *d);
void          _XFreeDisplayStructure(Display *d);
void          _XGetHostname(char *buf, int len);

/* Extension hooks (xlibint.c, extension.c) */
void         *XESetCreateGC(Display *d, int ext, void *p);
void         *XESetCopyGC(Display *d, int ext, void *p);
void         *XESetFreeGC(Display *d, int ext, void *p);
void         *XESetFlushGC(Display *d, int ext, void *p);
void         *XESetCreateFont(Display *d, int ext, void *p);
void         *XESetFreeFont(Display *d, int ext, void *p);
void         *XESetError(Display *d, int ext, void *p);
void         *XESetErrorString(Display *d, int ext, void *p);
void         *XESetEventToWire(Display *d, int ext, void *p);
void         *XESetWireToEvent(Display *d, int ext, void *p);
void         *XESetWireToError(Display *d, int ext, void *p);
void         *XESetBeforeFlush(Display *d, int ext, void *p);
void         *XESetPrintErrorValues(Display *d, int ext, void *p);
void         *XESetCopyEventCookie(Display *d, int ext, void *p);
void         *XESetWireToEventCookie(Display *d, int ext, void *p);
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
typedef Bool (*MwXFilterFunc)(Display *, Window, XEvent *, XPointer);
void          _XRegisterFilterByMask(Display *d, Window w, unsigned long mask,
                                     MwXFilterFunc func, XPointer data);
void          _XRegisterFilterByType(Display *d, Window w, int start_type,
                                     int end_type, MwXFilterFunc func,
                                     XPointer data);
void          _XUnregisterFilter(Display *d, Window w, MwXFilterFunc func,
                                 XPointer data);

#pragma GCC visibility pop

#endif /* MW_XLIBINT_DECLS_H */
