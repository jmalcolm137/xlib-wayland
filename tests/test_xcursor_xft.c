/* test_xcursor_xft.c — the libXcursor and libXft facades beyond cursor
 * shapes and text drawing: Xcursor files written, read back by nominal size
 * and rejected when malformed, theme lookup through XCURSOR_PATH and
 * Inherits, image cursors; XLFD parsing, font listing and retargeting an
 * XftDraw.  The file and parsing checks need no display. */
#include "mw_safe.h"
#include "mw_event.h"
#include <X11/Xlib.h>
#include <X11/Xcursor/Xcursor.h>
#include <fontconfig/fontconfig.h>
#include <X11/Xft/Xft.h>
#include <X11/cursorfont.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "harness.h"

void mw_xcursor_set_library_path(const char *__null_terminated path _Noescape);

static XcursorImage *_Nullable make_image(int dim, XcursorPixel fill, int delay)
{

    XcursorImage *__single im = ((XcursorImage *__single)(XcursorImageCreate(dim, dim)));
    if (!im || !im->pixels) return NULL;
    for (int i = 0; i < dim * dim; i++) im->pixels[i] = fill;
    im->xhot = (XcursorDim)dim / 2;
    im->yhot = 1;
    im->delay = (XcursorUInt)delay;
    return im;
 }

static void write_file(const char *__null_terminated path _Noescape,
                       const unsigned char *buf, size_t n)
{

    FILE *__single f = ((FILE *__single)(fopen(path, "wb")));
    if (!f) return;
    fwrite(buf, 1, n, f);
    fclose(f);
 }

static unsigned char *__counted_by_or_null(*n) _Nullable
read_file(const char *__null_terminated path _Noescape, size_t *n)
{
    FILE *__single f = ((FILE *__single)(fopen(path, "rb")));
    if (!f) return NULL;
    unsigned char *__bidi_indexable buf = malloc(1 << 16);
    if (!buf) { fclose(f); return NULL; }
    *n = fread(buf, 1, 1 << 16, f);
    fclose(f);
    return buf;
 }

static void put32(unsigned char *__bidi_indexable p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void xcursor_files(const char *__null_terminated dir _Noescape,
                          char *__counted_by(cplen) cursor_path, size_t cplen)
{
    char cpath[512];
    snprintf(cpath, sizeof cpath, "%s/two-sizes", dir);
    snprintf(cursor_path, cplen, "%s", cpath);
    char *__null_terminated cpath_s = strdup(cpath);

    /* Sizes 16 (one frame) and 24 (two frames), plus a comment. */
    XcursorImages *__single _Nullable images = XcursorImagesCreate(3);
    CHECK(images && images->nimage == 0);
    if (!images || !images->images) { free(cpath_s); return; }
    XcursorImage *__single _Nullable im0 = make_image(16, 0xff112233u, 0);
    XcursorImage *__single _Nullable im1 = make_image(24, 0xff445566u, 50);
    XcursorImage *__single _Nullable im2 = make_image(24, 0x80778899u, 60);
    if (!im0 || !im1 || !im2) {
        XcursorImageDestroy(im0); XcursorImageDestroy(im1);
        XcursorImageDestroy(im2); XcursorImagesDestroy(images);
        free(cpath_s);
        return;
    }
    images->images[0] = im0;
    images->images[1] = im1;
    images->images[2] = im2;
    _Set(images->images, images->nimage, images->images, 3);
    XcursorImagesSetName(images, "two-sizes");
    CHECK(images->name && !strcmp(images->name, "two-sizes"));
    XcursorComments *__single _Nullable comments = XcursorCommentsCreate(1);
    XcursorComment *__single _Nullable c =
        XcursorCommentCreate(XCURSOR_COMMENT_OTHER, 5);
    CHECK(comments && c);
    if (comments && c && c->comment && comments->comments) {
        static const char hello[] = "hello";
        char *__bidi_indexable cv =
            __null_terminated_to_indexable(c->comment);
        for (size_t i = 0; i < 6; i++)
            cv[i] = hello[i];
        comments->comments[0] = c;
        _Set(comments->comments, comments->ncomment, comments->comments, 1);
    }
    CHECK(XcursorFilenameSave(cpath_s, comments, images));
    XcursorCommentsDestroy(comments);
    XcursorImagesDestroy(images);

    XcursorImages *__single _Nullable got =
        XcursorFilenameLoadImages(cpath_s, 22);
    CHECK(got && got->nimage == 2);
    if (got && got->nimage == 2 && got->images) {
        CHECK(got->images[0]->size == 24 && got->images[0]->width == 24 &&
              got->images[0]->height == 24);
        CHECK(got->images[0]->xhot == 12 && got->images[0]->yhot == 1);
        CHECK(got->images[0]->delay == 50 && got->images[1]->delay == 60);
        CHECK(got->images[0]->pixels &&
              got->images[0]->pixels[0] == 0xff445566u &&
              got->images[1]->pixels &&
              got->images[1]->pixels[24 * 24 - 1] == 0x80778899u);
    }
    XcursorImagesDestroy(got);

    /* Ties go to the first size in the file; 20 is 4 from both. */
    XcursorImage *__single _Nullable one =
        XcursorFilenameLoadImage(cpath_s, 20);
    CHECK(one && one->size == 16 && one->pixels &&
          one->pixels[5] == 0xff112233u);
    XcursorImageDestroy(one);
    one = XcursorFilenameLoadImage(cpath_s, 100);
    CHECK(one && one->size == 24);
    XcursorImageDestroy(one);

    FILE *__single f = fopen(cpath, "rb");
    got = f ? XcursorFileLoadImages(f, 1) : NULL;
    CHECK(got && got->nimage == 1 && got->images &&
          got->images[0]->width == 16);
    XcursorImagesDestroy(got);
    if (f) fclose(f);

    got = XcursorFilenameLoadAllImages(cpath_s);
    CHECK(got && got->nimage == 3);
    XcursorImagesDestroy(got);

    XcursorComments *__single _Nullable cs = NULL;
    XcursorImages *__single _Nullable is = NULL;
    CHECK(XcursorFilenameLoad(cpath_s, &cs, &is));
    CHECK(cs && cs->ncomment == 1 && cs->comments &&
          cs->comments[0]->comment &&
          !strcmp(cs->comments[0]->comment, "hello") &&
          cs->comments[0]->comment_type == XCURSOR_COMMENT_OTHER);
    CHECK(is && is->nimage == 3);
    XcursorCommentsDestroy(cs);
    XcursorImagesDestroy(is);

    /* Malformed files are rejected, not over-read. */
    size_t n = 0;
    unsigned char *__single _Nullable buf = read_file(cpath, &n);
    CHECK(buf && n > 64);
    if (buf && n > 64) {
        char bad[512];
        snprintf(bad, sizeof bad, "%s/bad", dir);
        char *__null_terminated bad_s = strdup(bad);
        write_file(bad, buf, n - 7);                  /* truncated pixels */
        CHECK(XcursorFilenameLoadAllImages(bad_s) == NULL);
        CHECK(XcursorFilenameLoadImages(bad_s, 22) == NULL);

        unsigned char *__single _Nullable m_raw = malloc(n);
        if (m_raw) {
            unsigned char *__bidi_indexable mv = mw_xlib_bytes_mut(m_raw, n);
            const unsigned char *__bidi_indexable bv =
                mw_xlib_text_bytes(buf, n);
            for (size_t k = 0; k < n; k++)
                mv[k] = bv[k];
            put32(&mv[12], 0x7fffffffu); /* absurd ntoc */
            write_file(bad, m_raw, n);
            CHECK(XcursorFilenameLoadAllImages(bad_s) == NULL);

            /* The first table entry is the comment, the second the 16px image:
             * point its xhot past the width. */
            for (size_t k = 0; k < n; k++)
                mv[k] = bv[k];
            unsigned pos = (unsigned)mv[36] | ((unsigned)mv[37] << 8);
            put32(&mv[(size_t)pos + 24], 17);
            write_file(bad, m_raw, n);
            CHECK(XcursorFilenameLoadImage(bad_s, 16) == NULL);

            for (size_t k = 0; k < n; k++)
                mv[k] = bv[k];
            put32(&mv[36], 0x00ffffffu); /* chunk past EOF */
            write_file(bad, m_raw, n);
            CHECK(XcursorFilenameLoadImage(bad_s, 16) == NULL);

            mv[0] = 'Y';               /* bad magic */
            write_file(bad, m_raw, n);
            CHECK(XcursorFilenameLoadImage(bad_s, 16) == NULL);
            free(m_raw);
        }
        unlink(bad);
        free(bad_s);
    }
    free(buf);

    /* Theme lookup: t1 has no "foo" but inherits t2, which does. */
    char path[512], icons[256];
    snprintf(icons, sizeof icons, "%s/icons", dir);
    mw_mkdir(icons, sizeof icons, 0700);
    snprintf(path, sizeof path, "%s/t1", icons);
    mw_mkdir(path, sizeof path, 0700);
    snprintf(path, sizeof path, "%s/t2", icons);
    mw_mkdir(path, sizeof path, 0700);
    snprintf(path, sizeof path, "%s/t2/cursors", icons);
    mw_mkdir(path, sizeof path, 0700);
    snprintf(path, sizeof path, "%s/t1/index.theme", icons);
    static const char idx[] = "[Icon Theme]\nName=t1\nInherits = t1,t2\n";
    write_file(path, (const unsigned char *)idx, strlen(idx));
    char foo[512];
    snprintf(foo, sizeof foo, "%s/t2/cursors/foo", icons);
    char *__null_terminated foo_s = strdup(foo);
    f = fopen(cpath, "rb");
    got = f ? XcursorFileLoadAllImages(f) : NULL;
    if (f) fclose(f);
    CHECK(got && XcursorFilenameSaveImages(foo_s, got));
    XcursorImagesDestroy(got);
    free(foo_s);

    char env[600];
    snprintf(env, sizeof env, "/nonexistent:%s", icons);
    mw_xcursor_set_library_path(env);
    CHECK(!strcmp(XcursorLibraryPath(), env));
    got = XcursorLibraryLoadImages("foo", "t1", 24);
    CHECK(got && got->nimage == 2 && got->name && !strcmp(got->name, "foo"));
    XcursorImagesDestroy(got);
    one = XcursorLibraryLoadImage("foo", "t2", 16);
    CHECK(one && one->width == 16);
    XcursorImageDestroy(one);
    CHECK(XcursorLibraryLoadImages("nosuch", "t1", 24) == NULL);
    CHECK(XcursorLibraryShape("left_ptr") == XC_left_ptr);
    CHECK(XcursorLibraryShape("xterm") == XC_xterm);
    CHECK(XcursorLibraryShape("nosuch") == -1);
    unlink(foo);
    snprintf(path, sizeof path, "%s/t1/index.theme", icons); unlink(path);
    snprintf(path, sizeof path, "%s/t2/cursors", icons); rmdir(path);
    snprintf(path, sizeof path, "%s/t2", icons); rmdir(path);
    snprintf(path, sizeof path, "%s/t1", icons); rmdir(path);
    rmdir(icons);
    free(cpath_s);
}
/* fontconfig's legacy parser takes a borrowed FcChar8 name without Safe C's
 * noescape annotation; keep that external ABI call at one checked wrapper. */
static FcPattern *_Nullable fc_name_parse(const char *__null_terminated name)
{
    return FcNameParse((const FcChar8 *)name);
}

static void xlfd_checks(void)
{
    FcPattern *__single p = ((FcPattern *__single)(XftXlfdParse("-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
                                False, False)));
    CHECK(p != NULL);
    if (p) {
        FcChar8 *__null_terminated _Nullable s = NULL;
        int i = -1;
        double dv = 0;
        FcResult fr = FcPatternGetString(p, FC_FAMILY, 0, &s);
        CHECK(fr == FcResultMatch);
        CHECK(s && !strcmp((const char *)s, "fixed"));
        fr = FcPatternGetString(p, FC_FOUNDRY, 0, &s);
        CHECK(fr == FcResultMatch);
        CHECK(s && !strcmp((const char *)s, "misc"));
        CHECK(FcPatternGetInteger(p, FC_WEIGHT, 0, &i) == FcResultMatch &&
              i == FC_WEIGHT_MEDIUM);
        CHECK(FcPatternGetInteger(p, FC_SLANT, 0, &i) == FcResultMatch &&
              i == FC_SLANT_ROMAN);
        CHECK(FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &dv) == FcResultMatch &&
              dv == 13.0);
        CHECK(FcPatternGetDouble(p, FC_SIZE, 0, &dv) == FcResultMatch &&
              dv == 12.0);
        CHECK(FcPatternGetInteger(p, FC_SPACING, 0, &i) == FcResultMatch &&
              i == FC_CHARCELL);
        FcPatternDestroy(p);
    }
    p = XftXlfdParse("-*-helvetica-bold-o-*-*-*-140-*-*-p-*-*-*", False, False);
    CHECK(p != NULL);
    if (p) {
        FcChar8 *__null_terminated _Nullable s = NULL;
        int i = -1;
        FcResult fr = FcPatternGetString(p, FC_FOUNDRY, 0, &s);
        CHECK(fr == FcResultNoMatch);
        CHECK(FcPatternGetInteger(p, FC_WEIGHT, 0, &i) == FcResultMatch &&
              i == FC_WEIGHT_BOLD);
        CHECK(FcPatternGetInteger(p, FC_SLANT, 0, &i) == FcResultMatch &&
              i == FC_SLANT_OBLIQUE);
        FcPatternDestroy(p);
    }
    CHECK(XftXlfdParse("Sans-12", False, False) == NULL);
    CHECK(XftXlfdParse("-misc-fixed-medium-r-normal--13-120", False, False) == NULL);
    CHECK(XftXlfdParse("-a-b-c-d-e-f-0-0-0-0-p-0-x-y-z", False, False) == NULL);
    CHECK(XftXlfdParse("-a-b-c-d-e--0-0-0-0-p-0-iso8859-1", True, False) == NULL);
    CHECK(XftGetVersion() == XftVersion);
}

static int ink_pixels(Display *d, Drawable dr, int w, int h)
{

    XImage *__single img = ((XImage *__single)(XGetImage(d, dr, 0, 0, (unsigned)w, (unsigned)h, AllPlanes,
                            ZPixmap)));
    if (!img) return -1;
    int ink = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if ((XGetPixel(img, x, y) & 0xffffff) != 0xffffff) ink++;
    XDestroyImage(img);
    return ink;
 }

int main(void)
{
    char dir[256];
    snprintf(dir, sizeof dir, "%s/xcurXXXXXX", mw_tmpdir());
    char *__single _Nullable tmp_raw = mkdtemp(dir);
    char *__null_terminated _Nullable tmp = NULL;
    if (tmp_raw) tmp = mw_xlib_cstr(tmp_raw);
    CHECK(tmp != NULL);
    char cursor_path[512] = "";
    if (tmp) xcursor_files(tmp, cursor_path, sizeof cursor_path);
    char *__null_terminated cpath = strdup(cursor_path);
    xlfd_checks();

    Display *__single d = ((Display *__single)(XOpenDisplay(NULL)));
    if (!d) {
        if (tmp) { unlink(cursor_path); rmdir(tmp); }
        free(cpath);
        return mw_no_display();
    }
    int s = XDefaultScreen(d);

    XcursorImages *__single images = ((XcursorImages *__single)(XcursorFilenameLoadImages(cpath, 24)));
    Cursor c = XcursorImagesLoadCursor(d, images);
    CHECK(c != None);
    if (c) XFreeCursor(d, c);
    XcursorCursors *__single cs = ((XcursorCursors *__single)(XcursorImagesLoadCursors(d, images)));
    CHECK(cs && cs->ncursor == 2 && cs->ref == 1);
    XcursorAnimate *__single anim = ((XcursorAnimate *__single)(XcursorAnimateCreate(cs)));
    CHECK(anim && cs && cs->ref == 2);
    if (anim && cs && cs->ncursor == 2 && cs->cursors) {
        Cursor a = XcursorAnimateNext(anim), b = XcursorAnimateNext(anim);
        CHECK(a == cs->cursors[0] &&
              b == cs->cursors[1] &&
              XcursorAnimateNext(anim) == a);
    }
    XcursorCursorsDestroy(cs);
    XcursorAnimateDestroy(anim);
    XcursorImagesDestroy(images);
    c = XcursorFilenameLoadCursor(d, cpath);
    CHECK(c != None);
    if (c) XFreeCursor(d, c);
    CHECK(XcursorFilenameLoadCursor(d, "/nonexistent/cursor") == None);
    if (tmp) { unlink(cursor_path); rmdir(tmp); }

    FcFontSet *__single fs = ((FcFontSet *__single)(XftListFonts(d, s, NULL, FC_FAMILY, FC_FILE, NULL)));
    CHECK(fs && fs->nfont > 0);
    if (fs) FcFontSetDestroy(fs);
    fs = XftListFonts(d, s, FC_FAMILY, FcTypeString, "nosuch-family-xyz", NULL,
                      FC_FAMILY, NULL);
    CHECK(fs && fs->nfont == 0);
    if (fs) FcFontSetDestroy(fs);

    /* XftFontInfo* + XftFontOpenInfo.  Real libXft requires a pattern that
     * has been matched (with FC_FILE), not a bare FcNameParse result. */
    FcPattern *__single nm = fc_name_parse("monospace:size=12");
    FcResult fres;
    memset(&fres, 0, sizeof fres);
    FcPattern *__single pat = XftFontMatch(d, s, nm, &fres);
    FcPatternDestroy(nm);
    CHECK(pat != NULL);
    XftFontInfo *__single fi1 = ((XftFontInfo *__single)(XftFontInfoCreate(d, pat)));
    XftFontInfo *__single fi2 = ((XftFontInfo *__single)(XftFontInfoCreate(d, pat)));
    CHECK(fi1 && fi2 && XftFontInfoEqual(fi1, fi2) &&
          XftFontInfoHash(fi1) == XftFontInfoHash(fi2));
    XftFont *__single fi_font = ((XftFont *__single)(XftFontOpenInfo(d, NULL, fi1)));
    CHECK(fi_font != NULL);
    if (fi_font) XftFontClose(d, fi_font);
    XftFontInfoDestroy(d, fi1);
    XftFontInfoDestroy(d, fi2);
    FcPatternDestroy(pat);

    /* XcursorTryShapeCursor + XcursorImageHash */
    Cursor tc = XcursorTryShapeCursor(d, None, None, 68 /* XC_left_ptr */, 69,
                                      NULL, NULL);
    CHECK(tc != None);
    if (tc) XFreeCursor(d, tc);
    CHECK(XcursorTryShapeCursor(d, None, None, 69, 70, NULL, NULL) == None);
    unsigned char h1[XCURSOR_BITMAP_HASH_SIZE], h2[XCURSOR_BITMAP_HASH_SIZE],
                  h3[XCURSOR_BITMAP_HASH_SIZE], zeros[XCURSOR_BITMAP_HASH_SIZE];
    memset(zeros, 0, sizeof zeros);
    XImage *__single img = ((XImage *__single)(XCreateImage(d, XDefaultVisual(d, s), 1, XYBitmap, 0,
                               calloc(1, 4), 4, 4, 8, 1)));
    if (img) {
        XPutPixel(img, 1, 1, 1);
        XcursorImageHash(img, h1);
        XcursorImageHash(img, h2);
        CHECK(memcmp(h1, zeros, sizeof h1) != 0);
        CHECK(memcmp(h1, h2, sizeof h1) == 0);
        XPutPixel(img, 2, 2, 1);
        XcursorImageHash(img, h3);
        CHECK(memcmp(h1, h3, sizeof h1) != 0);
        XDestroyImage(img);
    }

    Window w = XCreateSimpleWindow(d, XRootWindow(d, s), 0, 0, 120, 60, 0,
                                   XBlackPixel(d, s), XWhitePixel(d, s));
    Pixmap pm = XCreatePixmap(d, w, 120, 60, (unsigned)XDefaultDepth(d, s));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, XWhitePixel(d, s));
    XFillRectangle(d, pm, gc, 0, 0, 120, 60);

    XftDraw *__single draw = ((XftDraw *__single)(XftDrawCreate(d, w, XDefaultVisual(d, s), XDefaultColormap(d, s))));
    XftFont *__single font = ((XftFont *__single)(XftFontOpenName(d, s, "monospace-20")));
    XftColor black;
    CHECK(draw && font);
    CHECK(XftColorAllocName(d, XDefaultVisual(d, s), XDefaultColormap(d, s),
                            "black", &black));
    if (draw && font) {
        CHECK(XftDrawDisplay(draw) == d && XftDrawDrawable(draw) == w &&
              XftDrawVisual(draw) == XDefaultVisual(d, s) &&
              XftDrawColormap(draw) == XDefaultColormap(d, s));
        CHECK(ink_pixels(d, pm, 120, 60) == 0);
        XftDrawChange(draw, pm);
        CHECK(XftDrawDrawable(draw) == pm);
        XftDrawStringUtf8(draw, &black, font, 4, 40, (const FcChar8 *)"Xft", 3);
        int ink = ink_pixels(d, pm, 120, 60);
        CHECK(ink > 20);

        const FcChar8 u16[] = { 'H', 0, 'i', 0 };
        XGlyphInfo e8, e16;
        XftTextExtentsUtf8(d, font, (const FcChar8 *)"Hi", 2, &e8);
        XftTextExtentsUtf16(d, font, u16, FcEndianLittle, 4, &e16);
        CHECK(e8.xOff > 0 && e8.xOff == e16.xOff);
        XftDrawStringUtf16(draw, &black, font, 4, 58, u16, FcEndianLittle, 4);
        CHECK(ink_pixels(d, pm, 120, 60) > ink);

        XftFont *__single copy = ((XftFont *__single)(XftFontCopy(d, font)));
        CHECK(copy == font);
        XftFontClose(d, copy);
        CHECK(XftCharIndex(d, font, 'A') != 0);   /* still open */
    }
    XftFont *__single xf = ((XftFont *__single)(XftFontOpenXlfd(d, s, "-*-dejavu sans-bold-r-normal--16-*-*-*-p-*-*-*")));
    CHECK(xf != NULL && xf->ascent > 0);
    if (xf) XftFontClose(d, xf);

    if (font) XftFontClose(d, font);
    if (draw) XftDrawDestroy(draw);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
    XDestroyWindow(d, w);
    XCloseDisplay(d);
    free(cpath);
    return mw_test_done();
 }
