/* Safe C contracts for the parts of Xlib called from checked project code. */
#ifdef __SAFE_C__
/* Hide the stock XFree signature so the checked contract below can declare
 * its parameter const void*: XFree never writes through the pointer, and
 * Safe C otherwise rejects freeing structs that contain pointer fields.  The
 * symbol and calling convention are unchanged. */
#define XFree __mw_safe_system_XFree
#define XListFontsWithInfo __mw_safe_system_XListFontsWithInfo
#define XListFonts __mw_safe_system_XListFonts
#define XGetFontPath __mw_safe_system_XGetFontPath
#define XVaNestedList __mw_safe_system_XVaNestedList
#define XVaCreateNestedList __mw_safe_system_XVaCreateNestedList
#define _XIMText __mw_safe_system__XIMText
#define XIMText __mw_safe_system_XIMText
#define _XIMPreeditDrawCallbackStruct __mw_safe_system__XIMPreeditDrawCallbackStruct
#define XIMPreeditDrawCallbackStruct __mw_safe_system_XIMPreeditDrawCallbackStruct
#include_next <X11/Xlib.h>
#undef XFree
#undef XListFontsWithInfo
#undef XListFonts
#undef XGetFontPath
#undef XVaNestedList
#undef XVaCreateNestedList
#undef _XIMText
#undef XIMText
#undef _XIMPreeditDrawCallbackStruct
#undef XIMPreeditDrawCallbackStruct
#pragma clang safe_c types
int XFree(const void *__single _Nullable data);
#ifndef MW_SAFEC_XIMTEXT_DECL
#define MW_SAFEC_XIMTEXT_DECL
/* XIMText's public union holds a char* multi-byte arm and a wchar_t* wide
 * arm of identical representation; the shim consumes only the multi-byte
 * arm.  A one-member wrapper struct preserves the exact size/alignment and
 * `.string.multi_byte` field access without Safe C's untagged-pointer-union
 * restriction.  XIMPreeditDrawCallbackStruct is restated identically so its
 * XIMText* member uses this checked type.  Layout and exported ABI are
 * unchanged for clients compiled against the stock header. */
typedef struct _MwSafeXIMText {
    unsigned short length;
    XIMFeedback *_Nullable feedback;
    Bool encoding_is_wchar;
    struct {
        char *_Nullable multi_byte;
    } string;
} XIMText;
typedef struct _MwSafeXIMPreeditDrawCallbackStruct {
    int caret;
    int chg_first;
    int chg_length;
    XIMText *_Nullable text;
} XIMPreeditDrawCallbackStruct;
#endif
#else
#include_next <X11/Xlib.h>
#endif
#ifdef __SAFE_C__
#pragma clang safe_c types
int XScreenCount(Display *dpy);
char *_Nullable XServerVendor(Display *dpy);
int XProtocolVersion(Display *dpy);
int XProtocolRevision(Display *dpy);
int XDisplayWidth(Display *dpy, int screen);
int XDisplayHeight(Display *dpy, int screen);
Window XRootWindow(Display *dpy, int screen);
VisualID XVisualIDFromVisual(Visual *visual);
Screen *_Nullable XScreenOfDisplay(Display *dpy, int screen);
int XCirculateSubwindows(Display *dpy, Window w, int direction);
int XCirculateSubwindowsDown(Display *dpy, Window w);
int XCirculateSubwindowsUp(Display *dpy, Window w);
int XRaiseWindow(Display *dpy, Window w);
int XLowerWindow(Display *dpy, Window w);
int XConfigureWindow(Display *dpy, Window w, unsigned int value_mask,
                     XWindowChanges *values);
int XRestackWindows(Display *dpy, Window *__counted_by(nwindows) windows,
                    int nwindows);
int XPeekEvent(Display *dpy, XEvent *event_return);
Bool XPeekIfEvent(Display *dpy, XEvent *event_return,
                  Bool (*predicate)(Display *, XEvent *, XPointer),
                  XPointer arg);
Bool XCheckIfEvent(Display *dpy, XEvent *event_return,
                   Bool (*predicate)(Display *, XEvent *, XPointer),
                   XPointer arg);
int XFreeFontNames(char **__null_terminated list);
char **__null_terminated _Nullable XListFontsWithInfo(
    Display *dpy, _Xconst char *__null_terminated pattern, int maxnames,
    int *count_return, XFontStruct *_Nullable *info_return);
Bool XGetFontProperty(XFontStruct *font_struct, Atom atom,
                      unsigned long *value_return);
int XFreeFontInfo(char **__null_terminated _Nullable names,
                  XFontStruct *__counted_by(actual_count) _Nullable free_info,
                  int actual_count);
Status XAllocNamedColor(Display *dpy, Colormap cmap,
                        _Xconst char *__null_terminated color_name,
                        XColor *screen_def_return, XColor *exact_def_return);
int XParseGeometry(_Xconst char *__null_terminated string,
                   int *_Nullable x_return, int *_Nullable y_return,
                   unsigned int *_Nullable width_return,
                   unsigned int *_Nullable height_return);
Status XGetCommand(Display *dpy, Window w,
                   char **__null_terminated _Nullable *argv_return,
                   int *argc_return);
void XFreeStringList(char **__null_terminated _Nullable list);
int XFreeFontPath(char **__null_terminated list);
int XSync(Display *dpy, Bool discard);
unsigned long XBlackPixel(Display *dpy, int screen);
unsigned long XWhitePixel(Display *dpy, int screen);
int XClearWindow(Display *dpy, Window w);
int XFreeExtensionList(char **__null_terminated _Nullable list);
int XChangeProperty(Display *dpy, Window w, Atom property, Atom type,
                    int format, int mode, const unsigned char *data,
                    int nelements);
int XGetWindowProperty(Display *dpy, Window w, Atom property,
                       long long_offset, long long_length, Bool delete,
                       Atom req_type, Atom *actual_type_return,
                       int *actual_format_return,
                       unsigned long *nitems_return,
                       unsigned long *bytes_after_return,
                       unsigned char *_Nullable *prop_return);
int XSetSelectionOwner(Display *dpy, Atom selection, Window owner, Time time);
struct _XrmHashBucketRec;
XIM _Nullable XOpenIM(Display *dpy, struct _XrmHashBucketRec *db,
                      char *res_name, char *res_class);
void XDestroyIC(XIC ic);
Display *_Nullable XDisplayOfIM(XIM im);
char *_Nullable XLocaleOfIM(XIM im);
char *_Nullable XKeysymToString(KeySym ks);
int XTextWidth(XFontStruct *fs,
               _Xconst char *__counted_by_or_null(count) s, int count);
int XTextWidth16(XFontStruct *fs,
                 _Xconst XChar2b *__counted_by_or_null(count) s, int count);
int XDrawText(Display *d, Drawable dr, GC gc, int x, int y,
              XTextItem *__counted_by_or_null(nitems) items, int nitems);
int XDrawText16(Display *d, Drawable dr, GC gc, int x, int y,
                XTextItem16 *__counted_by_or_null(nitems) items, int nitems);
int XDrawString(Display *d, Drawable dr, GC gc, int x, int y,
                _Xconst char *__counted_by_or_null(length) s, int length);
int XDrawImageString(Display *d, Drawable dr, GC gc, int x, int y,
                     _Xconst char *__counted_by_or_null(length) s, int length);
int XDrawString16(Display *d, Drawable dr, GC gc, int x, int y,
                  _Xconst XChar2b *__counted_by_or_null(length) s, int length);
int XDrawImageString16(Display *d, Drawable dr, GC gc, int x, int y,
                       _Xconst XChar2b *__counted_by_or_null(length) s, int length);
XModifierKeymap *_Nullable XGetModifierMapping(Display *dpy);
XModifierKeymap *_Nullable XNewModifiermap(int max_keys_per_mod);
XModifierKeymap *_Nullable XInsertModifiermapEntry(
    XModifierKeymap *_Nullable modmap, KeyCode keycode_entry, int modifier);
XModifierKeymap *_Nullable XDeleteModifiermapEntry(
    XModifierKeymap *_Nullable modmap, KeyCode keycode_entry, int modifier);
int XTextExtents(XFontStruct *fs, _Xconst char *__counted_by_or_null(nchars) s,
                 int nchars, int *dir, int *font_ascent, int *font_descent,
                 XCharStruct *overall);
int XTextExtents16(XFontStruct *fs,
                   _Xconst XChar2b *__counted_by_or_null(nchars) s,
                   int nchars, int *dir, int *font_ascent, int *font_descent,
                   XCharStruct *overall);
int XQueryTextExtents(Display *d, XID font_ID,
                      _Xconst char *__counted_by_or_null(nchars) string,
                      int nchars, int *dir, int *font_ascent,
                      int *font_descent, XCharStruct *overall);
int XQueryTextExtents16(Display *d, XID font_ID,
                        _Xconst XChar2b *__counted_by_or_null(nchars) string,
                        int nchars, int *dir, int *font_ascent,
                        int *font_descent, XCharStruct *overall);
XIM _Nullable XIMOfIC(XIC ic);
char **__null_terminated _Nullable XListFonts(
    Display *dpy, _Xconst char *pattern, int maxnames,
    int *_Nullable count_return);
Status XQueryTree(Display *dpy, Window w, Window *_Nullable root_return,
                  Window *_Nullable parent_return,
                  Window *_Nullable *children_return,
                  unsigned int *_Nullable nchildren_return);
char *_Nullable XGetAtomName(Display *dpy, Atom atom);
Atom *_Nullable XListProperties(Display *dpy, Window w,
                                int *_Nullable num_prop_return);
Status XGetIconName(Display *dpy, Window w, char *_Nullable *icon_name_return);
int XDeleteProperty(Display *dpy, Window w, Atom property);
int XmbLookupString(XIC ic, XKeyEvent *event, char *_Nullable buffer, int nbytes,
                    KeySym *_Nullable keysym, Status *_Nullable status);
int XwcLookupString(XIC ic, XKeyEvent *event,
                    wchar_t *__counted_by_or_null(nchars) _Nullable buffer,
                    int nchars, KeySym *_Nullable keysym,
                    Status *_Nullable status);
int Xutf8LookupString(XIC ic, XKeyEvent *event, char *_Nullable buffer, int nbytes,
                      KeySym *_Nullable keysym, Status *_Nullable status);
int XFreeModifiermap(XModifierKeymap *modifmap);
int XResizeWindow(Display *dpy, Window w, unsigned int width, unsigned int height);
int XChangeGC(Display *dpy, GC _Nullable gc, unsigned long valuemask,
              XGCValues *_Nullable values);
int XAddToExtensionList(XExtData *_Nullable *structure, XExtData *ext_data);
XExtData *_Nullable XFindOnExtensionList(XExtData *_Nullable *structure, int number);
int XReadBitmapFileData(_Xconst char *__null_terminated filename,
                        unsigned int *width, unsigned int *height,
                        unsigned char *_Nullable *data, int *_Nullable x_hot,
                        int *_Nullable y_hot);
Pixmap XCreateBitmapFromData(Display *dpy, Drawable d,
                             _Xconst char *data _Noescape,
                             unsigned int width, unsigned int height);
Pixmap XCreatePixmapFromBitmapData(Display *dpy, Drawable d, char *data _Noescape,
                                   unsigned int width, unsigned int height,
                                   unsigned long foreground,
                                   unsigned long background,
                                   unsigned int depth);
Status XInternAtoms(Display *dpy,
                    char *__null_terminated _Nullable *__counted_by(count) names,
                    int count, Bool only_if_exists,
                    Atom *__counted_by(count) atoms_return);
Status XGetAtomNames(Display *dpy, Atom *__counted_by(count) atoms, int count,
                     char *__null_terminated _Nullable *__counted_by(count) names_return);
int XSetCommand(Display *dpy, Window w,
                char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                int argc);
int XRotateWindowProperties(Display *dpy, Window w,
                            Atom *__counted_by(num_prop) properties,
                            int num_prop, int npositions);
Status XSetWMProtocols(Display *dpy, Window w, Atom *protocols, int count);
Status XGetWMProtocols(Display *dpy, Window w, Atom *_Nullable *protocols_return,
                       int *count_return);
int XSetTransientForHint(Display *dpy, Window w, Window prop_window);
Status XGetTransientForHint(Display *dpy, Window w, Window *prop_window_return);
Status XSetWMColormapWindows(Display *dpy, Window w, Window *colormap_windows,
                             int count);
Status XGetWMColormapWindows(Display *dpy, Window w,
                             Window *_Nullable *windows_return, int *count_return);
Window XGetSelectionOwner(Display *dpy, Atom selection);
char *_Nullable XDisplayName(_Xconst char *__null_terminated _Nullable string);
char *_Nullable XResourceManagerString(Display *dpy);
char *_Nullable XSetLocaleModifiers(_Xconst char *__null_terminated _Nullable mods);
char *_Nullable XScreenResourceString(Screen *screen);
int XInternalConnectionNumbers(Display *dpy,
                               int *_Nullable *_Nullable fd, int *_Nullable n);
int XNextEvent(Display *dpy, XEvent *event_return);
int XConnectionNumber(Display *dpy);
int XWindowEvent(Display *dpy, Window w, long event_mask,
                 XEvent *event_return);
Bool XFilterEvent(XEvent *event, Window w);
int XCheckIfEvent(Display *dpy, XEvent *event_return,
                  Bool (*pred)(Display *, XEvent *, XPointer), XPointer arg);
int XIfEvent(Display *dpy, XEvent *event_return,
             Bool (*pred)(Display *, XEvent *, XPointer), XPointer arg);
int XCheckTypedEvent(Display *dpy, int type, XEvent *event_return);
int XCheckMaskEvent(Display *dpy, long mask, XEvent *event_return);
int XPutBackEvent(Display *dpy, XEvent *event);
int XMoveResizeWindow(Display *dpy, Window w, int x, int y,
                      unsigned int width, unsigned int height);
int XMapSubwindows(Display *dpy, Window w);
int XSetInputFocus(Display *dpy, Window focus, int revert_to, Time time);
int XGetInputFocus(Display *dpy, Window *focus_return, int *revert_to_return);
unsigned long XNextRequest(Display *dpy);
unsigned long XLastKnownRequestProcessed(Display *dpy);
int XPending(Display *dpy);
int XReparentWindow(Display *dpy, Window w, Window parent, int x, int y);
int (*XSetErrorHandler(int (*handler)(Display *, XErrorEvent *)))(Display *, XErrorEvent *);
int (*_Nullable XSynchronize(Display *dpy, Bool on))(Display *);
int (*_Nullable XSetAfterFunction(Display *dpy,
                                  int (*proc)(Display *)))(Display *);

Bool XGetEventData(Display *dpy, XGenericEventCookie *cookie);
void XFreeEventData(Display *dpy, XGenericEventCookie *cookie);

int XSendEvent(Display *dpy, Window w, Bool propagate, long event_mask,
               XEvent *event_send);
int XGetErrorText(Display *dpy, int code, char *buffer, int length);
XFontStruct *_Nullable XLoadQueryFont(Display *dpy,
                                      _Xconst char *__null_terminated _Nullable name);
XFontStruct *_Nullable XQueryFont(Display *dpy, XID font_ID);
int XFontsOfFontSet(XFontSet fs, XFontStruct **_Nullable *font_struct_list,
                    char **_Nullable *font_name_list);
char *_Nullable XBaseFontNameListOfFontSet(XFontSet fs);
XFontSetExtents *_Nullable XExtentsOfFontSet(XFontSet fs);
XFontSet _Nullable XCreateFontSet(Display *display,
    _Xconst char *__null_terminated base_font_name_list,
    char **__null_terminated _Nullable *missing_charset_list,
    int *missing_charset_count,
    char *_Nullable *def_string);
void XFreeFontSet(Display *display, XFontSet font_set);
KeySym *_Nullable XGetKeyboardMapping(Display *dpy, KeyCode first_keycode,
                                      int count, int *_Nullable nkeys);
int XConvertSelection(Display *dpy, Atom selection, Atom target, Atom property,
                      Window requestor, Time time);

int XSetClipRectangles(Display *dpy, GC gc, int clip_x_origin,
                       int clip_y_origin,
                       XRectangle *__counted_by_or_null(n) _Nullable rectangles,
                       int n, int ordering);
int XSetDashes(Display *dpy, GC gc, int dash_offset,
               _Xconst char *__counted_by_or_null(n) dash_list, int n);
int XDrawPoints(Display *dpy, Drawable d, GC gc,
                XPoint *__counted_by_or_null(n) points, int n, int mode);
int XSelectInput(Display *dpy, Window w, long event_mask);
int XUnmapWindow(Display *dpy, Window w);
int XClearArea(Display *dpy, Window w, int x, int y, unsigned int width,
               unsigned int height, Bool exposures);
int XCopyArea(Display *dpy, Drawable src, Drawable dest, GC gc,
              int src_x, int src_y, unsigned int width, unsigned int height,
              int dest_x, int dest_y);
int XCopyPlane(Display *dpy, Drawable src, Drawable dest, GC gc,
               int src_x, int src_y, unsigned int width, unsigned int height,
               int dest_x, int dest_y, unsigned long plane);
int XStoreName(Display *dpy, Window w, _Xconst char *window_name);
int XGetErrorDatabaseText(Display *dpy, _Xconst char *name,
                          _Xconst char *message,
                          _Xconst char *default_string,
                          char *__counted_by_or_null(length) buffer_return,
                          int length);
Bool XTranslateCoordinates(Display *dpy, Window src_w, Window dest_w,
                           int src_x, int src_y, int *dest_x_return,
                           int *dest_y_return, Window *child_return);
int XChangeWindowAttributes(Display *dpy, Window w, unsigned long valuemask,
                            XSetWindowAttributes *attributes);
int XMapWindow(Display *dpy, Window w);
Bool XCheckTypedWindowEvent(Display *dpy, Window w, int type,
                            XEvent *event_return);
int XFillRectangle(Display *dpy, Drawable d, GC gc, int x, int y,
                   unsigned int width, unsigned int height);
int XFreeGC(Display *dpy, GC gc);
int XDestroyWindow(Display *dpy, Window w);
int XSetForeground(Display *dpy, GC gc, unsigned long foreground);
int XSetFunction(Display *dpy, GC gc, int function);
int XDrawLine(Display *dpy, Drawable d, GC gc, int x1, int y1,
              int x2, int y2);
Colormap XCreateColormap(Display *dpy, Window w, Visual *visual, int alloc);
Window XCreateWindow(Display *dpy, Window parent, int x, int y,
                     unsigned int width, unsigned int height,
                     unsigned int border_width, int depth,
                     unsigned int class, Visual *visual,
                     unsigned long valuemask,
                     XSetWindowAttributes *attributes);
Pixmap XCreatePixmap(Display *dpy, Drawable d, unsigned int width,
                     unsigned int height, unsigned int depth);
int XFreePixmap(Display *dpy, Pixmap pixmap);
int XDrawArc(Display *dpy, Drawable d, GC gc, int x, int y,
             unsigned int width, unsigned int height, int angle1, int angle2);
int XFillArc(Display *dpy, Drawable d, GC gc, int x, int y,
             unsigned int width, unsigned int height, int angle1, int angle2);
int XFreeFont(Display *dpy, XFontStruct *font_struct);
int XSetFont(Display *dpy, GC gc, Font font);
int XCopyGC(Display *dpy, GC src, unsigned long mask, GC dest);
Status XGetGCValues(Display *dpy, GC gc, unsigned long mask,
                    XGCValues *values_return);
int XDrawLines(Display *dpy, Drawable d, GC gc,
               XPoint *__counted_by_or_null(n) points, int n, int mode);
int XDrawSegments(Display *dpy, Drawable d, GC gc,
                  XSegment *__counted_by_or_null(n) segments, int n);
int XDrawRectangles(Display *dpy, Drawable d, GC gc,
                    XRectangle *__counted_by_or_null(n) rectangles, int n);
int XFillRectangles(Display *dpy, Drawable d, GC gc,
                    XRectangle *__counted_by_or_null(n) rectangles, int n);
int XDrawArcs(Display *dpy, Drawable d, GC gc,
              XArc *__counted_by_or_null(n) arcs, int n);
int XFillArcs(Display *dpy, Drawable d, GC gc,
              XArc *__counted_by_or_null(n) arcs, int n);
int XFillPolygon(Display *dpy, Drawable d, GC gc,
                 XPoint *__counted_by_or_null(n) points, int n,
                 int shape, int mode);
int XSetClipMask(Display *dpy, GC gc, Pixmap pixmap);
Status XGetGeometry(Display *dpy, Drawable d, Window *root_return,
                    int *x_return, int *y_return,
                    unsigned int *width_return, unsigned int *height_return,
                    unsigned int *border_width_return,
                    unsigned int *depth_return);
XImage *_Nullable XGetImage(Display *dpy, Drawable d, int x, int y,
                            unsigned int width, unsigned int height,
                            unsigned long plane_mask, int format);
int XQueryPointer(Display *dpy, Window w, Window *_Nullable root_return,
                  Window *_Nullable child_return, int *_Nullable root_x_return,
                  int *_Nullable root_y_return, int *_Nullable win_x_return,
                  int *_Nullable win_y_return, unsigned int *_Nullable mask_return);
KeyCode XKeysymToKeycode(Display *dpy, KeySym keysym);
int XGrabPointer(Display *dpy, Window grab_window, Bool owner_events,
                 unsigned int event_mask, int pointer_mode, int keyboard_mode,
                 Window confine_to, Cursor cursor, Time time);
int XUngrabPointer(Display *dpy, Time time);
int XGrabButton(Display *dpy, unsigned int button, unsigned int modifiers,
                Window grab_window, Bool owner_events, unsigned int event_mask,
                int pointer_mode, int keyboard_mode, Window confine_to,
                Cursor cursor);
int XUngrabButton(Display *dpy, unsigned int button, unsigned int modifiers,
                  Window grab_window);
int XGrabKey(Display *dpy, int keycode, unsigned int modifiers,
             Window grab_window, Bool owner_events, int pointer_mode,
             int keyboard_mode);
int XUngrabKey(Display *dpy, int keycode, unsigned int modifiers,
               Window grab_window);
int XGrabKeyboard(Display *dpy, Window w, Bool owner_events, int pointer_mode,
                  int keyboard_mode, Time time);
int XUngrabKeyboard(Display *dpy, Time time);
int XChangeActivePointerGrab(Display *dpy, unsigned int event_mask, Cursor cursor,
                             Time time);
int XWarpPointer(Display *dpy, Window src_w, Window dest_w, int src_x,
                 int src_y, unsigned int src_width, unsigned int src_height,
                 int dest_x, int dest_y);
int XChangePointerControl(Display *dpy, Bool do_accel, Bool do_thresh,
                          int accel_num, int accel_denom, int threshold);
int XGetPointerControl(Display *dpy, int *_Nullable accel_num_return,
                       int *_Nullable accel_denom_return,
                       int *_Nullable threshold_return);
int XGetPointerMapping(Display *dpy,
                       unsigned char *__counted_by_or_null(nmap) map_return,
                       int nmap);
int XSetPointerMapping(Display *dpy,
                       _Xconst unsigned char *__counted_by(nmap) map, int nmap);
Bool XQueryExtension(Display *dpy, const char *__null_terminated name,
                     int *major_opcode_return,
                     int *first_event_return,
                     int *first_error_return);
XImage *_Nullable XCreateImage(Display *_Nullable dpy, Visual *_Nullable visual,
                               unsigned int depth, int format, int offset,
                               char *_Nullable data, unsigned int width,
                               unsigned int height, int bitmap_pad,
                               int bytes_per_line);
int XPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
              int src_x, int src_y, int dest_x, int dest_y,
              unsigned int width, unsigned int height);
char *_Nullable XDisplayString(Display *dpy);
Window XCreateSimpleWindow(Display *dpy, Window parent, int x, int y,
                            unsigned int width, unsigned int height,
                            unsigned int border_width, unsigned long border,
                            unsigned long background);
Window XDefaultRootWindow(Display *dpy);
int XFlush(Display *dpy);
Display *_Nullable XOpenDisplay(_Xconst char *__null_terminated _Nullable display_name);
int XCloseDisplay(Display *dpy);
int XBell(Display *dpy, int percent);
Status XGetWindowAttributes(Display *dpy, Window w,
                           XWindowAttributes *window_attributes_return);
XOM _Nullable XOpenOM(Display *d, struct _XrmHashBucketRec *db,
                      _Xconst char *res_name, _Xconst char *res_class);
Status XCloseOM(XOM om);
Display *_Nullable XDisplayOfOM(XOM om);
char *_Nullable XLocaleOfOM(XOM om);
char *_Nullable XGetOMValues(XOM om, ...);
char *_Nullable XSetOMValues(XOM om, ...);
XOC _Nullable XCreateOC(XOM om, ...);
void XDestroyOC(XOC oc);
XOM _Nullable XOMOfOC(XOC oc);
char *_Nullable XGetOCValues(XOC oc, ...);
char *_Nullable XSetOCValues(XOC oc, ...);
int XmbTextEscapement(XFontSet fs, _Xconst char *__null_terminated s, int n);
int XwcTextEscapement(XFontSet fs,
                      _Xconst wchar_t *__counted_by_or_null(n) s, int n);
int Xutf8TextEscapement(XFontSet fs, _Xconst char *__null_terminated s, int n);
int XmbTextExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                   XRectangle *_Nullable ink, XRectangle *_Nullable logical);
int XwcTextExtents(XFontSet fs,
                   _Xconst wchar_t *__counted_by_or_null(n) s, int n,
                   XRectangle *_Nullable ink, XRectangle *_Nullable logical);
int Xutf8TextExtents(XFontSet fs, _Xconst char *__null_terminated s, int n,
                     XRectangle *_Nullable ink, XRectangle *_Nullable logical);
Status XmbTextPerCharExtents(XFontSet fs, _Xconst char *__null_terminated s,
                             int n,
                             XRectangle *__counted_by_or_null(nink) _Nullable ink,
                             XRectangle *__counted_by_or_null(nink) _Nullable logical,
                             int nink, int *_Nullable num,
                             XRectangle *_Nullable ink_ret,
                             XRectangle *_Nullable logical_ret);
Status XwcTextPerCharExtents(XFontSet fs,
                             _Xconst wchar_t *__counted_by_or_null(n) s,
                             int n,
                             XRectangle *__counted_by_or_null(nink) _Nullable ink,
                             XRectangle *__counted_by_or_null(nink) _Nullable logical,
                             int nink, int *_Nullable num,
                             XRectangle *_Nullable ink_ret,
                             XRectangle *_Nullable logical_ret);
Status Xutf8TextPerCharExtents(XFontSet fs, _Xconst char *__null_terminated s,
                               int n,
                               XRectangle *__counted_by_or_null(nink) _Nullable ink,
                               XRectangle *__counted_by_or_null(nink) _Nullable logical,
                               int nink, int *_Nullable num,
                               XRectangle *_Nullable ink_ret,
                               XRectangle *_Nullable logical_ret);
void XmbDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst char *__null_terminated s, int n);
void XwcDrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                   _Xconst wchar_t *__counted_by_or_null(n) s, int n);
void Xutf8DrawString(Display *d, Drawable dr, XFontSet fs, GC gc, int x, int y,
                     _Xconst char *__null_terminated s, int n);
void XmbDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                        int x, int y, _Xconst char *__null_terminated s, int n);
void XwcDrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                        int x, int y,
                        _Xconst wchar_t *__counted_by_or_null(n) s, int n);
void Xutf8DrawImageString(Display *d, Drawable dr, XFontSet fs, GC gc,
                          int x, int y, _Xconst char *__null_terminated s, int n);
void XmbDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XmbTextItem *__counted_by_or_null(nitems) items, int nitems);
void XwcDrawText(Display *d, Drawable dr, GC gc, int x, int y,
                 XwcTextItem *__counted_by_or_null(nitems) items, int nitems);
void Xutf8DrawText(Display *d, Drawable dr, GC gc, int x, int y,
                   XmbTextItem *__counted_by_or_null(nitems) items, int nitems);
XTimeCoord *_Nullable XGetMotionEvents(Display *dpy, Window w, Time start,
                                        Time stop, int *nevents);
XHostAddress *_Nullable XListHosts(Display *dpy, int *nhosts, Bool *state);
char *_Nullable Xpermalloc(unsigned int size);
char *_Nullable XGetDefault(Display *d, _Xconst char *prog,
                            _Xconst char *__null_terminated name);
Status XFetchName(Display *d, Window w, char *_Nullable *name);
int XSetIconName(Display *dpy, Window w, _Xconst char *__null_terminated icon_name);
Colormap *_Nullable XListInstalledColormaps(Display *d, Window w, int *_Nullable nret);
int XQueryColors(Display *d, Colormap cmap,
                 XColor *__counted_by_or_null(ncolors) defs, int ncolors);
int *_Nullable XListDepths(Display *d, int scr, int *count);
XPixmapFormatValues *_Nullable XListPixmapFormats(Display *d, int *count);
Cursor XCreateFontCursor(Display *dpy, unsigned int shape);
int XFreeCursor(Display *dpy, Cursor cursor);
GC _Nullable XCreateGC(Display *dpy, Drawable d, unsigned long valuemask,
                       XGCValues *values);
int XDefaultScreen(Display *dpy);
void XLockDisplay(Display *dpy);
void XUnlockDisplay(Display *dpy);
Colormap XDefaultColormap(Display *dpy, int screen);
Status XParseColor(Display *dpy, Colormap cmap,
                   _Xconst char *__null_terminated spec,
                   XColor *exact_def_return);

Atom XInternAtom(Display *dpy, _Xconst char *__null_terminated atom_name,
                 Bool only_if_exists);
int XStoreBytes(Display *dpy, _Xconst char *__null_terminated _Nullable bytes,
                int nbytes);
int XStoreBuffer(Display *dpy, _Xconst char *__null_terminated _Nullable bytes,
                 int nbytes, int buffer);
char *_Nullable XFetchBytes(Display *dpy, int *_Nullable nbytes);
char *_Nullable XFetchBuffer(Display *dpy, int *_Nullable nbytes, int buffer);
int XRotateBuffers(Display *dpy, int rotate);
int XFree(const void *__single _Nullable data);
long XMaxRequestSize(Display *dpy);
long XExtendedMaxRequestSize(Display *dpy);
XExtCodes *_Nullable XAddExtension(Display *dpy);
int XDefaultDepth(Display *dpy, int screen);
Window XRootWindowOfScreen(Screen *screen);
int XWidthOfScreen(Screen *screen);
int XHeightOfScreen(Screen *screen);
unsigned long XWhitePixelOfScreen(Screen *screen);
unsigned long XBlackPixelOfScreen(Screen *screen);
int XWriteBitmapFile(Display *dpy, _Xconst char *__null_terminated filename,
                     Pixmap bitmap, unsigned int width, unsigned int height,
                     int x_hot, int y_hot);
Status XReadBitmapFile(Display *dpy, Drawable d,
                       _Xconst char *__null_terminated filename,
                       unsigned int *width_return, unsigned int *height_return,
                       Pixmap *bitmap_return,
                       int *_Nullable x_hot_return, int *_Nullable y_hot_return);
int XAllocColorPlanes(Display *dpy, Colormap cmap, Bool contig,
                      unsigned long *__counted_by(ncolors) pixels,
                      int ncolors, int nreds, int ngreens, int nblues,
                      unsigned long *_Nullable red_mask_return,
                      unsigned long *_Nullable green_mask_return,
                      unsigned long *_Nullable blue_mask_return);
char **__null_terminated _Nullable XGetFontPath(Display *dpy,
                                                 int *_Nullable npaths);
int XSetFontPath(Display *dpy,
                 char *__null_terminated _Nullable *__counted_by(ndirs) directories,
                 int ndirs);
int XAddHosts(Display *dpy, XHostAddress *__counted_by(num_hosts) hosts,
              int num_hosts);
int XRemoveHosts(Display *dpy, XHostAddress *__counted_by(num_hosts) hosts,
                 int num_hosts);
int XAllocColorCells(Display *dpy, Colormap cmap, Bool contig,
                     unsigned long *__counted_by_or_null(nplanes) plane_masks_return,
                     unsigned int nplanes,
                     unsigned long *__counted_by_or_null(npixels) pixels_return,
                     unsigned int npixels);
char *_Nullable XGetIMValues(XIM im, ...);
char *_Nullable XSetIMValues(XIM im, ...);
XIC _Nullable XCreateIC(XIM im, ...);
Status XCloseIM(XIM im);
void XSetICFocus(XIC xic);
char *_Nullable XSetICValues(XIC ic, ...);
char *_Nullable XGetICValues(XIC ic, ...);
char *_Nullable XmbResetIC(XIC ic);
wchar_t *_Nullable XwcResetIC(XIC ic);
char *_Nullable Xutf8ResetIC(XIC ic);
#ifndef MW_SAFEC_XVA_NESTED_DECL
#define MW_SAFEC_XVA_NESTED_DECL
typedef const void *XVaNestedList;
XVaNestedList _Nullable XVaCreateNestedList(int dummy, ...);
#endif
KeySym XStringToKeysym(_Xconst char *__null_terminated s);
int (*_Nullable XESetCloseDisplay(Display *dpy, int extension,
    int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *);
#endif
