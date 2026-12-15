/* color.c — visuals, colormaps and colour allocation. */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <pthread.h>

/* ------------------------------------------------------------- colormaps */

Colormap XCreateColormap(Display *d, Window w, Visual *visual, int alloc)
{__unsafe { 
    (void)w; (void)alloc;
    MwColormap *__single cm = ((MwColormap *__single)(calloc(1, sizeof *cm)));
    if (!cm) return None;
    cm->id = mw_alloc_id(d);
    cm->screen = MWSCR(d);
    cm->visual = visual ? visual : &MWD(d)->visual;
    mw_register(d, cm->id, MW_OBJ_COLORMAP, cm);
    return cm->id;
 }}

int XFreeColormap(Display *d, Colormap cmap)
{__unsafe { 
    MwColormap *__single cm = ((MwColormap *__single)(mw_colormap(d, cmap)));
    if (cm) { mw_unregister(d, cmap); free(cm); }
    return 1;
 }}

Colormap XCopyColormapAndFree(Display *d, Colormap cmap)
{__unsafe { 
    MwColormap *__single cm = ((MwColormap *__single)(mw_colormap(d, cmap)));
    return XCreateColormap(d, MWSCR(d)->root,
                           cm ? cm->visual : &MWD(d)->visual, AllocNone);
 }}

int XInstallColormap(Display *d, Colormap cmap) {__unsafe {  (void)d; (void)cmap; return 1;  }}
int XUninstallColormap(Display *d, Colormap cmap) {__unsafe {  (void)d; (void)cmap; return 1;  }}

Colormap *XListInstalledColormaps(Display *d, Window w, int *nret)
{__unsafe { 
    (void)w;
    Colormap *__single cmaps = ((Colormap *__single)(malloc(sizeof(Colormap))));
    if (!cmaps) { if (nret) *nret = 0; return NULL; }
    ((Colormap *__unsafe_indexable)(cmaps))[0] = MWSCR(d)->cmap;
    if (nret) *nret = 1;
    return cmaps;
 }}

/* ---------------------------------------------------------------- colours */

static unsigned short c8to16(unsigned int v) {__unsafe {  return (unsigned short)(v * 257);  }}

int XQueryColor(Display *d, Colormap cmap, XColor *def)
{__unsafe { 
    (void)d; (void)cmap;
    unsigned long px = def->pixel;
    def->red   = c8to16((px >> 16) & 0xff);
    def->green = c8to16((px >>  8) & 0xff);
    def->blue  = c8to16(px & 0xff);
    def->flags = DoRed | DoGreen | DoBlue;
    return 1;
 }}

int XQueryColors(Display *d, Colormap cmap, XColor *defs, int ncolors)
{__unsafe { 
    for (int i = 0; i < ncolors; i++) XQueryColor(d, cmap, ((XColor *)mw_forge(&((XColor *__unsafe_indexable)(defs))[i])));
    return 1;
 }}

int XStoreColor(Display *d, Colormap cmap, XColor *c) {__unsafe {  (void)d; (void)cmap; (void)c; return 1;  }}
int XStoreColors(Display *d, Colormap cmap, XColor *c, int n) {__unsafe {  (void)d; (void)cmap; (void)c; (void)n; return 1;  }}

int XAllocColor(Display *d, Colormap cmap, XColor *def)
{__unsafe { 
    (void)d; (void)cmap;
    def->pixel = ((unsigned long)(def->red   >> 8) << 16)
               | ((unsigned long)(def->green >> 8) <<  8)
               | ((unsigned long)(def->blue  >> 8));
    def->flags = DoRed | DoGreen | DoBlue;
    return 1;
 }}

int XAllocColorCells(Display *d, Colormap cmap, Bool contig,
                     unsigned long *planes, unsigned int nplanes,
                     unsigned long *pixels, unsigned int ncolors)
{__unsafe { 
    /* The only visuals are TrueColor, whose colormaps are read-only: a real
     * server fails this, and clients fall back to XAllocColor.  Claiming
     * success handed out pixels 0, 1, 2 ... that XStoreColor cannot change,
     * so everything came out black. */
    (void)d; (void)cmap; (void)contig; (void)planes; (void)nplanes;
    (void)pixels; (void)ncolors;
    return 0;
 }}

int XFreeColors(Display *d, Colormap cmap, unsigned long *pixels,
                int npixels, unsigned long planes)
{__unsafe {  (void)d; (void)cmap; (void)pixels; (void)npixels; (void)planes; return 1;  }}

/* ----------------------------------------------------------- rgb.txt names */

typedef struct { char *_Unchecked _Nullable name; unsigned char r, g, b; } NamedColor;
static NamedColor *_Nullable g_named;
static int g_nnamed;

/* The standard X11 colour database (rgb.txt), embedded at build time because
 * it is not installed on all systems. */
static const struct { const char *_Unchecked _Nullable n; int r, g, b; } rgb_table[] = {
#include "rgb_table.h"
};

static pthread_once_t rgb_once = PTHREAD_ONCE_INIT;

static void load_rgb_once(void)
{__unsafe { 
    const char *paths[] = { "/usr/share/X11/rgb.txt", "/etc/X11/rgb.txt", NULL };
    FILE *__single f = ((FILE *__single)(NULL));
    for (int i = 0; ((const char * *__unsafe_indexable)(paths))[i]; i++) { f = fopen(((const char * *__unsafe_indexable)(paths))[i], "r"); if (f) break; }
    if (!f) { g_nnamed = -1; return; }
    char line[256];
    int cap = 1024;
    g_named = calloc(cap, sizeof(NamedColor));
    if (!g_named) { fclose(f); g_nnamed = -1; return; }
    while (fgets(line, sizeof line, f)) {
        if (((char *__unsafe_indexable)(line))[0] == '!' || ((char *__unsafe_indexable)(line))[0] == '#') continue;
        int r, g, b;
        char name[200];
        if (sscanf(line, "%d %d %d %199[^\n]", &r, &g, &b, name) == 4) {
            char *__single p = mw_cstr(name);
            while (*p == ' ' || *p == '\t') ({ char * __mw_old = (p); (p) = ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            if (g_nnamed >= cap) break;
            ((NamedColor *__unsafe_indexable)(g_named))[g_nnamed].name = mw_strdup(p);
            ((NamedColor *__unsafe_indexable)(g_named))[g_nnamed].r = (unsigned char)r;
            ((NamedColor *__unsafe_indexable)(g_named))[g_nnamed].g = (unsigned char)g;
            ((NamedColor *__unsafe_indexable)(g_named))[g_nnamed].b = (unsigned char)b;
            g_nnamed++;
        }
    }
    fclose(f);
 }}

static void load_rgb(void)
{__unsafe { 
    pthread_once(&rgb_once, load_rgb_once);
 }}

static int lookup_named(const char *spec, int *r, int *g, int *b)
{__unsafe { 
    static const struct { const char *_Unchecked _Nullable n; int r, g, b; } builtin[] = {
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
    for (int i = 0; i < g_nnamed; i++)
        if (strcasecmp(((NamedColor *__unsafe_indexable)(g_named))[i].name, spec) == 0) {
            *r = ((NamedColor *__unsafe_indexable)(g_named))[i].r; *g = ((NamedColor *__unsafe_indexable)(g_named))[i].g; *b = ((NamedColor *__unsafe_indexable)(g_named))[i].b;
            return 1;
        }
    return 0;
 }}

static int hexval(int c)
{__unsafe { 
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
 }}

static int parse_rgb_spec(const char *spec, unsigned short out[3])
{__unsafe { 
    const char *p = ((const char *)mw_forge((( (const char *__unsafe_indexable)(spec)) + (4))));   /* past "rgb:" */
    for (int i = 0; i < 3; i++) {
        while (*p == ' ' || *p == '\t') ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        unsigned long v = 0;
        int n = 0;
        while (isxdigit((unsigned char)*p) && n < 5) {
            v = v * 16 + (unsigned)hexval((unsigned char)*p);
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; }); n++;
        }
        if (n < 1 || n > 4) return 0;
        /* rgb: components are scaled to 16 bits (rgb:f/0/0 is full red),
         * unlike the legacy # form, which is left-justified. */
        ((unsigned short *__unsafe_indexable)(out))[i] = (unsigned short)((v * 0xffffu) / ((1u << (4 * n)) - 1));
        if (i < 2) {
            while (*p == ' ' || *p == '\t') ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
            if (*p != '/') return 0;
            ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        }
    }
    return 1;
 }}

static int parse_rgbi_spec(const char *spec, unsigned short out[3])
{__unsafe { 
    const char *p = ((const char *)mw_forge((( (const char *__unsafe_indexable)(spec)) + (5))));   /* past "rgbi:" */
    float f[3];
    for (int i = 0; i < 3; i++) {
        char *__single end = mw_cstr(NULL);
        ((float *__unsafe_indexable)(f))[i] = strtof(p, &end);
        if (end == p) return 0;
        p = end;
        if (i < 2) { if (*p != '/') return 0; ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; }); }
    }
    for (int i = 0; i < 3; i++) {
        if (((float *__unsafe_indexable)(f))[i] < 0) ((float *__unsafe_indexable)(f))[i] = 0;
        if (((float *__unsafe_indexable)(f))[i] > 1) ((float *__unsafe_indexable)(f))[i] = 1;
        ((unsigned short *__unsafe_indexable)(out))[i] = (unsigned short)(((float *__unsafe_indexable)(f))[i] * 65535.0f + 0.5f);
    }
    return 1;
 }}

int XParseColor(Display *d, Colormap cmap, _Xconst char *spec, XColor *def)
{__unsafe { 
    (void)d; (void)cmap;
    if (!spec) return 0;
    int r = 0, g = 0, b = 0;
    if (((const char *__unsafe_indexable)(spec))[0] == '#') {
        int n = (int)strlen(((const char *)mw_forge((( (const char *__unsafe_indexable)(spec)) + (1)))));
        if (n % 3) return 0;
        int per = n / 3;
        if (per < 1 || per > 4) return 0;
        unsigned v[3] = {0,0,0};
        for (int i = 0; i < n; i++) {
            int h = hexval(((const char *__unsafe_indexable)(spec))[1 + i]);
            if (h < 0) return 0;
            ((unsigned int *__unsafe_indexable)(v))[i / per] = (((unsigned int *__unsafe_indexable)(v))[i / per] << 4) | (unsigned)h;
        }
        /* libX11 left-justifies each component: "#f00" is red 0xf000,
         * "#ff0000" 0xff00. */
        int shift = 16 - 4 * per;
        def->red = (unsigned short)(((unsigned int *__unsafe_indexable)(v))[0] << shift);
        def->green = (unsigned short)(((unsigned int *__unsafe_indexable)(v))[1] << shift);
        def->blue = (unsigned short)(((unsigned int *__unsafe_indexable)(v))[2] << shift);
        def->flags = DoRed | DoGreen | DoBlue;
        return 1;
    }
    if (strncasecmp(spec, "rgb:", 4) == 0) {
        unsigned short v[3];
        if (parse_rgb_spec(spec, v)) {
            def->red = ((unsigned short *__unsafe_indexable)(v))[0]; def->green = ((unsigned short *__unsafe_indexable)(v))[1]; def->blue = ((unsigned short *__unsafe_indexable)(v))[2];
            def->flags = DoRed | DoGreen | DoBlue;
            return 1;
        }
    }
    if (strncasecmp(spec, "rgbi:", 5) == 0) {
        unsigned short v[3];
        if (parse_rgbi_spec(spec, v)) {
            def->red = ((unsigned short *__unsafe_indexable)(v))[0]; def->green = ((unsigned short *__unsafe_indexable)(v))[1]; def->blue = ((unsigned short *__unsafe_indexable)(v))[2];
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
 }}

int XLookupColor(Display *d, Colormap cmap, _Xconst char *spec, XColor *exact,
                 XColor *screen)
{__unsafe { 
    if (!XParseColor(d, cmap, spec, exact)) return 0;
    *screen = *exact;
    screen->pixel = ((unsigned long)(exact->red >> 8) << 16)
                  | ((unsigned long)(exact->green >> 8) << 8)
                  | (unsigned long)(exact->blue >> 8);
    return 1;
 }}

int XAllocNamedColor(Display *d, Colormap cmap, _Xconst char *spec,
                     XColor *screen, XColor *exact)
{__unsafe { 
    if (!XLookupColor(d, cmap, spec, exact, screen)) return 0;
    exact->pixel = screen->pixel;         /* libX11 sets it in both */
    return 1;
 }}

/* --------------------------------------------------------------- visuals */

XVisualInfo *XGetVisualInfo(Display *d, long vinfo_mask, XVisualInfo *vinfo,
                            int *nitems)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Visual *vs[2] = { &dp->visual, &dp->visual32 };
    int vdepths[2] = { 24, 32 };
    XVisualInfo *__single out = ((XVisualInfo *__single)(calloc(2, sizeof *out)));
    if (!out) { *nitems = 0; return NULL; }
    int n = 0;
    for (int i = 0; i < 2; i++) {
        Visual *v = ((Visual * *__unsafe_indexable)(vs))[i];
        if ((vinfo_mask & VisualIDMask) && vinfo->visualid != v->visualid)
            continue;
        if ((vinfo_mask & VisualScreenMask) && vinfo->screen != 0)
            continue;
        if ((vinfo_mask & VisualDepthMask) && vinfo->depth != ((int *__unsafe_indexable)(vdepths))[i])
            continue;
        if ((vinfo_mask & VisualClassMask) && vinfo->class != v->class)
            continue;
        if ((vinfo_mask & VisualRedMaskMask) && vinfo->red_mask != v->red_mask)
            continue;
        if ((vinfo_mask & VisualGreenMaskMask) && vinfo->green_mask != v->green_mask)
            continue;
        if ((vinfo_mask & VisualBlueMaskMask) && vinfo->blue_mask != v->blue_mask)
            continue;
        if ((vinfo_mask & VisualColormapSizeMask) && vinfo->colormap_size != 256)
            continue;
        if ((vinfo_mask & VisualBitsPerRGBMask) && vinfo->bits_per_rgb != 8)
            continue;
        ((XVisualInfo *__unsafe_indexable)(out))[n].visual = v;
        ((XVisualInfo *__unsafe_indexable)(out))[n].visualid = v->visualid;
        ((XVisualInfo *__unsafe_indexable)(out))[n].screen = 0;
        ((XVisualInfo *__unsafe_indexable)(out))[n].depth = ((int *__unsafe_indexable)(vdepths))[i];
        ((XVisualInfo *__unsafe_indexable)(out))[n].class = v->class;
        ((XVisualInfo *__unsafe_indexable)(out))[n].red_mask = v->red_mask;
        ((XVisualInfo *__unsafe_indexable)(out))[n].green_mask = v->green_mask;
        ((XVisualInfo *__unsafe_indexable)(out))[n].blue_mask = v->blue_mask;
        ((XVisualInfo *__unsafe_indexable)(out))[n].colormap_size = 256;
        ((XVisualInfo *__unsafe_indexable)(out))[n].bits_per_rgb = 8;
        n++;
    }
    if (!n) { free(out); out = NULL; }
    *nitems = n;
    return out;
 }}

Status XMatchVisualInfo(Display *d, int screen, int depth, int class,
                        XVisualInfo *vinfo)
{__unsafe { 
    (void)screen;
    if (class != TrueColor) return 0;     /* 0 is StaticGray, not "any" */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    Visual *__single v;
    if (depth == 24) v = &dp->visual;
    else if (depth == 32) v = &dp->visual32;
    else return 0;
    mw_memset(vinfo, 0, sizeof *vinfo);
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
 }}

int *XListDepths(Display *d, int scr, int *count)
{__unsafe { 
    (void)d; (void)scr;
    int *__single a = ((int *__single)(malloc(2 * sizeof(int))));
    if (!a) { *count = 0; return NULL; }
    ((int *__unsafe_indexable)(a))[0] = 24; ((int *__unsafe_indexable)(a))[1] = 32; *count = 2;
    return a;
 }}

XPixmapFormatValues *XListPixmapFormats(Display *d, int *count)
{__unsafe { 
    (void)d;
    XPixmapFormatValues *__single a = ((XPixmapFormatValues *__single)(malloc(2 * sizeof(XPixmapFormatValues))));
    if (!a) { *count = 0; return NULL; }
    ((XPixmapFormatValues *__unsafe_indexable)(a))[0].depth = 24; ((XPixmapFormatValues *__unsafe_indexable)(a))[0].bits_per_pixel = 32; ((XPixmapFormatValues *__unsafe_indexable)(a))[0].scanline_pad = 32;
    ((XPixmapFormatValues *__unsafe_indexable)(a))[1].depth = 32; ((XPixmapFormatValues *__unsafe_indexable)(a))[1].bits_per_pixel = 32; ((XPixmapFormatValues *__unsafe_indexable)(a))[1].scanline_pad = 32;
    *count = 2;
    return a;
 }}
