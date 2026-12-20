/* mw_ext.h — private bridge interface between libX11.so.6 and the sibling
 * extension facades (libXfixes, libXdamage, libXcursor, libXext, libXinerama).
 *
 * Every function declared here is exported through src/xlib/libX11.map and
 * checked against the implementation in libX11, eliminating ad-hoc local
 * `extern` declarations in the facade libraries.
 */
#ifndef MW_EXT_H
#define MW_EXT_H

#include <stdint.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "mw_safe.h"

#ifndef MW_EXPORT
#define MW_EXPORT __attribute__((visibility("default")))
#endif

/* Extension event and error base numbers (shared by extension.c and facades). */
#define MW_XFIXES_EVENT_BASE  92
#define MW_XFIXES_ERROR_BASE  128
#define MW_XDAMAGE_EVENT_BASE 94
#define MW_XDAMAGE_ERROR_BASE 155
#define MW_XSHM_EVENT_BASE    95
#define MW_XSYNC_EVENT_BASE   96
#define MW_XSYNC_ERROR_BASE   156

/* Time / event queue / region bridge */
MW_EXPORT Time mw_now(void);
MW_EXPORT void mw_queue_event(Display *d, XEvent *ev);
MW_EXPORT int  mw_region_rectangles(Region r, XRectangle *_Nullable *out);

/* Xcursor bridge */
MW_EXPORT Cursor      mw_cursor_load_named(Display *d, const char *name);
MW_EXPORT Cursor      mw_cursor_load_shape(Display *d, unsigned int shape);
MW_EXPORT Cursor      mw_cursor_from_image(Display *d, int w, int h,
                                           int xhot, int yhot,
                                           const uint32_t *pixels);
MW_EXPORT char *__null_terminated _Nullable mw_cursor_theme_peek(Display *d);
MW_EXPORT int         mw_cursor_size_get(Display *d);
MW_EXPORT void        mw_cursor_theme_set(Display *d, const char *__null_terminated _Nullable theme);
MW_EXPORT void        mw_cursor_size_set(Display *d, int size);

/* XFIXES / SYNC bridge */
MW_EXPORT Bool          mw_xfixes_query(int *event_base, int *error_base);
MW_EXPORT void          mw_xfixes_select_input(Display *d, Window w,
                                               Atom selection,
                                               unsigned long mask);
MW_EXPORT unsigned long mw_xfixes_new_region(Display *d,
                                               XRectangle *__counted_by_or_null(n) _Nullable rects,
                                               int n);
MW_EXPORT void          mw_xfixes_free_region(Display *d, unsigned long region);
MW_EXPORT Region _Nullable mw_xfixes_region(Display *d, unsigned long region);
MW_EXPORT void          mw_xfixes_change_cursor(Display *d, Cursor image,
                                                Cursor target);
MW_EXPORT void          mw_xfixes_change_cursor_by_name(Display *d, Cursor image,
                                                        Atom name);
MW_EXPORT Atom          mw_xfixes_cursor_name(Display *d, Cursor cursor);
MW_EXPORT void          mw_xfixes_set_cursor_name(Display *d, Cursor cursor,
                                                  Atom name);
MW_EXPORT void          mw_xfixes_hide_cursor(Display *d, Bool hide);
MW_EXPORT uint32_t *_Nullable mw_xfixes_cursor_pixels(Display *d, int *w,
                                                      int *h, int *xhot,
                                                      int *yhot,
                                                      unsigned long *serial,
                                                      Atom *name);
MW_EXPORT void          mw_xfixes_set_window_shape(Display *d, Window win,
                                                   int kind, int x_off,
                                                   int y_off, Region _Nullable region);
MW_EXPORT void          mw_xfixes_set_picture_clip(Display *d,
                                                   unsigned long picture,
                                                   int x_origin, int y_origin,
                                                   Region _Nullable region);
MW_EXPORT int           mw_xfixes_picture_clip(Display *d, unsigned long picture,
                                               Region out);
MW_EXPORT Pixmap        mw_xfixes_gc_clip(GC gc, Region out);
MW_EXPORT void          mw_xfixes_set_disconnect_mode(Display *d, int mode);
MW_EXPORT int           mw_xfixes_disconnect_mode(Display *d);
MW_EXPORT unsigned long mw_xsync_new_counter(Display *d);

/* DAMAGE bridge */
MW_EXPORT int           mw_xdamage_eventbase(void);
MW_EXPORT int           mw_xdamage_errorbase(void);
MW_EXPORT unsigned long mw_xdamage_new(Display *d, Drawable drawable, int level);
MW_EXPORT void          mw_xdamage_free(Display *d, unsigned long id);
MW_EXPORT void          mw_xdamage_subtract(Display *d, unsigned long damage,
                                            unsigned long repair,
                                            unsigned long parts);
MW_EXPORT void          mw_xdamage_add(Display *d, Drawable drawable,
                                       unsigned long region);

/* SHAPE bridge (libXext's XShape* API; same arguments as the X calls) */
MW_EXPORT void        mw_shape_combine_rectangles(Display *d, Window dest, int kind,
                                                  int x_off, int y_off,
                                                  XRectangle *__counted_by(n_rects) _Nullable rects,
                                                  int n_rects, int op, int ordering);
MW_EXPORT void        mw_shape_combine_mask(Display *d, Window dest, int kind,
                                            int x_off, int y_off, Pixmap src, int op);
MW_EXPORT void        mw_shape_combine_shape(Display *d, Window dest, int kind,
                                             int x_off, int y_off, Window src,
                                             int src_kind, int op);
MW_EXPORT void        mw_shape_offset_shape(Display *d, Window dest, int kind,
                                            int x_off, int y_off);
MW_EXPORT void        mw_shape_select_input(Display *d, Window w,
                                            unsigned long mask);
MW_EXPORT unsigned long mw_shape_input_selected(Display *d, Window w);
MW_EXPORT Status      mw_shape_query_extents(Display *d, Window w, Bool *bounding_shaped,
                                             int *xbs, int *ybs, unsigned int *wbs,
                                             unsigned int *hbs, Bool *clip_shaped,
                                             int *xcs, int *ycs, unsigned int *wcs,
                                             unsigned int *hcs);
MW_EXPORT XRectangle *__counted_by(*count) _Nullable
mw_shape_get_rectangles(Display *d, Window w, int kind,
                        int *count, int *ordering);

/* Xinerama / RandR output bridge */
MW_EXPORT int  mw_xinerama_count(Display *d);
MW_EXPORT void mw_xinerama_screen(Display *d, int i,
                                  int *_Nullable x, int *_Nullable y,
                                  int *_Nullable w, int *_Nullable h);
MW_EXPORT void mw_output_metrics(Display *d, int *_Nullable w, int *_Nullable h,
                                 int *_Nullable mm_w, int *_Nullable mm_h,
                                 int *_Nullable refresh_mhz,
                                 char *__single _Nullable *_Nullable mode_name_buf,
                                 size_t *_Nullable mode_name_sz);
MW_EXPORT void mw_output_set_size(Display *d, int w, int h);

#endif /* MW_EXT_H */
