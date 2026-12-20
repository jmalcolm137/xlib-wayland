/* font.c — X core font emulation over FreeType/fontconfig + text drawing. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>

/* Fills XFontStruct's per_char array and bounds directly through the legacy
 * Xlib pointer fields, which have no Safe C counted annotations. */
static bool fill_font_struct(Display *d, MwXFont *xf, XFontStruct *fs);

/* Object-table GC lookup is type-erased through void *. */
static struct _XGC *_Nullable font_gc_for_id(Display *d, XID id)
{
    return mw_lookup_gc(d, id);
}

/* Font names this shim can actually serve (core fixed font aliases plus
 * comma/wildcard font-set patterns); an explicit unavailable name must fail
 * like the X server instead of silently substituting a fontconfig fallback. */
static bool font_name_known(const char *__null_terminated name)
{
    if (strchr(name, ',') || strchr(name, '*') || strchr(name, '?'))
        return true;
    static const char *const known[] = {
        "fixed",
        "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
        "-misc-fixed-medium-r-normal--14-130-75-75-c-70-iso8859-1",
        "-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1",
    };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (strcasecmp(name, known[i]) == 0) return true;
    return false;
}

/* Font loading creates the XFontStruct emulation and registers the font in
 * the display's type-erased object table; keep those raw ABI allocations here. */
static MwXFont *_Nullable load_xfont(Display *d,
                                     const char *__null_terminated _Nullable name,
                                     bool query)
{
    (void)query;
    const char *__null_terminated use_name = name ? name : "fixed";
    if (!font_name_known(use_name)) return NULL;
    MwFont *__single _Nullable rf = mw_font_create(use_name, 0);
    if (!rf) return NULL;
    MwXFont *__single _Nullable xf = calloc(1, sizeof *xf);
    XFontStruct *__single _Nullable fs = calloc(1, sizeof *fs);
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
    mw_register_font(d, xf->id, xf);
    return xf;
}

static void destroy_xfont(Display *d, MwXFont *xf)
{
    mw_unregister(d, xf->id);
    if (xf->fs) { free(xf->fs->properties); free(xf->fs->per_char); free(xf->fs); }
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
{
    (void)d;
    MwFont *_Nullable rf = xf->rfont;
    if (!rf) return false;
    fs->ext_data = NULL;
    fs->direction = FontLeftToRight;
    fs->min_byte1 = 0;
    fs->max_byte1 = 0;
    fs->min_char_or_byte2 = 0;
    fs->max_char_or_byte2 = 255;
    fs->all_chars_exist = True;
    fs->default_char = '?';
    /* Match the core fixed-font metrics/properties reported by the Xorg
     * server so XGetFontProperty works on loaded fonts as expected. */
    static const struct { const char *name; unsigned long value; } fixed_props[] = {
        { "FONTNAME_REGISTRY", 95 }, { "FOUNDRY", 97 },
        { "FAMILY_NAME", 98 }, { "WEIGHT_NAME", 100 },
        { "SLANT", 102 }, { "SETWIDTH_NAME", 104 },
        { "ADD_STYLE_NAME", 95 }, { "PIXEL_SIZE", 13 },
        { "POINT_SIZE", 120 }, { "RESOLUTION_X", 75 },
        { "RESOLUTION_Y", 75 }, { "SPACING", 110 },
        { "AVERAGE_WIDTH", 60 }, { "CHARSET_REGISTRY", 113 },
        { "CHARSET_ENCODING", 115 }, { "COPYRIGHT", 116 },
        { "CAP_HEIGHT", 9 }, { "X_HEIGHT", 6 },
        { "FONT", 117 }, { "WEIGHT", 10 },
        { "RESOLUTION", 103 }, { "QUAD_WIDTH", 6 }
    };
    size_t nfp = sizeof fixed_props / sizeof fixed_props[0];
    XFontProp *__bidi_indexable props = calloc(nfp, sizeof *props);
    if (!props) return false;
    for (size_t i = 0; i < nfp; i++) {
        props[i].name = mw_intern_atom(d, fixed_props[i].name, False);
        props[i].card32 = fixed_props[i].value;
    }
    fs->properties = props;
    fs->n_properties = (int)nfp;
    XCharStruct *__bidi_indexable pc = calloc(256, sizeof *pc);
    if (!pc) { free(fs->properties); fs->properties = NULL; fs->n_properties = 0; return false; }
    fs->per_char = pc;
    fs->ascent = xf->ascent;
    fs->descent = xf->descent;

    for (int c = 0; c < 256; c++) {
        int w = 0, lb = 0, rsb = 0;
        mw_font_char_metrics(rf, (unsigned)c, &w, &lb, &rsb);
        pc[c].lbearing = (short)lb;
        /* X's rbearing is where the ink ends, measured from the origin:
         * the advance less the right side bearing. */
        pc[c].rbearing = (short)(w - rsb);
        if (pc[c].rbearing < pc[c].lbearing) pc[c].rbearing = pc[c].lbearing;
        pc[c].width = (short)w;
        pc[c].ascent = (short)xf->ascent;
        pc[c].descent = (short)xf->descent;
        pc[c].attributes = 0;
    }
    /* The bounds are the per-field minimum and maximum over every
     * character (they used to be copied from 'x'). */
    fs->min_bounds = pc[0];
    fs->max_bounds = pc[0];
    for (int c = 1; c < 256; c++) {
#define MW_BOUND(f) do { \
        if (pc[c].f < fs->min_bounds.f) fs->min_bounds.f = pc[c].f; \
        if (pc[c].f > fs->max_bounds.f) fs->max_bounds.f = pc[c].f; } while (0)
        MW_BOUND(lbearing); MW_BOUND(rbearing); MW_BOUND(width);
        MW_BOUND(ascent); MW_BOUND(descent);
#undef MW_BOUND
    }
    return true;
 }
Font XLoadFont(Display *d, _Xconst char *__null_terminated _Nullable name)
{
    MwXFont *__single _Nullable xf = load_xfont(d, name, false);
    return xf ? xf->id : None;
 }

XFontStruct *_Nullable XLoadQueryFont(Display *d, _Xconst char *__null_terminated _Nullable name)
{
    MwXFont *__single _Nullable xf = load_xfont(d, name, true);
    return xf ? xf->fs : NULL;
 }

XFontStruct *_Nullable XQueryFont(Display *d, XID font_ID)
{
    MwXFont *__single xf = ((MwXFont *__single)(mw_font(d, font_ID)));
    /* As on a real server, a GContext (XGContextFromGC) names the GC's
     * font. */
    if (!xf) {
        struct _XGC *__single _Nullable gc = font_gc_for_id(d, font_ID);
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

static bool font_pattern_match(const char *__null_terminated pat,
                               const char *__null_terminated name)
{
    while (*pat) {
        if (*pat == '*') {
            while (*pat == '*') pat++;
            if (!*pat) return true;
            for (const char *t = name;; t++) {
                if (font_pattern_match(pat, t)) return true;
                if (!*t) return false;
            }
        }
        if (!*name) return false;
        if (*pat != '?' &&
            tolower((unsigned char)*pat) != tolower((unsigned char)*name))
            return false;
        pat++; name++;
    }
    return *name == 0;
}

/* XListFonts returns a caller-owned NULL-terminated char** list; the raw
 * pointer-array allocation/ownership is the audited boundary. */
char **__null_terminated _Nullable XListFonts(Display *d, _Xconst char *pattern,
                                              int maxnames, int *count)
{
    (void)d;
    if (maxnames == 0) {
        if (count) *count = 0;
        return NULL;
    }
    static const char *const names[] = {
        "-misc-fixed-medium-r-normal--13-120-75-75-c-70-iso8859-1",
        "-misc-fixed-medium-r-normal--14-130-75-75-c-70-iso8859-1",
        "-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1",
        "fixed",
    };
    if (!pattern) pattern = "*";
    int n = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (font_pattern_match(pattern, names[i])) n++;
    if (maxnames > 0 && n > maxnames) n = maxnames;
    if (n == 0) { if (count) *count = 0; return NULL; }
    /* NULL-terminated: XFreeFontNames walks the list to its NULL. */
    char **__bidi_indexable out = calloc((size_t)n + 1, sizeof(char *));
    if (!out) { if (count) *count = 0; return NULL; }
    int actual = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0] && actual < n; i++) {
        if (!font_pattern_match(pattern, names[i])) continue;
        char *copy = mw_abi_str(mw_strdup(names[i]));
        if (!copy) break;
        out[actual++] = copy;
    }
    if (count) *count = actual;
    return mw_xlib_strlist(out);
 }
int XFreeFontNames(char **__null_terminated list)
{
    if (!list) return 0;
    for (char **__bidi_indexable p = __null_terminated_to_indexable(list); *p; p++) free(*p);
    free(list);
    return 1;
 }

/* Builds caller-owned XFontStruct and string-list outputs for XListFontsWithInfo;
 * XFontStruct contains raw pointer fields so the array copy stays audited. */
char **__null_terminated _Nullable XListFontsWithInfo(
    Display *d, _Xconst char *pattern, int maxnames,
    int *count, XFontStruct *_Nullable *info)
{
    int n = 0;
    char **__null_terminated _Nullable names = XListFonts(d, pattern, maxnames, &n);
    if (count) *count = n;
    if (!names) {
        if (info) *info = NULL;
        return NULL;
    }
    if (n <= 0) {
        if (info) *info = NULL;
        return names;
    }
    XFontStruct *__bidi_indexable arr = calloc((size_t)n, sizeof(XFontStruct));
    char **__bidi_indexable names_v = __null_terminated_to_indexable(names);
    if (!arr) {
        for (int i = 0; i < n; i++) free(names_v[i]);
        free(names);
        if (count) *count = 0;
        if (info) *info = NULL;
        return NULL;
    }
    for (int i = 0; i < n; i++) {
        char *__null_terminated _Nullable nm = names_v[i]
            ? mw_xlib_cstr(names_v[i]) : NULL;
        XFontStruct *__single _Nullable fs = XLoadQueryFont(d, nm);
        if (fs) {
            XFontStruct *dst = &arr[i];
            dst->ext_data = fs->ext_data;
            dst->fid = None;
            dst->direction = fs->direction;
            dst->min_char_or_byte2 = fs->min_char_or_byte2;
            dst->max_char_or_byte2 = fs->max_char_or_byte2;
            dst->min_byte1 = fs->min_byte1;
            dst->max_byte1 = fs->max_byte1;
            dst->all_chars_exist = fs->all_chars_exist;
            dst->default_char = fs->default_char;
            dst->min_bounds = fs->min_bounds;
            dst->max_bounds = fs->max_bounds;
            dst->ascent = fs->ascent;
            dst->descent = fs->descent;
            dst->per_char = NULL;
            dst->properties = NULL;
            dst->n_properties = 0;
            XFreeFont(d, fs);
        }
    }
    if (info) *info = arr;
    else free(arr);
    return names;
}

/* XFontProp arrays are raw Xlib property pointers without a Safe C count. */
Bool XGetFontProperty(XFontStruct *fs, Atom atom, unsigned long *value)
{
    if (!fs) return False;
    if (fs->properties && fs->n_properties > 0) {
        size_t nprop = (size_t)fs->n_properties;
        if (nprop > SIZE_MAX / sizeof(XFontProp)) return False;
        const unsigned char *__bidi_indexable raw =
            mw_xlib_text_bytes(fs->properties, nprop * sizeof(XFontProp));
        for (size_t i = 0; i < nprop; i++) {
            _Slice(const unsigned char, pp, raw,
                   i * sizeof(XFontProp), sizeof(XFontProp));
            (void)pp_n;
            XFontProp p;
            memcpy(&p, pp, sizeof p);
            if (p.name == atom) {
                if (value) *value = p.card32;
                return True;
            }
        }
    }
    /* Xorg leaves *value untouched when the property is not present. */
    return False;
}

/* --------------------------------------------------------------- metrics */

static void char_info(XFontStruct *fs, unsigned int c, XCharStruct *out);

/* Core text metrics index XFontStruct.per_char directly through the legacy
 * Xlib array pointer. */
int XTextWidth(XFontStruct *fs, _Xconst char *__counted_by_or_null(n) s, int n)
{
    if (!fs) return 0;
    int total = 0;
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (fs->per_char) {
            XCharStruct ci;
            char_info(fs, c, &ci);
            total += ci.width;
        } else {
            total += fs->max_bounds.width;
        }
    }
    return total;
 }

/* 16-bit core text metrics likewise index the unchecked per_char array. */
int XTextWidth16(XFontStruct *fs, _Xconst XChar2b *__counted_by_or_null(n) s,
                 int n)
{
    if (!fs) return 0;
    int total = 0;
    for (int i = 0; i < n; i++) {
        unsigned int c = ((unsigned)s[i].byte1 << 8) | s[i].byte2;
        if (c < 256 && fs->per_char) {
            XCharStruct ci;
            char_info(fs, c, &ci);
            total += ci.width;
        } else {
            total += fs->max_bounds.width;
        }
    }
    return total;
 }

/* The overall extents of a run, as libX11 computes them: each character
 * sits at its pen position, so lbearing/rbearing are the extreme ink edges
 * over the run, width the sum of the advances. */
/* Per-character bounds lookup into the legacy per_char array. */
static void char_info(XFontStruct *fs, unsigned int c, XCharStruct *out)
{
    if (fs->per_char && c >= fs->min_char_or_byte2 && c <= fs->max_char_or_byte2) {
        size_t count = (size_t)(fs->max_char_or_byte2 - fs->min_char_or_byte2 + 1);
        if (count > SIZE_MAX / sizeof(XCharStruct)) {
            *out = fs->max_bounds;
            return;
        }
        const unsigned char *__bidi_indexable raw =
            mw_xlib_text_bytes(fs->per_char, count * sizeof(XCharStruct));
        size_t idx = (size_t)(c - fs->min_char_or_byte2);
        _Slice(const unsigned char, cp, raw, idx * sizeof(XCharStruct),
               sizeof(XCharStruct));
        (void)cp_n;
        memcpy(out, cp, sizeof *out);
        return;
    }
    *out = fs->max_bounds;
}

/* Computes aggregate extents over a character run using per_char cells. */
static void run_extents(XFontStruct *fs,
                        const unsigned int *__counted_by_or_null(n) _Nullable cs,
                        int n, XCharStruct *overall)
{
    memset(overall, 0, sizeof *overall);
    if (!cs || n <= 0) { overall->width = 0; return; }
    int x = 0;
    for (int i = 0; i < n; i++) {
        XCharStruct pc;
        char_info(fs, cs[i], &pc);
        if (i == 0 || x + pc.lbearing < overall->lbearing)
            overall->lbearing = (short)(x + pc.lbearing);
        if (i == 0 || x + pc.rbearing > overall->rbearing)
            overall->rbearing = (short)(x + pc.rbearing);
        if (i == 0 || pc.ascent > overall->ascent) overall->ascent = pc.ascent;
        if (i == 0 || pc.descent > overall->descent) overall->descent = pc.descent;
        x += pc.width;
    }
    overall->width = (short)x;
 }

static int text_extents(XFontStruct *fs,
                        const unsigned int *__counted_by_or_null(n) _Nullable cs,
                        int n, int *dir, int *font_ascent, int *font_descent,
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
                       const unsigned char *__sized_by(len) utf8, int len,
                       int fill_bg)
{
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
            for (int i = 0; i < len; i++) {
                if (fs->per_char) {
                    XCharStruct ci;
                    char_info(fs, (unsigned char)utf8[i], &ci);
                    tw += ci.width;
                } else {
                    tw += fs->max_bounds.width;
                }
            }
        }
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->background & 0xffffff));
        mw_rect(c, x, y - (gc->xfont ? gc->xfont->ascent : 0),
                tw, gc->xfont ? gc->xfont->ascent + gc->xfont->descent : 0);
        mw_fill_path(c);
        mw_set_source_argb(c, 0xff000000u | (uint32_t)(gc->foreground & 0xffffff));
    }
    if (MW_TRACE()) {
        fprintf(stderr, "MW: core-draw %d bytes drawable=%dx%d '", len, w, h);
        for (int i = 0; i < len && i < 12; i++)
            fputc((unsigned char)utf8[i], stderr);
        fprintf(stderr, "'\n");
    }
    if (gc->xfont && gc->xfont->rfont)
        mw_show_utf8(c, gc->xfont->rfont, (const char *)utf8, len, x, y);
    mw_canvas_end(c);
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, dr)));
    if (win) mw_window_damage(win);
    return 1;
 }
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
                       const char *__counted_by_or_null(length) s, int length,
                       int fill_bg)
{
    if (length <= 0) return 1;
    unsigned char stackbuf[512];
    unsigned char *__bidi_indexable buf = stackbuf;
    if ((size_t)length * 2 > sizeof stackbuf) {
        buf = malloc((size_t)length * 2);
        if (!buf) return 0;
    }
    int o = 0;
    for (int i = 0; i < length; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 0x80) buf[o++] = ch;
        else {
            buf[o++] = (unsigned char)(0xc0 | (ch >> 6));
            buf[o++] = (unsigned char)(0x80 | (ch & 0x3f));
        }
    }
    int r = draw_glyphs(d, dr, gc, x, y, buf, o, fill_bg);
    if (buf != stackbuf) free(buf);
    return r;
 }

/* UTF-8 text for the Xmb/Xutf8 entry points. */
int mw_draw_utf8(Display *d, Drawable dr, GC gc, int x, int y,
                 const char *__sized_by(length) s, int length, int fill_bg)
{
    return draw_glyphs(d, dr, gc, x, y, (const unsigned char *)s, length, fill_bg);
 }

int XDrawString(Display *d, Drawable dr, GC gc, int x, int y,
                _Xconst char *__counted_by_or_null(length) s, int length)
{  return draw_latin1(d, dr, gc, x, y, s, length, 0);  }

int XDrawImageString(Display *d, Drawable dr, GC gc, int x, int y,
                     _Xconst char *__counted_by_or_null(length) s, int length)
{  return draw_latin1(d, dr, gc, x, y, s, length, 1);  }


/* Converts 16-bit XChar2b runs into a temporary UTF-8 buffer for drawing. */
static int draw_string16_common(Display *d, Drawable dr, GC gc, int x, int y,
                                _Xconst XChar2b *__counted_by_or_null(length) s,
                                int length, int fill_bg)
{
    if (!s || length <= 0) return 0;
    unsigned char stack_buf[256];
    unsigned char *__bidi_indexable buf = stack_buf;
    if ((size_t)length * 4 + 1 > sizeof stack_buf) {
        buf = malloc((size_t)length * 4 + 1);
        if (!buf) return 0;
    }
    int o = 0;
    for (int i = 0; i < length; i++) {
        unsigned int c = ((unsigned)s[i].byte1 << 8) | s[i].byte2;
        char tmp[8]; int n;
        char2b_to_utf8(c, tmp, &n);
        for (int k = 0; k < n; k++) buf[o++] = (unsigned char)tmp[k];
    }
    buf[o] = 0;
    int r = draw_glyphs(d, dr, gc, x, y, buf, o, fill_bg);
    if (buf != stack_buf) free(buf);
    return r;
 }

int XDrawString16(Display *d, Drawable dr, GC gc, int x, int y,
                  _Xconst XChar2b *__counted_by_or_null(length) s, int length)
{  return draw_string16_common(d, dr, gc, x, y, s, length, 0);  }

int XDrawImageString16(Display *d, Drawable dr, GC gc, int x, int y,
                       _Xconst XChar2b *__counted_by_or_null(length) s, int length)
{  return draw_string16_common(d, dr, gc, x, y, s, length, 1);  }


/* Walks caller-supplied XTextItem16 array (raw Xlib item list pointers). */
int XDrawText16(Display *d, Drawable dr, GC gc, int x, int y,
                XTextItem16 *__counted_by_or_null(nitems) items, int nitems)
{
    if (!gc || !items || nitems <= 0) return 0;
    for (int i = 0; i < nitems; i++) {
        if (items[i].font != None) XSetFont(d, gc, items[i].font);
        x += items[i].delta;
        if (items[i].nchars > 0 && items[i].chars) {
            XDrawString16(d, dr, gc, x, y, items[i].chars, items[i].nchars);
            x += XTextWidth16(gc->xfont ? gc->xfont->fs : NULL,
                              items[i].chars, items[i].nchars);
        }
    }
    return 1;
 }

/* Walks caller-supplied XTextItem array (raw Xlib item list pointers). */
int XDrawText(Display *d, Drawable dr, GC gc, int x, int y,
              XTextItem *__counted_by_or_null(nitems) items, int nitems)
{
    if (!gc || !items || nitems <= 0) return 0;
    for (int i = 0; i < nitems; i++) {
        if (items[i].font != None) XSetFont(d, gc, items[i].font);
        x += items[i].delta;
        if (items[i].nchars > 0 && items[i].chars) {
            XDrawString(d, dr, gc, x, y, items[i].chars, items[i].nchars);
            x += XTextWidth(gc->xfont ? gc->xfont->fs : NULL,
                            items[i].chars, items[i].nchars);
        }
    }
    return 1;
 }
static XFontStruct *_Nullable font_struct_for_id(Display *d, XID font_ID)
{
    MwXFont *__single xf = ((MwXFont *__single)(mw_font(d, font_ID)));
    if (!xf) {
        struct _XGC *__single _Nullable gc = font_gc_for_id(d, font_ID);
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
XFontSet _Nullable XCreateFontSet(Display *d, _Xconst char *base_font_name_list,
                                  char **__null_terminated _Nullable *missing_charset_list,
                                  int *missing_charset_count,
                                  char *_Nullable *def_string)
{
    if (missing_charset_list) *missing_charset_list = NULL;
    if (missing_charset_count) *missing_charset_count = 0;
    if (def_string) *def_string = mw_abi_str("");
    MwXFont *__single _Nullable xf =
        load_xfont(d, base_font_name_list, true);
    if (!xf) return NULL;
    /* One font serves the whole set; its accessors return storage kept here,
     * as libX11's do (the caller must not free them). */
    xf->fs_base_name = mw_abi_str(mw_strdup(base_font_name_list ? base_font_name_list : "fixed"));
    xf->fs_names[0] = xf->fs_base_name;
    xf->fs_structs[0] = xf->fs;
    XRectangle r = { 0, (short)-xf->ascent, (unsigned short)xf->max_width,
                     (unsigned short)(xf->ascent + xf->descent) };
    xf->fs_extents.max_logical_extent = r;
    xf->fs_extents.max_ink_extent = r;
    struct _XOC *__single oc = calloc(1, sizeof *oc);
    if (!oc) {
        release_font_id(d, xf->id);
        return NULL;
    }
    oc->font = xf;
    return oc;
}

/* The set's font goes like any other: when nothing (no GC borrowing it in
 * the middle of a draw) refers to it any more. */
void XFreeFontSet(Display *d, XFontSet fs)
{
    if (!fs) return;
    MwXFont *__single xf = mw_fontset_xfont(fs);
    if (xf) release_font_id(d, xf->id);
    free(fs);
 }

int XFontsOfFontSet(XFontSet fs, XFontStruct **_Nullable *font_struct_list,
                    char **_Nullable *font_name_list)
{
    MwXFont *__single xf = mw_fontset_xfont(fs);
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
    MwXFont *__single xf = mw_fontset_xfont(fs);
    return xf ? xf->fs_base_name : NULL;
 }

XFontSetExtents *_Nullable XExtentsOfFontSet(XFontSet fs)
{
    MwXFont *__single xf = mw_fontset_xfont(fs);
    return xf ? &xf->fs_extents : NULL;
 }
