/* color.c — visuals, colormaps and colour allocation. */
#include "mw_safe.h"
#include <X11/Xproto.h>
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <pthread.h>

/* ------------------------------------------------------------- colormaps */

Colormap XCreateColormap(Display *d, Window w, Visual *visual, int alloc)
{ 
    (void)w;
    Visual *__single v = visual ? visual : &MWD(d)->visual;
    MwColormap *__single cm = ((MwColormap *__single)(calloc(1, sizeof *cm)));
    if (!cm) return None;
    cm->id = mw_alloc_id(d);
    cm->screen = MWSCR(d);
    cm->visual = v;
    /* Xorg rejects AllocAll for a read-only visual class (TrueColor etc.);
     * the client-side XID is still allocated and returned, and the server
     * reports BadMatch. */
    if (alloc == AllocAll && v->class != PseudoColor &&
        v->class != GrayScale && v->class != DirectColor) {
        mw_deliver_error(d, BadMatch, X_CreateColormap, 0, v->visualid, 0);
        return cm->id;
    }
    mw_register_colormap(d, cm->id, cm);
    return cm->id;
 }

int XFreeColormap(Display *d, Colormap cmap)
{ 
    MwColormap *__single cm = ((MwColormap *__single)(mw_colormap(d, cmap)));
    if (cm) { mw_unregister(d, cmap); free(cm); }
    return 1;
 }

Colormap XCopyColormapAndFree(Display *d, Colormap cmap)
{ 
    MwColormap *__single cm = ((MwColormap *__single)(mw_colormap(d, cmap)));
    return XCreateColormap(d, MWSCR(d)->root,
                           cm ? cm->visual : &MWD(d)->visual, AllocNone);
 }

int XInstallColormap(Display *d, Colormap cmap) {  (void)d; (void)cmap; return 1;  }
int XUninstallColormap(Display *d, Colormap cmap) {  (void)d; (void)cmap; return 1;  }

Colormap *_Nullable XListInstalledColormaps(Display *d, Window w, int *_Nullable nret)
{
    (void)w;
    Colormap *__bidi_indexable cmaps = malloc(sizeof(Colormap));
    if (!cmaps) { if (nret) *nret = 0; return NULL; }
    cmaps[0] = MWSCR(d)->cmap;
    if (nret) *nret = 1;
    return cmaps;
 }

/* ---------------------------------------------------------------- colours */

static unsigned short c8to16(unsigned int v) {  return (unsigned short)(v * 257);  }

int XQueryColor(Display *d, Colormap cmap, XColor *def)
{ 
    (void)d; (void)cmap;
    unsigned long px = def->pixel;
    def->red   = c8to16((px >> 16) & 0xff);
    def->green = c8to16((px >>  8) & 0xff);
    def->blue  = c8to16(px & 0xff);
    def->flags = DoRed | DoGreen | DoBlue;
    return 1;
 }

int XQueryColors(Display *d, Colormap cmap,
                XColor *__counted_by_or_null(ncolors) defs, int ncolors)
{
    for (int i = 0; i < ncolors; i++) XQueryColor(d, cmap, &defs[i]);
    return 1;
 }

int XStoreColor(Display *d, Colormap cmap, XColor *c)
{
    (void)c;
    /* TrueColor colormaps are read-only; the real server reports BadAccess
     * for StoreColors (which XStoreColor emits as a one-entry request). */
    mw_deliver_error(d, BadAccess, 89 /* X_StoreColors */, 0, cmap, 0);
    return 1;
 }
int XStoreColors(Display *d, Colormap cmap, XColor *c, int n)
{
    (void)c; (void)n;
    mw_deliver_error(d, BadAccess, 89, 0, cmap, 0);
    return 1;
 }

int XAllocColor(Display *d, Colormap cmap, XColor *def)
{ 
    (void)d; (void)cmap;
    /* TrueColor colormaps quantise each component to 8 bits and leave the
     * caller's flags field untouched, as real Xorg libX11 does. */
    unsigned int r = def->red >> 8, g = def->green >> 8, b = def->blue >> 8;
    def->pixel = ((unsigned long)r << 16) | ((unsigned long)g << 8) | b;
    def->red = c8to16(r);
    def->green = c8to16(g);
    def->blue = c8to16(b);
    return 1;
 }

int XAllocColorCells(Display *d, Colormap cmap, Bool contig,
                     unsigned long *__counted_by_or_null(nplanes) plane_masks_return,
                     unsigned int nplanes,
                     unsigned long *__counted_by_or_null(npixels) pixels_return,
                     unsigned int npixels)
{ 
    /* The only visuals are TrueColor, whose colormaps are read-only: a real
     * server fails this, and clients fall back to XAllocColor.  Claiming
     * success handed out pixels 0, 1, 2 ... that XStoreColor cannot change,
     * so everything came out black. */
    (void)d; (void)cmap; (void)contig; (void)plane_masks_return; (void)nplanes;
    (void)pixels_return; (void)npixels;
    return 0;
 }

int XFreeColors(Display *d, Colormap cmap, unsigned long *pixels,
                int npixels, unsigned long planes)
{  (void)d; (void)cmap; (void)pixels; (void)npixels; (void)planes; return 1;  }

/* ----------------------------------------------------------- rgb.txt names */

typedef struct { char *__null_terminated _Nullable name; unsigned char r, g, b; } NamedColor;
static NamedColor *_Nullable g_named;
static int g_nnamed;

/* The standard X11 colour database (rgb.txt), embedded at build time because
 * it is not installed on all systems. */
static const struct { const char *__null_terminated n; int r, g, b; } rgb_table[] = {
#include "rgb_table.h"
};

static pthread_once_t rgb_once = PTHREAD_ONCE_INIT;

static void load_rgb_once(void)
{
    static const char *const paths[] = { "/usr/share/X11/rgb.txt",
                                         "/etc/X11/rgb.txt", NULL };
    FILE *__single f = NULL;
    for (int i = 0; paths[i]; i++) {
        f = fopen(paths[i], "r");
        if (f) break;
    }
    if (!f) { g_nnamed = -1; return; }
    char line[256];
    int cap = 1024;
    NamedColor *__bidi_indexable named = calloc((size_t)cap, sizeof *named);
    if (!named) { fclose(f); g_nnamed = -1; return; }
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '!' || line[0] == '#') continue;
        int r, g, b;
        char name[200];
        if (sscanf(line, "%d %d %d %199[^\n]", &r, &g, &b, name) == 4) {
            size_t k = 0;
            while (name[k] == ' ' || name[k] == '\t') k++;
            if (n >= cap) break;
            named[n].name = strndup(name + k, sizeof name - k);
            named[n].r = (unsigned char)r;
            named[n].g = (unsigned char)g;
            named[n].b = (unsigned char)b;
            n++;
        }
    }
    fclose(f);
    g_named = named;
    g_nnamed = n;
 }

static void load_rgb(void)
{ 
    pthread_once(&rgb_once, load_rgb_once);
 }

static int lookup_named(const char *spec, int *r, int *g, int *b)
{ 
    static const struct { const char *__null_terminated n; int r, g, b; } builtin[] = {
        {"white",255,255,255},{"black",0,0,0},{"red",255,0,0},{"green",0,255,0},
        {"blue",0,0,255},{"yellow",255,255,0},{"cyan",0,255,255},
        {"magenta",255,0,255},{"gray",190,190,190},{"grey",190,190,190},
        {"darkgray",169,169,169},{"lightgray",211,211,211},
        {"lightgrey",211,211,211},{"orange",255,165,0},{"purple",160,32,240},
        {"brown",165,42,42},{"pink",255,192,203},{"gold",255,215,0},
        {"navy",0,0,128},{"teal",0,128,128},{"olive",128,128,0},
        {"maroon",176,48,96},{"silver",192,192,192},{"lime",0,255,0},
        {"aqua",0,255,255},{"fuchsia",255,0,255},{"tan",210,180,140},
        {"beige",245,245,220},{"ivory",255,255,240},{"khaki",240,230,140},
        {"salmon",250,128,114},{"turquoise",64,224,208},{"violet",238,130,238},
        {"indigo",75,0,130},{"chocolate",210,105,30},{"coral",255,127,80},
        {"crimson",220,20,60},{"orchid",218,112,214},{"plum",221,160,221},
        {"wheat",245,222,179},{"snow",255,250,250},{"azure",240,255,255},
        {"ghostwhite",248,248,255},{"whitesmoke",245,245,245},
        {"gainsboro",220,220,220},{"dimGray",105,105,105},
        {"dimgray",105,105,105},{"lightblue",173,216,230},
        {"lightgreen",144,238,144},{"skyblue",135,206,235},
        {"royalblue",65,105,225},{"steelblue",70,130,180},
        {"midnightblue",25,25,112},{"seagreen",46,139,87},
        {"forestgreen",34,139,34},{"darkgreen",0,100,0},{"darkred",139,0,0},
        {"darkblue",0,0,139},{"darkcyan",0,139,139},
        {"darkmagenta",139,0,139},{"darkorange",255,140,0},
        {"goldenrod",218,165,32},{"sienna",160,82,45},{"peru",205,133,63},
        {"blueviolet",138,43,226},{"mediumpurple",147,112,219},
    };
    for (size_t i = 0; i < sizeof(rgb_table)/sizeof(rgb_table[0]); i++)
        if (strcasecmp(rgb_table[i].n, spec) == 0) {
            *r = rgb_table[i].r; *g = rgb_table[i].g; *b = rgb_table[i].b;
            return 1;
        }
    for (size_t i = 0; i < sizeof(builtin)/sizeof(builtin[0]); i++)
        if (strcasecmp(builtin[i].n, spec) == 0) {
            *r = builtin[i].r; *g = builtin[i].g; *b = builtin[i].b;
            return 1;
        }
    load_rgb();
    NamedColor *__bidi_indexable named = g_named;
    if (named && named[0].name) {
        for (int i = 0; i < g_nnamed; i++) {
            if (named[i].name && strcasecmp(named[i].name, spec) == 0) {
                *r = named[i].r; *g = named[i].g; *b = named[i].b;
                return 1;
            }
        }
    }
    return 0;
 }

static int hexval(int c)
{ 
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
 }

static int parse_rgb_spec(const char *spec, unsigned short *__counted_by(3) out)
{
    const char *__bidi_indexable p = __null_terminated_to_indexable(spec);
    size_t pos = 4;   /* past "rgb:" */
    for (int i = 0; i < 3; i++) {
        while (p[pos] == ' ' || p[pos] == '\t') pos++;
        unsigned long v = 0;
        int n = 0;
        while (isxdigit((unsigned char)p[pos]) && n < 5) {
            v = v * 16 + (unsigned)hexval((unsigned char)p[pos]);
            pos++;
            n++;
        }
        if (n < 1 || n > 4) return 0;
        /* rgb: components are scaled to 16 bits (rgb:f/0/0 is full red),
         * unlike the legacy # form, which is left-justified. */
        out[i] = (unsigned short)((v * 0xffffu) / ((1u << (4 * n)) - 1));
        if (i < 2) {
            while (p[pos] == ' ' || p[pos] == '\t') pos++;
            if (p[pos] != '/') return 0;
            pos++;
        }
    }
    return 1;
 }

/* The float triplet parser uses strtof on a small mutable component buffer. */
static int parse_rgbi_spec(const char *__null_terminated spec,
                           unsigned short *__counted_by(3) out)
{
    const char *__bidi_indexable si = __null_terminated_to_indexable(spec);
    size_t pos = 5;
    float f[3];
    for (int i = 0; i < 3; i++) {
        char buf[64];
        size_t len = 0;
        while (si[pos] && si[pos] != '/') {
            if (len + 1 >= sizeof buf) return 0;
            buf[len++] = si[pos++];
        }
        buf[len] = 0;
        char *__single end = NULL;
        float v = strtof(buf, &end);
        if (!end || end == buf || *end != 0) return 0;
        f[i] = v;
        if (i < 2) {
            if (si[pos] != '/') return 0;
            pos++;
        } else if (si[pos] != 0) {
            return 0;
        }
    }
    for (int i = 0; i < 3; i++) {
        if (f[i] < 0) f[i] = 0;
        if (f[i] > 1) f[i] = 1;
        out[i] = (unsigned short)(f[i] * 65535.0f + 0.5f);
    }
    return 1;
 }

int XParseColor(Display *d, Colormap cmap, _Xconst char *spec, XColor *def)
{
    (void)d; (void)cmap;
    if (!spec) return 0;
    const char *__bidi_indexable sp = __null_terminated_to_indexable(spec);
    int r = 0, g = 0, b = 0;
    if (sp[0] == '#') {
        size_t n = strlen(spec + 1);
        if (n % 3) return 0;
        size_t per = n / 3;
        if (per < 1 || per > 4) return 0;
        unsigned v[3] = {0,0,0};
        for (size_t i = 0; i < n; i++) {
            int h = hexval((unsigned char)sp[1 + i]);
            if (h < 0) return 0;
            v[i / per] = (v[i / per] << 4) | (unsigned)h;
        }
        /* libX11 left-justifies each component: "#f00" is red 0xf000,
         * "#ff0000" 0xff00. */
        int shift = 16 - 4 * (int)per;
        def->red = (unsigned short)(v[0] << shift);
        def->green = (unsigned short)(v[1] << shift);
        def->blue = (unsigned short)(v[2] << shift);
        def->flags = DoRed | DoGreen | DoBlue;
        return 1;
    }
    if (strncasecmp(spec, "rgb:", 4) == 0) {
        unsigned short v[3];
        if (parse_rgb_spec(spec, v)) {
            def->red = v[0]; def->green = v[1]; def->blue = v[2];
            def->flags = DoRed | DoGreen | DoBlue;
            return 1;
        }
    }
    if (strncasecmp(spec, "rgbi:", 5) == 0) {
        unsigned short v[3];
        if (parse_rgbi_spec(spec, v)) {
            def->red = v[0]; def->green = v[1]; def->blue = v[2];
            def->flags = DoRed | DoGreen | DoBlue;
            return 1;
        }
    }
    if (lookup_named(spec, &r, &g, &b)) {
        def->red = c8to16(r); def->green = c8to16(g); def->blue = c8to16(b);
        def->flags = DoRed | DoGreen | DoBlue;
        return 1;
    }
    /* last resorts */
    if (strcasecmp(spec, "black") == 0) { def->red=def->green=def->blue=0; def->flags=7; return 1; }
    if (strcasecmp(spec, "white") == 0) { def->red=def->green=def->blue=65535; def->flags=7; return 1; }
    return 0;
 }

int XLookupColor(Display *d, Colormap cmap, _Xconst char *spec, XColor *exact,
                 XColor *screen)
{ 
    XColor parsed;
    memset(&parsed, 0, sizeof parsed);
    if (!XParseColor(d, cmap, spec, &parsed)) return 0;
    exact->red = parsed.red;
    exact->green = parsed.green;
    exact->blue = parsed.blue;
    screen->red = parsed.red;
    screen->green = parsed.green;
    screen->blue = parsed.blue;
    /* Xorg's Xcms lookup path reports the colormap-representable screen
     * colour rounded down to the high byte for explicit rgb: components
     * (e.g. rgb:12/34/56 -> 0x1200/0x3400/0x5600), while named and #rrggbb
     * colours already have 8-bit-expanded values and pass through unchanged.
     * Real libX11 leaves the caller's flags and pixel fields untouched. */
    if (strncasecmp(spec, "rgb:", 4) == 0) {
        screen->red = (unsigned short)(parsed.red & 0xff00u);
        screen->green = (unsigned short)(parsed.green & 0xff00u);
        screen->blue = (unsigned short)(parsed.blue & 0xff00u);
    }
    return 1;
 }

int XAllocNamedColor(Display *d, Colormap cmap, _Xconst char *spec,
                     XColor *screen, XColor *exact)
{ 
    if (!XLookupColor(d, cmap, spec, exact, screen)) return 0;
    /* libX11 sets the allocated TrueColor pixel in both outputs while
     * leaving flags untouched. */
    unsigned long px = ((unsigned long)(exact->red >> 8) << 16)
                     | ((unsigned long)(exact->green >> 8) << 8)
                     | (unsigned long)(exact->blue >> 8);
    exact->pixel = px;
    screen->pixel = px;
    return 1;
 }

/* --------------------------------------------------------------- visuals */

static bool visual_matches(long mask, XVisualInfo *__single tmpl,
                           Visual *v, int depth)
{
    if ((mask & VisualIDMask) && tmpl->visualid != v->visualid)
        return false;
    if ((mask & VisualScreenMask) && tmpl->screen != 0)
        return false;
    if ((mask & VisualDepthMask) && tmpl->depth != depth)
        return false;
    if ((mask & VisualClassMask) && tmpl->class != v->class)
        return false;
    if ((mask & VisualRedMaskMask) && tmpl->red_mask != v->red_mask)
        return false;
    if ((mask & VisualGreenMaskMask) && tmpl->green_mask != v->green_mask)
        return false;
    if ((mask & VisualBlueMaskMask) && tmpl->blue_mask != v->blue_mask)
        return false;
    if ((mask & VisualColormapSizeMask) && tmpl->colormap_size != 256)
        return false;
    if ((mask & VisualBitsPerRGBMask) && tmpl->bits_per_rgb != 8)
        return false;
    return true;
}

XVisualInfo *__counted_by(*nitems) _Nullable
XGetVisualInfo(Display *d, long vinfo_mask, XVisualInfo *vinfo,
               int *nitems)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Visual *vs[2] = { &dp->visual, &dp->visual32 };
    int vdepths[2] = { 24, 32 };
    XVisualInfo *__bidi_indexable out = calloc(2, sizeof *out);
    if (!out) { *nitems = 0; return NULL; }
    int n = 0;
    for (int i = 0; i < 2; i++) {
        Visual *v = vs[i];
        if (vinfo_mask != 0 && !visual_matches(vinfo_mask, vinfo, v, vdepths[i]))
            continue;
        out[n].visual = v;
        out[n].visualid = v->visualid;
        out[n].screen = 0;
        out[n].depth = vdepths[i];
        out[n].class = v->class;
        out[n].red_mask = v->red_mask;
        out[n].green_mask = v->green_mask;
        out[n].blue_mask = v->blue_mask;
        out[n].colormap_size = 256;
        out[n].bits_per_rgb = 8;
        n++;
    }
    if (!n) { free(out); out = NULL; }
    *nitems = n;
    return out;
 }

Status XMatchVisualInfo(Display *d, int screen, int depth, int class,
                        XVisualInfo *vinfo)
{ 
    (void)screen;
    if (class != TrueColor) return 0;     /* 0 is StaticGray, not "any" */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Visual *__single v;
    if (depth == 24) v = &dp->visual;
    else if (depth == 32) v = &dp->visual32;
    else return 0;
    memset(vinfo, 0, sizeof *vinfo);
    vinfo->visual = v;
    vinfo->visualid = v->visualid;
    vinfo->depth = depth;
    vinfo->class = TrueColor;
    vinfo->red_mask = v->red_mask;
    vinfo->green_mask = v->green_mask;
    vinfo->blue_mask = v->blue_mask;
    vinfo->bits_per_rgb = 8;
    vinfo->colormap_size = 256;
    return 1;
 }

int *_Nullable XListDepths(Display *d, int scr, int *count)
{
    (void)d; (void)scr;
    static const int depths[] = { 24, 1, 4, 8, 15, 16, 32 };
    size_t n = sizeof depths / sizeof depths[0];
    int *__bidi_indexable a = malloc(n * sizeof(int));
    if (!a) { if (count) *count = 0; return NULL; }
    for (size_t i = 0; i < n; i++) a[i] = depths[i];
    if (count) *count = (int)n;
    return a;
 }

XPixmapFormatValues *_Nullable XListPixmapFormats(Display *d, int *count)
{
    (void)d;
    static const XPixmapFormatValues formats[] = {
        { 1, 1, 32 }, { 4, 8, 32 }, { 8, 8, 32 }, { 15, 16, 32 },
        { 16, 16, 32 }, { 24, 32, 32 }, { 32, 32, 32 }
    };
    size_t n = sizeof formats / sizeof formats[0];
    XPixmapFormatValues *__bidi_indexable a =
        malloc(n * sizeof(XPixmapFormatValues));
    if (!a) { if (count) *count = 0; return NULL; }
    for (size_t i = 0; i < n; i++) a[i] = formats[i];
    if (count) *count = (int)n;
    return a;
 }
