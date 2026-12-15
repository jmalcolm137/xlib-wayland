/* xshape.c — per-window SHAPE state, tracked locally for bounding/clip.  The
 * XShape* API itself is in libXext (src/xext/xext.c), which calls these. */
#include "mw_safe.h"
#include "internal.h"
#include "mw_ext.h"

#pragma GCC visibility push(default)
#include <X11/extensions/shape.h>
#pragma GCC visibility pop
#include <stdlib.h>
#include <string.h>

void mw_shape_init(Display *d) {__unsafe {  (void)d;  }}

void mw_shape_combine_rectangles(Display *d, Window dest, int kind, int x_off,
                             int y_off, XRectangle *rects, int n_rects,
                             int op, int ordering)
{__unsafe { 
    (void)ordering;
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dest)));
    if (!w) return;
    if (kind != ShapeBounding && kind != ShapeClip) return;
    if (!w->has_shape) {
        pixman_region32_init_rect(&w->shape, 0, 0, (unsigned)w->w, (unsigned)w->h);
        w->has_shape = true;
    }
    pixman_region32_t add;
    pixman_region32_init(&add);
    for (int i = 0; i < n_rects; i++)
        pixman_region32_union_rect(&add, &add, ((XRectangle *__unsafe_indexable)(rects))[i].x + x_off,
                                   ((XRectangle *__unsafe_indexable)(rects))[i].y + y_off, ((XRectangle *__unsafe_indexable)(rects))[i].width,
                                   ((XRectangle *__unsafe_indexable)(rects))[i].height);
    switch (op) {
    case ShapeSet:      pixman_region32_copy(&w->shape, &add); break;
    case ShapeUnion:    pixman_region32_union(&w->shape, &w->shape, &add); break;
    case ShapeIntersect:pixman_region32_intersect(&w->shape, &w->shape, &add); break;
    case ShapeSubtract: pixman_region32_subtract(&w->shape, &w->shape, &add); break;
    case ShapeInvert: {
        pixman_region32_t inv;
        pixman_region32_init(&inv);
        pixman_region32_subtract(&inv, &add, &w->shape);
        pixman_region32_copy(&w->shape, &inv);
        pixman_region32_fini(&inv);
        break;
    }
    default: break;
    }
    pixman_region32_fini(&add);
    mw_window_damage(w);
 }}

void mw_shape_combine_mask(Display *d, Window dest, int kind, int x_off, int y_off,
                       Pixmap src, int op)
{__unsafe { 
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dest)));
    if (!w) return;
    if (kind != ShapeBounding && kind != ShapeClip) return;
    if (src == None) {
        if (kind == ShapeBounding) {
            if (w->has_shape) pixman_region32_fini(&w->shape);
            w->has_shape = false;
            mw_window_damage(w);
        }
        return;
    }
    mw_render_drain(d);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, src)));
    if (!pm || !pm->surface) return;
    mw_surface_flush(pm->surface);
    int pw = mw_surface_width(pm->surface);
    int ph = mw_surface_height(pm->surface);
    const uint32_t *__single px = ((const uint32_t *__single)((const uint32_t *)mw_surface_data(pm->surface)));
    int stride = mw_surface_stride(pm->surface) / 4;
    if (!px || pw <= 0 || ph <= 0 || stride <= 0) return;

    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    size_t nrects = 0, cap = 0;
    for (int y = 0; y < ph; y++) {
        const uint32_t *row = ((const uint32_t *)mw_forge((( (const uint32_t *__unsafe_indexable)(px)) + ((size_t)y * (size_t)stride))));
        int x = 0;
        while (x < pw) {
            if (((const uint32_t *__unsafe_indexable)(row))[x] & 1u) {
                int x0 = x;
                while (x < pw && (((const uint32_t *__unsafe_indexable)(row))[x] & 1u)) x++;
                if (!MW_GROW(rects, cap, nrects + 1)) {
                    free(rects);
                    return;
                }
                ((XRectangle *__unsafe_indexable)(rects))[nrects].x = (short)x0;
                ((XRectangle *__unsafe_indexable)(rects))[nrects].y = (short)y;
                ((XRectangle *__unsafe_indexable)(rects))[nrects].width = (unsigned short)(x - x0);
                ((XRectangle *__unsafe_indexable)(rects))[nrects].height = 1;
                nrects++;
            } else {
                x++;
            }
        }
    }
    mw_shape_combine_rectangles(d, dest, kind, x_off, y_off,
                                rects, (int)nrects, op, YXBanded);
    free(rects);
 }}

void mw_shape_combine_shape(Display *d, Window dest, int kind, int x_off, int y_off,
                        Window src, int src_kind, int op)
{__unsafe { 
    (void)src_kind;
    MwWindow *__single s = ((MwWindow *__single)(mw_window(d, src)));
    if (s && s->has_shape) {
        int n = 0;
        pixman_box32_t *__single boxes = ((pixman_box32_t *__single)(pixman_region32_rectangles(&s->shape, &n)));
        XRectangle *__single rects = ((XRectangle *__single)(n > 0 ? malloc((size_t)n * sizeof *rects) : NULL));
        if (n > 0 && !rects) return;
        for (int i = 0; i < n; i++) {
            ((XRectangle *__unsafe_indexable)(rects))[i].x = (short)((pixman_box32_t *__unsafe_indexable)(boxes))[i].x1;
            ((XRectangle *__unsafe_indexable)(rects))[i].y = (short)((pixman_box32_t *__unsafe_indexable)(boxes))[i].y1;
            ((XRectangle *__unsafe_indexable)(rects))[i].width = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(boxes))[i].x2 - ((pixman_box32_t *__unsafe_indexable)(boxes))[i].x1);
            ((XRectangle *__unsafe_indexable)(rects))[i].height = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(boxes))[i].y2 - ((pixman_box32_t *__unsafe_indexable)(boxes))[i].y1);
        }
        mw_shape_combine_rectangles(d, dest, kind, x_off, y_off, rects, n, op, YXBanded);
        free(rects);
        return;
    }
    XRectangle box = { (short)x_off, (short)y_off,
                       (unsigned short)(s ? s->w : 0), (unsigned short)(s ? s->h : 0) };
    mw_shape_combine_rectangles(d, dest, kind, 0, 0, &box, 1, op, 0);
 }}

void mw_shape_offset_shape(Display *d, Window dest, int kind, int x_off, int y_off)
{__unsafe { 
    (void)kind;
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dest)));
    if (w && w->has_shape) {
        pixman_region32_translate(&w->shape, x_off, y_off);
        mw_window_damage(w);
    }
 }}

Status mw_shape_query_extents(Display *d, Window w, Bool *bounding_shaped,
                          int *xbs, int *ybs, unsigned int *wbs,
                          unsigned int *hbs, Bool *clip_shaped,
                          int *xcs, int *ycs, unsigned int *wcs,
                          unsigned int *hcs)
{__unsafe { 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 0;
    if (bounding_shaped) *bounding_shaped = win->has_shape;
    if (win->has_shape) {
        pixman_box32_t *__single e = ((pixman_box32_t *__single)(pixman_region32_extents(&win->shape)));
        if (xbs) *xbs = e->x1;
        if (ybs) *ybs = e->y1;
        if (wbs) *wbs = (unsigned int)(e->x2 - e->x1);
        if (hbs) *hbs = (unsigned int)(e->y2 - e->y1);
    } else {
        if (xbs) *xbs = 0;
        if (ybs) *ybs = 0;
        if (wbs) *wbs = (unsigned int)win->w;
        if (hbs) *hbs = (unsigned int)win->h;
    }
    if (clip_shaped) *clip_shaped = False;
    if (xcs) *xcs = 0;
    if (ycs) *ycs = 0;
    if (wcs) *wcs = (unsigned int)win->w;
    if (hcs) *hcs = (unsigned int)win->h;
    return 1;
 }}

XRectangle *mw_shape_get_rectangles(Display *d, Window w, int kind, int *count,
                                int *ordering)
{__unsafe { 
    (void)kind;
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (count) *count = 0;
    if (ordering) *ordering = 0;
    if (!win) return NULL;
    /* A copy, not a struct assignment: the fini below would otherwise free
     * the window's live shape. */
    pixman_region32_t reg;
    if (win->has_shape) { pixman_region32_init(&reg); pixman_region32_copy(&reg, &win->shape); }
    else pixman_region32_init_rect(&reg, 0, 0, (unsigned)win->w, (unsigned)win->h);
    int n = 0;
    pixman_box32_t *__single boxes = ((pixman_box32_t *__single)(pixman_region32_rectangles(&reg, &n)));
    XRectangle *__single out = ((XRectangle *__single)(n ? malloc(sizeof(XRectangle) * n) : NULL));
    if (n && !out) n = 0;
    for (int i = 0; i < n; i++) {
        ((XRectangle *__unsafe_indexable)(out))[i].x = (short)((pixman_box32_t *__unsafe_indexable)(boxes))[i].x1;
        ((XRectangle *__unsafe_indexable)(out))[i].y = (short)((pixman_box32_t *__unsafe_indexable)(boxes))[i].y1;
        ((XRectangle *__unsafe_indexable)(out))[i].width = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(boxes))[i].x2 - ((pixman_box32_t *__unsafe_indexable)(boxes))[i].x1);
        ((XRectangle *__unsafe_indexable)(out))[i].height = (unsigned short)(((pixman_box32_t *__unsafe_indexable)(boxes))[i].y2 - ((pixman_box32_t *__unsafe_indexable)(boxes))[i].y1);
    }
    if (count) *count = n;
    pixman_region32_fini(&reg);
    return out;
 }}
