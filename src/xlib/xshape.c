/* xshape.c — per-window SHAPE state, tracked locally for bounding/clip.  The
 * XShape* API itself is in libXext (src/xext/xext.c), which calls these. */
#include "mw_safe.h"
#include "mw_event.h"
#include "internal.h"
#include "mw_ext.h"

#pragma GCC visibility push(default)
#include <X11/extensions/shape.h>
#pragma GCC visibility pop
#include <stdlib.h>
#include <string.h>

void mw_shape_init(Display *d) { (void)d; }


static void shape_notify(Display *d, MwWindow *w, int kind)
{
    if (!d || !w || !(w->shape_input_mask & 1UL)) return;
    XShapeEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.type = 64 + ShapeNotify;
    ev.display = d;
    ev.window = w->id;
    ev.kind = kind;
    bool *__single has = kind == ShapeInput ? &w->has_input_shape : &w->has_shape;
    pixman_region32_t *reg = kind == ShapeInput ? &w->input_shape : &w->shape;
    if (*has) {
        const pixman_box32_t *e = pixman_region32_extents(reg);
        ev.x = (int)e->x1;
        ev.y = (int)e->y1;
        ev.width = (int)(e->x2 - e->x1);
        ev.height = (int)(e->y2 - e->y1);
        ev.shaped = True;
    } else {
        ev.x = 0;
        ev.y = 0;
        ev.width = w->w;
        ev.height = w->h;
        ev.shaped = False;
    }
    ev.time = mw_now();
    mw_queue_event(d, mw_event_from_member(&ev));
}

void mw_shape_combine_rectangles(Display *d, Window dest, int kind, int x_off,
                             int y_off,
                             XRectangle *__counted_by(n_rects) _Nullable rects,
                             int n_rects, int op, int ordering)
{
    (void)ordering;
    MwWindow *w = mw_window(d, dest);
    if (!w) return;
    if (kind != ShapeBounding && kind != ShapeClip && kind != ShapeInput)
        return;
    bool *__single has = kind == ShapeInput ? &w->has_input_shape : &w->has_shape;
    pixman_region32_t *reg = kind == ShapeInput ? &w->input_shape : &w->shape;
    if (!*has) {
        pixman_region32_init_rect(reg, 0, 0, (unsigned)w->w, (unsigned)w->h);
        *has = true;
    }
    pixman_region32_t add;
    pixman_region32_init(&add);
    if (rects)
        for (int i = 0; i < n_rects; i++)
            pixman_region32_union_rect(&add, &add,
                                       rects[i].x + x_off,
                                       rects[i].y + y_off,
                                       rects[i].width,
                                       rects[i].height);
    switch (op) {
    case ShapeSet:      pixman_region32_copy(reg, &add); break;
    case ShapeUnion:    pixman_region32_union(reg, reg, &add); break;
    case ShapeIntersect:pixman_region32_intersect(reg, reg, &add); break;
    case ShapeSubtract: pixman_region32_subtract(reg, reg, &add); break;
    case ShapeInvert: {
        pixman_region32_t inv;
        pixman_region32_init(&inv);
        pixman_region32_subtract(&inv, &add, reg);
        pixman_region32_copy(reg, &inv);
        pixman_region32_fini(&inv);
        break;
    }
    default: break;
    }
    pixman_region32_fini(&add);
    mw_window_damage(w);
    shape_notify(d, w, kind);
}

void mw_shape_combine_mask(Display *d, Window dest, int kind, int x_off, int y_off,
                       Pixmap src, int op)
{
    MwWindow *__single w = ((MwWindow *__single)(mw_window(d, dest)));
    if (!w) return;
    if (kind != ShapeBounding && kind != ShapeClip && kind != ShapeInput)
        return;
    if (src == None) {
        bool *__single has = kind == ShapeInput ? &w->has_input_shape : &w->has_shape;
        pixman_region32_t *reg = kind == ShapeInput ? &w->input_shape : &w->shape;
        if (*has) pixman_region32_fini(reg);
        *has = false;
        mw_window_damage(w);
        shape_notify(d, w, kind);
        return;
    }
    mw_render_drain(d);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, src)));
    if (!pm || !pm->surface) return;
    mw_surface_flush(pm->surface);
    int pw = mw_surface_width(pm->surface);
    int ph = mw_surface_height(pm->surface);
    const uint32_t *__bidi_indexable px = mw_surface_px_view(pm->surface);
    int stride = mw_surface_stride(pm->surface) / 4;
    if (!px || pw <= 0 || ph <= 0 || stride <= 0) return;

    XRectangle *__bidi_indexable rects = malloc(16 * sizeof *rects);
    if (!rects) return;
    size_t nrects = 0, cap = 16;
    for (int y = 0; y < ph; y++) {
        int x = 0;
        while (x < pw) {
            if (px[(size_t)y * (size_t)stride + (size_t)x] & 1u) {
                int x0 = x;
                while (x < pw && (px[(size_t)y * (size_t)stride + (size_t)x] & 1u)) x++;
                if (nrects == cap) {
                    size_t ncap = cap ? cap * 2 : 16;
                    if (ncap <= cap || ncap > SIZE_MAX / sizeof *rects) {
                        free(rects);
                        return;
                    }
                    XRectangle *__bidi_indexable nr =
                        malloc(ncap * sizeof *nr);
                    if (!nr) { free(rects); return; }
                    for (size_t k = 0; k < nrects; k++) nr[k] = rects[k];
                    free(rects);
                    rects = nr;
                    cap = ncap;
                }
                rects[nrects].x = (short)x0;
                rects[nrects].y = (short)y;
                rects[nrects].width = (unsigned short)(x - x0);
                rects[nrects].height = 1;
                nrects++;
            } else {
                x++;
            }
        }
    }
    mw_shape_combine_rectangles(d, dest, kind, x_off, y_off,
                                rects, (int)nrects, op, YXBanded);
    free(rects);
}

void mw_shape_combine_shape(Display *d, Window dest, int kind, int x_off, int y_off,
                        Window src, int src_kind, int op)
{
    MwWindow *s = mw_window(d, src);
    bool shaped = s && (src_kind == ShapeInput ? s->has_input_shape : s->has_shape);
    pixman_region32_t *sreg = s && src_kind == ShapeInput ? &s->input_shape :
                              s ? &s->shape : NULL;
    if (s && sreg && shaped) {
        int n = 0;
        const pixman_box32_t *__bidi_indexable boxes =
            mw_pixman_boxes_view(sreg, &n);
        XRectangle *__bidi_indexable rects = NULL;
        if (n > 0 && boxes) {
            rects = malloc((size_t)n * sizeof *rects);
            if (!rects) return;
            for (int i = 0; i < n; i++) {
                const pixman_box32_t *box = &boxes[(size_t)i];
                rects[i].x = (short)box->x1;
                rects[i].y = (short)box->y1;
                rects[i].width = (unsigned short)(box->x2 - box->x1);
                rects[i].height = (unsigned short)(box->y2 - box->y1);
            }
        }
        mw_shape_combine_rectangles(d, dest, kind, x_off, y_off, rects, n, op, YXBanded);
        free(rects);
        return;
    }
    XRectangle box = { (short)x_off, (short)y_off,
                       (unsigned short)(s ? s->w : 0), (unsigned short)(s ? s->h : 0) };
    mw_shape_combine_rectangles(d, dest, kind, 0, 0, &box, 1, op, 0);
}

void mw_shape_offset_shape(Display *d, Window dest, int kind, int x_off, int y_off)
{
    MwWindow *w = mw_window(d, dest);
    if (w) {
        if (kind == ShapeBounding || kind == ShapeClip || kind == ShapeInput) {
            bool shaped = kind == ShapeInput ? w->has_input_shape : w->has_shape;
            pixman_region32_t *reg = kind == ShapeInput ? &w->input_shape : &w->shape;
            if (shaped) {
                pixman_region32_translate(reg, x_off, y_off);
                mw_window_damage(w);
            }
        }
        shape_notify(d, w, kind);
    }
}

void mw_shape_select_input(Display *d, Window w, unsigned long mask)
{
    MwWindow *win = mw_window(d, w);
    if (!win) return;
    /* The server keeps only the ShapeNotifyMask bit for XShapeInputSelected. */
    win->shape_input_mask = mask & 1UL;
}

unsigned long mw_shape_input_selected(Display *d, Window w)
{
    MwWindow *win = mw_window(d, w);
    return win ? win->shape_input_mask : 0;
}

Status mw_shape_query_extents(Display *d, Window w, Bool *bounding_shaped,
                          int *xbs, int *ybs, unsigned int *wbs,
                          unsigned int *hbs, Bool *clip_shaped,
                          int *xcs, int *ycs, unsigned int *wcs,
                          unsigned int *hcs)
{
    MwWindow *win = mw_window(d, w);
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
}

XRectangle *__counted_by(*count) _Nullable
mw_shape_get_rectangles(Display *d, Window w, int kind, int *count,
                        int *ordering)
{
    MwWindow *win = mw_window(d, w);
    if (count) *count = 0;
    if (ordering) *ordering = YXBanded;
    if (!win) return NULL;
    /* A copy, not a struct assignment: the fini below would otherwise free
     * the window's live shape. */
    pixman_region32_t reg;
    bool shaped = kind == ShapeInput ? win->has_input_shape : win->has_shape;
    pixman_region32_t *src = kind == ShapeInput ? &win->input_shape : &win->shape;
    if (shaped) { pixman_region32_init(&reg); pixman_region32_copy(&reg, src); }
    else pixman_region32_init_rect(&reg, 0, 0, (unsigned)win->w, (unsigned)win->h);
    int n = 0;
    const pixman_box32_t *__bidi_indexable boxes =
        mw_pixman_boxes_view(&reg, &n);
    XRectangle *__bidi_indexable out = NULL;
    if (n) {
        out = malloc(sizeof(XRectangle) * n);
        if (!out) n = 0;
    }
    if (n && out && boxes) {
        for (int i = 0; i < n; i++) {
            const pixman_box32_t *box = &boxes[(size_t)i];
            out[i].x = (short)box->x1;
            out[i].y = (short)box->y1;
            out[i].width = (unsigned short)(box->x2 - box->x1);
            out[i].height = (unsigned short)(box->y2 - box->y1);
        }
    }
    if (count) *count = n;
    pixman_region32_fini(&reg);
    return out;
}
