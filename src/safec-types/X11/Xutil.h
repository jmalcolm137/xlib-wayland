/* Safe C contracts for the parts of Xlib's Xutil called from checked code. */
#ifdef __SAFE_C__
/* The real XSaveContext signature takes _Xconst char* but Xlib stores the
 * pointer and XFindContext returns it as char* (XPointer).  Hide the stock
 * declaration so the checked contract can keep the stored pointer mutable;
 * the symbol and one-pointer ABI are unchanged. */
#define XSaveContext __mw_safe_system_XSaveContext
#include_next <X11/Xutil.h>
#undef XSaveContext
#else
#include_next <X11/Xutil.h>
#endif
#ifdef __SAFE_C__
#pragma clang safe_c types
void XwcFreeStringList(wchar_t **__null_terminated _Nullable list);
int XwcTextListToTextProperty(Display *dpy,
                              wchar_t *_Nullable *__counted_by(count) list,
                              int count, XICCEncodingStyle style,
                              XTextProperty *text_prop_return);
int XwcTextPropertyToTextList(Display *dpy, _Xconst XTextProperty *text_prop,
                              wchar_t **__null_terminated _Nullable *list_return,
                              int *_Nullable count_return);
int XWMGeometry(Display *_Nullable dpy, int screen,
                _Xconst char *__null_terminated _Nullable user_geom,
                _Xconst char *__null_terminated _Nullable def_geom,
                unsigned int bw, XSizeHints *_Nullable hints,
                int *_Nullable x_return, int *_Nullable y_return,
                int *_Nullable width_return, int *_Nullable height_return,
                int *_Nullable gravity_return);
Status XGetWMSizeHints(Display *dpy, Window w, XSizeHints *hints_return,
                       long *_Nullable supplied_return, Atom property);
void XConvertCase(KeySym sym, KeySym *lower, KeySym *upper);
int XLookupString(XKeyEvent *event_struct,
                  char *__counted_by_or_null(bytes_buffer) buffer_return,
                  int bytes_buffer, KeySym *_Nullable keysym_return,
                  XComposeStatus *_Nullable status_in_out);
XImage *_Nullable (XSubImage)(XImage *ximage, int x, int y,
                              unsigned int width, unsigned int height);
XImage *_Nullable XGetSubImage(Display *dpy, Drawable d, int x, int y,
                               unsigned int width, unsigned int height,
                               unsigned long plane_mask, int format,
                               XImage *dest_image, int dest_x, int dest_y);
Status XGetTextProperty(Display *dpy, Window window,
                        XTextProperty *text_prop_return, Atom property);
Status XMatchVisualInfo(Display *dpy, int screen, int depth, int class,
                        XVisualInfo *vinfo_return);
void XSetTextProperty(Display *dpy, Window w, XTextProperty *text_prop,
                      Atom property);
Status XGetWMName(Display *dpy, Window w, XTextProperty *text_prop_return);
Status XGetWMIconName(Display *dpy, Window w, XTextProperty *text_prop_return);
Status XGetWMClientMachine(Display *dpy, Window w, XTextProperty *text_prop_return);
void XSetWMClientMachine(Display *dpy, Window w, XTextProperty *text_prop);
XClassHint *_Nullable XAllocClassHint(void);
XSizeHints *_Nullable XAllocSizeHints(void);
XWMHints *_Nullable XAllocWMHints(void);
Status XGetNormalHints(Display *dpy, Window w, XSizeHints *hints_return);
Status XGetWMNormalHints(Display *dpy, Window w, XSizeHints *hints_return,
                         long *_Nullable supplied_return);
int Xutf8TextListToTextProperty(Display *dpy,
    char *__null_terminated _Nullable *__counted_by(count) list, int count,
    XICCEncodingStyle style, XTextProperty *text_prop_return);
int Xutf8TextPropertyToTextList(Display *dpy, _Xconst XTextProperty *text_prop,
                                char **__null_terminated _Nullable *list_return,
                                int *_Nullable count_return);
int XmbTextListToTextProperty(Display *dpy,
    char *__null_terminated _Nullable *__counted_by(count) list, int count,
    XICCEncodingStyle style, XTextProperty *text_prop_return);
int XmbTextPropertyToTextList(Display *dpy, _Xconst XTextProperty *text_prop,
                              char **__null_terminated _Nullable *list_return,
                              int *_Nullable count_return);
Status XGetClassHint(Display *dpy, Window w, XClassHint *class_hints_return);
int XSetClassHint(Display *dpy, Window w, XClassHint *class_hints);
int XSetWMHints(Display *dpy, Window w, XWMHints *wm_hints);
XWMHints *_Nullable XGetWMHints(Display *dpy, Window w);
void XSetWMSizeHints(Display *dpy, Window w, XSizeHints *hints, Atom property);
Region _Nullable XCreateRegion(void);
int XDestroyRegion(Region _Nullable r);
Bool XEmptyRegion(Region r);
int XClipBox(Region r, XRectangle *rect_return);
int XRectInRegion(Region r, int x, int y, unsigned int width,
                  unsigned int height);
int XUnionRectWithRegion(XRectangle *rectangle, Region src, Region dest);
int XSubtractRegion(Region sra, Region srb, Region dr);
int XUnionRegion(Region srca, Region srcb, Region dr);
int XIntersectRegion(Region srca, Region srcb, Region dr);
int XOffsetRegion(Region r, int dx, int dy);
void XSetWMNormalHints(Display *dpy, Window w, XSizeHints *hints);
void XSetWMName(Display *dpy, Window w, XTextProperty *text_prop);
void XSetWMIconName(Display *dpy, Window w, XTextProperty *text_prop);
void XSetWMProperties(Display *dpy, Window w, XTextProperty *_Nullable window_name,
                      XTextProperty *_Nullable icon_name,
                      char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                      int argc, XSizeHints *_Nullable normal_hints,
                      XWMHints *_Nullable wm_hints,
                      XClassHint *_Nullable class_hints);
void XmbSetWMProperties(Display *d, Window w,
                        _Xconst char *__null_terminated _Nullable window_name,
                        _Xconst char *__null_terminated _Nullable icon_name,
                        char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                        int argc, XSizeHints *normal_hints, XWMHints *wm_hints,
                        XClassHint *class_hints);
void Xutf8SetWMProperties(Display *d, Window w,
                          _Xconst char *__null_terminated _Nullable window_name,
                          _Xconst char *__null_terminated _Nullable icon_name,
                          char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                          int argc, XSizeHints *normal_hints, XWMHints *wm_hints,
                          XClassHint *class_hints);
int XSetStandardProperties(Display *d, Window w,
                           _Xconst char *__null_terminated _Nullable window_name,
                           _Xconst char *__null_terminated _Nullable icon_name,
                           Pixmap icon_pixmap,
                           char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                           int argc, XSizeHints *hints);
XIconSize *_Nullable XAllocIconSize(void);
Status XGetIconSizes(Display *dpy, Window w,
                      XIconSize *_Nullable *size_list_return, int *count_return);
Status XGetRGBColormaps(Display *dpy, Window w,
                        XStandardColormap *_Nullable *stdcmap_return,
                        int *count_return, Atom property);
int XSetIconSizes(Display *dpy, Window w,
                  XIconSize *__counted_by_or_null(count) size_list, int count);
void XSetStandardColormap(Display *dpy, Window w, XStandardColormap *cmap,
                          Atom property);
Status XGetStandardColormap(Display *dpy, Window w, XStandardColormap *cmap,
                            Atom property);
void XSetRGBColormaps(Display *dpy, Window w,
                      XStandardColormap *__counted_by_or_null(count) stdcmaps,
                      int count, Atom property);

XVisualInfo *_Nullable XGetVisualInfo(Display *d, long vinfo_mask,
                                      XVisualInfo *vinfo, int *nitems);
Bool XEqualRegion(Region r1, Region r2);
Bool XPointInRegion(Region r, int x, int y);
int XShrinkRegion(Region r, int dx, int dy);
int XDeleteContext(Display *dpy, XID rid, XContext context);
int XFindContext(Display *dpy, XID rid, XContext context,
                 XPointer *_Nullable data_return);
int XSaveContext(Display *dpy, XID rid, XContext context,
                 char *_Nullable data);
Region _Nullable XPolygonRegion(XPoint *__counted_by(n) points, int n,
                                int fill_rule);
int XSetRegion(Display *dpy, GC gc, Region r);
int XXorRegion(Region sra, Region srb, Region dr);
void XFreeStringList(char **__null_terminated _Nullable list);
Status XStringListToTextProperty(char *__null_terminated _Nullable *__counted_by(count) list,
                                 int count, XTextProperty *text_prop_return);
Status XTextPropertyToStringList(XTextProperty *tp,
                                 char **__null_terminated _Nullable *list_rtrn,
                                 int *count_rtrn);
#endif
