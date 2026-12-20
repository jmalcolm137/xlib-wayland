/* font.c — X core font emulation over FreeType/fontconfig + text drawing. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>

/* Built-in core fixed font metrics reported by the Xorg server for the
 * "fixed"/"6x13" aliases (the standard 6x13 ISO8859-1 bitmap font).  The
 * public XFontStruct is part of Xlib's ABI: XTextWidth/XTextExtents and
 * the Xmb/Xwc/Xutf8 extent functions return these per-character ink and
 * advance values. */
    static const struct { short lb, rb, w, asc, desc; } mw_fixed_metrics[256] = {
    {0,5,6,9,0},{0,5,6,7,-2},{0,6,6,11,2},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{1,5,6,9,-5},
    {0,5,6,8,-1},{0,5,6,9,0},{0,5,6,9,0},{0,3,6,11,-4},
    {0,3,6,5,2},{2,6,6,5,2},{2,6,6,11,-4},{0,6,6,11,2},
    {0,6,6,11,-10},{0,6,6,8,-7},{0,6,6,5,-4},{0,6,6,2,-1},
    {0,6,6,-1,2},{2,6,6,11,2},{0,3,6,11,2},{0,6,6,11,-4},
    {0,6,6,5,2},{2,3,6,11,2},{0,5,6,8,-1},{0,5,6,8,-1},
    {0,5,6,6,0},{0,5,6,6,-1},{0,5,6,9,0},{2,4,6,5,-4},
    {0,0,6,0,0},{2,3,6,9,0},{1,4,6,9,-6},{0,5,6,8,-1},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,8,0},{2,3,6,9,-6},
    {1,4,6,10,1},{1,4,6,10,1},{0,5,6,9,-4},{0,5,6,7,-2},
    {1,4,6,2,1},{0,5,6,5,-4},{1,4,6,2,1},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{1,4,6,7,1},{1,4,6,7,1},
    {0,5,6,9,0},{0,5,6,6,-2},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{1,4,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,1},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{1,4,6,10,1},
    {0,5,6,9,0},{1,4,6,10,1},{0,5,6,9,-6},{0,5,6,0,1},
    {2,4,6,10,-8},{0,5,6,6,0},{0,5,6,9,0},{0,5,6,6,0},
    {0,5,6,9,0},{0,5,6,6,0},{0,5,6,9,0},{0,5,6,6,2},
    {0,5,6,9,0},{1,4,6,8,0},{0,4,6,8,2},{0,5,6,9,0},
    {1,4,6,9,0},{0,5,6,6,0},{0,5,6,6,0},{0,5,6,6,0},
    {0,5,6,6,2},{0,5,6,6,2},{0,5,6,6,0},{0,5,6,6,0},
    {0,5,6,8,0},{0,5,6,6,0},{0,5,6,6,0},{0,5,6,6,0},
    {0,5,6,6,0},{0,5,6,6,2},{0,5,6,6,0},{0,5,6,10,1},
    {2,3,6,9,0},{0,5,6,10,1},{0,5,6,9,-6},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},
    {0,0,6,0,0},{2,3,6,9,0},{0,5,6,9,-1},{0,5,6,9,0},
    {0,5,6,7,-1},{0,5,6,9,0},{2,3,6,9,0},{1,5,6,10,0},
    {1,4,6,10,-8},{0,5,6,10,-1},{0,5,6,9,-2},{0,5,6,7,-1},
    {0,5,6,5,-2},{1,4,6,5,-4},{0,5,6,10,-1},{0,5,6,9,-8},
    {1,5,6,9,-5},{0,5,6,8,-1},{0,3,6,10,-5},{0,3,6,10,-5},
    {2,4,6,10,-8},{0,5,6,6,2},{0,5,6,9,0},{2,4,6,5,-4},
    {2,4,6,0,2},{0,3,6,10,-5},{0,5,6,9,-2},{0,5,6,7,-1},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,9,0},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,9,0},{0,5,6,9,2},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},
    {1,4,6,10,0},{1,4,6,10,0},{1,5,6,10,0},{1,4,6,10,0},
    {0,5,6,9,0},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,6,-1},
    {0,5,6,10,1},{0,5,6,10,0},{0,5,6,10,0},{0,5,6,10,0},
    {0,5,6,10,0},{0,5,6,10,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,10,0},{0,5,6,6,0},{0,5,6,6,2},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {1,4,6,9,0},{1,4,6,9,0},{1,5,6,9,0},{1,4,6,9,0},
    {0,5,6,10,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,8,-1},
    {0,5,6,7,1},{0,5,6,9,0},{0,5,6,9,0},{0,5,6,9,0},
    {0,5,6,9,0},{0,5,6,9,2},{0,5,6,8,2},{0,5,6,9,2},
    };
static const struct { short lb, rb, w, asc, desc; } mw_cursor_metrics[154] = {
{-6,8,17,6,8},{-7,9,17,7,9},{-13,1,17,0,14},{-14,2,17,1,15},
{-3,5,17,9,1},{-4,6,17,10,2},{-3,5,17,9,1},{-4,6,17,10,2},
{-14,2,17,3,5},{-14,2,17,4,5},{-6,7,17,6,8},{-7,8,17,7,9},
{0,14,17,13,1},{-1,15,17,14,2},{-13,1,17,13,1},{-14,2,17,14,2},
{-6,7,17,13,1},{-7,8,17,14,2},{-7,7,17,9,1},{-8,8,17,10,2},
{-8,7,17,8,8},{-8,8,17,8,8},{-4,6,17,0,14},{-5,7,17,1,15},
{-7,7,17,7,7},{-8,8,17,8,8},{-6,8,17,3,13},{-6,9,17,3,13},
{-7,8,17,9,7},{-7,9,17,9,7},{-7,9,17,7,8},{-7,9,17,7,9},
{-7,9,17,7,8},{-7,9,17,7,8},{-7,9,17,7,8},{-7,9,17,7,9},
{-7,8,17,7,8},{-7,9,17,7,9},{-5,5,17,5,5},{-6,6,17,6,6},
{-6,6,17,5,7},{-7,7,17,6,8},{-5,5,17,7,7},{-6,6,17,8,8},
{-14,1,17,0,15},{-14,1,17,0,16},{-14,1,17,0,15},{-14,1,17,0,15},
{-6,6,17,5,7},{-7,7,17,6,8},{-6,8,17,6,8},{-7,9,17,7,9},
{-7,7,17,7,7},{-8,8,17,8,8},{-14,2,17,2,13},{-14,2,17,3,13},
{-2,14,17,0,16},{-2,14,17,0,16},{-12,1,17,0,16},{-12,1,17,0,16},
{0,15,17,0,14},{0,16,17,1,15},{-6,9,17,8,6},{-6,9,17,8,6},
{-8,8,17,8,8},{-8,8,17,8,8},{-7,7,17,6,8},{-8,8,17,7,9},
{0,8,17,0,14},{-1,9,17,1,15},{0,14,17,6,7},{-1,15,17,7,8},
{0,10,17,7,7},{-1,11,17,8,8},{-8,8,17,8,8},{-8,7,17,8,8},
{0,10,17,9,1},{-1,11,17,10,2},{-9,1,17,9,1},{-10,2,17,10,2},
{-14,2,17,5,11},{-14,2,17,5,11},{-8,8,17,8,8},{-8,7,17,8,8},
{-4,11,17,1,13},{-4,12,17,1,15},{-10,1,17,15,1},{-11,2,17,15,1},
{-7,8,17,12,4},{-7,9,17,12,4},{-4,6,17,5,5},{-5,7,17,6,6},
{-4,5,17,7,8},{-5,6,17,8,8},{-7,1,17,0,14},{-8,2,17,1,15},
{-13,1,17,6,7},{-14,2,17,7,8},{-9,1,17,7,7},{-10,2,17,8,8},
{-8,8,17,8,8},{-8,7,17,8,8},{-6,8,17,6,8},{-7,9,17,7,9},
{-6,6,17,-1,14},{-8,8,17,0,16},{-3,4,17,15,0},{-4,5,17,15,1},
{-7,8,17,3,4},{-7,8,17,4,5},{1,16,17,3,4},{0,16,17,4,5},
{-15,0,17,3,4},{-15,1,17,4,5},{-3,4,17,-1,16},{-4,5,17,0,16},
{-3,4,17,7,8},{-4,5,17,7,8},{-10,5,17,0,16},{-11,5,17,0,16},
{-7,7,17,7,7},{-8,8,17,8,8},{-6,10,17,7,9},{-6,10,17,7,9},
{-9,2,17,2,14},{-10,2,17,2,14},{-7,8,17,7,9},{-7,9,17,7,9},
{-7,8,17,6,7},{-7,9,17,7,7},{-6,7,16,6,7},{-7,8,16,7,8},
{0,14,17,0,14},{-1,15,17,1,15},{0,14,17,0,14},{-1,15,17,1,15},
{-13,1,17,0,14},{-14,2,17,1,15},{-6,7,17,0,14},{-7,8,17,1,15},
{-7,7,17,0,10},{-8,8,17,1,11},{-3,4,17,0,16},{-4,5,17,0,16},
{0,10,17,0,10},{-1,11,17,1,11},{-7,7,17,2,12},{-8,8,17,2,14},
{-9,1,17,0,10},{-10,2,17,1,11},{-15,1,17,9,7},{-15,1,17,9,7},
{-3,4,10,7,7},{-4,5,10,8,8},
};

static bool font_pattern_match(const char *__null_terminated pat _Noescape,
                               const char *__null_terminated name _Noescape);

static bool font_fixed_component(const char *__null_terminated comp _Noescape)
{
    static const char *const aliases[] = {
        "fixed",
        "6x13",
        "-misc-fixed-medium-r-semicondensed--13-100-100-100-c-60-iso8859-1",
        "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1",
        "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1",
    };
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++)
        if (font_pattern_match(comp, aliases[i]))
            return true;
    return false;
}

static bool font_fixed_non6_component(const char *__null_terminated comp _Noescape)
{
    static const char *const aliases[] = {
        "fixed",
        "-misc-fixed-medium-r-semicondensed--13-100-100-100-c-60-iso8859-1",
        "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1",
        "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1",
    };
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++)
        if (font_pattern_match(comp, aliases[i]))
            return true;
    return false;
}

/* Built-in Xorg font selected by a name or XFontSet base-list component:
 * the fixed 6x13 aliases (including patterns such as "*" resolving to the
 * first built-in match) and the cursor font. */
enum MwBuiltinFont { MW_BUILTIN_NONE = 0, MW_BUILTIN_FIXED, MW_BUILTIN_CURSOR };

static bool font_cursor_component(const char *__null_terminated comp _Noescape)
{
    return font_pattern_match(comp, "cursor");
}

static enum MwBuiltinFont font_builtin_kind(const char *__null_terminated name)
{
    if (!name || !*name) return MW_BUILTIN_FIXED;
    const char *__bidi_indexable p = __null_terminated_to_indexable(name);
    char comp[256];
    size_t n = 0;
    enum MwBuiltinFont found = MW_BUILTIN_NONE;
    for (size_t i = 0; ; i++) {
        char c = p[i];
        if (c == ',' || c == '\0') {
            comp[n] = 0;
            if (font_fixed_component(comp))
                return MW_BUILTIN_FIXED;
            if (found == MW_BUILTIN_NONE && font_cursor_component(comp))
                found = MW_BUILTIN_CURSOR;
            n = 0;
            if (c == '\0')
                break;
        } else if (n + 1 < sizeof comp) {
            comp[n++] = c;
        }
    }
    return found;
}


/* Fills XFontStruct's per_char array and bounds directly through the legacy
 * Xlib pointer fields, which have no Safe C counted annotations. */
static bool fill_font_struct(Display *d, MwXFont *xf, XFontStruct *fs, enum MwBuiltinFont kind);

/* Object-table GC lookup is type-erased through void *. */
static struct _XGC *_Nullable font_gc_for_id(Display *d, XID id)
{
    return mw_lookup_gc(d, id);
}

/* Direct XLoadFont/XLoadQueryFont accepts only a single font name or
 * pattern that resolves to a built-in Xorg font; comma lists belong to
 * XCreateFontSet and unknown names must fail rather than silently picking a
 * fontconfig fallback. */
static bool font_name_known(const char *__null_terminated name)
{
    if (strchr(name, ',')) return false;
    return font_builtin_kind(name) != MW_BUILTIN_NONE;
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
    enum MwBuiltinFont kind = font_builtin_kind(use_name);
    MwFont *__single _Nullable rf =
        mw_font_create("fixed", 0);
    if (!rf) return NULL;
    MwXFont *__single _Nullable xf = calloc(1, sizeof *xf);
    XFontStruct *__single _Nullable fs = calloc(1, sizeof *fs);
    if (!xf || !fs) { free(xf); free(fs); mw_font_destroy(rf); return NULL; }
    xf->id = mw_alloc_id(d);
    xf->rfont = rf;
    xf->ascent = mw_font_ascent(rf);
    xf->descent = mw_font_descent(rf);
    xf->max_width = mw_font_max_width(rf);
    if (kind == MW_BUILTIN_FIXED) {
        xf->ascent = 11;
        xf->descent = 2;
        xf->max_width = 6;
    } else if (kind == MW_BUILTIN_CURSOR) {
        xf->ascent = 16;
        xf->descent = 17;
        xf->max_width = 17;
    }
    fs->fid = xf->id;
    if (!fill_font_struct(d, xf, fs, kind)) {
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
static bool fill_font_struct(Display *d, MwXFont *xf, XFontStruct *fs,
                             enum MwBuiltinFont kind)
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
    fs->all_chars_exist = kind == MW_BUILTIN_FIXED ? False : True;
    fs->default_char = kind == MW_BUILTIN_FIXED ? 0 : (kind == MW_BUILTIN_CURSOR ? 0 : '?');
    if (kind == MW_BUILTIN_CURSOR) {
        fs->max_char_or_byte2 = 153;
        static const struct { const char *name; unsigned long value; } cursor_props[] = {
            { "COPYRIGHT", 118 }, { "POINT_SIZE", 310 }, { "FONT", 119 },
            { "WEIGHT", 10 }, { "RESOLUTION", 107 }, { "RESOLUTION_X", 78 },
            { "RESOLUTION_Y", 78 }, { "X_HEIGHT", ~0UL }, { "QUAD_WIDTH", 13 }
        };
        size_t np = sizeof cursor_props / sizeof cursor_props[0];
        XFontProp *__bidi_indexable cp = calloc(np, sizeof *cp);
        if (!cp) return false;
        for (size_t i = 0; i < np; i++) {
            cp[i].name = mw_intern_atom(d, cursor_props[i].name, False);
            cp[i].card32 = cursor_props[i].value;
        }
        fs->properties = cp;
        fs->n_properties = (int)np;
    }
    if (kind != MW_BUILTIN_CURSOR) {
        /* Match the core fixed-font properties reported by the Xorg server
         * so XGetFontProperty works on loaded fonts as expected. */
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
    }
    XCharStruct *__bidi_indexable pc = calloc(256, sizeof *pc);
    if (!pc) { free(fs->properties); fs->properties = NULL; fs->n_properties = 0; return false; }
    fs->per_char = pc;
    fs->ascent = xf->ascent;
    fs->descent = xf->descent;

    for (int c = 0; c < 256; c++) {
        if (kind == MW_BUILTIN_FIXED) {
            pc[c].lbearing = mw_fixed_metrics[c].lb;
            pc[c].rbearing = mw_fixed_metrics[c].rb;
            pc[c].width = mw_fixed_metrics[c].w;
            pc[c].ascent = mw_fixed_metrics[c].asc;
            pc[c].descent = mw_fixed_metrics[c].desc;
            pc[c].attributes = 0;
            continue;
        }
        if (kind == MW_BUILTIN_CURSOR) {
            if (c < 154) {
                pc[c].lbearing = mw_cursor_metrics[c].lb;
                pc[c].rbearing = mw_cursor_metrics[c].rb;
                pc[c].width = mw_cursor_metrics[c].w;
                pc[c].ascent = mw_cursor_metrics[c].asc;
                pc[c].descent = mw_cursor_metrics[c].desc;
            }
            pc[c].attributes = 0;
            continue;
        }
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
    if (kind == MW_BUILTIN_CURSOR) {
        fs->min_bounds.lbearing = -15;
        fs->min_bounds.rbearing = 0;
        fs->min_bounds.width = 10;
        fs->min_bounds.ascent = -1;
        fs->min_bounds.descent = 0;
        fs->min_bounds.attributes = 0;
        fs->max_bounds.lbearing = 1;
        fs->max_bounds.rbearing = 16;
        fs->max_bounds.width = 17;
        fs->max_bounds.ascent = 15;
        fs->max_bounds.descent = 16;
        fs->max_bounds.attributes = 0;
    } else if (kind == MW_BUILTIN_FIXED) {
        /* Built-in core fixed font bounds reported by the Xorg server. */
        fs->min_bounds.lbearing = 0;
        fs->min_bounds.rbearing = 0;
        fs->min_bounds.width = 6;
        fs->min_bounds.ascent = -1;
        fs->min_bounds.descent = -10;
        fs->min_bounds.attributes = 0;
        fs->max_bounds.lbearing = 2;
        fs->max_bounds.rbearing = 6;
        fs->max_bounds.width = 6;
        fs->max_bounds.ascent = 11;
        fs->max_bounds.descent = 2;
        fs->max_bounds.attributes = 0;
    } else {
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

static bool font_pattern_match(const char *__null_terminated pat _Noescape,
                               const char *__null_terminated name _Noescape)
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

/* Xwayland/Xorg exposes a scalable built-in XLFD alias for full 14-field
 * fixed-font patterns (for example pixel 14 -> the canonical
 * "...semicondensed--14-101-100-100-c-0-iso8859-1" name).  Parse the full
 * XLFD query, validate the accepted fixed fields, and format the returned
 * canonical alias the server reports.  Patterns with fewer fields are plain
 * XListFonts wildcard matches against the explicit built-in names. */
static bool xlfd_slice_uint(const char *__bidi_indexable p, size_t off,
                            size_t len, int *out)
{
    if (len == 0) return false;
    long v = 0;
    for (size_t i = 0; i < len; i++) {
        char c = p[off + i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
        if (v > 999999) return false;
    }
    *out = (int)v;
    return true;
}

static bool xlfd_slice_has_wild(const char *__bidi_indexable p, size_t off,
                                size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = p[off + i];
        if (c == '*' || c == '?') return true;
    }
    return false;
}

static bool xlfd_glob_rec(const char *__bidi_indexable p, size_t off,
                          size_t len, const char *__bidi_indexable d,
                          size_t dlen, size_t pi, size_t di)
{
    if (pi == len) return di == dlen;
    char pc = p[off + pi];
    if (pc == '*') {
        if (pi + 1 == len) return true;
        for (size_t k = di; k <= dlen; k++)
            if (xlfd_glob_rec(p, off, len, d, dlen, pi + 1, k))
                return true;
        return false;
    }
    if (di >= dlen) return false;
    if (pc == '?' ||
        tolower((unsigned char)pc) == tolower((unsigned char)d[di]))
        return xlfd_glob_rec(p, off, len, d, dlen, pi + 1, di + 1);
    return false;
}

static bool xlfd_slice_match(const char *__bidi_indexable p, size_t off,
                             size_t len, const char *__null_terminated def)
{
    const char *__bidi_indexable d = __null_terminated_to_indexable(def);
    size_t dlen = 0;
    while (d[dlen]) dlen++;
    return xlfd_glob_rec(p, off, len, d, dlen, 0, 0);
}

static const unsigned short mw_fixed_alias_points[61] = {
120, 7, 14, 22, 29, 36, 43, 51, 58, 65, 72, 79,
87, 94, 101, 108, 116, 123, 130, 137, 145, 152, 159, 166,
173, 181, 188, 195, 202, 210, 217, 224, 231, 238, 246, 253,
260, 267, 275, 282, 289, 296, 304, 311, 318, 326, 333, 341,
348, 354, 361, 369, 376, 383, 391, 398, 406, 413, 419, 426,
434,
};

static bool xlist_generated_alias(const char *__null_terminated pattern _Noescape,
                                  char *__counted_by(cap) out, size_t cap,
                                  int *pixel_out, size_t *len_out)
{
    if (!pattern || pattern[0] != '-') return false;
    const char *__bidi_indexable p = __null_terminated_to_indexable(pattern);
    size_t off[14], len[14];
    int nf = 0;
    size_t start = 1;
    for (size_t i = 1; ; i++) {
        if (p[i] == '-' || p[i] == '\0') {
            if (nf >= 14) return false;
            off[nf] = start;
            len[nf] = i - start;
            nf++;
            if (p[i] == '\0') break;
            start = i + 1;
        }
    }
    if (nf != 14) return false;
    if (!xlfd_slice_match(p, off[0], len[0], "misc") ||
        !xlfd_slice_match(p, off[1], len[1], "fixed") ||
        !xlfd_slice_match(p, off[2], len[2], "medium") ||
        !xlfd_slice_match(p, off[3], len[3], "r") ||
        !xlfd_slice_match(p, off[4], len[4], "semicondensed") ||
        !xlfd_slice_match(p, off[5], len[5], "") ||
        !xlfd_slice_match(p, off[10], len[10], "c") ||
        !xlfd_slice_match(p, off[12], len[12], "iso8859") ||
        !xlfd_slice_match(p, off[13], len[13], "1"))
        return false;
    int pixel = 0, resx = 100, resy = 100, avg = 0, point = 0;
    bool pixel_wild = false;
    if (!xlfd_slice_uint(p, off[6], len[6], &pixel)) {
        if (!xlfd_slice_has_wild(p, off[6], len[6]) ||
            !xlfd_slice_match(p, off[6], len[6], "17"))
            return false;
        pixel = 17;
        pixel_wild = true;
    }
    if (!xlfd_slice_uint(p, off[8], len[8], &resx)) {
        if (!xlfd_slice_has_wild(p, off[8], len[8]) ||
            !xlfd_slice_match(p, off[8], len[8], "100"))
            return false;
        resx = 100;
    }
    if (!xlfd_slice_uint(p, off[9], len[9], &resy)) {
        if (!xlfd_slice_has_wild(p, off[9], len[9]) ||
            !xlfd_slice_match(p, off[9], len[9], "100"))
            return false;
        resy = 100;
    }
    if (!xlfd_slice_uint(p, off[7], len[7], &point)) {
        if (!xlfd_slice_has_wild(p, off[7], len[7]) ||
            !xlfd_slice_match(p, off[7], len[7], "120"))
            return false;
        if (pixel_wild)
            point = 120;
        else if (resy == 100 && pixel >= 0 && pixel <= 60)
            point = mw_fixed_alias_points[pixel];
        else if (resy > 0)
            point = (int)(((long)pixel * 720 + resy / 2) / resy);
        else
            point = 0;
    }
    if (!xlfd_slice_uint(p, off[11], len[11], &avg)) {
        if (!xlfd_slice_has_wild(p, off[11], len[11]) ||
            !xlfd_slice_match(p, off[11], len[11], "0"))
            return false;
        avg = 0;
    }
    int n = snprintf(out, cap,
                     "-misc-fixed-medium-r-semicondensed--%d-%d-%d-%d-c-%d-iso8859-1",
                     pixel, point, resx, resy, avg);
    if (n <= 0 || (size_t)n >= cap) return false;
    if (pixel_out) *pixel_out = pixel;
    if (len_out) *len_out = (size_t)n;
    return true;
}

static int xlfd_name_pixel(const char *__null_terminated name _Noescape)
{
    const char *__bidi_indexable q = __null_terminated_to_indexable(name);
    for (size_t i = 0; q[i]; i++) {
        if (q[i] == '-' && q[i + 1] == '-') {
            size_t j = i + 2;
            if (q[j] < '0' || q[j] > '9') return -1;
            int v = 0;
            while (q[j] >= '0' && q[j] <= '9') {
                v = v * 10 + (q[j] - '0');
                j++;
            }
            return v;
        }
    }
    return -1;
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
        "-misc-fixed-medium-r-semicondensed--13-100-100-100-c-60-iso8859-1",
        "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1",
        "6x13",
        "cursor",
        "fixed",
        "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1",
    };
    if (!pattern) pattern = "*";
    int matched[8];
    int nbase = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (font_pattern_match(pattern, names[i])) matched[nbase++] = (int)i;
    char generated[256];
    int gen_pixel = 0;
    size_t gen_len = 0;
    bool have_gen = xlist_generated_alias(pattern, generated,
                                          sizeof generated, &gen_pixel,
                                          &gen_len);
    char *gen_copy = NULL;
    if (have_gen) {
        gen_copy = mw_abi_str(mw_strdup_bounded(generated, gen_len));
        if (!gen_copy) {
            have_gen = false;
        } else {
            for (int i = 0; i < nbase; i++) {
                if (strcmp(names[matched[i]], gen_copy) != 0) continue;
                /* Xwayland lists both its explicit positive-pixel fixed
                 * aliases and the equivalent scalable alias; the pixel-0
                 * fallback appears only once. */
                int mi = matched[i];
                if (mi == 0 || mi == 1) break;
                have_gen = false;
                free(gen_copy);
                gen_copy = NULL;
                break;
            }
        }
    }
    int pos = 0;
    if (have_gen) {
        /* The server lists positive-pixel built-in aliases first, then the
         * generated scalable alias, then the pixel-0 fallback alias. */
        for (int i = 0; i < nbase; i++)
            if (xlfd_name_pixel(names[matched[i]]) > 0) pos = i + 1;
    }
    int n = nbase + (have_gen ? 1 : 0);
    if (maxnames > 0 && n > maxnames) n = maxnames;
    if (n == 0) {
        free(gen_copy);
        if (count) *count = 0;
        return NULL;
    }
    /* NULL-terminated: XFreeFontNames walks the list to its NULL. */
    char **__bidi_indexable out = calloc((size_t)n + 1, sizeof(char *));
    if (!out) {
        free(gen_copy);
        if (count) *count = 0;
        return NULL;
    }
    int actual = 0;
    for (int i = 0; i <= nbase; i++) {
        if (have_gen && gen_copy && i == pos && actual < n) {
            out[actual++] = gen_copy;
            gen_copy = NULL;
        }
        if (i == nbase || actual >= n) continue;
        char *copy = mw_abi_str(mw_strdup(names[matched[i]]));
        if (!copy) break;
        out[actual++] = copy;
    }
    free(gen_copy);
    if (count) *count = actual;
    return mw_xlib_strlist(&out[0]);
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
    static const char pixel0_name[] =
        "-misc-fixed-medium-r-semicondensed--0-0-75-75-c-0-iso8859-1";
    static const char pixel13_name[] =
        "-misc-fixed-medium-r-semicondensed--13-120-75-75-c-60-iso8859-1";
    for (int i = 0; i < n; i++) {
        if (names_v[i]) {
            char *__null_terminated oldn = mw_xlib_cstr(names_v[i]);
            const char *__null_terminated canon = oldn;
            if (strcmp(oldn, "cursor") != 0 &&
                strcmp(oldn, pixel13_name) != 0)
                canon = pixel0_name;
            if (strcmp(oldn, canon) != 0) {
                char *__null_terminated repl = mw_strdup(canon);
                if (repl) {
                    char *plain = mw_abi_str(repl);
                    if (plain) { free(oldn); names_v[i] = plain; }
                    else free(repl);
                }
            }
        }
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

void mw_xfont_char_info(XFontStruct *fs, unsigned int c, XCharStruct *out);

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
            mw_xfont_char_info(fs, c, &ci);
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
            mw_xfont_char_info(fs, c, &ci);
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
void mw_xfont_char_info(XFontStruct *fs, unsigned int c, XCharStruct *out)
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
        mw_xfont_char_info(fs, cs[i], &pc);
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
    /* Real libX11's local XTextExtents/XTextExtents16 return status 0 even
     * after filling the extents; only the server QueryTextExtents calls
     * report success. */
    return 0;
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
    gc->font_explicit = true;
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
                    mw_xfont_char_info(fs, (unsigned char)utf8[i], &ci);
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
    XFontStruct *__single fs = font_struct_for_id(d, font_ID);
    (void)XTextExtents(fs, string, nchars, direction_return,
                       font_ascent_return, font_descent_return,
                       overall_return);
    return fs != NULL;
 }

int XQueryTextExtents16(Display *d, XID font_ID,
                        _Xconst XChar2b *__counted_by_or_null(nchars) string,
                        int nchars, int *direction_return,
                        int *font_ascent_return, int *font_descent_return,
                        XCharStruct *overall_return)
{
    XFontStruct *__single fs = font_struct_for_id(d, font_ID);
    (void)XTextExtents16(fs, string, nchars, direction_return,
                         font_ascent_return, font_descent_return,
                         overall_return);
    return fs != NULL;
 }

/* ------------------------------------------------------------- font sets */

/* XFontSet base-name patterns follow libX11's accepted forms: each comma
 * component may match a text (fixed) built-in alias, but patterns with a
 * trailing/local '*' not starting with '-' or '*' are rejected by the font
 * set parser, and cursor-only selections fail (missing ISO8859-1 charset). */
/* Returns 1 when a component selects the fixed fontset, 0 to try the next
 * comma component, and -1 for a long XLFD pattern that matches no real alias
 * (libX11 aborts such a list instead of falling through to later entries). */
static int fontset_name_result(const char *__null_terminated name _Noescape)
{
    if (!name || !*name) return 0;
    const char *__bidi_indexable p = __null_terminated_to_indexable(name);
    char comp[512];
    size_t n = 0;
    for (size_t i = 0; ; i++) {
        char c = p[i];
        if (c == ',' || c == '\0') {
            comp[n] = 0;
            if (n > 0) {
                bool has_star = false;
                for (size_t k = 0; k < n; k++)
                    if (comp[k] == '*') { has_star = true; break; }
                bool star_ok = !has_star || comp[0] == '-' || comp[0] == '*';
                bool matched = font_fixed_component(comp);
                bool matches_other = font_fixed_non6_component(comp);
                bool skip_only_6x13 = false;
                if (has_star && comp[0] == '*' && matched && !matches_other) {
                    /* Wildcards matching only the 6x13 alias are rejected by
                     * libX11 unless the remainder is all digits (e.g. "*13"). */
                    for (size_t k = 1; k < n; k++)
                        if (!isdigit((unsigned char)comp[k])) {
                            skip_only_6x13 = true;
                            break;
                        }
                }
                if (star_ok && matched && !skip_only_6x13)
                    return 1;
                if (comp[0] == '-' && !matched) {
                    int fields = 0;
                    for (size_t k = 0; k < n; k++)
                        if (comp[k] == '-') fields++;
                    if (fields >= 11)
                        return -1;
                }
            }
            n = 0;
            if (c == '\0')
                break;
        } else if (n + 1 < sizeof comp) {
            comp[n++] = c;
        }
    }
    return 0;
}

static XFontSet _Nullable fontset_missing(Display *d,
                                          char **__null_terminated _Nullable *missing_charset_list,
                                          int *missing_charset_count)
{
    (void)d;
    if (missing_charset_list) {
        char **__single v = calloc(2, sizeof(char *));
        if (v) {
            char *name = mw_abi_str(mw_strdup("ISO8859-1"));
            if (name) {
                v[0] = name;
                *missing_charset_list = mw_xlib_strlist(&v[0]);
                if (missing_charset_count) *missing_charset_count = 1;
                return NULL;
            }
            free(v);
        }
        *missing_charset_list = NULL;
    }
    if (missing_charset_count) *missing_charset_count = 1;
    return NULL;
}

/* XFontSet uses the opaque XOC handle as a type-erased MwXFont*, and its
 * accessor arrays are legacy Xlib pointer fields; keep this ABI boundary. */
XFontSet _Nullable XCreateFontSet(Display *d, _Xconst char *base_font_name_list,
                                  char **__null_terminated _Nullable *missing_charset_list,
                                  int *missing_charset_count,
                                  char *_Nullable *def_string)
{
    if (missing_charset_list) *missing_charset_list = NULL;
    if (missing_charset_count) *missing_charset_count = 0;
    const char *__null_terminated base =
        base_font_name_list ? base_font_name_list : "fixed";
    if (fontset_name_result(base) != 1)
        return fontset_missing(d, missing_charset_list, missing_charset_count);
    if (def_string) *def_string = mw_abi_str("");
    MwXFont *__single _Nullable xf = load_xfont(d, "fixed", true);
    if (!xf)
        return fontset_missing(d, missing_charset_list, missing_charset_count);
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
