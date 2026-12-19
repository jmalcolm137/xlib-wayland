/* xcursor.c — a libXcursor facade over the Wayland Xlib shim.
 *
 * Installed as libXcursor.so.1.  GDK loads themed cursors through libXcursor;
 * with the system library it would upload cursor images to an X server we do
 * not have.  Here the named/shape lookups become Wayland cursor-theme lookups
 * (via libX11's mw_cursor_* helpers) and image cursors become ARGB Wayland
 * cursor buffers.  Xcursor files are read and written here as libXcursor
 * does, and themed images are found on XcursorLibraryPath() through each
 * theme's index.theme Inherits chain.  Animated cursors show their first
 * frame (XcursorSupportsAnim is false).
 */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include <stdatomic.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/Xlib.h>
#pragma GCC visibility pop

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "mw_ext.h"
#include "xcursor_io.h"

/* ------------------------------------------------------- object helpers */

XcursorImage *XcursorImageCreate(int width, int height)
{
    if (width <= 0 || height <= 0) return NULL;
    if (width > XCURSOR_IMAGE_MAX_SIZE || height > XCURSOR_IMAGE_MAX_SIZE)
        return NULL;
    XcursorImage *__single image = ((XcursorImage *__single)(calloc(1, sizeof *image)));
    if (!image) return NULL;
    image->version = XCURSOR_IMAGE_VERSION;
    image->size = width > height ? (XcursorDim)width : (XcursorDim)height;
    XcursorPixel *pixels = calloc((size_t)width * height, sizeof(XcursorPixel));
    if (!pixels) { free(image); return NULL; }
    image->width = (XcursorDim)width, image->height = (XcursorDim)height,
        image->pixels = pixels;
    return image;
 }

void XcursorImageDestroy(XcursorImage *image)
{
    if (!image) return;
    free(image->pixels);
    free(image);
 }

XcursorImages *XcursorImagesCreate(int size)
{
    if (size < 0) return NULL;
    XcursorImages *__single images = ((XcursorImages *__single)(calloc(1, sizeof *images)));
    if (!images) return NULL;
    images->images = calloc(size ? (size_t)size : 1, sizeof *images->images);
    images->nimage = 0;
    if (!images->images) { free(images); return NULL; }
    return images;
 }

void XcursorImagesDestroy(XcursorImages *images)
{
    if (!images) return;
    if (images->images)
        for (int i = 0; i < images->nimage; i++)
            XcursorImageDestroy(images->images[i]);
    free(images->images);
    free(images->name);
    free(images);
 }

void XcursorImagesSetName(XcursorImages *images, const char *__null_terminated _Nullable name)
{
    if (!images || !name) return;
    char *__null_terminated copy = strdup(name);
    if (!copy) return;
    free(images->name);
    images->name = copy;
 }


static int xcur_comment_read(XcursorFile *file, char *__null_terminated comment,
                             int len)
{
    if (len <= 0) return 0;
    unsigned char *__bidi_indexable buf = malloc((size_t)len);
    if (!buf) return -1;
    int r = (*file->read)(file, buf, len);
    if (r == len) {
        char *__bidi_indexable dst = __null_terminated_to_indexable(comment);
        for (int i = 0; i < len; i++)
            dst[i] = (char)buf[i];
        dst[len] = 0;
    }
    free(buf);
    return r;
}

static int xcur_comment_write(XcursorFile *file,
                              const char *__null_terminated comment,
                              int len)
{
    if (len <= 0) return 0;
    unsigned char *__bidi_indexable buf = malloc((size_t)len);
    if (!buf) return 0;
    const char *__bidi_indexable src = __null_terminated_to_indexable(comment);
    for (int i = 0; i < len; i++)
        buf[i] = (unsigned char)src[i];
    int r = (*file->write)(file, buf, len);
    free(buf);
    return r;
}

XcursorComment *XcursorCommentCreate(XcursorUInt comment_type, int length)
{
    if (length < 0 || length > XCURSOR_COMMENT_MAX_LEN) return NULL;
    XcursorComment *__single comment =
        ((XcursorComment *__single)(calloc(1, sizeof *comment)));
    if (!comment) return NULL;
    char *text = calloc((size_t)length + 1, 1);
    if (!text) {
        free(comment);
        return NULL;
    }
    comment->version = XCURSOR_COMMENT_VERSION;
    comment->comment_type = comment_type;
    comment->comment = mw_xlib_cstr(text);
    return comment;
 }

void XcursorCommentDestroy(XcursorComment *comment)
{
    if (!comment) return;
    free(comment->comment);
    free(comment);
 }

XcursorComments *XcursorCommentsCreate(int size)
{
    if (size < 0) return NULL;
    XcursorComments *__single comments = ((XcursorComments *__single)(calloc(1, sizeof *comments)));
    if (!comments) return NULL;
    comments->comments = calloc(size ? (size_t)size : 1,
                                sizeof *comments->comments);
    comments->ncomment = 0;
    if (!comments->comments) { free(comments); return NULL; }
    return comments;
 }

void XcursorCommentsDestroy(XcursorComments *comments)
{
    if (!comments) return;
    if (comments->comments)
        for (int i = 0; i < comments->ncomment; i++)
            XcursorCommentDestroy(comments->comments[i]);
    free(comments->comments);
    free(comments);
 }

XcursorCursors *XcursorCursorsCreate(Display *dpy, int size)
{
    if (size < 0) return NULL;
    XcursorCursors *__single cursors = ((XcursorCursors *__single)(calloc(1, sizeof *cursors)));
    if (!cursors) return NULL;
    cursors->cursors = calloc(size ? (size_t)size : 1, sizeof(Cursor));
    cursors->ncursor = 0;
    if (!cursors->cursors) { free(cursors); return NULL; }
    cursors->dpy = dpy;
    cursors->ref = 1;
    return cursors;
 }

void XcursorCursorsDestroy(XcursorCursors *cursors)
{
    if (!cursors || --cursors->ref > 0) return;
    if (cursors->cursors)
        for (int i = 0; i < cursors->ncursor; i++)
            if (cursors->cursors[i]) XFreeCursor(cursors->dpy, cursors->cursors[i]);
    free(cursors->cursors);
    free(cursors);
 }

XcursorAnimate *XcursorAnimateCreate(XcursorCursors *cursors)
{
    if (!cursors) return NULL;
    XcursorAnimate *__single animate = ((XcursorAnimate *__single)(calloc(1, sizeof *animate)));
    if (!animate) return NULL;
    cursors->ref++;
    animate->cursors = cursors;
    return animate;
 }

void XcursorAnimateDestroy(XcursorAnimate *animate)
{
    if (!animate) return;
    XcursorCursorsDestroy(animate->cursors);
    free(animate);
 }

Cursor XcursorAnimateNext(XcursorAnimate *animate)
{
    if (!animate || !animate->cursors || animate->cursors->ncursor <= 0)
        return None;
    if (animate->sequence < 0 || animate->sequence >= animate->cursors->ncursor)
        animate->sequence = 0;
    if (!animate->cursors->cursors) return None;
    return animate->cursors->cursors[animate->sequence++];
 }

/* ---------------------------------------------------------- file format
 *
 * Little-endian 32-bit words: the "Xcur" header (magic, header length,
 * version, ntoc), ntoc table entries (type, subtype, position), and chunks
 * that each start with (header length, type, subtype, version) matching
 * their table entry.  Image chunks add width, height, xhot, yhot, delay and
 * width*height ARGB pixels; comment chunks add a length and the text. */

typedef struct {
    XcursorUInt type, subtype, position;
} XcTocEntry;

typedef struct {
    XcursorUInt ntoc;
    XcTocEntry *__counted_by_or_null(ntoc) _Nullable toc;
} XcHeader;

#define XC_MAX_TOC 0x10000

static XcursorBool read_uint(XcursorFile *file, XcursorUInt *v)
{
    unsigned char b[4];
    if ((*file->read)(file, b, 4) != 4) return XcursorFalse;
    *v = (XcursorUInt)mw_xcur_rd32(b);
    return XcursorTrue;
 }

static XcursorBool write_uint(XcursorFile *file, XcursorUInt v)
{
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8),
                           (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    return (*file->write)(file, b, 4) == 4;
 }

static XcursorBool skip_bytes(XcursorFile *file, XcursorUInt n)
{
    unsigned char buf[64];
    while (n > 0) {
        int chunk = n > sizeof buf ? (int)sizeof buf : (int)n;
        if ((*file->read)(file, buf, chunk) != chunk) return XcursorFalse;
        n -= (XcursorUInt)chunk;
    }
    return XcursorTrue;
 }

static void header_free(XcHeader *h)
{
    if (!h) return;
    free(h->toc);
    free(h);
 }

static XcHeader *_Nullable header_read(XcursorFile *file)
{
    XcursorUInt magic, len, version, ntoc;
    if (!file || !file->read || !file->seek) return NULL;
    if (!read_uint(file, &magic) || magic != XCURSOR_MAGIC) return NULL;
    if (!read_uint(file, &len) || len < XCURSOR_FILE_HEADER_LEN) return NULL;
    if (!read_uint(file, &version) || !read_uint(file, &ntoc)) return NULL;
    if (ntoc > XC_MAX_TOC) return NULL;
    if (!skip_bytes(file, len - XCURSOR_FILE_HEADER_LEN)) return NULL;
    XcHeader *__single h = ((XcHeader *__single)(calloc(1, sizeof *h)));
    if (!h) return NULL;
    XcTocEntry *toc = calloc(ntoc ? ntoc : 1, sizeof *toc);
    if (!toc) { free(h); return NULL; }
    h->ntoc = ntoc, h->toc = toc;
    for (XcursorUInt i = 0; i < ntoc; i++) {
        if (!read_uint(file, &h->toc[i].type) ||
            !read_uint(file, &h->toc[i].subtype) ||
            !read_uint(file, &h->toc[i].position)) {
            header_free(h);
            return NULL;
        }
    }
    return h;
 }

/* Seek to table entry i and check its chunk header; returns the extra header
 * bytes past min_len that the caller must skip after reading its fields. */
static XcursorBool chunk_open(XcursorFile *file, const XcHeader *h,
                              XcursorUInt i, XcursorUInt min_len,
                              XcursorUInt *version, XcursorUInt *extra)
{
    XcursorUInt len, type, subtype;
    if (!h || !h->toc || i >= h->ntoc) return XcursorFalse;
    if ((*file->seek)(file, (long)h->toc[i].position, SEEK_SET) < 0)
        return XcursorFalse;
    if (!read_uint(file, &len) || !read_uint(file, &type) ||
        !read_uint(file, &subtype) || !read_uint(file, version))
        return XcursorFalse;
    if (type != h->toc[i].type || subtype != h->toc[i].subtype ||
        len < min_len)
        return XcursorFalse;
    *extra = len - min_len;
    return XcursorTrue;
 }

static XcursorImage *_Nullable image_read(XcursorFile *file, const XcHeader *h,
                                XcursorUInt i)
{
    XcursorUInt version, extra, w, ht, xhot, yhot, delay;
    if (!chunk_open(file, h, i, XCURSOR_IMAGE_HEADER_LEN, &version, &extra) ||
        !h || !h->toc || i >= h->ntoc)
        return NULL;
    if (!read_uint(file, &w) || !read_uint(file, &ht) ||
        !read_uint(file, &xhot) || !read_uint(file, &yhot) ||
        !read_uint(file, &delay))
        return NULL;
    if (w == 0 || ht == 0 || w > XCURSOR_IMAGE_MAX_SIZE ||
        ht > XCURSOR_IMAGE_MAX_SIZE || xhot > w || yhot > ht)
        return NULL;
    if (!skip_bytes(file, extra)) return NULL;
    XcursorImage *__single image = ((XcursorImage *__single)(XcursorImageCreate((int)w, (int)ht)));
    unsigned char *__bidi_indexable row = malloc((size_t)w * 4);
    if (!image || !row || !image->pixels) {
        XcursorImageDestroy(image);
        free(row);
        return NULL;
    }
    image->version = version;
    image->size = h->toc[i].subtype;
    image->xhot = xhot;
    image->yhot = yhot;
    image->delay = delay;
    for (XcursorUInt y = 0; y < ht; y++) {
        if ((*file->read)(file, row, (int)w * 4) != (int)w * 4) {
            XcursorImageDestroy(image);
            free(row);
            return NULL;
        }
        for (XcursorUInt x = 0; x < w; x++)
            image->pixels[(size_t)y * w + x] =
                (XcursorPixel)mw_xcur_rd32(row + (size_t)x * 4);
    }
    free(row);
    return image;
 }

static XcursorComment *_Nullable comment_read(XcursorFile *file, const XcHeader *h,
                                    XcursorUInt i)
{
    XcursorUInt version, extra, length;
    if (!chunk_open(file, h, i, XCURSOR_COMMENT_HEADER_LEN, &version, &extra) ||
        !h || !h->toc || i >= h->ntoc)
        return NULL;
    if (!read_uint(file, &length) || length > XCURSOR_COMMENT_MAX_LEN)
        return NULL;
    if (!skip_bytes(file, extra)) return NULL;
    XcursorComment *c = XcursorCommentCreate(h->toc[i].subtype, (int)length);
    if (!c || !c->comment) { XcursorCommentDestroy(c); return NULL; }
    c->version = version;
    if (length && xcur_comment_read(file, c->comment, (int)length) != (int)length) {
        XcursorCommentDestroy(c);
        return NULL;
    }
    return c;
 }

/* The nominal size nearest the request (the first such on ties), and how
 * many images have it. */
static XcursorDim best_size(const XcHeader *h, XcursorDim size, int *nsizes)
{
    XcursorDim best = 0;
    *nsizes = 0;
    if (!h || !h->toc) return 0;
    for (XcursorUInt i = 0; i < h->ntoc; i++) {
        if (h->toc[i].type != XCURSOR_IMAGE_TYPE) continue;
        XcursorDim s = h->toc[i].subtype;
        long d = labs((long)s - (long)size), bd = labs((long)best - (long)size);
        if (!best || d < bd) {
            best = s;
            *nsizes = 1;
        } else if (s == best) {
            (*nsizes)++;
        }
    }
    return best;
 }

static const XcursorImage *_Nullable images_at(const XcursorImages *images, int i)
{
    if (!images || !images->images || i < 0 || i >= images->nimage) return NULL;
    return images->images[i];
}

static const XcursorComment *_Nullable comments_at(const XcursorComments *comments, int i)
{
    if (!comments || !comments->comments || i < 0 || i >= comments->ncomment)
        return NULL;
    return comments->comments[i];
}

static bool images_append(XcursorImages *images, XcursorImage *image)
{
    if (!images || !images->images || !image) return false;
    int n = images->nimage;
    images->nimage = n + 1, images->images = images->images;
    images->images[n] = image;
    return true;
}

static bool comments_append(XcursorComments *comments, XcursorComment *comment)
{
    if (!comments || !comments->comments || !comment) return false;
    int n = comments->ncomment;
    comments->ncomment = n + 1, comments->comments = comments->comments;
    comments->comments[n] = comment;
    return true;
}

static bool cursors_append(XcursorCursors *cursors, Cursor cursor)
{
    if (!cursors || !cursors->cursors || !cursor) return false;
    int n = cursors->ncursor;
    cursors->ncursor = n + 1, cursors->cursors = cursors->cursors;
    cursors->cursors[n] = cursor;
    return true;
}

XcursorImage *XcursorXcFileLoadImage(XcursorFile *file, int size)
{
    if (!file || size < 0) return NULL;
    XcHeader *__single h = ((XcHeader *__single)(header_read(file)));
    if (!h || !h->toc) { header_free(h); return NULL; }
    int n;
    XcursorDim best = best_size(h, (XcursorDim)size, &n);
    XcursorImage *__single image = ((XcursorImage *__single)(NULL));
    for (XcursorUInt i = 0; best && i < h->ntoc; i++) {
        if (h->toc[i].type == XCURSOR_IMAGE_TYPE &&
            h->toc[i].subtype == best) {
            image = image_read(file, h, i);
            break;
        }
    }
    header_free(h);
    return image;
 }

XcursorImages *XcursorXcFileLoadImages(XcursorFile *file, int size)
{
    if (!file || size < 0) return NULL;
    XcHeader *__single h = ((XcHeader *__single)(header_read(file)));
    if (!h || !h->toc) { header_free(h); return NULL; }
    int n;
    XcursorDim best = best_size(h, (XcursorDim)size, &n);
    XcursorImages *__single images = ((XcursorImages *__single)(best ? XcursorImagesCreate(n) : NULL));
    for (XcursorUInt i = 0; images && i < h->ntoc; i++) {
        if (h->toc[i].type != XCURSOR_IMAGE_TYPE || h->toc[i].subtype != best)
            continue;
        XcursorImage *__single image = image_read(file, h, i);
        if (!image || !images_append(images, image)) {
            XcursorImageDestroy(image);
            XcursorImagesDestroy(images);
            images = NULL;
            break;
        }
    }
    header_free(h);
    return images;
 }

static XcursorBool xc_load(XcursorFile *file,
                           XcursorComments *_Nullable *_Nullable commentsp,
                           XcursorImages *_Nullable *imagesp)
{
    XcHeader *__single h = ((XcHeader *__single)(header_read(file)));
    if (!h || !h->toc) { header_free(h); return XcursorFalse; }
    int nimage = 0, ncomment = 0;
    for (XcursorUInt i = 0; i < h->ntoc; i++) {
        if (h->toc[i].type == XCURSOR_IMAGE_TYPE) nimage++;
        else if (h->toc[i].type == XCURSOR_COMMENT_TYPE) ncomment++;
    }
    XcursorImages *__single images = XcursorImagesCreate(nimage);
    if (!images) { header_free(h); return XcursorFalse; }
    XcursorComments *__single comments = commentsp ? XcursorCommentsCreate(ncomment) : NULL;
    if (commentsp && !comments) {
        XcursorImagesDestroy(images);
        header_free(h);
        return XcursorFalse;
    }
    XcursorBool ok = XcursorTrue;
    for (XcursorUInt i = 0; ok && i < h->ntoc; i++) {
        if (h->toc[i].type == XCURSOR_IMAGE_TYPE) {
            XcursorImage *__single image = image_read(file, h, i);
            if (image) {
                if (!images_append(images, image)) { XcursorImageDestroy(image); ok = XcursorFalse; }
            } else ok = XcursorFalse;
        } else if (comments && h->toc[i].type == XCURSOR_COMMENT_TYPE) {
            XcursorComment *__single c = comment_read(file, h, i);
            if (c) {
                if (!comments_append(comments, c)) { XcursorCommentDestroy(c); ok = XcursorFalse; }
            } else ok = XcursorFalse;
        }
    }
    header_free(h);
    if (!ok) {
        XcursorImagesDestroy(images);
        XcursorCommentsDestroy(comments);
        return XcursorFalse;
    }
    *imagesp = images;
    if (commentsp) *commentsp = comments;
    return XcursorTrue;
 }

XcursorImages *XcursorXcFileLoadAllImages(XcursorFile *file)
{
    XcursorImages *__single images = ((XcursorImages *__single)(NULL));
    if (!file || !xc_load(file, NULL, &images)) return NULL;
    return images;
 }

XcursorBool XcursorXcFileLoad(XcursorFile *file,
                              XcursorComments *_Nullable *_Nullable commentsp,
                              XcursorImages *_Nullable *_Nullable imagesp)
{
    if (!file || !commentsp || !imagesp) return XcursorFalse;
    return xc_load(file, commentsp, imagesp);
 }

XcursorBool XcursorXcFileSave(XcursorFile *file,
                              const XcursorComments *comments,
                              const XcursorImages *images)
{
    if (!file || !file->write || !comments || !images) return XcursorFalse;
    if (comments->ncomment < 0 || images->nimage < 0) return XcursorFalse;
    unsigned long ntoc = (unsigned long)comments->ncomment +
                         (unsigned long)images->nimage;
    if (ntoc > XC_MAX_TOC) return XcursorFalse;
    for (int i = 0; i < images->nimage; i++) {
        const XcursorImage *im = images_at(images, i);
        if (!im || !im->pixels || !im->width || !im->height ||
            im->width > XCURSOR_IMAGE_MAX_SIZE ||
            im->height > XCURSOR_IMAGE_MAX_SIZE)
            return XcursorFalse;
    }
    for (int i = 0; i < comments->ncomment; i++) {
        const XcursorComment *c = comments_at(comments, i);
        if (!c || !c->comment || strlen(c->comment) > XCURSOR_COMMENT_MAX_LEN)
            return XcursorFalse;
    }

    if (!write_uint(file, XCURSOR_MAGIC) ||
        !write_uint(file, XCURSOR_FILE_HEADER_LEN) ||
        !write_uint(file, XCURSOR_FILE_VERSION) ||
        !write_uint(file, (XcursorUInt)ntoc))
        return XcursorFalse;
    unsigned long long pos = XCURSOR_FILE_HEADER_LEN + ntoc * XCURSOR_FILE_TOC_LEN;
    for (int i = 0; i < comments->ncomment; i++) {
        const XcursorComment *c = comments_at(comments, i);
        if (!c || !c->comment) return XcursorFalse;
        if (pos > 0xffffffffull ||
            !write_uint(file, XCURSOR_COMMENT_TYPE) ||
            !write_uint(file, c->comment_type) ||
            !write_uint(file, (XcursorUInt)pos))
            return XcursorFalse;
        pos += XCURSOR_COMMENT_HEADER_LEN + strlen(c->comment);
    }
    for (int i = 0; i < images->nimage; i++) {
        const XcursorImage *im = images_at(images, i);
        if (!im) return XcursorFalse;
        if (pos > 0xffffffffull ||
            !write_uint(file, XCURSOR_IMAGE_TYPE) ||
            !write_uint(file, im->size) ||
            !write_uint(file, (XcursorUInt)pos))
            return XcursorFalse;
        pos += XCURSOR_IMAGE_HEADER_LEN +
               (unsigned long long)im->width * im->height * 4;
    }
    for (int i = 0; i < comments->ncomment; i++) {
        const XcursorComment *c = comments_at(comments, i);
        if (!c || !c->comment) return XcursorFalse;
        XcursorUInt len = (XcursorUInt)strlen(c->comment);
        if (!write_uint(file, XCURSOR_COMMENT_HEADER_LEN) ||
            !write_uint(file, XCURSOR_COMMENT_TYPE) ||
            !write_uint(file, c->comment_type) ||
            !write_uint(file, XCURSOR_COMMENT_VERSION) ||
            !write_uint(file, len))
            return XcursorFalse;
        if (len && xcur_comment_write(file, c->comment, (int)len) != (int)len)
            return XcursorFalse;
    }
    for (int i = 0; i < images->nimage; i++) {
        const XcursorImage *im = images_at(images, i);
        if (!im || !im->pixels) return XcursorFalse;
        if (!write_uint(file, XCURSOR_IMAGE_HEADER_LEN) ||
            !write_uint(file, XCURSOR_IMAGE_TYPE) ||
            !write_uint(file, im->size) ||
            !write_uint(file, XCURSOR_IMAGE_VERSION) ||
            !write_uint(file, im->width) || !write_uint(file, im->height) ||
            !write_uint(file, im->xhot) || !write_uint(file, im->yhot) ||
            !write_uint(file, im->delay))
            return XcursorFalse;
        size_t n = (size_t)im->width * im->height;
        for (size_t k = 0; k < n; k++)
            if (!write_uint(file, im->pixels[k])) return XcursorFalse;
    }
    return XcursorTrue;
 }

/* ------------------------------------------------- stdio and filenames */

static int stdio_read(XcursorFile *file, unsigned char *__sized_by(len) buf, int len)
{
    if (len <= 0 || !file->closure) return 0;
    return (int)fread(buf, 1, (size_t)len, file->closure);
 }

static int stdio_write(XcursorFile *file, unsigned char *__sized_by(len) buf, int len)
{
    if (len <= 0 || !file->closure) return 0;
    return (int)fwrite(buf, 1, (size_t)len, file->closure);
 }

static int stdio_seek(XcursorFile *file, long offset, int whence)
{
    if (!file->closure) return -1;
    return fseek(file->closure, offset, whence);
 }

static void stdio_file(XcursorFile *xf, FILE *f)
{
    xf->closure = f;
    xf->read = stdio_read;
    xf->write = stdio_write;
    xf->seek = stdio_seek;
 }

XcursorImage *XcursorFileLoadImage(FILE *_Nullable file, int size)
{
    if (!file) return NULL;
    XcursorFile f;
    stdio_file(&f, file);
    return XcursorXcFileLoadImage(&f, size);
 }

XcursorImages *XcursorFileLoadImages(FILE *_Nullable file, int size)
{
    if (!file) return NULL;
    XcursorFile f;
    stdio_file(&f, file);
    return XcursorXcFileLoadImages(&f, size);
 }

XcursorImages *XcursorFileLoadAllImages(FILE *_Nullable file)
{
    if (!file) return NULL;
    XcursorFile f;
    stdio_file(&f, file);
    return XcursorXcFileLoadAllImages(&f);
 }

XcursorBool XcursorFileLoad(FILE *_Nullable file,
                            XcursorComments *_Nullable *_Nullable commentsp,
                            XcursorImages *_Nullable *_Nullable imagesp)
{
    if (!file) return XcursorFalse;
    XcursorFile f;
    stdio_file(&f, file);
    return XcursorXcFileLoad(&f, commentsp, imagesp);
 }

XcursorBool XcursorFileSave(FILE *_Nullable file,
                            const XcursorComments *_Nullable comments,
                            const XcursorImages *_Nullable images)
{
    if (!file) return XcursorFalse;
    XcursorFile f;
    stdio_file(&f, file);
    return XcursorXcFileSave(&f, comments, images) && fflush(file) != EOF;
 }

XcursorBool XcursorFileSaveImages(FILE *_Nullable file,
                                  const XcursorImages *_Nullable images)
{
    XcursorComments *__single comments = XcursorCommentsCreate(0);
    if (!comments) return XcursorFalse;
    XcursorBool ok = XcursorFileSave(file, comments, images);
    XcursorCommentsDestroy(comments);
    return ok;
 }

XcursorImage *XcursorFilenameLoadImage(const char *__null_terminated _Nullable filename,
                                       int size)
{
    if (!filename) return NULL;
    FILE *__single f = fopen(filename, "rb");
    if (!f) return NULL;
    XcursorImage *__single image = XcursorFileLoadImage(f, size);
    fclose(f);
    return image;
 }

XcursorImages *XcursorFilenameLoadImages(const char *__null_terminated _Nullable filename,
                                         int size)
{
    if (!filename) return NULL;
    FILE *__single f = fopen(filename, "rb");
    if (!f) return NULL;
    XcursorImages *__single images = XcursorFileLoadImages(f, size);
    fclose(f);
    return images;
 }

XcursorImages *XcursorFilenameLoadAllImages(const char *__null_terminated _Nullable filename)
{
    if (!filename) return NULL;
    FILE *__single f = fopen(filename, "rb");
    if (!f) return NULL;
    XcursorImages *__single images = XcursorFileLoadAllImages(f);
    fclose(f);
    return images;
 }

XcursorBool XcursorFilenameLoad(const char *__null_terminated _Nullable filename,
                                XcursorComments *_Nullable *_Nullable commentsp,
                                XcursorImages *_Nullable *_Nullable imagesp)
{
    if (!filename) return XcursorFalse;
    FILE *__single f = fopen(filename, "rb");
    if (!f) return XcursorFalse;
    XcursorBool ok = XcursorFileLoad(f, commentsp, imagesp);
    fclose(f);
    return ok;
 }

XcursorBool XcursorFilenameSave(const char *__null_terminated _Nullable filename,
                                const XcursorComments *_Nullable comments,
                                const XcursorImages *_Nullable images)
{
    if (!filename || !comments || !images) return XcursorFalse;
    FILE *__single f = fopen(filename, "wb");
    if (!f) return XcursorFalse;
    XcursorBool ok = XcursorFileSave(f, comments, images);
    if (fclose(f) == EOF) ok = XcursorFalse;
    return ok;
 }

XcursorBool XcursorFilenameSaveImages(const char *__null_terminated _Nullable filename,
                                      const XcursorImages *_Nullable images)
{
    XcursorComments *__single comments = XcursorCommentsCreate(0);
    if (!comments) return XcursorFalse;
    XcursorBool ok = XcursorFilenameSave(filename, comments, images);
    XcursorCommentsDestroy(comments);
    return ok;
 }

/* ------------------------------------------------------------ cursors */

Cursor XcursorImageLoadCursor(Display *dpy, const XcursorImage *_Nullable image)
{
    if (!image || !image->pixels) return None;
    return mw_cursor_from_image(dpy, (int)image->width, (int)image->height,
                                (int)image->xhot, (int)image->yhot,
                                image->pixels);
 }

Cursor XcursorImagesLoadCursor(Display *dpy, const XcursorImages *_Nullable images)
{
    if (!images || images->nimage <= 0) return None;
    return XcursorImageLoadCursor(dpy, images_at(images, 0));
 }

XcursorCursors *XcursorImagesLoadCursors(Display *dpy,
                                         const XcursorImages *_Nullable images)
{
    if (!images || images->nimage <= 0) return NULL;
    XcursorCursors *__single cursors = XcursorCursorsCreate(dpy, images->nimage);
    if (!cursors) return NULL;
    for (int i = 0; i < images->nimage; i++) {
        Cursor c = XcursorImageLoadCursor(dpy, images_at(images, i));
        if (!c || !cursors_append(cursors, c)) {
            if (c) XFreeCursor(dpy, c);
            XcursorCursorsDestroy(cursors);
            return NULL;
        }
    }
    return cursors;
 }

Cursor XcursorFilenameLoadCursor(Display *dpy, const char *__null_terminated _Nullable file)
{
    XcursorImages *__single images =
        XcursorFilenameLoadImages(file, XcursorGetDefaultSize(dpy));
    if (!images) return None;
    Cursor c = XcursorImagesLoadCursor(dpy, images);
    XcursorImagesDestroy(images);
    return c;
 }

XcursorCursors *XcursorFilenameLoadCursors(Display *dpy,
                                           const char *__null_terminated _Nullable file)
{
    XcursorImages *__single images =
        XcursorFilenameLoadImages(file, XcursorGetDefaultSize(dpy));
    if (!images) return NULL;
    XcursorCursors *__single cursors = XcursorImagesLoadCursors(dpy, images);
    XcursorImagesDestroy(images);
    return cursors;
 }

static XcursorCursors *_Nullable single_cursor(Display *dpy, Cursor c)
{
    if (!c) return NULL;
    XcursorCursors *__single cursors = XcursorCursorsCreate(dpy, 1);
    if (!cursors) { XFreeCursor(dpy, c); return NULL; }
    if (!cursors_append(cursors, c)) {
        XcursorCursorsDestroy(cursors);
        XFreeCursor(dpy, c);
        return NULL;
    }
    return cursors;
 }

Cursor XcursorLibraryLoadCursor(Display *dpy,
                                const char *__null_terminated _Nullable file)
{
    if (!file) return None;
    return mw_cursor_load_named(dpy, file);
 }

XcursorCursors *XcursorLibraryLoadCursors(Display *dpy,
                                          const char *__null_terminated _Nullable file)
{
    return single_cursor(dpy, XcursorLibraryLoadCursor(dpy, file));
 }

Cursor XcursorShapeLoadCursor(Display *dpy, unsigned int shape)
{
    return mw_cursor_load_shape(dpy, shape);
 }

XcursorCursors *XcursorShapeLoadCursors(Display *dpy, unsigned int shape)
{
    return single_cursor(dpy, XcursorShapeLoadCursor(dpy, shape));
 }

/* ------------------------------------------------------- theme library */

/* The cursorfont names in glyph order (shape = index * 2), sorted. */
static const char *const standard_names[] = {
    "X_cursor", "arrow", "based_arrow_down", "based_arrow_up", "boat",
    "bogosity", "bottom_left_corner", "bottom_right_corner", "bottom_side",
    "bottom_tee", "box_spiral", "center_ptr", "circle", "clock", "coffee_mug",
    "cross", "cross_reverse", "crosshair", "diamond_cross", "dot", "dotbox",
    "double_arrow", "draft_large", "draft_small", "draped_box", "exchange",
    "fleur", "gobbler", "gumby", "hand1", "hand2", "heart", "icon",
    "iron_cross", "left_ptr", "left_side", "left_tee", "leftbutton",
    "ll_angle", "lr_angle", "man", "middlebutton", "mouse", "pencil", "pirate",
    "plus", "question_arrow", "right_ptr", "right_side", "right_tee",
    "rightbutton", "rtl_logo", "sailboat", "sb_down_arrow",
    "sb_h_double_arrow", "sb_left_arrow", "sb_right_arrow", "sb_up_arrow",
    "sb_v_double_arrow", "shuttle", "sizing", "spider", "spraycan", "star",
    "target", "tcross", "top_left_arrow", "top_left_corner",
    "top_right_corner", "top_side", "top_tee", "trek", "ul_angle", "umbrella",
    "ur_angle", "watch", "xterm",
};
#define NUM_STANDARD_NAMES (int)(sizeof standard_names / sizeof *standard_names)

/* Checked in-process path override for the Xcursor test harness; production
 * resolves $XCURSOR_PATH below and the override is unused there. */
static _Thread_local char *__null_terminated _Nullable xcur_test_path;
void mw_xcursor_set_library_path(const char *__null_terminated path _Noescape);
void mw_xcursor_set_library_path(const char *__null_terminated path _Noescape)
{
    xcur_test_path = mw_strdup(path);
}

const char *__null_terminated XcursorLibraryPath(void)
{
    _Thread_local static const char *__null_terminated _Nullable path;
    if (xcur_test_path) return xcur_test_path;
    if (!path) {
        path = getenv("XCURSOR_PATH");
        if (!path)
            path = "~/.local/share/icons:~/.icons:/usr/share/icons:"
                   "/usr/share/pixmaps";
    }
    return path ? path : "";
 }

int XcursorLibraryShape(const char *__null_terminated _Nullable library)
{
    if (!library) return -1;
    int lo = 0, hi = NUM_STANDARD_NAMES - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(library, standard_names[mid]);
        if (!c) return mid << 1;
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return -1;
 }

static FILE *_Nullable library_open(const char *__null_terminated _Nullable file,
                                    const char *__null_terminated _Nullable theme)
{
    if (!file || !*file || strchr(file, '/')) return NULL;
    const char *__null_terminated path = XcursorLibraryPath();
    FILE *__single f = theme ? mw_xcur_scan_theme(theme, file, path, 0) : NULL;
    if (!f) f = mw_xcur_scan_theme("default", file, path, 0);
    return f;
 }

XcursorImage *XcursorLibraryLoadImage(const char *__null_terminated _Nullable file,
                                      const char *__null_terminated _Nullable theme,
                                      int size)
{
    FILE *__single f = library_open(file, theme);
    if (!f) return NULL;
    XcursorImage *__single image = XcursorFileLoadImage(f, size);
    fclose(f);
    return image;
 }

XcursorImages *XcursorLibraryLoadImages(const char *__null_terminated _Nullable file,
                                        const char *__null_terminated _Nullable theme,
                                        int size)
{
    FILE *__single f = library_open(file, theme);
    if (!f) return NULL;
    XcursorImages *__single images = XcursorFileLoadImages(f, size);
    fclose(f);
    if (images && file) XcursorImagesSetName(images, file);
    return images;
 }

XcursorImage *XcursorShapeLoadImage(unsigned int shape,
                                    const char *__null_terminated _Nullable theme,
                                    int size)
{
    unsigned int id = shape >> 1;
    if (id >= (unsigned int)NUM_STANDARD_NAMES) return NULL;
    return XcursorLibraryLoadImage(standard_names[id], theme, size);
 }

XcursorImages *XcursorShapeLoadImages(unsigned int shape,
                                      const char *__null_terminated _Nullable theme,
                                      int size)
{
    unsigned int id = shape >> 1;
    if (id >= (unsigned int)NUM_STANDARD_NAMES) return NULL;
    return XcursorLibraryLoadImages(standard_names[id], theme, size);
 }

/* ---------------------------------------------------------- settings */

static _Atomic XcursorBool resizable, theme_core;

XcursorBool XcursorSupportsARGB(Display *dpy)
{
    (void)dpy;
    return XcursorTrue;
 }

XcursorBool XcursorSupportsAnim(Display *dpy)
{
    (void)dpy;
    return XcursorFalse;
 }

XcursorBool XcursorSetDefaultSize(Display *dpy, int size)
{
    mw_cursor_size_set(dpy, size);
    return XcursorTrue;
 }

int XcursorGetDefaultSize(Display *dpy)
{
    return mw_cursor_size_get(dpy);
 }

XcursorBool XcursorSetResizable(Display *dpy, XcursorBool flag)
{
    (void)dpy;
    atomic_store_explicit(&resizable, flag ? XcursorTrue : XcursorFalse, memory_order_release);
    return XcursorTrue;
 }

XcursorBool XcursorGetResizable(Display *dpy)
{
    (void)dpy;
    return atomic_load_explicit(&resizable, memory_order_acquire);
 }

XcursorBool XcursorSetTheme(Display *dpy,
                            const char *__null_terminated _Nullable theme)
{
    mw_cursor_theme_set(dpy, theme ? theme : "");
    return XcursorTrue;
 }

/* As in libXcursor, the string belongs to the library (callers never free
 * it -- a fresh copy per call leaked), and NULL means no theme is set. */
char *__null_terminated _Nullable XcursorGetTheme(Display *dpy)
{
    return mw_cursor_theme_peek(dpy);
 }

XcursorBool XcursorSetThemeCore(Display *dpy, XcursorBool flag)
{
    (void)dpy;
    atomic_store_explicit(&theme_core, flag ? XcursorTrue : XcursorFalse, memory_order_release);
    return XcursorTrue;
 }

XcursorBool XcursorGetThemeCore(Display *dpy)
{
    (void)dpy;
    return atomic_load_explicit(&theme_core, memory_order_acquire);
 }

/* ------------------------------------------- Xlib cursor hook entry points */

/* Minimal RFC 1321 MD5 matching libXcursor's XcursorImageHash. */
typedef struct { uint32_t s[4]; uint64_t bits; unsigned char buf[64]; } XcMd5;

static void md5_block(uint32_t *__counted_by(4) s,
                      const unsigned char *__counted_by(64) b)
{
    static const uint32_t k[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u,
    };
    static const unsigned r[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21,
    };
    uint32_t m[16];
    for (int i = 0; i < 16; i++) m[i] = mw_xcur_rd32(b + i * 4);
    uint32_t a = s[0], bb = s[1], c = s[2], d = s[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16)      { f = (bb & c) | ((~bb) & d); g = (uint32_t)i; }
        else if (i < 32) { f = (d & bb) | ((~d) & c);  g = (uint32_t)(5 * i + 1) & 15u; }
        else if (i < 48) { f = bb ^ c ^ d;             g = (uint32_t)(3 * i + 5) & 15u; }
        else             { f = c ^ (bb | (~d));        g = (uint32_t)(7 * i) & 15u; }
        uint32_t tmp = d;
        d = c; c = bb;
        uint32_t v = a + f + k[i] + m[g];
        bb = bb + ((v << r[i]) | (v >> (32u - r[i])));
        a = tmp;
    }
    s[0] += a; s[1] += bb; s[2] += c; s[3] += d;
 }

static void md5_update(XcMd5 *ctx,
                       const unsigned char *__counted_by(len) data, size_t len)
{
    size_t idx = (size_t)((ctx->bits >> 3) & 63u);
    ctx->bits += (uint64_t)len * 8u;
    for (size_t i = 0; i < len; i++) {
        ctx->buf[idx++] = data[i];
        if (idx == 64) { md5_block(ctx->s, ctx->buf); idx = 0; }
    }
 }

#ifdef __SAFE_C__
void XcursorImageHash(XImage *_Nullable image,
                      unsigned char *__counted_by(XCURSOR_BITMAP_HASH_SIZE) hash)
#else
void XcursorImageHash(XImage *_Nullable image,
                      unsigned char hash[XCURSOR_BITMAP_HASH_SIZE])
#endif
{
    memset(hash, 0, XCURSOR_BITMAP_HASH_SIZE);
    if (!image || image->width <= 0 || image->height <= 0) return;
    XcMd5 ctx = { { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u }, 0, {0} };
    for (int y = 0; y < image->height; y++) {
        for (int x = 0; x < image->width; x++) {
            unsigned char b = (unsigned char)(XGetPixel(image, x, y) ? 1 : 0);
            md5_update(&ctx, &b, 1);
        }
    }
    uint64_t total_bits = ctx.bits;
    unsigned char pad = 0x80;
    md5_update(&ctx, &pad, 1);
    unsigned char zero = 0;
    while (((ctx.bits >> 3) & 63u) != 56u) md5_update(&ctx, &zero, 1);
    unsigned char len_le[8];
    for (int i = 0; i < 8; i++) len_le[i] = (unsigned char)(total_bits >> (8 * i));
    md5_update(&ctx, len_le, 8);
    for (int i = 0; i < 4; i++) {
        hash[i * 4 + 0] = (unsigned char)(ctx.s[i]);
        hash[i * 4 + 1] = (unsigned char)(ctx.s[i] >> 8);
        hash[i * 4 + 2] = (unsigned char)(ctx.s[i] >> 16);
        hash[i * 4 + 3] = (unsigned char)(ctx.s[i] >> 24);
    }
 }

void XcursorNoticeCreateBitmap(Display *dpy, Pixmap pid,
                               unsigned int width, unsigned int height)
{
    (void)dpy; (void)pid; (void)width; (void)height;
 }

void XcursorNoticePutBitmap(Display *dpy, Drawable draw, XImage *image)
{
    (void)dpy; (void)draw; (void)image;
 }

Cursor XcursorTryShapeBitmapCursor(Display *dpy, Pixmap source, Pixmap mask,
                                   XColor *foreground, XColor *background,
                                   unsigned int x, unsigned int y)
{
    (void)dpy; (void)source; (void)mask; (void)foreground; (void)background;
    (void)x; (void)y;
    return None;
 }

Cursor XcursorTryShapeCursor(Display *dpy, Font source_font, Font mask_font,
                             unsigned int source_char, unsigned int mask_char,
                             XColor _Xconst *foreground,
                             XColor _Xconst *background)
{
    (void)source_font; (void)mask_font; (void)foreground; (void)background;
    /* Standard cursorfont shapes are even glyph indices paired with mask_char == source_char + 1. */
    if ((source_char & 1u) != 0 ||
        (mask_char != 0 && mask_char != source_char + 1) ||
        (source_char >> 1) >= (unsigned int)NUM_STANDARD_NAMES)
        return None;
    return XcursorShapeLoadCursor(dpy, source_char);
 }
