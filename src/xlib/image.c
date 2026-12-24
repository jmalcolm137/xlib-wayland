/* image.c — XImage objects and pixmaps (including bitmaps). */
#include "mw_safe.h"
#include "internal.h"
#include <X11/Xproto.h>

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ---------------------------------------------------------- XImage funcs */

/* As the server lays images out: XY formats are one bit per pixel per
 * plane, a depth-1 ZPixmap is one bit, deeper ones 8/16/32. */
static int img_bpp(int depth, int format)
{
    if (format == XYBitmap || format == XYPixmap || depth == 1) return 1;
    if (depth <= 8) return 8;
    if (depth <= 16) return 16;
    return 32;
 }

/* An XYPixmap holds `depth` bit planes of bytes_per_line * height bytes each,
 * most significant plane first. */
static bool img_planar(const XImage *img)
{
    return img->format == XYPixmap && img->depth > 1;
 }

static bool img_in_bounds(const XImage *img, int x, int y)
{
    return img && img->data && x >= 0 && y >= 0 &&
           x < img->width && y < img->height;
 }

/* Size in bytes of XImage's public raw pixel allocation: all planes for an
 * XYPixmap, otherwise one plane. */
static size_t img_buffer_bytes(const XImage *img)
{
    if (!img || !img->data || img->bytes_per_line <= 0 || img->height <= 0)
        return 0;
    size_t planes = img_planar(img) ? (size_t)img->depth : 1;
    if (planes == 0) return 0;
    size_t bpl = (size_t)img->bytes_per_line;
    size_t h = (size_t)img->height;
    if (bpl > SIZE_MAX / h) return 0;
    size_t rowbytes = bpl * h;
    if (rowbytes > SIZE_MAX / planes) return 0;
    return rowbytes * planes;
 }

/* Reads raw XImage pixel/planar memory at byte/word offsets. */
static unsigned long img_get_pixel(XImage *img, int x, int y)
{
    if (!img_in_bounds(img, x, y)) return 0;
    size_t nbytes = img_buffer_bytes(img);
    if (!nbytes) return 0;
    const unsigned char *__bidi_indexable data =
        mw_xlib_text_bytes(img->data, nbytes);
    size_t off = (size_t)y * (size_t)img->bytes_per_line;
    if (img_planar(img)) {
        size_t plane = (size_t)img->bytes_per_line * (size_t)img->height;
        unsigned long v = 0;
        for (int p = 0; p < img->depth; p++) {
            unsigned char b = data[plane * (size_t)p + off + (size_t)(x >> 3)];
            v = (v << 1) | ((b >> (x & 7)) & 1);
        }
        return v;
    }
    switch (img->bits_per_pixel) {
    case 32: {
        uint32_t v = 0;
        _Slice(const unsigned char, px, data, off + (size_t)x * 4, 4);
        (void)px_n;
        memcpy(&v, px, sizeof v);
        return v;
    }
    case 16: {
        uint16_t v = 0;
        _Slice(const unsigned char, px, data, off + (size_t)x * 2, 2);
        (void)px_n;
        memcpy(&v, px, sizeof v);
        return v;
    }
    case 8:  return data[off + (size_t)x];
    case 1:  return (unsigned long)((data[off + (size_t)(x >> 3)] >> (x & 7)) & 1);
    default: return 0;
    }
}

/* Writes raw XImage pixel/planar memory at byte/word offsets. */
static int img_put_pixel(XImage *img, int x, int y, unsigned long v)
{
    if (!img_in_bounds(img, x, y)) return 0;
    size_t nbytes = img_buffer_bytes(img);
    if (!nbytes) return 0;
    unsigned char *__bidi_indexable data = mw_xlib_bytes_mut(img->data, nbytes);
    size_t off = (size_t)y * (size_t)img->bytes_per_line;
    if (img_planar(img)) {
        size_t plane = (size_t)img->bytes_per_line * (size_t)img->height;
        for (int p = 0; p < img->depth; p++) {
            size_t idx = plane * (size_t)p + off + (size_t)(x >> 3);
            if ((v >> (img->depth - 1 - p)) & 1)
                data[idx] |= (unsigned char)(1 << (x & 7));
            else
                data[idx] &= (unsigned char)~(1 << (x & 7));
        }
        return 1;
    }
    switch (img->bits_per_pixel) {
    case 32: {
        uint32_t v32 = (uint32_t)v;
        _Slice(unsigned char, px, data, off + (size_t)x * 4, 4);
        (void)px_n;
        memcpy(px, &v32, sizeof v32);
        break;
    }
    case 16: {
        uint16_t v16 = (uint16_t)v;
        _Slice(unsigned char, px, data, off + (size_t)x * 2, 2);
        (void)px_n;
        memcpy(px, &v16, sizeof v16);
        break;
    }
    case 8:  data[off + (size_t)x] = (uint8_t)v; break;
    case 1: {
        size_t idx = off + (size_t)(x >> 3);
        if (v & 1) data[idx] |= (unsigned char)(1 << (x & 7));
        else       data[idx] &= (unsigned char)~(1 << (x & 7));
        break;
    }
    default: return 0;
    }
    return 1;
}

static int img_add_pixel(XImage *img, long v)
{
    if (!img || !img->data) return 0;
    for (int y = 0; y < img->height; y++)
        for (int x = 0; x < img->width; x++)
            img_put_pixel(img, x, y,
                          (unsigned long)((long)img_get_pixel(img, x, y) + v));
    /* libX11's default ZPixmap add_pixel callback returns 0; keep the
     * observable return value identical (the pixel update still happens). */
    return 0;
 }

static int img_destroy(XImage *img)
{
    if (!img) return 0;
    free(img->data);
    free(img);
    return 1;
 }

/* Copies sub-image pixels through raw XImage pixel accessors. */
static XImage *_Nullable img_sub_image(XImage *img, int x, int y,
                                       unsigned int w, unsigned int h);
/* Legacy create_image callback forwarding raw display/image arguments. */
static XImage *_Nullable img_create_image(struct _XDisplay *d, Visual *v,
                                          unsigned int depth, int format,
                                          int offset, char *data,
                                          unsigned int width, unsigned int height,
                                          int bitmap_pad, int bytes_per_line);

static void set_funcs(XImage *img)
{
    img->f.create_image = img_create_image;
    img->f.destroy_image = img_destroy;
    img->f.get_pixel = img_get_pixel;
    img->f.put_pixel = img_put_pixel;
    img->f.sub_image = img_sub_image;
    img->f.add_pixel = img_add_pixel;
 }

/* Validates a caller-built XImage and installs this shim's pixel callbacks;
 * the accepted field ranges match libX11's XInitImage (format/depth relation,
 * 0..32 bits_per_pixel/bitmap_unit, byte pad 8/16/32).  Invalid images leave
 * the existing function pointers untouched and report Failure. */
Status XInitImage(XImage *image)
{
    if (!image) return 0;
    switch (image->format) {
    case XYBitmap:
        if (image->depth != 1) return 0;
        break;
    case XYPixmap:
    case ZPixmap:
        if (image->depth == 0 || image->depth > 32) return 0;
        break;
    default:
        return 0;
    }
    if (image->bitmap_pad != 8 && image->bitmap_pad != 16 &&
        image->bitmap_pad != 32)
        return 0;
    if (image->bits_per_pixel < 0 || image->bits_per_pixel > 32)
        return 0;
    if (image->bitmap_unit < 0 || image->bitmap_unit > 32)
        return 0;
    set_funcs(image);
    return 1;
 }

/* Allocates/fills the legacy XImage struct and installs raw callbacks. */
XImage *XCreateImage(Display *d, Visual *visual, unsigned int depth, int format,
                     int offset, char *data, unsigned int width,
                     unsigned int height, int bitmap_pad, int bytes_per_line)
{
    /* Reject geometry the pixel accessors cannot address safely: the X
     * protocol caps sizes at 16 bits, depth must be a real pixel depth (the
     * planar path shifts by depth-1), and a pad below one byte would make
     * bytes_per_line zero. */
    if (width > 65535 || height > 65535 || depth < 1 || depth > 32)
        return NULL;
    if (bitmap_pad != 0 && bitmap_pad != 8 && bitmap_pad != 16 &&
        bitmap_pad != 32)
        return NULL;
    if (bytes_per_line < 0 || offset < 0 || offset > 65535) return NULL;
    XImage *__single img = ((XImage *__single)(calloc(1, sizeof *img)));
    if (!img) return NULL;
    img->width = (int)width;
    img->height = (int)height;
    img->xoffset = offset;
    img->format = format;
    img->depth = (int)depth;
    img->bits_per_pixel = img_bpp((int)depth, format);
    img->byte_order = LSBFirst;
    img->bitmap_unit = 32;
    img->bitmap_bit_order = LSBFirst;
    img->bitmap_pad = bitmap_pad ? bitmap_pad : 32;
    Visual *__single v = ((Visual *__single)(visual));
    if (!v && d) v = &MWD(d)->visual;
    img->red_mask = v ? v->red_mask : 0x00ff0000;
    img->green_mask = v ? v->green_mask : 0x0000ff00;
    img->blue_mask = v ? v->blue_mask : 0x000000ff;
    /* As in libX11: an XY-format row also holds the `offset` leading bits. */
    long bits = format == ZPixmap ? (long)width * img->bits_per_pixel
                                  : (long)width + offset;
    int pad = img->bitmap_pad;
    long min_bpl = ((bits + pad - 1) / pad) * (pad / 8);
    if (bytes_per_line > 0) {
        /* A caller-supplied pitch shorter than a row would let the accessors
         * index past each row into the next and off the end of the buffer. */
        if (bytes_per_line < min_bpl) { free(img); return NULL; }
        img->bytes_per_line = bytes_per_line;
    } else {
        img->bytes_per_line = (int)min_bpl;
    }
    /* As in libX11, the pixels are the caller's: NULL stays NULL. */
    img->data = data;
    img->obdata = NULL;
    set_funcs(img);
    return img;
 }

/* An image with its own zeroed pixels (XGetImage, XSubImage, MIT-SHM). */
/* Allocates caller-zeroed raw XImage pixel memory. */
XImage *_Nullable mw_create_image_alloc(Display *_Nullable d, Visual *_Nullable visual,
                                        unsigned int depth, int format,
                                        unsigned int width,
                              unsigned int height, int bitmap_pad)
{
    XImage *__single img = ((XImage *__single)(XCreateImage(d, visual, depth, format, 0, NULL, width,
                               height, bitmap_pad, 0)));
    if (!img) return NULL;
    size_t planes = (format == XYPixmap && depth > 1) ? depth : 1;
    img->data = calloc((size_t)img->bytes_per_line * (height ? height : 1) * planes, 1);
    if (!img->data) { free(img); return NULL; }
    return img;
 }

static XImage *_Nullable img_create_image(struct _XDisplay *d, Visual *v,
                                          unsigned int depth, int format,
                                          int offset, char *data,
                                          unsigned int width, unsigned int height,
                                          int bitmap_pad, int bytes_per_line)
{
    return XCreateImage((Display *)d, v, depth, format, offset, data,
                        width, height, bitmap_pad, bytes_per_line);
 }

static XImage *_Nullable img_sub_image(XImage *img, int x, int y, unsigned int w,
                                       unsigned int h)
{
    /* As in libX11, the result owns a copy of the pixels (callers hand it to
     * XDestroyImage), and the part of the rectangle outside the source is
     * left zero. */
    if (!img) return NULL;
    XImage *_Nullable sub = mw_create_image_alloc(NULL, NULL, img->depth, img->format,
                                        w, h, img->bitmap_pad);
    if (!sub || !sub->data) { if (sub) img_destroy(sub); return NULL; }
    sub->red_mask = img->red_mask;
    sub->green_mask = img->green_mask;
    sub->blue_mask = img->blue_mask;
    if (x < 0 || y < 0) return sub;
    int cw = (int)w, ch = (int)h;
    if (x + cw > img->width)  cw = img->width - x;
    if (y + ch > img->height) ch = img->height - y;
    for (int r = 0; r < ch; r++)
        for (int c = 0; c < cw; c++)
            img_put_pixel(sub, c, r, img_get_pixel(img, x + c, y + r));
    return sub;
 }

/* ---------------------------------------------------------- get/put image */

/* Copies raster surface pixels into a raw temporary/XImage buffer. */
XImage *_Nullable XGetImage(Display *d, Drawable dr, int x, int y,
                            unsigned int width, unsigned int height,
                            unsigned long plane_mask, int format)
{
    if (width == 0 || height == 0 || width > 32767 || height > 32767)
        return NULL;
    mw_render_drain(d);
    int dw, dh, depth;
    MwSurface *_Nullable s = mw_drawable_surface(d, dr, &dw, &dh, &depth);
    if (!s) {
        mw_bad_resource(d, BadDrawable, X_GetImage, dr);
        return NULL;
    }
    if (x < 0 || y < 0 ||
        (long long)x + (long long)width > (long long)dw ||
        (long long)y + (long long)height > (long long)dh) {
        mw_deliver_error(d, BadMatch, X_GetImage, 0, dr, 0);
        return NULL;
    }
    Visual *__single vis = ((Visual *__single)(depth >= 32 ? &MWD(d)->visual32 : &MWD(d)->visual));
    XImage *_Nullable img = mw_create_image_alloc(d, vis, (unsigned int)depth,
                                        format == XYPixmap ? ZPixmap : format,
                                        width, height, 32);
    if (!img) return NULL;
    uint32_t *__bidi_indexable tmp = calloc((size_t)width * height, sizeof *tmp);
    if (!tmp) { XDestroyImage(img); return NULL; }
    mw_surface_get(s, x, y, (int)width, (int)height, tmp, (int)width);
    for (unsigned int j = 0; j < height; j++)
        for (unsigned int i = 0; i < width; i++) {
            uint32_t px = tmp[(size_t)j * (size_t)width + (size_t)i];
            unsigned long out;
            if (depth == 8)       out = (px >> 24) & 0xff;
            else if (depth >= 32) out = px;
            else if (depth == 1)  out = px & 1u;          /* bitmaps: bit values */
            else                  out = px & 0xffffffu;
            img_put_pixel(img, (int)i, (int)j, out & plane_mask);
        }
    free(tmp);
    return img;
 }

/* XGetSubImage is XGetImage blitted into a caller-supplied XImage at
 * (dest_x,dest_y): any part that falls outside the destination is clipped, and
 * the destination image is returned.  GDK reaches it through its image path. */
XImage *_Nullable XGetSubImage(Display *d, Drawable dr, int x, int y,
                               unsigned int width, unsigned int height,
                               unsigned long plane_mask, int format,
                               XImage *dest_image, int dest_x, int dest_y)
{
    if (!dest_image) return NULL;
    XImage *__single src = ((XImage *__single)(XGetImage(d, dr, x, y, width, height, plane_mask, format)));
    if (!src) return NULL;
    for (unsigned int j = 0; j < height; j++) {
        for (unsigned int i = 0; i < width; i++) {
            int dx = dest_x + (int)i;
            int dy = dest_y + (int)j;
            if (dx < 0 || dy < 0 ||
                dx >= dest_image->width || dy >= dest_image->height)
                continue;
            img_put_pixel(dest_image, dx, dy, img_get_pixel(src, (int)i, (int)j));
        }
    }
    XDestroyImage(src);
    return dest_image;
 }

/* Uploads raw XImage pixel/planar rows into a surface/canvas. */
int XPutImage(Display *d, Drawable dr, GC gc, XImage *img,
              int src_x, int src_y, int dest_x, int dest_y,
              unsigned int width, unsigned int height)
{
    if (!img) return 0;
    /* As in libX11, the source rectangle is clipped to the image; a negative
     * source offset moves the destination with it.  Work in long long so the
     * arithmetic cannot overflow on hostile offsets. */
    if (width > 65535 || height > 65535) return 0;
    long long sx = src_x, sy = src_y, dx = dest_x, dy = dest_y;
    long long lw = width, lh = height;
    if (sx < 0) { dx -= sx; lw += sx; sx = 0; }
    if (sy < 0) { dy -= sy; lh += sy; sy = 0; }
    if (sx + lw > img->width)  lw = img->width - sx;
    if (sy + lh > img->height) lh = img->height - sy;
    if (lw <= 0 || lh <= 0) return 0;
    if (dx < INT_MIN / 2 || dx > INT_MAX / 2 ||
        dy < INT_MIN / 2 || dy > INT_MAX / 2) return 0;
    src_x = (int)sx; src_y = (int)sy; dest_x = (int)dx; dest_y = (int)dy;
    int w = (int)lw, h = (int)lh;
    width = (unsigned int)w;
    height = (unsigned int)h;
    /* A 1-bit image (XYBitmap, or a depth-1 XImage) carries bit values, not
     * pixels: the X server draws set bits in the GC foreground and clear bits
     * in the GC background.  Treating the 0/1 values as pixels made every
     * bitmap image (Motif/XPM depth-1 graphics, the help viewer's bitonal
     * TIFF art, window icons, ...) come out solid black. */
    int onebit = (img->format == XYBitmap || img->depth == 1);
    uint32_t fg = 0xff000000u | ((uint32_t)(gc ? gc->foreground : 0) & 0xffffff);
    uint32_t bg = 0xff000000u | ((uint32_t)(gc ? gc->background : 0) & 0xffffff);
    /* A depth-32 drawable keeps the image's alpha: cairo uploads premultiplied
     * ARGB icons this way, and forcing alpha to 0xff made every transparent
     * icon pixel opaque black.  A 24-bit drawable has no alpha, so those stay
     * opaque. */
    int dw = 0, dh = 0, ddepth = 0;
    MwSurface *__single dsurf = ((MwSurface *__single)(mw_drawable_surface(d, dr, &dw, &dh, &ddepth)));
    if (!dsurf) return 0;
    int keep_alpha = (ddepth >= 32);
    int alpha_only = (ddepth == 8);

    /* Fast path: unclipped 32-bit ZPixmap GXcopy AllPlanes on a 1x surface
     * writes straight into the destination surface without a temp allocation. */
    if (!onebit && !alpha_only && img->format == ZPixmap &&
        img->bits_per_pixel == 32 && img->data &&
        img->bytes_per_line >= img->width * 4 &&
        mw_surface_scale(dsurf) == 1 && mw_surface_px_mut(dsurf) &&
        (!gc || (gc->function == GXcopy &&
                 (gc->plane_mask & 0xfffffful) == 0xfffffful &&
                 !gc->has_clip_rects && gc->clip_mask == None))) {
        mw_render_drain(d);
        int cx = dest_x, cy = dest_y, csx = src_x, csy = src_y;
        int cw = (int)width, ch = (int)height;
        if (cx < 0) { csx -= cx; cw += cx; cx = 0; }
        if (cy < 0) { csy -= cy; ch += cy; cy = 0; }
        if (cx + cw > dw) cw = dw - cx;
        if (cy + ch > dh) ch = dh - cy;
        if (cw > 0 && ch > 0) {
            uint32_t *__bidi_indexable dst = mw_surface_px_mut(dsurf);
            size_t nbytes = img_buffer_bytes(img);
            const unsigned char *__bidi_indexable srcb =
                nbytes ? mw_xlib_text_bytes(img->data, nbytes) : NULL;
            int dstride = mw_surface_stride(dsurf) / 4;
            if (dst && srcb) {
                for (int j = 0; j < ch; j++) {
                    size_t dbase = (size_t)(cy + j) * (size_t)dstride + (size_t)cx;
                    size_t sbase = (size_t)(csy + j) * (size_t)img->bytes_per_line +
                                   (size_t)csx * 4;
                    if (keep_alpha) {
                        for (int i = 0; i < cw; i++) {
                            uint32_t sv = 0;
                            _Slice(const unsigned char, sp, srcb,
                                   sbase + (size_t)i * 4, 4);
                            (void)sp_n;
                            memcpy(&sv, sp, sizeof sv);
                            dst[dbase + (size_t)i] = sv;
                        }
                    } else {
                        for (int i = 0; i < cw; i++) {
                            uint32_t sv = 0;
                            _Slice(const unsigned char, sp, srcb,
                                   sbase + (size_t)i * 4, 4);
                            (void)sp_n;
                            memcpy(&sv, sp, sizeof sv);
                            dst[dbase + (size_t)i] = 0xff000000u | (sv & 0xffffffu);
                        }
                    }
                }
            }
            mw_surface_mark_dirty(dsurf);
        }
        MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
        if (win) mw_window_damage_rect(win, dest_x, dest_y, (int)width, (int)height);
        return 0;
    }

    MwSurface *__single tmp = ((MwSurface *__single)(mw_surface_create((int)width, (int)height)));
    if (!tmp) return 0;
    uint32_t *__bidi_indexable td = mw_surface_px_mut(tmp);
    if (!td) { mw_surface_destroy(tmp); return 0; }
    int tstride = mw_surface_stride(tmp) / 4;
    for (unsigned int j = 0; j < height; j++)
        for (unsigned int i = 0; i < width; i++) {
            unsigned long px = img_get_pixel(img, src_x + (int)i, src_y + (int)j);
            td[(size_t)j * (size_t)tstride + i] = onebit
                ? (px ? fg : bg)
                : (alpha_only ? (((uint32_t)px & 0xffu) << 24)
                              : (keep_alpha ? (uint32_t)px
                                            : (0xff000000u | ((uint32_t)px & 0xffffffu))));
        }
    mw_surface_mark_dirty(tmp);
    MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_for_drawable(d, dr, gc, NULL, NULL)));
    if (c) {
        mw_canvas_put_image(c, tmp, dest_x, dest_y, 0, 0, (int)width, (int)height);
        mw_canvas_end(c);
    }
    mw_surface_destroy(tmp);
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
    if (win) mw_window_damage_rect(win, dest_x, dest_y, (int)width, (int)height);
    return 0;
}
/* ---------------------------------------------------------------- pixmaps */

/* Allocates/registers a pixmap object and its raster surface. */
Pixmap XCreatePixmap(Display *d, Drawable dr, unsigned int width,
                     unsigned int height, unsigned int depth)
{

    (void)dr;
    MwPixmap *__single pm = ((MwPixmap *__single)(calloc(1, sizeof *pm)));
    if (!pm) { mw_bad_alloc(d, X_CreatePixmap); return None; }
    pm->id = mw_alloc_id(d);
    pm->w = (int)width; pm->h = (int)height;
    pm->depth = (int)depth;
    pm->screen = MWSCR(d);
    pm->surface = mw_surface_create((int)width, (int)height);
    if (!pm->surface) { free(pm); mw_bad_alloc(d, X_CreatePixmap); return None; }
    mw_surface_clear(pm->surface, 0x00000000);
    mw_register_pixmap(d, pm->id, pm);
    if (MW_TRACE_RENDER())
        fprintf(stderr, "MW: XCreatePixmap id=0x%lx %ux%u depth=%u lookup=%p\n",
                (unsigned long)pm->id, width, height, depth,
                (void *)mw_pixmap(d, pm->id));
    return pm->id;
 }

int XFreePixmap(Display *d, Pixmap p)
{
    mw_render_drain(d);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, p)));
    if (!pm) {
        mw_bad_resource(d, BadPixmap, X_FreePixmap, p);
        return 1;
    }
    if (pm->surface) mw_surface_destroy(pm->surface);
    if (MWD(d)->damages) mw_xdamage_drawable_gone(d, p);
    mw_unregister(d, p);
    free(pm);
    return 1;
 }

/* Expands packed bitmap bytes into raw surface pixels. */
Pixmap XCreateBitmapFromData(Display *d, Drawable dr, _Xconst char *data,
                             unsigned int width, unsigned int height)
{
    Pixmap p = XCreatePixmap(d, dr, width, height, 1);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, p)));
    if (!pm || !pm->surface) return None;
    uint32_t *__bidi_indexable dst = mw_surface_px_mut(pm->surface);
    int dstride = mw_surface_stride(pm->surface) / 4;
    if (!dst || !data) return p;
    size_t stride = ((size_t)width + 7) / 8;
    if (height && stride > SIZE_MAX / (size_t)height) return p;
    const unsigned char *__bidi_indexable src =
        mw_xlib_text_bytes((const void *)data, stride * (size_t)height);
    for (unsigned int y = 0; y < height; y++) {
        for (unsigned int x = 0; x < width; x++) {
            unsigned char b = src[(size_t)y * stride + (size_t)(x >> 3)];
            dst[(size_t)y * (size_t)dstride + (size_t)x] =
                ((b >> (x & 7)) & 1) ? 0xffffffffu : 0x00000000u;
        }
    }
    mw_surface_mark_dirty(pm->surface);
    return p;
}

/* Expands packed bitmap bytes into raw colored surface pixels. */
Pixmap XCreatePixmapFromBitmapData(Display *d, Drawable dr, char *data,
                                   unsigned int width, unsigned int height,
                                   unsigned long fg, unsigned long bg,
                                   unsigned int depth)
{
    Pixmap p = XCreatePixmap(d, dr, width, height, depth);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, p)));
    if (!pm || !pm->surface) return None;
    uint32_t *__bidi_indexable dst = mw_surface_px_mut(pm->surface);
    int dstride = mw_surface_stride(pm->surface) / 4;
    if (!dst || !data) return p;
    uint32_t fgpx = 0xff000000u | (uint32_t)(fg & 0xffffffu);
    uint32_t bgpx = 0xff000000u | (uint32_t)(bg & 0xffffffu);
    size_t stride = ((size_t)width + 7) / 8;
    if (height && stride > SIZE_MAX / (size_t)height) return p;
    const unsigned char *__bidi_indexable src =
        mw_xlib_text_bytes((const void *)data, stride * (size_t)height);
    for (unsigned int y = 0; y < height; y++) {
        for (unsigned int x = 0; x < width; x++) {
            unsigned char b = src[(size_t)y * stride + (size_t)(x >> 3)];
            dst[(size_t)y * (size_t)dstride + (size_t)x] =
                ((b >> (x & 7)) & 1) ? fgpx : bgpx;
        }
    }
    mw_surface_mark_dirty(pm->surface);
    return p;
}

/* -------------------------------------------------------- XBM file I/O */

/* Parse the integer following the first occurrence of key in line. */
static bool xbm_key_value(const char *__null_terminated line _Noescape,
                          const char *__null_terminated key _Noescape,
                          int *out)
{
    const char *__bidi_indexable l = __null_terminated_to_indexable(line);
    const char *__bidi_indexable k = __null_terminated_to_indexable(key);
    size_t klen = strlen(key);
    for (size_t i = 0; l[i]; i++) {
        size_t j = 0;
        while (j < klen && l[i + j] && l[i + j] == k[j]) j++;
        if (j == klen) {
            char rest[512];
            size_t p = i + klen, r = 0;
            while (l[p] && r + 1 < sizeof rest) rest[r++] = l[p++];
            rest[r] = 0;
            int v;
            if (sscanf(rest, "%d", &v) == 1) { *out = v; return true; }
            return false;
        }
    }
    return false;
}

/* Parses legacy XBM text with raw string/pointer scans and hex conversion. */
static int parse_xbm(_Xconst char *__null_terminated data _Noescape, int *w,
                     int *h, char *_Nullable *bits_out, int *xhot, int *yhot)
{
    const char *__bidi_indexable in = __null_terminated_to_indexable(data);
    int bw = 0, bh = 0, nbytes = 0, xh = -1, yh = -1;
    /* find the _width / _height (and optional _x_hot / _y_hot) defines */
    size_t pos = 0;
    int more = 1;
    while (more && in[pos]) {
        size_t line_start = pos;
        while (in[pos] && in[pos] != '\n') pos++;
        size_t len = pos - line_start;
        char line[512];
        int n = len < 511 ? (int)len : 511;
        for (int i = 0; i < n; i++) line[i] = in[line_start + (size_t)i];
        line[n] = 0;
        int v;
        if (xbm_key_value(line, "_width", &v)) bw = v;
        else if (xbm_key_value(line, "_height", &v)) bh = v;
        else if (xbm_key_value(line, "_x_hot", &v)) xh = v;
        else if (xbm_key_value(line, "_y_hot", &v)) yh = v;
        (void)bits_out; (void)nbytes;
        if (!in[pos]) {
            more = 0;
        } else {
            pos++;
        }
    }
    if (bw <= 0 || bh <= 0 || bw > 32767 || bh > 32767) return -1;
    nbytes = (bw + 7) / 8 * bh;
    char *__single bits = calloc((size_t)nbytes, 1);
    if (!bits) return -1;
    /* collect hex bytes from the braces */
    int idx = 0;
    int in_braces = 0;
    pos = 0;
    while (in[pos]) {
        char ch = in[pos];
        if (ch == '{') {
            /* libX11's XBM reader consumes the opening-brace line up to its
             * newline before reading hex bytes: a one-line "{ 0x.. }" body is
             * rejected as BitmapFileInvalid even though other scanners accept
             * it.  Ignore only trailing horizontal whitespace/CR. */
            size_t q = pos + 1;
            while (in[q] && in[q] != '\n') {
                if (in[q] != ' ' && in[q] != '\t' && in[q] != '\r')
                    return -1;
                q++;
            }
            in_braces = 1; pos++; continue;
        }
        if (ch == '}') { in_braces = 0; pos++; continue; }
        if (!in_braces) { pos++; continue; }
        if (ch == '0' && (in[pos + 1] == 'x' || in[pos + 1] == 'X')) {
            size_t p = pos + 2;
            unsigned long byte = 0;
            int any = 0;
            while (in[p]) {
                char c = in[p];
                int d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else break;
                if (byte > (ULONG_MAX - (unsigned long)d) / 16)
                    byte = ULONG_MAX;
                else
                    byte = byte * 16 + (unsigned long)d;
                any = 1;
                p++;
            }
            if (any && idx < nbytes) {
                unsigned char *__bidi_indexable bv =
                    mw_xlib_bytes_mut(bits, (size_t)nbytes);
                bv[idx] = (unsigned char)(byte & 0xffu);
                idx++;
                pos = p;
                continue;
            }
        }
        pos++;
    }
    if (idx < nbytes) {
        free(bits);
        return -1;
    }
    *w = bw; *h = bh; *bits_out = bits;
    if (xhot) *xhot = xh;
    if (yhot) *yhot = yh;
    return 0;
}

/* Reads a bounded XBM file into a raw byte buffer and parses it. */
int XReadBitmapFileData(_Xconst char *__null_terminated filename, unsigned int *width,
                        unsigned int *height, unsigned char *_Nullable *data,
                        int *_Nullable x_hot, int *_Nullable y_hot)
{

    FILE *__single f = ((FILE *__single)(fopen(filename, "rb")));
    if (!f) return BitmapOpenFailed;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return BitmapFileInvalid; }
    long sz = ftell(f);
    /* Even a 32767x32767 XBM in hex text is well under 1 GiB; cap far lower
     * so a hostile path (/dev/zero, a huge file) cannot exhaust memory. */
    if (sz < 0 || sz > (64L << 20)) { fclose(f); return BitmapFileInvalid; }
    fseek(f, 0, SEEK_SET);
    char *__bidi_indexable buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return BitmapNoMemory; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = 0;
    fclose(f);
    int w = 0, h = 0, xh = -1, yh = -1; char *__single _Nullable bits = NULL;
    int r = parse_xbm(buf, &w, &h, &bits, &xh, &yh);
    free(buf);
    if (r != 0) return BitmapFileInvalid;
    *width = w; *height = h;
    *data = (unsigned char *)bits;
    if (x_hot) *x_hot = xh;
    if (y_hot) *y_hot = yh;
    return BitmapSuccess;
 }

int XReadBitmapFile(Display *d, Drawable dr, _Xconst char *filename,
                    unsigned int *width, unsigned int *height, Pixmap *bitmap,
                    int *x_hot, int *y_hot)
{
    unsigned char *__single data = ((unsigned char *__single)(NULL));
    int r = XReadBitmapFileData(filename, width, height, &data, x_hot, y_hot);
    if (r != BitmapSuccess) return r;
    *bitmap = XCreateBitmapFromData(d, dr, (char *)data, *width, *height);
    free(data);
    return BitmapSuccess;
 }

/* Writes raw bitmap pixels as legacy XBM text.  Real libX11 derives every
 * identifier from the file basename (including any extension), writes all
 * bytes on one indented line and omits the hotspot defines when either
 * coordinate is negative; keep the generated file byte-compatible. */
int XWriteBitmapFile(Display *d, _Xconst char *filename, Pixmap bitmap,
                     unsigned int width, unsigned int height, int x_hot, int y_hot)
{
    FILE *__single f = fopen(filename, "w");
    if (!f) return BitmapOpenFailed;
    const char *__null_terminated base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    fprintf(f, "#define %s_width %u\n#define %s_height %u\n",
            base, width, base, height);
    /* As libX11: the hotspot as defines the reader (any XBM reader) parses. */
    if (x_hot >= 0 && y_hot >= 0)
        fprintf(f, "#define %s_x_hot %d\n#define %s_y_hot %d\n",
                base, x_hot, base, y_hot);
    fprintf(f, "static unsigned char %s_bits[] = {\n", base);
    MwPixmap *__single pm = ((MwPixmap *__single)(mw_pixmap(d, bitmap)));
    int stride = (int)((width + 7) / 8);
    unsigned char *__bidi_indexable row =
        calloc(stride ? (size_t)stride : 1u, 1);
    if (!row) { fclose(f); return BitmapNoMemory; }
    const uint32_t *__bidi_indexable surf_px = pm && pm->surface
        ? mw_surface_px_view(pm->surface) : NULL;
    int ss = pm && pm->surface ? mw_surface_stride(pm->surface) / 4 : 0;
    size_t total = (size_t)stride * (size_t)height;
    size_t written = 0;
    if (total > 0)
        fputs("   ", f);
    for (unsigned int y = 0; y < height; y++) {
        for (int z = 0; z < stride; z++) row[(size_t)z] = 0;
        for (unsigned int x = 0; x < width; x++) {
            uint32_t px = 0;
            if (surf_px && (int)x < pm->w && (int)y < pm->h)
                px = surf_px[(size_t)y * (size_t)ss + x];
            if (px & 0xffffff)
                row[(size_t)(x >> 3)] |= (unsigned char)(1u << (x & 7));
        }
        for (int i = 0; i < stride; i++) {
            written++;
            fprintf(f, "0x%02x%s", (unsigned int)row[(size_t)i],
                    written < total ? ", " : "};");
        }
    }
    if (total == 0)
        fputs("};", f);
    fputc('\n', f);
    free(row);
    fclose(f);
    return BitmapSuccess;
 }

/* Function entry points for the XImage macros in <X11/Xutil.h>.  Real libX11
 * exports both the macros and these functions; binaries built with -z now or
 * language bindings that look up the symbols bind to them directly. */
MW_EXPORT int (XDestroyImage)(XImage *ximage);
MW_EXPORT unsigned long (XGetPixel)(XImage *ximage, int x, int y);
MW_EXPORT int (XPutPixel)(XImage *ximage, int x, int y, unsigned long pixel);
MW_EXPORT XImage *(XSubImage)(XImage *ximage, int x, int y,
                            unsigned int width, unsigned int height);
MW_EXPORT int (XAddPixel)(XImage *ximage, long value);

MW_EXPORT int (XDestroyImage)(XImage *ximage)
{
    if (!ximage) return 0;
    if (ximage->f.destroy_image) return ximage->f.destroy_image(ximage);
    free(ximage->data);
    free(ximage);
    return 1;
 }

MW_EXPORT unsigned long (XGetPixel)(XImage *ximage, int x, int y)
{
    if (!ximage || !ximage->f.get_pixel) return 0;
    return ximage->f.get_pixel(ximage, x, y);
 }

MW_EXPORT int (XPutPixel)(XImage *ximage, int x, int y, unsigned long pixel)
{
    if (!ximage || !ximage->f.put_pixel) return 0;
    return ximage->f.put_pixel(ximage, x, y, pixel);
 }

/* Sub-image entry point forwarding through the legacy XImage callback table. */
MW_EXPORT XImage *(XSubImage)(XImage *ximage, int x, int y,
                            unsigned int width, unsigned int height)
{

    if (!ximage || !ximage->f.sub_image) return NULL;
    return ximage->f.sub_image(ximage, x, y, width, height);
 }

MW_EXPORT int (XAddPixel)(XImage *ximage, long value)
{
    if (!ximage || !ximage->f.add_pixel) return 0;
    return ximage->f.add_pixel(ximage, value);
 }
