/* Safe C contracts for Xcursor used by the checked libXcursor facade. */
#ifndef MW_SAFE_XCURSOR_H
#define MW_SAFE_XCURSOR_H
#ifndef __SAFE_C__
#include_next <X11/Xcursor/Xcursor.h>
#else
#ifndef _XCURSOR_H_
#define _XCURSOR_H_
#include <stdio.h>
#include <stdint.h>
#include <X11/Xfuncproto.h>
#include <X11/Xlib.h>

typedef int             XcursorBool;
typedef uint32_t        XcursorUInt;
typedef XcursorUInt     XcursorDim;
typedef XcursorUInt     XcursorPixel;

#define XcursorTrue     1
#define XcursorFalse    0

#define XCURSOR_MAGIC   0x72756358
#define XCURSOR_LIB_MAJOR 1
#define XCURSOR_LIB_MINOR 2
#define XCURSOR_LIB_REVISION 3
#define XCURSOR_LIB_VERSION ((XCURSOR_LIB_MAJOR * 10000) + \
                             (XCURSOR_LIB_MINOR * 100) + \
                             (XCURSOR_LIB_REVISION))
#define XCURSOR_FILE_MAJOR 1
#define XCURSOR_FILE_MINOR 0
#define XCURSOR_FILE_VERSION ((XCURSOR_FILE_MAJOR << 16) | (XCURSOR_FILE_MINOR))
#define XCURSOR_FILE_HEADER_LEN (4 * 4)
#define XCURSOR_FILE_TOC_LEN    (3 * 4)

typedef struct _XcursorFileToc {
    XcursorUInt type;
    XcursorUInt subtype;
    XcursorUInt position;
} XcursorFileToc;

typedef struct _XcursorFileHeader {
    XcursorUInt magic;
    XcursorUInt header;
    XcursorUInt version;
    XcursorUInt ntoc;
    XcursorFileToc *tocs;
} XcursorFileHeader;

#define XCURSOR_CHUNK_HEADER_LEN (4 * 4)
typedef struct _XcursorChunkHeader {
    XcursorUInt header;
    XcursorUInt type;
    XcursorUInt subtype;
    XcursorUInt version;
} XcursorChunkHeader;

#define XCURSOR_COMMENT_TYPE        0xfffe0001
#define XCURSOR_COMMENT_VERSION     1
#define XCURSOR_COMMENT_HEADER_LEN  (XCURSOR_CHUNK_HEADER_LEN + (1 * 4))
#define XCURSOR_COMMENT_COPYRIGHT   1
#define XCURSOR_COMMENT_LICENSE     2
#define XCURSOR_COMMENT_OTHER       3
#define XCURSOR_COMMENT_MAX_LEN     0x100000

typedef struct _XcursorComment {
    XcursorUInt version;
    XcursorUInt comment_type;
    char *__null_terminated _Nullable comment;
} XcursorComment;

#define XCURSOR_IMAGE_TYPE          0xfffd0002
#define XCURSOR_IMAGE_VERSION       1
#define XCURSOR_IMAGE_HEADER_LEN    (XCURSOR_CHUNK_HEADER_LEN + (5 * 4))
#define XCURSOR_IMAGE_MAX_SIZE      0x7fff

typedef struct _XcursorImage {
    XcursorUInt version;
    XcursorDim  size;
    XcursorDim  width;
    XcursorDim  height;
    XcursorDim  xhot;
    XcursorDim  yhot;
    XcursorUInt delay;
    XcursorPixel *__counted_by_or_null(width * height) _Nullable pixels;
} XcursorImage;

typedef struct _XcursorImages {
    int nimage;
    XcursorImage **__counted_by_or_null(nimage) _Nullable images;
    char *__null_terminated _Nullable name;
} XcursorImages;

typedef struct _XcursorCursors {
    Display *dpy;
    int ref;
    int ncursor;
    Cursor *__counted_by_or_null(ncursor) _Nullable cursors;
} XcursorCursors;

typedef struct _XcursorAnimate {
    XcursorCursors *_Nullable cursors;
    int sequence;
} XcursorAnimate;

typedef struct _XcursorFile XcursorFile;
struct _XcursorFile {
    FILE *_Nullable closure;
    int (*read)(XcursorFile *file,
                unsigned char *__sized_by(len) buf, int len);
    int (*write)(XcursorFile *file,
                 unsigned char *__sized_by(len) buf, int len);
    int (*seek)(XcursorFile *file, long offset, int whence);
};

typedef struct _XcursorComments {
    int ncomment;
    XcursorComment **__counted_by_or_null(ncomment) _Nullable comments;
} XcursorComments;

#define XCURSOR_CORE_THEME "core"

_XFUNCPROTOBEGIN

XcursorImage *_Nullable XcursorImageCreate(int width, int height);
void XcursorImageDestroy(XcursorImage *_Nullable image);
XcursorImages *_Nullable XcursorImagesCreate(int size);
void XcursorImagesDestroy(XcursorImages *_Nullable images);
void XcursorImagesSetName(XcursorImages *_Nullable images,
                          const char *__null_terminated _Nullable name);
XcursorCursors *_Nullable XcursorCursorsCreate(Display *dpy, int size);
void XcursorCursorsDestroy(XcursorCursors *_Nullable cursors);
XcursorAnimate *_Nullable XcursorAnimateCreate(XcursorCursors *_Nullable cursors);
void XcursorAnimateDestroy(XcursorAnimate *_Nullable animate);
Cursor XcursorAnimateNext(XcursorAnimate *_Nullable animate);
XcursorComment *_Nullable XcursorCommentCreate(XcursorUInt comment_type,
                                               int length);
void XcursorCommentDestroy(XcursorComment *_Nullable comment);
XcursorComments *_Nullable XcursorCommentsCreate(int size);
void XcursorCommentsDestroy(XcursorComments *_Nullable comments);

XcursorImage *_Nullable XcursorXcFileLoadImage(XcursorFile *_Nullable file,
                                               int size);
XcursorImages *_Nullable XcursorXcFileLoadImages(XcursorFile *_Nullable file,
                                                 int size);
XcursorImages *_Nullable XcursorXcFileLoadAllImages(XcursorFile *_Nullable file);
XcursorBool XcursorXcFileLoad(XcursorFile *_Nullable file,
                              XcursorComments *_Nullable *commentsp,
                              XcursorImages *_Nullable *imagesp);
XcursorBool XcursorXcFileSave(XcursorFile *_Nullable file,
                              const XcursorComments *_Nullable comments,
                              const XcursorImages *_Nullable images);

XcursorImage *_Nullable XcursorFileLoadImage(FILE *_Nullable file, int size);
XcursorImages *_Nullable XcursorFileLoadImages(FILE *_Nullable file, int size);
XcursorImages *_Nullable XcursorFileLoadAllImages(FILE *_Nullable file);
XcursorBool XcursorFileLoad(FILE *_Nullable file,
                            XcursorComments *_Nullable *commentsp,
                            XcursorImages *_Nullable *imagesp);
XcursorBool XcursorFileSaveImages(FILE *_Nullable file,
                                  const XcursorImages *_Nullable images);
XcursorBool XcursorFileSave(FILE *_Nullable file,
                            const XcursorComments *_Nullable comments,
                            const XcursorImages *_Nullable images);

XcursorImage *_Nullable XcursorFilenameLoadImage(
    const char *__null_terminated _Nullable filename, int size);
XcursorImages *_Nullable XcursorFilenameLoadImages(
    const char *__null_terminated _Nullable filename, int size);
XcursorImages *_Nullable XcursorFilenameLoadAllImages(
    const char *__null_terminated _Nullable file);
XcursorBool XcursorFilenameLoad(const char *__null_terminated _Nullable file,
                                XcursorComments *_Nullable *commentsp,
                                XcursorImages *_Nullable *imagesp);
XcursorBool XcursorFilenameSaveImages(const char *__null_terminated _Nullable filename,
                                      const XcursorImages *_Nullable images);
XcursorBool XcursorFilenameSave(const char *__null_terminated _Nullable file,
                                const XcursorComments *_Nullable comments,
                                const XcursorImages *_Nullable images);

XcursorImage *_Nullable XcursorLibraryLoadImage(
    const char *__null_terminated _Nullable library,
    const char *__null_terminated _Nullable theme, int size);
XcursorImages *_Nullable XcursorLibraryLoadImages(
    const char *__null_terminated _Nullable library,
    const char *__null_terminated _Nullable theme, int size);
const char *__null_terminated XcursorLibraryPath(void);
int XcursorLibraryShape(const char *__null_terminated _Nullable library);

Cursor XcursorImageLoadCursor(Display *dpy, const XcursorImage *_Nullable image);
XcursorCursors *_Nullable XcursorImagesLoadCursors(
    Display *dpy, const XcursorImages *_Nullable images);
Cursor XcursorImagesLoadCursor(Display *dpy, const XcursorImages *_Nullable images);
Cursor XcursorFilenameLoadCursor(Display *dpy,
                                 const char *__null_terminated _Nullable file);
XcursorCursors *_Nullable XcursorFilenameLoadCursors(
    Display *dpy, const char *__null_terminated _Nullable file);
Cursor XcursorLibraryLoadCursor(Display *dpy,
                                const char *__null_terminated _Nullable file);
XcursorCursors *_Nullable XcursorLibraryLoadCursors(
    Display *dpy, const char *__null_terminated _Nullable file);
XcursorImage *_Nullable XcursorShapeLoadImage(unsigned int shape,
                                              const char *__null_terminated _Nullable theme,
                                              int size);
XcursorImages *_Nullable XcursorShapeLoadImages(unsigned int shape,
                                                const char *__null_terminated _Nullable theme,
                                                int size);
Cursor XcursorShapeLoadCursor(Display *dpy, unsigned int shape);
XcursorCursors *_Nullable XcursorShapeLoadCursors(Display *dpy, unsigned int shape);

Cursor XcursorTryShapeCursor(Display *dpy, Font source_font, Font mask_font,
                             unsigned int source_char, unsigned int mask_char,
                             XColor _Xconst *_Nullable foreground,
                             XColor _Xconst *_Nullable background);
void XcursorNoticeCreateBitmap(Display *dpy, Pixmap pid,
                               unsigned int width, unsigned int height);
void XcursorNoticePutBitmap(Display *dpy, Drawable draw, XImage *image);
Cursor XcursorTryShapeBitmapCursor(Display *dpy, Pixmap source, Pixmap mask,
                                   XColor *foreground, XColor *background,
                                   unsigned int x, unsigned int y);
#define XCURSOR_BITMAP_HASH_SIZE 16
void XcursorImageHash(XImage *_Nullable image,
                      unsigned char *__counted_by(XCURSOR_BITMAP_HASH_SIZE) hash);

XcursorBool XcursorSupportsARGB(Display *dpy);
XcursorBool XcursorSupportsAnim(Display *dpy);
XcursorBool XcursorSetDefaultSize(Display *dpy, int size);
int XcursorGetDefaultSize(Display *dpy);
XcursorBool XcursorSetResizable(Display *dpy, XcursorBool flag);
XcursorBool XcursorGetResizable(Display *dpy);
XcursorBool XcursorSetTheme(Display *dpy,
                            const char *__null_terminated _Nullable theme);
char *__null_terminated _Nullable XcursorGetTheme(Display *dpy);
XcursorBool XcursorGetThemeCore(Display *dpy);
XcursorBool XcursorSetThemeCore(Display *dpy, XcursorBool theme_core);

_XFUNCPROTOEND
#endif /* _XCURSOR_H_ */
#endif /* __SAFE_C__ */
#endif /* MW_SAFE_XCURSOR_H */
