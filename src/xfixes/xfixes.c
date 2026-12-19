/* xfixes.c — a libXfixes facade over the Wayland Xlib shim.
 *
 * Installed as libXfixes.so.3 so that GDK's XFixes calls (clipboard
 * owner-change notifications, regions, cursor changes) reach the shim's
 * in-process implementation instead of the system libXfixes, which would send
 * X protocol the shim does not speak.  The heavy lifting is in src/xlib/xfixes.c.
 */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/extensions/Xfixes.h>
#pragma GCC visibility pop

#include <stdlib.h>
#include <string.h>
#pragma GCC visibility push(default)
#include <X11/Xutil.h>
#pragma GCC visibility pop

#include "mw_ext.h"
#include "xlibint_decls.h"

Bool XFixesQueryExtension(Display *dpy, int *event_base_return,
                          int *error_base_return)
{
    (void)dpy;
    return mw_xfixes_query(event_base_return, error_base_return);
}

Status XFixesQueryVersion(Display *dpy, int *major_version_return,
                          int *minor_version_return)
{
    (void)dpy;
    if (major_version_return) *major_version_return = XFIXES_MAJOR;
    if (minor_version_return) *minor_version_return = XFIXES_MINOR;
    return 1;
}

int XFixesVersion(void) { return XFIXES_VERSION; }

void XFixesSelectSelectionInput(Display *dpy, Window win, Atom selection,
                                unsigned long eventMask)
{ mw_xfixes_select_input(dpy, win, selection, eventMask); }

/* The shim has no hardware cursor to query; a no-op keeps callers happy. */
void XFixesSelectCursorInput(Display *dpy, Window win, unsigned long eventMask)
{ (void)dpy; (void)win; (void)eventMask; }

XserverRegion XFixesCreateRegion(
    Display *dpy,
    XRectangle *__counted_by_or_null(nrectangles) _Nullable rectangles,
    int nrectangles)
{ return (XserverRegion)mw_xfixes_new_region(dpy, rectangles, nrectangles); }

/* The region operations work on the Xlib regions behind the XIDs; an
 * unknown region is ignored (the server would raise BadRegion). */
static Region _Nullable reg(Display *dpy, XserverRegion r) { return mw_xfixes_region(dpy, r); }

static void region_set(Region dst, Region src)
{
    XSubtractRegion(dst, dst, dst);
    if (src) XUnionRegion(dst, src, dst);
}

void XFixesSetRegion(Display *dpy, XserverRegion region,
                     XRectangle *__counted_by(nrectangles) _Nullable rectangles,
                     int nrectangles)
{
    Region r = reg(dpy, region);
    if (!r) return;
    region_set(r, NULL);
    for (int i = 0; rectangles && i < nrectangles; i++)
        XUnionRectWithRegion(&rectangles[i], r, r);
}

void XFixesCopyRegion(Display *dpy, XserverRegion dst, XserverRegion src)
{
    Region d = reg(dpy, dst), s = reg(dpy, src);
    if (d && s && d != s) region_set(d, s);
}

void XFixesUnionRegion(Display *dpy, XserverRegion dst, XserverRegion src1,
                       XserverRegion src2)
{
    Region d = reg(dpy, dst), a = reg(dpy, src1), b = reg(dpy, src2);
    if (d && a && b) XUnionRegion(a, b, d);
}

void XFixesIntersectRegion(Display *dpy, XserverRegion dst, XserverRegion src1,
                           XserverRegion src2)
{
    Region d = reg(dpy, dst), a = reg(dpy, src1), b = reg(dpy, src2);
    if (d && a && b) XIntersectRegion(a, b, d);
}

void XFixesSubtractRegion(Display *dpy, XserverRegion dst, XserverRegion src1,
                          XserverRegion src2)
{
    Region d = reg(dpy, dst), a = reg(dpy, src1), b = reg(dpy, src2);
    if (d && a && b) XSubtractRegion(a, b, d);
}

void XFixesInvertRegion(Display *dpy, XserverRegion dst, XRectangle *rect,
                        XserverRegion src)
{
    Region d = reg(dpy, dst), s = reg(dpy, src);
    if (!d || !s || !rect) return;
    Region box = XCreateRegion();
    if (!box) return;
    XUnionRectWithRegion(rect, box, box);
    XSubtractRegion(box, s, d);
    XDestroyRegion(box);
}

void XFixesTranslateRegion(Display *dpy, XserverRegion region, int dx, int dy)
{
    Region r = reg(dpy, region);
    if (r) XOffsetRegion(r, dx, dy);
}

void XFixesRegionExtents(Display *dpy, XserverRegion dst, XserverRegion src)
{
    Region d = reg(dpy, dst), s = reg(dpy, src);
    if (!d || !s) return;
    XRectangle box;
    XClipBox(s, &box);
    region_set(d, NULL);
    if (!XEmptyRegion(s)) XUnionRectWithRegion(&box, d, d);
}

XserverRegion XFixesCreateRegionFromWindow(Display *dpy, Window window, int kind)
{
    /* The window's shape (its box when unshaped); WindowRegionBounding and
     * WindowRegionClip have the ShapeBounding / ShapeClip values. */
    int n = 0, ordering;
    XRectangle *__single rects = ((XRectangle *__single)(mw_shape_get_rectangles(dpy, window, kind, &n, &ordering)));
    XserverRegion id = (XserverRegion)mw_xfixes_new_region(dpy, rects, n);
    free(rects);
    return id;
}

void XFixesSetGCClipRegion(Display *dpy, GC gc, int clip_x_origin,
                           int clip_y_origin, XserverRegion region)
{
    Region r = region ? reg(dpy, region) : NULL;
    if (!r) { XSetClipMask(dpy, gc, None); return; }
    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    int n = mw_region_rectangles(r, &rects);
    if (n < 0) return;
    XSetClipRectangles(dpy, gc, clip_x_origin, clip_y_origin, rects, n, YXBanded);
    free(rects);
}

XRectangle *_Nullable XFixesFetchRegionAndBounds(Display *dpy, XserverRegion region,
                                       int *nrectanglesRet, XRectangle *bounds)
{
    Region r = reg(dpy, region);
    if (nrectanglesRet) *nrectanglesRet = 0;
    if (bounds) *bounds = (XRectangle){0};
    if (!r) return NULL;
    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    int n = mw_region_rectangles(r, &rects);
    if (n < 0) return NULL;
    if (bounds && n > 0) XClipBox(r, bounds);
    /* The caller frees with XFree (which is free() here); return a block
     * even for an empty region, as libXfixes does. */
    if (!rects) rects = malloc(sizeof *rects);
    if (nrectanglesRet) *nrectanglesRet = n;
    return rects;
}

XRectangle *_Nullable XFixesFetchRegion(Display *dpy, XserverRegion region,
                              int *nrectanglesRet)
{
    XRectangle bounds;
    return XFixesFetchRegionAndBounds(dpy, region, nrectanglesRet, &bounds);
}

void XFixesDestroyRegion(Display *dpy, XserverRegion region)
{ mw_xfixes_free_region(dpy, (unsigned long)region); }

void XFixesChangeCursor(Display *dpy, Cursor source, Cursor destination)
{ mw_xfixes_change_cursor(dpy, source, destination); }

void XFixesChangeSaveSet(Display *dpy, Window win, int mode, int target,
                         int map)
{ (void)dpy; (void)win; (void)mode; (void)target; (void)map; }

void XFixesExpandRegion(Display *dpy, XserverRegion dst, XserverRegion src,
                        unsigned left, unsigned right, unsigned top,
                        unsigned bottom)
{
    Region d = reg(dpy, dst), s = reg(dpy, src);
    if (!d || !s) return;
    XRectangle *__single rects = ((XRectangle *__single)(NULL));
    int n = mw_region_rectangles(s, &rects);
    if (n < 0) return;
    region_set(d, NULL);
    const unsigned char *__bidi_indexable raw = n > 0
        ? mw_xlib_text_bytes(rects, (size_t)n * sizeof *rects) : NULL;
    for (int i = 0; i < n; i++) {
        if (!raw) break;
        _Slice(const unsigned char, rp, raw, (size_t)i * sizeof *rects,
               sizeof *rects);
        (void)rp_n;
        XRectangle src_r;
        memcpy(&src_r, rp, sizeof src_r);
        XRectangle r = { (short)(src_r.x - (int)left),
                         (short)(src_r.y - (int)top),
                         (unsigned short)(src_r.width + left + right),
                         (unsigned short)(src_r.height + top + bottom) };
        XUnionRectWithRegion(&r, d, d);
    }
    free(rects);
}

/* The set pixels of a depth-1 pixmap. */
static void bitmap_to_region(Display *dpy, Pixmap bitmap, Region out)
{
    Window root;
    int x, y;
    unsigned int w, h, bw, depth;
    if (!XGetGeometry(dpy, bitmap, &root, &x, &y, &w, &h, &bw, &depth)) return;
    XImage *__single img = ((XImage *__single)(XGetImage(dpy, bitmap, 0, 0, w, h, 1, XYPixmap)));
    if (!img) return;
    for (unsigned int j = 0; j < h; j++) {
        for (unsigned int i = 0; i < w; ) {
            if (!XGetPixel(img, (int)i, (int)j)) { i++; continue; }
            unsigned int start = i;
            while (i < w && XGetPixel(img, (int)i, (int)j)) i++;
            XRectangle r = { (short)start, (short)j,
                             (unsigned short)(i - start), 1 };
            XUnionRectWithRegion(&r, out, out);
        }
    }
    XDestroyImage(img);
}

XserverRegion XFixesCreateRegionFromBitmap(Display *dpy, Pixmap bitmap)
{
    XserverRegion id = (XserverRegion)mw_xfixes_new_region(dpy, NULL, 0);
    Region r = reg(dpy, id);
    if (r) bitmap_to_region(dpy, bitmap, r);
    return id;
}

XserverRegion XFixesCreateRegionFromGC(Display *dpy, GC gc)
{
    XserverRegion id = (XserverRegion)mw_xfixes_new_region(dpy, NULL, 0);
    Region r = reg(dpy, id);
    if (r && gc) {
        Pixmap mask = mw_xfixes_gc_clip(gc, r);
        if (mask != None) bitmap_to_region(dpy, mask, r);
    }
    return id;
}

XserverRegion XFixesCreateRegionFromPicture(Display *dpy, XID picture)
{
    XserverRegion id = (XserverRegion)mw_xfixes_new_region(dpy, NULL, 0);
    Region r = reg(dpy, id);
    if (r) mw_xfixes_picture_clip(dpy, picture, r);
    return id;
}

void XFixesSetPictureClipRegion(Display *dpy, XID picture, int clip_x_origin,
                                int clip_y_origin, XserverRegion region)
{
    mw_xfixes_set_picture_clip(dpy, picture, clip_x_origin, clip_y_origin,
                               region ? reg(dpy, region) : NULL);
}

void XFixesSetWindowShapeRegion(Display *dpy, Window win, int shape_kind,
                                int x_off, int y_off, XserverRegion region)
{
    Region r = region ? reg(dpy, region) : NULL;
    if (region && !r) return;
    mw_xfixes_set_window_shape(dpy, win, shape_kind, x_off, y_off, r);
}

/* One malloc block (struct, pixels, name), freed with XFree, as in libXfixes. */
XFixesCursorImage *_Nullable XFixesGetCursorImage(Display *dpy)
{
    int w = 0, h = 0, xhot = 0, yhot = 0;
    unsigned long serial = 0;
    Atom atom = None;
    uint32_t *__single _Nullable px_raw =
        mw_xfixes_cursor_pixels(dpy, &w, &h, &xhot, &yhot, &serial, &atom);
    if (!px_raw) return NULL;
    uint32_t *px = px_raw;
    char *__single _Nullable name = atom != None ? XGetAtomName(dpy, atom) : NULL;
    const char *__null_terminated name_s =
        name ? mw_xlib_cstr(name) : "";
    size_t npix = (size_t)w * (size_t)h;
    size_t nlen = strlen(name_s) + 1;
    XFixesCursorImage *__single _Nullable ci_raw =
        malloc(sizeof *ci_raw + npix * sizeof(unsigned long) + nlen);
    if (!ci_raw) {
        if (name) XFree(name);
        free(px);
        return NULL;
    }
    XFixesCursorImage *ci = ci_raw;
    Window root, child;
    int rx = 0, ry = 0, wx, wy;
    unsigned int mask;
    XQueryPointer(dpy, XDefaultRootWindow(dpy), &root, &child, &rx, &ry,
                  &wx, &wy, &mask);
    ci->x = (short)rx;
    ci->y = (short)ry;
    ci->width = (unsigned short)w;
    ci->height = (unsigned short)h;
    ci->xhot = (unsigned short)xhot;
    ci->yhot = (unsigned short)yhot;
    ci->cursor_serial = serial;
    const uint32_t *__bidi_indexable pxv = mw_xlib_u32_view(px, npix);
    unsigned long *__bidi_indexable pixels = NULL;
    char *__single n = NULL;
    char *__bidi_indexable nv = NULL;
    /* XFixesGetCursorImage returns one allocation holding the struct,
     * pixel words, and name; Xorg clients free it with XFree, so the interior
     * pointers must stay inside this single Xlib-ABI block. */
    __unsafe {
        unsigned char *base = (unsigned char *)ci_raw;
        pixels = __unsafe_forge_bidi_indexable(unsigned long *,
            base + sizeof *ci_raw, npix);
        nv = __unsafe_forge_bidi_indexable(char *,
            base + sizeof *ci_raw + npix * sizeof(unsigned long), nlen);
        ci->pixels = __unsafe_forge_single(unsigned long *,
            base + sizeof *ci_raw);
        n = __unsafe_forge_single(char *,
            base + sizeof *ci_raw + npix * sizeof(unsigned long));
    }
    for (size_t i = 0; i < npix; i++)
        pixels[i] = (unsigned long)pxv[i];
    const char *__bidi_indexable name_v = __null_terminated_to_indexable(name_s);
    for (size_t i = 0; i < nlen; i++)
        nv[i] = name_v[i];
    ci->atom = atom;
    ci->name = mw_xlib_cstr(n);
    if (name) XFree(name);
    free(px);
    return ci;
}

void XFixesHideCursor(Display *dpy, Window win)
{
    (void)win;
    mw_xfixes_hide_cursor(dpy, True);
}

void XFixesShowCursor(Display *dpy, Window win)
{
    (void)win;
    mw_xfixes_hide_cursor(dpy, False);
}

void XFixesSetCursorName(Display *dpy, Cursor cursor, const char *name)
{ if (name) mw_xfixes_set_cursor_name(dpy, cursor, XInternAtom(dpy, name, False)); }

/* The caller owns the returned string, as with libXfixes. */
const char *__null_terminated _Nullable XFixesGetCursorName(
    Display *dpy, Cursor cursor, Atom *_Nullable atom)
{
    Atom a = mw_xfixes_cursor_name(dpy, cursor);
    if (atom) *atom = a;
    char *__single _Nullable n = a != None ? XGetAtomName(dpy, a) : NULL;
    const char *__null_terminated src = n ? mw_xlib_cstr(n) : "";
    char *__null_terminated _Nullable copy = mw_strdup(src);
    if (n) XFree(n);
    return copy;
}

void XFixesChangeCursorByName(Display *dpy, Cursor source, const char *name)
{
    if (name)
        mw_xfixes_change_cursor_by_name(dpy, source, XInternAtom(dpy, name, False));
}

/* Wayland has no portable way to confine the pointer to a line: barriers get
 * an id callers can destroy, but are not enforced. */
PointerBarrier XFixesCreatePointerBarrier(
    Display *dpy, Window w, int x1, int y1, int x2, int y2,
    int directions, int num_devices,
    int *__counted_by_or_null(num_devices) _Nullable devices)
{
    (void)w; (void)x1; (void)y1; (void)x2; (void)y2; (void)directions;
    (void)num_devices; (void)devices;
    return (PointerBarrier)_XAllocID(dpy);
}

void XFixesDestroyPointerBarrier(Display *dpy, PointerBarrier b)
{ (void)dpy; (void)b; }

void XFixesSetClientDisconnectMode(Display *dpy, int disconnect_mode)
{ mw_xfixes_set_disconnect_mode(dpy, disconnect_mode); }

int XFixesGetClientDisconnectMode(Display *dpy)
{ return mw_xfixes_disconnect_mode(dpy); }
