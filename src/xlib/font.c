/* font.c — X core font emulation over FreeType/fontconfig + text drawing. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Fills XFontStruct's per_char array and bounds directly through the legacy
 * Xlib pointer fields, which have no Safe C counted annotations. */
static bool fill_font_struct(Display *d, MwXFont *xf, XFontStruct *fs);

/* Object-table GC lookup is type-erased through void *. */
__unsafe static struct _XGC *font_gc_for_id(Display *d, XID id)
{
    return (struct _XGC *)mw_lookup(d, id, MW_OBJ_GC);
}

/* XFontSet is the same opaque handle as our MwXFont in this shim. */
__unsafe static MwXFont *fontset_as_xfont(XFontSet fs)
{
    return (MwXFont *)fs;
}

/* Font loading creates the XFontStruct emulation and registers the font in
 * the display's type-erased object table; keep those raw ABI allocations here. */
static MwXFont *load_xfont(Display *d, const char *name, bool query)
{__unsafe { 
    (void)query;
    if (!name) name = "fixed";
    MwFont *__single rf = ((MwFont *__single)(mw_font_create(name, 0)));
    if (!rf) return NULL;
    MwXFont *__single xf = ((MwXFont *__single)(calloc(1, sizeof *xf)));
    XFontStruct *__single fs = ((XFontStruct *__single)(calloc(1, sizeof *fs)));
    if (!xf || !fs) { free(xf); free(fs); mw_font_destroy(rf); return NULL; }
    xf->id = mw_alloc_id(d);
    xf->rfont = rf;
    xf->ascent = mw_font_ascent(rf);
    xf->descent = mw_font_descent(rf);
    xf->max_width = mw_font_max_width(rf);
    fs->fid = xf->id;
    if (!fill_font_struct(d, xf, fs)) {
        free(xf); free(fs); mw_font_destroy(rf); return NULL;
    }
    xf->fs = fs;
    mw_register(d, xf->id, MW_OBJ_FONT, xf);
    return xf;
 }}

static void destroy_xfont(Display *d, MwXFont *xf)
{
    mw_unregister(d, xf->id);
    if (xf->fs) { free(xf->fs->per_char); free(xf->fs); }
    if (xf->rfont) mw_font_destroy(xf->rfont);
    free(xf->fs_base_name);
    free(xf);
 }

void mw_font_unref(Display *d, MwXFont *xf)
{
    if (!xf) return;
    if (--xf->refs <= 0 && xf->released) destroy_xfont(d, xf);
 }

/* Point a GC at a font, holding a reference so the font survives its ID
 * being released while the GC still draws with it. */
void mw_gc_set_xfont(Display *d, GC gc, MwXFont *_Nullable xf)
{
    if (xf) xf->refs++;
    MwXFont *__single old = ((MwXFont *__single)(gc->xfont));
    gc->xfont = xf;
    gc->font = xf ? xf->id : None;
    mw_font_unref(d, old);
 }

/* The font a GC gets when none is given: one per display, not one per GC
 * (each load measures 256 glyphs three times).  The display holds a
 * reference; if the client released its ID, a fresh one is loaded. */
MwXFont *_Nullable mw_default_font(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->default_font && dp->default_font->released) {
        mw_font_unref(d, dp->default_font);
        dp->default_font = NULL;
    }
    if (!dp->default_font) {
        dp->default_font = load_xfont(d, "fixed", false);
        if (dp->default_font) dp->default_font->refs++;
    }
    return dp->default_font;
 }

static void release_font_id(Display *d, Font id)
{
    MwXFont *__single xf = mw_font(d, id);
    if (!xf || xf->released) return;
    xf->released = true;
    if (xf->refs <= 0) destroy_xfont(d, xf);
 }

/* Fills XFontStruct's per_char array and bounds directly through the legacy
 * Xlib pointer fields, which have no Safe C counted annotations. */
static bool fill_font_struct(Display *d, MwXFont *xf, XFontStruct *fs)
{__unsafe { 
    (void)d;
    fs->ext_data = NULL;
    fs->direction = FontLeftToRight;
    fs->min_byte1 = 0;
    fs->max_byte1 = 0;
    fs->min_char_or_byte2 = 0;
    fs->max_char_or_byte2 = 255;
    fs->all_chars_exist = True;
    fs->default_char = '?';
    fs->n_properties = 0;
    fs->properties = NULL;
    fs->per_char = calloc(256, sizeof(XCharStruct));
    if (!fs->per_char) return false;
    fs->ascent = xf->ascent;
    fs->descent = xf->descent;

    XCharStruct *__single pc = ((XCharStruct *__single)(fs->per_char));
    for (int c = 0; c < 256; c++) {
        int w = 0, lb = 0, rsb = 0;
        mw_font_char_metrics(xf->rfont, (unsigned)c, &w, &lb, &rsb);
        ((XCharStruct *__unsafe_indexable)(pc))[c].lbearing = (short)lb;
        /* X's rbearing is where the ink ends, measured from the origin:
         * the advance less the right side bearing. */
        ((XCharStruct *__unsafe_indexable)(pc))[c].rbearing = (short)(w - rsb);
        if (((XCharStruct *__unsafe_indexable)(pc))[c].rbearing < ((XCharStruct *__unsafe_indexable)(pc))[c].lbearing) ((XCharStruct *__unsafe_indexable)(pc))[c].rbearing = ((XCharStruct *__unsafe_indexable)(pc))[c].lbearing;
        ((XCharStruct *__unsafe_indexable)(pc))[c].width = (short)w;
        ((XCharStruct *__unsafe_indexable)(pc))[c].ascent = (short)xf->ascent;
        ((XCharStruct *__unsafe_indexable)(pc))[c].descent = (short)xf->descent;
        ((XCharStruct *__unsafe_indexable)(pc))[c].attributes = 0;
    }
    /* The bounds are the per-field minimum and maximum over every
     * character (they used to be copied from 'x'). */
    fs->min_bounds = ((XCharStruct *__unsafe_indexable)(pc))[0];
    fs->max_bounds = ((XCharStruct *__unsafe_indexable)(pc))[0];
    for (int c = 1; c < 256; c++) {
#define MW_BOUND(f) do { \
        if (((XCharStruct *__unsafe_indexable)(pc))[c].f < fs->min_bounds.f) fs->min_bounds.f = ((XCharStruct *__unsafe_indexable)(pc))[c].f; \
        if (((XCharStruct *__unsafe_indexable)(pc))[c].f > fs->max_bounds.f) fs->max_bounds.f = ((XCharStruct *__unsafe_indexable)(pc))[c].f; } while (0)
        MW_BOUND(lbearing); MW_BOUND(rbearing); MW_BOUND(width);
        MW_BOUND(ascent); MW_BOUND(descent);
#undef MW_BOUND
    }
    return true;
 }}

Font XLoadFont(Display *d, _Xconst char *__null_terminated _Nullable name)
{
    MwXFont *__single xf = ((MwXFont *__single)(load_xfont(d, name, false)));
    return xf ? xf->id : None;
 }

XFontStruct *_Nullable XLoadQueryFont(Display *d, _Xconst char *__null_terminated _Nullable name)
{
    MwXFont *__single xf = ((MwXFont *__single)(load_xfont(d, name, true)));
    return xf ? xf->fs : NULL;
 }

XFontStruct *_Nullable XQueryFont(Display *d, XID font_ID)
{
    MwXFont *__single xf = ((MwXFont *__single)(mw_font(d, font_ID)));
    /* As on a real server, a GContext (XGContextFromGC) names the GC's
     * font. */
    if (!xf) {
        struct _XGC *__single gc = font_gc_for_id(d, font_ID);
        if (gc) xf = gc->xfont;
    }
    return xf ? xf->fs : NULL;
 }

int XFreeFont(Display *d, XFontStruct *fs)
{
    if (!fs) return 0;
    release_font_id(d, fs->fid);
    return 1;
 }

int XUnloadFont(Display *d, Font font)
{
    if (!mw_font(d, font)) return 0;
    release_font_id(d, font);
    return 1;
 }

/* XListFonts returns a caller-owned NULL-terminated char** list; the raw
 * pointer-array allocation/ownership is the audited boundary. */
char **XListFonts(Display *d, _Xconst char *pattern, int maxnames, int *count)
{__unsafe { 
    (void)d; (void)pattern;
    if (maxnames <= 0) {
        if (count) *count = 0;
        return NULL;
    }
    const char *names[] = {
        "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
        "-misc-fixed-medium-r-normal--14-130-75-75-c-70-iso8859-1",
        "-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1",
        "fixed",
    };
    int n = (int)(sizeof(names) / sizeof(((const char * *__unsafe_indexable)(names))[0]));
    if (n > maxnames) n = maxnames;
    /* NULL-terminated: XFreeFontNames walks the list to its NULL. */
    char **__single out = ((char **__single)(calloc((size_t)n + 1, sizeof(char *))));
    if (!out) { if (count) *count = 0; return NULL; }
    int actual = 0;
    for (int i = 0; i < n; i++) {
        ((char * *__unsafe_indexable)(out))[actual] = mw_strdup(((const char * *__unsafe_indexable)(names))[i]);
        if (!((char * *__unsafe_indexable)(out))[actual]) break;
        actual++;
    }
    if (count) *count = actual;
    return out;
 }}

int XFreeFontNames(char **__null_terminated list)
{
    if (!list) return 0;
    for (char **__bidi_indexable p = __null_terminated_to_indexable(list); *p; p++) free(*p);
    free(list);
    return 1;
 }

/* Builds caller-owned XFontStruct and string-list outputs for XListFontsWithInfo;
 * XFontStruct contains raw pointer fields so the array copy stays audited. */
char **XListFontsWithInfo(Display *d, _Xconst char *pattern, int maxnames,
                          int *count, XFontStruct **info)
{__unsafe { 
    int n = 0;
    char **__single names = ((char **__single)(XListFonts(d, pattern, maxnames, &n)));
    if (count) *count = n;
    if (!names || n <= 0) {
        if (info) *info = NULL;
        return names;
    }
    XFontStruct *__single arr = ((XFontStruct *__single)(calloc((size_t)n, sizeof(XFontStruct))));
    if (!arr) {
        XFreeFontNames(names);
        if (count) *count = 0;
        if (info) *info = NULL;
        return NULL;
    }
    for (int i = 0; i < n; i++) {
        XFontStruct *fs = XLoadQueryFont(d, ((char * *__unsafe_indexable)(names))[i]);
        if (fs) {
            ((XFontStruct *__unsafe_indexable)(arr))[i] = *fs;
            ((XFontStruct *__unsafe_indexable)(arr))[i].fid = None;
            ((XFontStruct *__unsafe_indexable)(arr))[i].per_char = NULL;
            ((XFontStruct *__unsafe_indexable)(arr))[i].properties = NULL;
            ((XFontStruct *__unsafe_indexable)(arr))[i].n_properties = 0;
            XFreeFont(d, fs);
        }
    }
    if (info) *info = arr;
    else free(arr);
    return names;
 }}

/* XFontProp arrays are raw Xlib property pointers without a Safe C count. */
Bool XGetFontProperty(XFontStruct *fs, Atom atom, unsigned long *value)
{__unsafe { 
    if (!fs) return False;
    if (fs->properties && fs->n_properties > 0) {
        for (int i = 0; i < fs->n_properties; i++) {
            if (((XFontProp *__unsafe_indexable)(fs->properties))[i].name == atom) {
                if (value) *value = ((XFontProp *__unsafe_indexable)(fs->properties))[i].card32;
                return True;
            }
        }
    }
    if (value) *value = 0;
    return False;
 }}

/* --------------------------------------------------------------- metrics */

/* Core text metrics index XFontStruct.per_char directly through the legacy
 * Xlib array pointer. */
int XTextWidth(XFontStruct *fs, _Xconst char *s, int n)
{__unsafe { 
    if (!fs) return 0;
    int total = 0;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)((const char *__unsafe_indexable)(s))[i];
        total += fs->per_char ? ((XCharStruct *__unsafe_indexable)(fs->per_char))[c].width : fs->max_bounds.width;
    }
    return total;
 }}

/* 16-bit core text metrics likewise index the unchecked per_char array. */
int XTextWidth16(XFontStruct *fs, _Xconst XChar2b *s, int n)
{__unsafe { 
    if (!fs) return 0;
    int total = 0;
    for (int i = 0; i < n; i++) {
        unsigned int c = ((unsigned)((const XChar2b *__unsafe_indexable)(s))[i].byte1 << 8) | ((const XChar2b *__unsafe_indexable)(s))[i].byte2;
        total += (c < 256 && fs->per_char) ? ((XCharStruct *__unsafe_indexable)(fs->per_char))[c].width
                                           : fs->max_bounds.width;
    }
    return total;
 }}

/* The overall extents of a run, as libX11 computes them: each character
 * sits at its pen position, so lbearing/rbearing are the extreme ink edges
 * over the run, width the sum of the advances. */
/* Per-character bounds lookup into the legacy per_char array. */
static XCharStruct *char_info(XFontStruct *fs, unsigned int c)
{__unsafe { 
    if (fs->per_char && c >= fs->min_char_or_byte2 && c <= fs->max_char_or_byte2)
        return ((XCharStruct *)mw_forge(&((XCharStruct *__unsafe_indexable)(fs->per_char))[c - fs->min_char_or_byte2]));
    return &fs->max_bounds;
 }}

/* Computes aggregate extents over a character run using per_char cells. */
static void run_extents(XFontStruct *fs, const unsigned int *_Nullable cs,
                        int n, XCharStruct *overall)
{__unsafe { 
    mw_memset(overall, 0, sizeof *overall);
    if (!cs || n <= 0) { overall->width = 0; return; }
    int x = 0;
    for (int i = 0; i < n; i++) {
        XCharStruct *pc = char_info(fs, ((const unsigned int *__unsafe_indexable)(cs))[i]);
        if (i == 0 || x + pc->lbearing < overall->lbearing)
            overall->lbearing = (short)(x + pc->lbearing);
        if (i == 0 || x + pc->rbearing > overall->rbearing)
            overall->rbearing = (short)(x + pc->rbearing);
        if (i == 0 || pc->ascent > overall->ascent) overall->ascent = pc->ascent;
        if (i == 0 || pc->descent > overall->descent) overall->descent = pc->descent;
        x += pc->width;
    }
    overall->width = (short)x;
 }}

static int text_extents(XFontStruct *fs, const unsigned int *_Nullable cs, int n,
                        int *dir, int *font_ascent, int *font_descent,
                        XCharStruct *overall)
{
    if (dir) *dir = FontLeftToRight;
    if (font_ascent) *font_ascent = fs ? fs->ascent : 0;
    if (font_descent) *font_descent = fs ? fs->descent : 0;
    if (overall) {
        if (fs) run_extents(fs, cs, n, overall);
        else memset(overall, 0, sizeof *overall);
    }
    return 1;
 }

/* Text extent entry point converts the source run and walks legacy per_char
 * metrics; the temporary codepoint array is a raw allocation boundary. */
int XTextExtents(XFontStruct *fs, _Xconst char *__counted_by_or_null(n) s,
                 int n, int *dir, int *font_ascent, int *font_descent,
                 XCharStruct *overall)
{
    if (n <= 0 || !s) return text_extents(fs, NULL, 0, dir, font_ascent, font_descent, overall);
    unsigned int stackbuf[256];
    unsigned int *__bidi_indexable cs = stackbuf;
    if (n > 256) {
        cs = malloc(sizeof *cs * (size_t)n);
        if (!cs) return 0;
    }
    for (int i = 0; i < n; i++) cs[i] = (unsigned char)s[i];
    int r = text_extents(fs, cs, n, dir, font_ascent, font_descent, overall);
    if (cs != stackbuf) free(cs);
    return r;
 }

/* The core fonts here cover one byte of characters: a 16-bit character
 * with a non-zero first byte measures as the font's default (max) cell. */
/* 16-bit text extent conversion walks XChar2b input and per_char metrics. */
int XTextExtents16(XFontStruct *fs,
                   _Xconst XChar2b *__counted_by_or_null(n) s,
                   int n, int *dir, int *font_ascent, int *font_descent,
                   XCharStruct *overall)
{
    if (n <= 0 || !s) return text_extents(fs, NULL, 0, dir, font_ascent, font_descent, overall);
    unsigned int stackbuf[256];
    unsigned int *__bidi_indexable cs = stackbuf;
    if (n > 256) {
        cs = malloc(sizeof *cs * (size_t)n);
        if (!cs) return 0;
    }
    for (int i = 0; i < n; i++)
        cs[i] = s[i].byte1 ? 0x10000u : s[i].byte2;
    int r = text_extents(fs, cs, n, dir, font_ascent, font_descent, overall);
    if (cs != stackbuf) free(cs);
    return r;
 }

/* --------------------------------------------------------------- drawing */

int XSetFont(Display *d, GC gc, Font font)
{
    mw_gc_set_xfont(d, gc, mw_font(d, font));
    return 1;
 }

/* Drawing core text measures the background cell from legacy per_char arrays
 * and forwards UTF-8 bytes to the raster canvas; audited raw-font boundary. */
static int draw_glyphs(Display *d, Drawable dr, GC gc, int x, int y,
                       const unsigned char *utf8, int len, int fill_bg)
{__unsafe { 
    int w, h;
    MwCanvas *__single c = ((MwCanvas *__single)(mw_canvas_for_drawable(d, dr, gc, &w, &h)));
    if (!c) return 0;
    /* Image text always draws with GXcopy and a solid fill (only the plane
     * mask applies), and its background is exactly the text's cell box:
     * [x, x + width) x [y - ascent, y + descent). */
    if (fill_bg) mw_set_operator(c, GXcopy);
    if (fill_bg && gc->xfont && gc->xfont->rfont) {
        int tw = mw_font_text_width_utf8(gc->xfont->rfont, (const char *)utf8, len);
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->background & 0xffffff));
        mw_rect(c, x, y - gc->xfont->ascent,
                tw, gc->xfont->ascent + gc->xfont->descent);
        mw_fill_path(c);
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->foreground & 0xffffff));
    } else if (fill_bg) {
        /* XDrawImageString paints the string's background over its full text
         * extent before drawing the glyphs.  The extent is a pixel width, not
         * the byte count: using the byte count under-filled badly ("a" erased
         * 3px of a 9px cell), and Motif relies on this to erase the old text
         * cursor -- so typing left the cursor's remains behind as the
         * insertion point advanced. */
        int tw = 0;
        if (gc->xfont && gc->xfont->fs) {
            XFontStruct *__single fs = gc->xfont->fs;
            for (int i = 0; i < len; i++)
                tw += fs->per_char
                    ? ((XCharStruct *__unsafe_indexable)(fs->per_char))[(unsigned char)((const unsigned char *__unsafe_indexable)(utf8))[i]].width
                    : fs->max_bounds.width;
        }
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->background & 0xffffff));
        mw_rect(c, x, y - (gc->xfont ? gc->xfont->ascent : 0),
                tw, gc->xfont ? gc->xfont->ascent + gc->xfont->descent : 0);
        mw_fill_path(c);
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->foreground & 0xffffff));
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: core-draw %d bytes drawable=%dx%d '%.*s'\n",
                len, w, h, len > 12 ? 12 : len, (const char *)utf8);
    if (gc->xfont && gc->xfont->rfont)
        mw_show_utf8(c, gc->xfont->rfont, (const char *)utf8, len, x, y);
    mw_canvas_end(c);
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
    if (win) mw_window_damage(win);
    return 1;
 }}

static void char2b_to_utf8(unsigned int c, char *__counted_by(4) buf,
                           int *out)
{
    if (c < 0x80) { buf[0] = (char)c; *out = 1; }
    else if (c < 0x800) {
        buf[0] = (char)(0xC0 | (c >> 6)); buf[1] = (char)(0x80 | (c & 0x3F));
        *out = 2;
    } else {
        buf[0] = (char)(0xE0 | (c >> 12));
        buf[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (c & 0x3F));
        *out = 3;
    }
    buf[*out] = 0;
 }

/* Core 8-bit text is Latin-1 (the core fonts are ISO 8859-1): convert it to
 * UTF-8 for the raster, or a byte like 0xE9 (é) would be taken as the lead of
 * a multibyte sequence and swallow the characters after it. */
/* Converts Latin-1 core text into a temporary UTF-8 byte buffer. */
static int draw_latin1(Display *d, Drawable dr, GC gc, int x, int y,
                       const char *s, int length, int fill_bg)
{__unsafe { 
    if (length <= 0) return 1;
    unsigned char stackbuf[512], *buf = stackbuf;
    if ((size_t)length * 2 > sizeof stackbuf) {
        buf = malloc((size_t)length * 2);
        if (!buf) return 0;
    }
    int o = 0;
    for (int i = 0; i < length; i++) {
        unsigned char ch = (unsigned char)((const char *__unsafe_indexable)(s))[i];
        if (ch < 0x80) ((unsigned char *__unsafe_indexable)(buf))[o++] = ch;
        else { ((unsigned char *__unsafe_indexable)(buf))[o++] = (unsigned char)(0xc0 | (ch >> 6));
               ((unsigned char *__unsafe_indexable)(buf))[o++] = (unsigned char)(0x80 | (ch & 0x3f)); }
    }
    int r = draw_glyphs(d, dr, gc, x, y, buf, o, fill_bg);
    if (buf != stackbuf) free(buf);
    return r;
 }}

/* UTF-8 text for the Xmb/Xutf8 entry points. */
int mw_draw_utf8(Display *d, Drawable dr, GC gc, int x, int y,
                 const char *__sized_by(length) s, int length, int fill_bg)
{
    return draw_glyphs(d, dr, gc, x, y, (const unsigned char *)s, length, fill_bg);
 }

int XDrawString(Display *d, Drawable dr, GC gc, int x, int y,
                _Xconst char *s, int length)
{  return draw_latin1(d, dr, gc, x, y, s, length, 0);  }

int XDrawImageString(Display *d, Drawable dr, GC gc, int x, int y,
                     _Xconst char *s, int length)
{  return draw_latin1(d, dr, gc, x, y, s, length, 1);  }

/* Converts 16-bit XChar2b runs into a temporary UTF-8 buffer for drawing. */
static int draw_string16_common(Display *d, Drawable dr, GC gc, int x, int y,
                                _Xconst XChar2b *s, int length, int fill_bg)
{__unsafe { 
    if (!s || length <= 0) return 0;
    char stack_buf[256];
    char *__single buf = ((size_t)length * 4 + 1 <= sizeof stack_buf
        ? mw_cstr(stack_buf) : mw_v(malloc((size_t)length * 4 + 1)));
    if (!buf) return 0;
    int o = 0;
    for (int i = 0; i < length; i++) {
        unsigned int c = ((unsigned)((const XChar2b *__unsafe_indexable)(s))[i].byte1 << 8) | ((const XChar2b *__unsafe_indexable)(s))[i].byte2;
        char tmp[8]; int n;
        char2b_to_utf8(c, tmp, &n);
        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (o)))), tmp, (size_t)n); o += n;
    }
    ((char *__unsafe_indexable)(buf))[o] = 0;
    int r = draw_glyphs(d, dr, gc, x, y, (unsigned char *)buf, o, fill_bg);
    if (buf != stack_buf) free(buf);
    return r;
 }}

int XDrawString16(Display *d, Drawable dr, GC gc, int x, int y,
                  _Xconst XChar2b *s, int length)
{  return draw_string16_common(d, dr, gc, x, y, s, length, 0);  }

int XDrawImageString16(Display *d, Drawable dr, GC gc, int x, int y,
                       _Xconst XChar2b *s, int length)
{  return draw_string16_common(d, dr, gc, x, y, s, length, 1);  }

/* Walks caller-supplied XTextItem16 array (raw Xlib item list pointers). */
int XDrawText16(Display *d, Drawable dr, GC gc, int x, int y,
                XTextItem16 *items, int nitems)
{__unsafe { 
    if (!gc || !items || nitems <= 0) return 0;
    for (int i = 0; i < nitems; i++) {
        if (((XTextItem16 *__unsafe_indexable)(items))[i].font != None) XSetFont(d, gc, ((XTextItem16 *__unsafe_indexable)(items))[i].font);
        x += ((XTextItem16 *__unsafe_indexable)(items))[i].delta;
        if (((XTextItem16 *__unsafe_indexable)(items))[i].nchars > 0 && ((XTextItem16 *__unsafe_indexable)(items))[i].chars) {
            XDrawString16(d, dr, gc, x, y, ((XTextItem16 *__unsafe_indexable)(items))[i].chars, ((XTextItem16 *__unsafe_indexable)(items))[i].nchars);
            x += XTextWidth16(gc->xfont ? gc->xfont->fs : NULL,
                              ((XTextItem16 *__unsafe_indexable)(items))[i].chars, ((XTextItem16 *__unsafe_indexable)(items))[i].nchars);
        }
    }
    return 1;
 }}

/* Walks caller-supplied XTextItem array (raw Xlib item list pointers). */
int XDrawText(Display *d, Drawable dr, GC gc, int x, int y,
              XTextItem *items, int nitems)
{__unsafe { 
    if (!gc || !items) return 0;
    for (int i = 0; i < nitems; i++) {
        if (((XTextItem *__unsafe_indexable)(items))[i].font != None) XSetFont(d, gc, ((XTextItem *__unsafe_indexable)(items))[i].font);
        x += ((XTextItem *__unsafe_indexable)(items))[i].delta;
        if (((XTextItem *__unsafe_indexable)(items))[i].nchars > 0 && ((XTextItem *__unsafe_indexable)(items))[i].chars) {
            XDrawString(d, dr, gc, x, y, ((XTextItem *__unsafe_indexable)(items))[i].chars, ((XTextItem *__unsafe_indexable)(items))[i].nchars);
            x += XTextWidth(gc->xfont ? gc->xfont->fs : NULL,
                            ((XTextItem *__unsafe_indexable)(items))[i].chars, ((XTextItem *__unsafe_indexable)(items))[i].nchars);
        }
    }
    return 1;
 }}
static XFontStruct *_Nullable font_struct_for_id(Display *d, XID font_ID)
{
    MwXFont *__single xf = ((MwXFont *__single)(mw_font(d, font_ID)));
    if (!xf) {
        struct _XGC *__single gc = font_gc_for_id(d, font_ID);
        if (gc) xf = gc->xfont;
    }
    return xf ? xf->fs : NULL;
 }

int XQueryTextExtents(Display *d, XID font_ID,
                      _Xconst char *__counted_by_or_null(nchars) string,
                      int nchars, int *direction_return,
                      int *font_ascent_return, int *font_descent_return,
                      XCharStruct *overall_return)
{
    return XTextExtents(font_struct_for_id(d, font_ID), string, nchars,
                        direction_return, font_ascent_return,
                        font_descent_return, overall_return);
 }

int XQueryTextExtents16(Display *d, XID font_ID,
                        _Xconst XChar2b *__counted_by_or_null(nchars) string,
                        int nchars, int *direction_return,
                        int *font_ascent_return, int *font_descent_return,
                        XCharStruct *overall_return)
{
    return XTextExtents16(font_struct_for_id(d, font_ID), string, nchars,
                          direction_return, font_ascent_return,
                          font_descent_return, overall_return);
 }

/* ------------------------------------------------------------- font sets */

/* XFontSet uses the opaque XOC handle as a type-erased MwXFont*, and its
 * accessor arrays are legacy Xlib pointer fields; keep this ABI boundary. */
XFontSet XCreateFontSet(Display *d, _Xconst char *base_font_name_list,
                        char ***missing_charset_list, int *missing_charset_count,
                        char **def_string)
{__unsafe { 
    if (missing_charset_list) *missing_charset_list = NULL;
    if (missing_charset_count) *missing_charset_count = 0;
    if (def_string) *def_string = (char *)"";
    MwXFont *__single xf = ((MwXFont *__single)(load_xfont(d, base_font_name_list, true)));
    if (!xf) return NULL;
    /* One font serves the whole set; its accessors return storage kept here,
     * as libX11's do (the caller must not free them). */
    xf->fs_base_name = mw_strdup(base_font_name_list ? base_font_name_list : "fixed");
    ((char * *__unsafe_indexable)(xf->fs_names))[0] = xf->fs_base_name;
    ((XFontStruct * *__unsafe_indexable)(xf->fs_structs))[0] = xf->fs;
    XRectangle r = { 0, (short)-xf->ascent, (unsigned short)xf->max_width,
                     (unsigned short)(xf->ascent + xf->descent) };
    xf->fs_extents.max_logical_extent = r;
    xf->fs_extents.max_ink_extent = r;
    return (XFontSet)xf;
 }}

/* The set's font goes like any other: when nothing (no GC borrowing it in
 * the middle of a draw) refers to it any more. */
void XFreeFontSet(Display *d, XFontSet fs)
{
    MwXFont *__single xf = fontset_as_xfont(fs);
    if (xf) release_font_id(d, xf->id);
 }

int XFontsOfFontSet(XFontSet fs, XFontStruct **_Nullable *font_struct_list,
                    char **_Nullable *font_name_list)
{
    MwXFont *__single xf = fontset_as_xfont(fs);
    if (!xf) {
        if (font_struct_list) *font_struct_list = NULL;
        if (font_name_list) *font_name_list = NULL;
        return 0;
    }
    if (font_struct_list) *font_struct_list = xf->fs_structs;
    if (font_name_list) *font_name_list = xf->fs_names;
    return 1;
 }

char *_Nullable XBaseFontNameListOfFontSet(XFontSet fs)
{
    MwXFont *__single xf = fontset_as_xfont(fs);
    return xf ? xf->fs_base_name : NULL;
 }

XFontSetExtents *_Nullable XExtentsOfFontSet(XFontSet fs)
{
    MwXFont *__single xf = fontset_as_xfont(fs);
    return xf ? &xf->fs_extents : NULL;
 }
