/* test_xcursor_xft.c — the libXcursor and libXft facades beyond cursor
 * shapes and text drawing: Xcursor files written, read back by nominal size
 * and rejected when malformed, theme lookup through XCURSOR_PATH and
 * Inherits, image cursors; XLFD parsing, font listing and retargeting an
 * XftDraw.  The file and parsing checks need no display. */
#include <X11/Xlib.h>
#include <X11/Xcursor/Xcursor.h>
#include <X11/Xft/Xft.h>
#include <X11/cursorfont.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "harness.h"

static XcursorImage *make_image(int dim, XcursorPixel fill, int delay)
{
    XcursorImage *im = XcursorImageCreate(dim, dim);
    if (!im) return NULL;
    for (int i = 0; i < dim * dim; i++) im->pixels[i] = fill;
    im->xhot = (XcursorDim)dim / 2;
    im->yhot = 1;
    im->delay = (XcursorUInt)delay;
    return im;
}

static void write_file(const char *path, const unsigned char *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(buf, 1, n, f);
    fclose(f);
}

static unsigned char *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char *buf = malloc(1 << 16);
    *n = buf ? fread(buf, 1, 1 << 16, f) : 0;
    fclose(f);
    return buf;
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void xcursor_files(const char *dir, char *cursor_path, size_t cplen)
{
    snprintf(cursor_path, cplen, "%s/two-sizes", dir);

    /* Sizes 16 (one frame) and 24 (two frames), plus a comment. */
    XcursorImages *images = XcursorImagesCreate(3);
    CHECK(images && images->nimage == 0);
    if (!images) return;
    images->images[images->nimage++] = make_image(16, 0xff112233u, 0);
    images->images[images->nimage++] = make_image(24, 0xff445566u, 50);
    images->images[images->nimage++] = make_image(24, 0x80778899u, 60);
    XcursorImagesSetName(images, "two-sizes");
    CHECK(images->name && !strcmp(images->name, "two-sizes"));
    XcursorComments *comments = XcursorCommentsCreate(1);
    XcursorComment *c = XcursorCommentCreate(XCURSOR_COMMENT_OTHER, 5);
    CHECK(comments && c);
    if (comments && c) {
        memcpy(c->comment, "hello", 6);
        comments->comments[comments->ncomment++] = c;
    }
    CHECK(XcursorFilenameSave(cursor_path, comments, images));
    XcursorCommentsDestroy(comments);
    XcursorImagesDestroy(images);

    XcursorImages *got = XcursorFilenameLoadImages(cursor_path, 22);
    CHECK(got && got->nimage == 2);
    if (got && got->nimage == 2) {
        CHECK(got->images[0]->size == 24 && got->images[0]->width == 24 &&
              got->images[0]->height == 24);
        CHECK(got->images[0]->xhot == 12 && got->images[0]->yhot == 1);
        CHECK(got->images[0]->delay == 50 && got->images[1]->delay == 60);
        CHECK(got->images[0]->pixels[0] == 0xff445566u &&
              got->images[1]->pixels[24 * 24 - 1] == 0x80778899u);
    }
    XcursorImagesDestroy(got);

    /* Ties go to the first size in the file; 20 is 4 from both. */
    XcursorImage *one = XcursorFilenameLoadImage(cursor_path, 20);
    CHECK(one && one->size == 16 && one->pixels[5] == 0xff112233u);
    XcursorImageDestroy(one);
    one = XcursorFilenameLoadImage(cursor_path, 100);
    CHECK(one && one->size == 24);
    XcursorImageDestroy(one);

    FILE *f = fopen(cursor_path, "rb");
    got = f ? XcursorFileLoadImages(f, 1) : NULL;
    CHECK(got && got->nimage == 1 && got->images[0]->width == 16);
    XcursorImagesDestroy(got);
    if (f) fclose(f);

    got = XcursorFilenameLoadAllImages(cursor_path);
    CHECK(got && got->nimage == 3);
    XcursorImagesDestroy(got);

    XcursorComments *cs = NULL;
    XcursorImages *is = NULL;
    CHECK(XcursorFilenameLoad(cursor_path, &cs, &is));
    CHECK(cs && cs->ncomment == 1 && !strcmp(cs->comments[0]->comment, "hello") &&
          cs->comments[0]->comment_type == XCURSOR_COMMENT_OTHER);
    CHECK(is && is->nimage == 3);
    XcursorCommentsDestroy(cs);
    XcursorImagesDestroy(is);

    /* Malformed files are rejected, not over-read. */
    size_t n = 0;
    unsigned char *buf = read_file(cursor_path, &n);
    CHECK(buf && n > 64);
    if (buf && n > 64) {
        char bad[512];
        snprintf(bad, sizeof bad, "%s/bad", dir);
        write_file(bad, buf, n - 7);                  /* truncated pixels */
        CHECK(XcursorFilenameLoadAllImages(bad) == NULL);
        CHECK(XcursorFilenameLoadImages(bad, 22) == NULL);

        unsigned char *m = malloc(n);
        memcpy(m, buf, n);
        put32(m + 12, 0x7fffffffu);                   /* absurd ntoc */
        write_file(bad, m, n);
        CHECK(XcursorFilenameLoadAllImages(bad) == NULL);

        /* The first table entry is the comment, the second the 16px image:
         * point its xhot past the width. */
        memcpy(m, buf, n);
        unsigned pos = (unsigned)m[16 + 12 + 8] | (unsigned)m[16 + 12 + 9] << 8;
        put32(m + pos + 24, 17);
        write_file(bad, m, n);
        CHECK(XcursorFilenameLoadImage(bad, 16) == NULL);

        memcpy(m, buf, n);
        put32(m + 16 + 12 + 8, 0x00ffffffu);          /* chunk past EOF */
        write_file(bad, m, n);
        CHECK(XcursorFilenameLoadImage(bad, 16) == NULL);

        m[0] = 'Y';                                   /* bad magic */
        write_file(bad, m, n);
        CHECK(XcursorFilenameLoadImage(bad, 16) == NULL);
        free(m);
        unlink(bad);
    }
    free(buf);

    /* Theme lookup: t1 has no "foo" but inherits t2, which does. */
    char path[512], icons[256];
    snprintf(icons, sizeof icons, "%s/icons", dir);
    mkdir(icons, 0700);
    snprintf(path, sizeof path, "%s/t1", icons); mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/t2", icons); mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/t2/cursors", icons); mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/t1/index.theme", icons);
    const char *idx = "[Icon Theme]\nName=t1\nInherits = t1,t2\n";
    write_file(path, (const unsigned char *)idx, strlen(idx));
    char foo[512];
    snprintf(foo, sizeof foo, "%s/t2/cursors/foo", icons);
    f = fopen(cursor_path, "rb");
    got = f ? XcursorFileLoadAllImages(f) : NULL;
    if (f) fclose(f);
    CHECK(got && XcursorFilenameSaveImages(foo, got));
    XcursorImagesDestroy(got);

    char env[600];
    snprintf(env, sizeof env, "/nonexistent:%s", icons);
    setenv("XCURSOR_PATH", env, 1);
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
}

static void xlfd_checks(void)
{
    FcPattern *p = XftXlfdParse("-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
                                False, False);
    CHECK(p != NULL);
    if (p) {
        FcChar8 *s = NULL;
        int i = -1;
        double dv = 0;
        CHECK(FcPatternGetString(p, FC_FAMILY, 0, &s) == FcResultMatch &&
              !strcmp((char *)s, "fixed"));
        CHECK(FcPatternGetString(p, FC_FOUNDRY, 0, &s) == FcResultMatch &&
              !strcmp((char *)s, "misc"));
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
        FcChar8 *s = NULL;
        int i = -1;
        CHECK(FcPatternGetString(p, FC_FOUNDRY, 0, &s) == FcResultNoMatch);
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
    XImage *img = XGetImage(d, dr, 0, 0, (unsigned)w, (unsigned)h, AllPlanes,
                            ZPixmap);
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
    char *tmp = mkdtemp(dir);
    CHECK(tmp != NULL);
    char cursor_path[512] = "";
    if (tmp) xcursor_files(tmp, cursor_path, sizeof cursor_path);
    xlfd_checks();

    Display *d = XOpenDisplay(NULL);
    if (!d) {
        if (tmp) { unlink(cursor_path); rmdir(tmp); }
        return mw_no_display();
    }
    int s = DefaultScreen(d);

    XcursorImages *images = XcursorFilenameLoadImages(cursor_path, 24);
    Cursor c = XcursorImagesLoadCursor(d, images);
    CHECK(c != None);
    if (c) XFreeCursor(d, c);
    XcursorCursors *cs = XcursorImagesLoadCursors(d, images);
    CHECK(cs && cs->ncursor == 2 && cs->ref == 1);
    XcursorAnimate *anim = XcursorAnimateCreate(cs);
    CHECK(anim && cs->ref == 2);
    if (anim && cs && cs->ncursor == 2) {
        Cursor a = XcursorAnimateNext(anim), b = XcursorAnimateNext(anim);
        CHECK(a == cs->cursors[0] && b == cs->cursors[1] &&
              XcursorAnimateNext(anim) == a);
    }
    XcursorCursorsDestroy(cs);
    XcursorAnimateDestroy(anim);
    XcursorImagesDestroy(images);
    c = XcursorFilenameLoadCursor(d, cursor_path);
    CHECK(c != None);
    if (c) XFreeCursor(d, c);
    CHECK(XcursorFilenameLoadCursor(d, "/nonexistent/cursor") == None);
    if (tmp) { unlink(cursor_path); rmdir(tmp); }

    FcFontSet *fs = XftListFonts(d, s, NULL, FC_FAMILY, FC_FILE, NULL);
    CHECK(fs && fs->nfont > 0);
    if (fs) FcFontSetDestroy(fs);
    fs = XftListFonts(d, s, FC_FAMILY, FcTypeString, "nosuch-family-xyz", NULL,
                      FC_FAMILY, NULL);
    CHECK(fs && fs->nfont == 0);
    if (fs) FcFontSetDestroy(fs);

    /* XftFontInfo* + XftFontOpenInfo */
    FcPattern *pat = FcNameParse((const FcChar8 *)"monospace:size=12");
    XftFontInfo *fi1 = XftFontInfoCreate(d, pat);
    XftFontInfo *fi2 = XftFontInfoCreate(d, pat);
    CHECK(fi1 && fi2 && XftFontInfoEqual(fi1, fi2) &&
          XftFontInfoHash(fi1) == XftFontInfoHash(fi2));
    XftFont *fi_font = XftFontOpenInfo(d, NULL, fi1);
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
    XImage *img = XCreateImage(d, DefaultVisual(d, s), 1, XYBitmap, 0,
                               calloc(1, 4), 4, 4, 8, 1);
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

    Window w = XCreateSimpleWindow(d, RootWindow(d, s), 0, 0, 120, 60, 0,
                                   BlackPixel(d, s), WhitePixel(d, s));
    Pixmap pm = XCreatePixmap(d, w, 120, 60, (unsigned)DefaultDepth(d, s));
    GC gc = XCreateGC(d, pm, 0, NULL);
    XSetForeground(d, gc, WhitePixel(d, s));
    XFillRectangle(d, pm, gc, 0, 0, 120, 60);

    XftDraw *draw = XftDrawCreate(d, w, DefaultVisual(d, s), DefaultColormap(d, s));
    XftFont *font = XftFontOpenName(d, s, "monospace-20");
    XftColor black;
    CHECK(draw && font);
    CHECK(XftColorAllocName(d, DefaultVisual(d, s), DefaultColormap(d, s),
                            "black", &black));
    if (draw && font) {
        CHECK(XftDrawDisplay(draw) == d && XftDrawDrawable(draw) == w &&
              XftDrawVisual(draw) == DefaultVisual(d, s) &&
              XftDrawColormap(draw) == DefaultColormap(d, s));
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

        XftFont *copy = XftFontCopy(d, font);
        CHECK(copy == font);
        XftFontClose(d, copy);
        CHECK(XftCharIndex(d, font, 'A') != 0);   /* still open */
    }
    XftFont *xf = XftFontOpenXlfd(d, s, "-*-dejavu sans-bold-r-normal--16-*-*-*-p-*-*-*");
    CHECK(xf != NULL && xf->ascent > 0);
    if (xf) XftFontClose(d, xf);

    if (font) XftFontClose(d, font);
    if (draw) XftDrawDestroy(draw);
    XFreeGC(d, gc);
    XFreePixmap(d, pm);
    XDestroyWindow(d, w);
    XCloseDisplay(d);
    return mw_test_done();
}
