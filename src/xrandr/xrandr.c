/* xrandr.c — a single-output XRandR facade over wl_output. */
#pragma GCC visibility push(default)
#include "mw_safe.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#pragma GCC visibility pop

#include "mw_ext.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Xwayland advertises all four rotations and both reflections on its
 * Wayland output CRTC; keep the legacy and RandR 1.2 views in sync. */
#define MW_RR_ROTATIONS \
    (RR_Rotate_0 | RR_Rotate_90 | RR_Rotate_180 | RR_Rotate_270 | \
     RR_Reflect_X | RR_Reflect_Y)


Bool XRRQueryExtension(Display *d, int *event_base, int *error_base)
{
    (void)d;
    if (event_base) *event_base = 90;
    if (error_base) *error_base = 90;
    return True;
}

Status XRRQueryVersion(Display *d, int *major, int *minor)
{
    (void)d;
    if (major) *major = 1;
    if (minor) *minor = 4;
    return 1;
}

static short screen_rate(Display *d)
{
    int mhz = 60000;
    mw_output_metrics(d, NULL, NULL, NULL, NULL, &mhz, NULL, NULL);
    return (short)((mhz + 500) / 1000);
}

static void fill_mode(Display *d, XRRModeInfo *m)
{
    int w = 0, h = 0, mhz = 60000;
    char *__single _Nullable name_buf = NULL;
    size_t name_sz = 0;
    mw_output_metrics(d, &w, &h, NULL, NULL, &mhz, &name_buf, &name_sz);
    *m = (XRRModeInfo){0};
    m->id = 1;
    m->width = (unsigned)w;
    m->height = (unsigned)h;
    /* Clients derive the refresh rate as dotClock / (hTotal * vTotal). */
    m->dotClock = (unsigned long)m->width * m->height * (unsigned long)mhz / 1000;
    m->hSyncStart = m->width;
    m->hSyncEnd = m->width;
    m->hTotal = m->width;
    m->vSyncStart = m->height;
    m->vSyncEnd = m->height;
    m->vTotal = m->height;
    /* libXrandr always supplies a NUL-terminated name ("1920x1080");
     * clients print and compare it.  It lives with the display. */
    if (!name_buf || name_sz == 0) return;
    int nl = snprintf(name_buf, name_sz, "%ux%u", m->width, m->height);
    if (nl < 0) return;
    m->name = name_buf;
    m->nameLength = (unsigned)nl;
    m->modeFlags = RR_HSyncPositive | RR_VSyncPositive;
}

XRRScreenResources * _Nullable XRRGetScreenResources(Display *d, Window w)
{
    (void)w;
    XRRScreenResources *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    RRCrtc *crtcs = malloc(sizeof(RRCrtc));
    RROutput *outputs = malloc(sizeof(RROutput));
    XRRModeInfo *modes = malloc(sizeof(XRRModeInfo));
    if (!crtcs || !outputs || !modes) {
        free(crtcs); free(outputs); free(modes);
        XRRFreeScreenResources(r);
        return NULL;
    }
    crtcs[0] = 2, outputs[0] = 3;
    fill_mode(d, &modes[0]);
    r->timestamp = mw_now();
    r->configTimestamp = r->timestamp;
    r->ncrtc = 1;
    r->crtcs = crtcs;
    r->noutput = 1;
    r->outputs = outputs;
    r->nmode = 1;
    r->modes = modes;
    return r;
}

XRRScreenResources * _Nullable XRRGetScreenResourcesCurrent(Display *d, Window w)
{ return XRRGetScreenResources(d, w); }

void XRRFreeScreenResources(XRRScreenResources *r)
{
    if (!r) return;
    free(r->crtcs); free(r->outputs); free(r->modes);
    free(r);
}

struct XrrModeBlock {
    XRRModeInfo m;
    size_t name_cap;
    char name[] __counted_by(name_cap);
};

XRRModeInfo * _Nullable XRRAllocModeInfo(const char *name, int nameLength)
{
    if (nameLength < 0) return NULL;
    size_t name_sz = (size_t)nameLength + 1;
    struct XrrModeBlock *__bidi_indexable block =
        calloc(1, sizeof *block + name_sz);
    if (!block) return NULL;
    block->name_cap = name_sz;
    block->m.name = block->name;
    block->m.nameLength = (unsigned)nameLength;
    if (name && nameLength) {
        const char *__bidi_indexable nv = __null_terminated_to_indexable(name);
        for (int i = 0; i < nameLength; i++)
            block->name[i] = nv[i];
    }
    return &block->m;
}

void XRRFreeModeInfo(XRRModeInfo *m) { free(m); }

XRROutputInfo * _Nullable XRRGetOutputInfo(Display *d, XRRScreenResources *res, RROutput out)
{
    (void)res;
    XRROutputInfo *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    char *name = mw_abi_str(mw_strdup("WAYLAND-1"));
    RRCrtc *crtcs = malloc(sizeof(RRCrtc));
    RRMode *modes = malloc(sizeof(RRMode));
    if (!name || !crtcs || !modes) {
        free(name); free(crtcs); free(modes);
        XRRFreeOutputInfo(o);
        return NULL;
    }
    crtcs[0] = 2, modes[0] = 1;
    o->name = name;
    o->crtcs = crtcs;
    o->modes = modes;
    o->timestamp = mw_now();
    o->crtc = out == 3 ? 2 : 0;
    o->nameLen = (int)(sizeof("WAYLAND-1") - 1);
    int mm_w = 0, mm_h = 0;
    mw_output_metrics(d, NULL, NULL, &mm_w, &mm_h, NULL, NULL, NULL);
    o->mm_width  = (unsigned)mm_w;
    o->mm_height = (unsigned)mm_h;
    o->connection = RR_Connected;
    o->subpixel_order = SubPixelUnknown;
    o->ncrtc = 1;
    o->nclone = 0;
    o->nmode = 1;
    o->npreferred = 1;
    return o;
}

void XRRFreeOutputInfo(XRROutputInfo *o)
{
    if (!o) return;
    free(o->name); free(o->crtcs); free(o->clones); free(o->modes);
    free(o);
}

XRRCrtcInfo * _Nullable XRRGetCrtcInfo(Display *d, XRRScreenResources *res, RRCrtc crtc)
{
    (void)res; (void)crtc;
    XRRCrtcInfo *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    RROutput *outputs = malloc(sizeof(RROutput));
    RROutput *possible = malloc(sizeof(RROutput));
    if (!outputs || !possible) {
        free(outputs); free(possible); free(c);
        return NULL;
    }
    outputs[0] = 3, possible[0] = 3;
    int ow = 0, oh = 0;
    mw_output_metrics(d, &ow, &oh, NULL, NULL, NULL, NULL, NULL);
    c->timestamp = mw_now();
    c->x = 0; c->y = 0;
    c->width = (unsigned)ow;
    c->height = (unsigned)oh;
    c->mode = 1;
    c->rotation = RR_Rotate_0;
    c->noutput = 1;
    c->outputs = outputs;
    c->rotations = MW_RR_ROTATIONS;
    c->npossible = 1;
    c->possible = possible;
    return c;
}

void XRRFreeCrtcInfo(XRRCrtcInfo *c)
{
    if (!c) return;
    free(c->outputs); free(c->possible);
    free(c);
}

RROutput XRRGetOutputPrimary(Display *d, Window w)
{ (void)d; (void)w; return 3; }

void XRRSelectInput(Display *d, Window w, int mask) { (void)d; (void)w; (void)mask; }

Bool XRRUpdateConfiguration(XEvent *event) { (void)event; return True; }

int XRRRootToScreen(Display *d, Window root)
{
    (void)d; (void)root;
    return 0;
}

Status XRRGetScreenSizeRange(Display *d, Window w, int *minWidth, int *minHeight,
                             int *maxWidth, int *maxHeight)
{
    (void)w;
    int ow = 0, oh = 0;
    mw_output_metrics(d, &ow, &oh, NULL, NULL, NULL, NULL, NULL);
    *minWidth = *minHeight = 1;
    *maxWidth = ow;
    *maxHeight = oh;
    return 1;
}

void XRRSetScreenSize(Display *d, Window w, int width, int height,
                      int mmWidth, int mmHeight)
{
    (void)w; (void)mmWidth; (void)mmHeight;
    mw_output_set_size(d, width, height);
}

/* RandR 1.5 monitors.  We advertise 1.4, so GDK takes the 1.3 path
 * (XRRGetOutputInfo); these exist so a program that links libXrandr finds the
 * symbols, and so advertising 1.5 later is a one-line change. */
XRRMonitorInfo * _Nullable XRRGetMonitors(Display *d, Window w, Bool get_active,
                               int *nmonitors)
{

    (void)w; (void)get_active;
    int ow = 0, oh = 0, mm_w = 0, mm_h = 0;
    mw_output_metrics(d, &ow, &oh, &mm_w, &mm_h, NULL, NULL, NULL);
    XRRMonitorInfo *__single m = ((XRRMonitorInfo *__single)(XRRAllocateMonitor(d, 1)));
    if (!m) { if (nmonitors) *nmonitors = 0; return NULL; }
    m->name = None;
    m->primary = True;
    m->automatic = False;
    m->x = 0;
    m->y = 0;
    m->width   = ow;
    m->height  = oh;
    m->mwidth  = mm_w;
    m->mheight = mm_h;
    m->outputs[0] = 3;
    if (nmonitors) *nmonitors = 1;
    return m;
 }

/* As in Xorg, a monitor and its outputs are one allocation, so either
 * XRRFreeMonitors or XFree releases it. */
struct XrrMonitorBlock {
    XRRMonitorInfo m;
    size_t nout;
    RROutput outputs[] __counted_by(nout);
};

XRRMonitorInfo * _Nullable XRRAllocateMonitor(Display *dpy, int noutput)
{
    (void)dpy;
    if (noutput < 0) return NULL;
    if ((size_t)noutput > (SIZE_MAX - sizeof(struct XrrMonitorBlock)) / sizeof(RROutput))
        return NULL;
    struct XrrMonitorBlock *__bidi_indexable block =
        calloc(1, sizeof *block + (size_t)noutput * sizeof(RROutput));
    if (!block) return NULL;
    block->nout = (size_t)noutput;
    block->m.outputs = block->outputs;
    block->m.noutput = noutput;
    return &block->m;
}

void XRRFreeMonitors(XRRMonitorInfo *monitors) { free(monitors); }

void XRRSetMonitor(Display *dpy, Window window, XRRMonitorInfo *monitor)
{ (void)dpy; (void)window; (void)monitor; }

void XRRDeleteMonitor(Display *dpy, Window window, Atom name)
{ (void)dpy; (void)window; (void)name; }

/* The remaining RandR entry points a GTK2 application may link.  There is one
 * output whose configuration the compositor owns, so gamma and mode-setting
 * requests are accepted and not carried, and output properties report "not
 * found".  They exist so nothing fails to resolve at load time. */

XRRCrtcGamma * _Nullable XRRAllocGamma(int size)
{
    XRRCrtcGamma *__single g = ((XRRCrtcGamma *__single)(malloc(sizeof *g)));
    if (!g) return NULL;
    unsigned short *red = calloc((size_t)size, sizeof(unsigned short));
    unsigned short *green = calloc((size_t)size, sizeof(unsigned short));
    unsigned short *blue = calloc((size_t)size, sizeof(unsigned short));
    if (!red || !green || !blue) {
        free(red); free(green); free(blue); free(g);
        return NULL;
    }
    *g = (XRRCrtcGamma){ .size = size, .red = red,
                         .green = green, .blue = blue };
    return g;
}

void XRRFreeGamma(XRRCrtcGamma *gamma)
{
    if (!gamma) return;
    free(gamma->red);
    free(gamma->green);
    free(gamma->blue);
    free(gamma);
}

/* No gamma correction is visible to a Wayland client: report the identity
 * ramp.  Setting a ramp is not possible and is ignored. */
#define GAMMA_SIZE 256

int XRRGetCrtcGammaSize(Display *d, RRCrtc crtc) { (void)d; (void)crtc; return GAMMA_SIZE; }
XRRCrtcGamma *_Nullable XRRGetCrtcGamma(Display *d, RRCrtc crtc)
{
    (void)d; (void)crtc;
    XRRCrtcGamma *g = malloc(sizeof *g);
    if (!g) return NULL;
    unsigned short *red = calloc(GAMMA_SIZE, sizeof *red);
    unsigned short *green = calloc(GAMMA_SIZE, sizeof *green);
    unsigned short *blue = calloc(GAMMA_SIZE, sizeof *blue);
    if (!red || !green || !blue) {
        free(red); free(green); free(blue); free(g);
        return NULL;
    }
    for (int i = 0; i < GAMMA_SIZE; i++) {
        unsigned short v = (unsigned short)(i * 65535 / (GAMMA_SIZE - 1));
        red[i] = v;
        green[i] = v;
        blue[i] = v;
    }
    *g = (XRRCrtcGamma){ .size = GAMMA_SIZE, .red = red,
                         .green = green, .blue = blue };
    return g;
}
void XRRSetCrtcGamma(Display *d, RRCrtc crtc, XRRCrtcGamma *gamma)
{ (void)d; (void)crtc; (void)gamma; }

int XRRGetOutputProperty(Display *dpy, RROutput output, Atom property,
                         long offset, long length, Bool delete, Bool pending,
                         Atom req_type, Atom *actual_type, int *actual_format,
                         unsigned long *nitems, unsigned long *bytes_after,
                         unsigned char *_Nullable *prop)
{
    (void)output; (void)delete; (void)pending; (void)req_type;
    Atom emu = XInternAtom(dpy, "RANDR Emulation", False);
    Atom nd = XInternAtom(dpy, "non-desktop", False);
    if (actual_type)   *actual_type = None;
    if (actual_format) *actual_format = 0;
    if (nitems)        *nitems = 0;
    if (bytes_after)   *bytes_after = 0;
    if (prop)          *prop = NULL;
    if (property != emu && property != nd) return BadName;
    if (offset < 0) return BadValue;
    if (length <= 0) return Success;
    if (offset > 0) {
        if (actual_type)   *actual_type = XA_INTEGER;
        if (actual_format) *actual_format = 32;
        return Success;
    }
    long *__bidi_indexable value = calloc(1, sizeof(long));
    if (!value) return BadAlloc;
    value[0] = property == emu ? 1 : 0;
    if (actual_type)   *actual_type = XA_INTEGER;
    if (actual_format) *actual_format = 32;
    if (nitems)        *nitems = 1;
    if (prop)          *prop = (unsigned char *)value;
    else free(value);
    return Success;
}

Status XRRSetCrtcConfig(Display *dpy, XRRScreenResources *res, RRCrtc crtc,
                        Time timestamp, int x, int y, RRMode mode,
                        Rotation rotation, RROutput *outputs, int noutputs)
{
    (void)dpy; (void)res; (void)crtc; (void)timestamp; (void)x; (void)y;
    (void)mode; (void)rotation; (void)outputs; (void)noutputs;
    return Success;
}

void XRRSetOutputPrimary(Display *dpy, Window window, RROutput output)
{ (void)dpy; (void)window; (void)output; }

/* RandR 1.4 providers.  The compositor owns the single output, so there is no
 * display-provider indirection to report: hand back an empty provider list.
 * Firefox's GL probe reads nproviders and skips the provider lookup at zero. */
XRRProviderResources * _Nullable XRRGetProviderResources(Display *d, Window w)
{
    (void)d; (void)w;
    XRRProviderResources *__single r = ((XRRProviderResources *__single)(calloc(1, sizeof *r)));
    if (!r) return NULL;
    r->timestamp = mw_now();
    r->nproviders = 0;
    r->providers = NULL;
    return r;
}

void XRRFreeProviderResources(XRRProviderResources *r)
{
    if (!r) return;
    free(r->providers);
    free(r);
}

XRRProviderInfo * _Nullable XRRGetProviderInfo(Display *d, XRRScreenResources *res,
                                    RRProvider provider)
{
    (void)d; (void)res; (void)provider;
    return NULL;
}

void XRRFreeProviderInfo(XRRProviderInfo *info)
{
    if (!info) return;
    free(info->crtcs);
    free(info->outputs);
    free(info->name);
    free(info->associated_providers);
    free(info->associated_capability);
    free(info);
}

int XRRSetProviderOutputSource(Display *dpy, XID provider, XID source_provider)
{ (void)dpy; (void)provider; (void)source_provider; return BadValue; }

int XRRSetProviderOffloadSink(Display *dpy, XID provider, XID sink_provider)
{ (void)dpy; (void)provider; (void)sink_provider; return BadValue; }

/* Output and provider properties: there are none, and the compositor owns the
 * output, so changes are dropped and queries find nothing. */
Atom * _Nullable XRRListOutputProperties(Display *dpy, RROutput output, int *nprop)
{
    (void)output;
    if (nprop) *nprop = 0;
    Atom *__bidi_indexable list = malloc(2 * sizeof(Atom));
    if (!list) return NULL;
    list[0] = XInternAtom(dpy, "RANDR Emulation", False);
    list[1] = XInternAtom(dpy, "non-desktop", False);
    if (nprop) *nprop = 2;
    return list;
}

XRRPropertyInfo * _Nullable XRRQueryOutputProperty(Display *dpy, RROutput output, Atom property)
{
    (void)output;
    Atom emu = XInternAtom(dpy, "RANDR Emulation", False);
    Atom nd = XInternAtom(dpy, "non-desktop", False);
    if (property != emu && property != nd) return NULL;
    struct RrPropertyBlock {
        XRRPropertyInfo info;
        long values[2];
    };
    struct RrPropertyBlock *__single block =
        ((struct RrPropertyBlock *__single)(calloc(1, sizeof *block)));
    if (!block) return NULL;
    if (property == nd) {
        block->values[0] = 0;
        block->values[1] = 1;
        block->info.num_values = 2;
        block->info.values = block->values;
    }
    return &block->info;
 }

void XRRConfigureOutputProperty(Display *dpy, RROutput output, Atom property,
                                Bool pending, Bool range, int num_values,
                                long *values)
{
    (void)dpy; (void)output; (void)property; (void)pending; (void)range;
    (void)num_values; (void)values;
}

void XRRChangeOutputProperty(Display *dpy, RROutput output, Atom property,
                             Atom type, int format, int mode,
                             _Xconst unsigned char *data, int nelements)
{
    (void)dpy; (void)output; (void)property; (void)type; (void)format;
    (void)mode; (void)data; (void)nelements;
}

void XRRDeleteOutputProperty(Display *dpy, RROutput output, Atom property)
{ (void)dpy; (void)output; (void)property; }

Atom * _Nullable XRRListProviderProperties(Display *dpy, RRProvider provider, int *nprop)
{
    (void)dpy; (void)provider;
    if (nprop) *nprop = 0;
    return NULL;
}

XRRPropertyInfo * _Nullable XRRQueryProviderProperty(Display *dpy, RRProvider provider,
                                          Atom property)
{ (void)dpy; (void)provider; (void)property; return NULL; }

void XRRConfigureProviderProperty(Display *dpy, RRProvider provider,
                                  Atom property, Bool pending, Bool range,
                                  int num_values, long *values)
{
    (void)dpy; (void)provider; (void)property; (void)pending; (void)range;
    (void)num_values; (void)values;
}

void XRRChangeProviderProperty(Display *dpy, RRProvider provider,
                               Atom property, Atom type, int format, int mode,
                               _Xconst unsigned char *data, int nelements)
{
    (void)dpy; (void)provider; (void)property; (void)type; (void)format;
    (void)mode; (void)data; (void)nelements;
}

void XRRDeleteProviderProperty(Display *dpy, RRProvider provider, Atom property)
{ (void)dpy; (void)provider; (void)property; }

int XRRGetProviderProperty(Display *dpy, RRProvider provider, Atom property,
                           long offset, long length, Bool _delete, Bool pending,
                           Atom req_type, Atom *actual_type, int *actual_format,
                           unsigned long *nitems, unsigned long *bytes_after,
                           unsigned char **prop)
{
    return XRRGetOutputProperty(dpy, provider, property, offset, length,
                                _delete, pending, req_type, actual_type,
                                actual_format, nitems, bytes_after, prop);
}

/* User-defined modes cannot be added to a Wayland output. */
RRMode XRRCreateMode(Display *dpy, Window window, XRRModeInfo *modeInfo)
{ (void)dpy; (void)window; (void)modeInfo; return None; }

void XRRDestroyMode(Display *dpy, RRMode mode) { (void)dpy; (void)mode; }

void XRRAddOutputMode(Display *dpy, RROutput output, RRMode mode)
{ (void)dpy; (void)output; (void)mode; }

void XRRDeleteOutputMode(Display *dpy, RROutput output, RRMode mode)
{ (void)dpy; (void)output; (void)mode; }

/* The CRTC is never transformed: report identity with no filter.  Like Xorg
 * the attributes are one allocation, released with XFree. */
Status XRRGetCrtcTransform(Display *dpy, RRCrtc crtc,
                           XRRCrtcTransformAttributes *_Nullable *attributes)
{
    (void)dpy; (void)crtc;
    if (!attributes) return False;
    struct XrrTransformBlock {
        XRRCrtcTransformAttributes a;
        size_t cap;
        char empty[] __counted_by(cap);
    };
    struct XrrTransformBlock *__bidi_indexable block =
        calloc(1, sizeof *block + 1);
    if (!block) return False;
    block->cap = 1;
    block->empty[0] = 0;
    for (int i = 0; i < 3; i++) {
        block->a.pendingTransform.matrix[i][i] = XDoubleToFixed(1);
        block->a.currentTransform.matrix[i][i] = XDoubleToFixed(1);
    }
    block->a.pendingFilter = block->empty;
    block->a.currentFilter = block->empty;
    block->a.pendingParams = NULL;
    block->a.currentParams = NULL;
    *attributes = &block->a;
    return True;
}

void XRRSetCrtcTransform(Display *dpy, RRCrtc crtc, XTransform *transform,
                         _Xconst char *filter, XFixed *params, int nparams)
{ (void)dpy; (void)crtc; (void)transform; (void)filter; (void)params; (void)nparams; }

/* Panning: the panning area is the CRTC itself, with no tracking or borders. */
XRRPanning * _Nullable XRRGetPanning(Display *dpy, XRRScreenResources *resources, RRCrtc crtc)
{
    /* Panning is off: an all-zero area, as an X server reports it. */
    (void)dpy; (void)resources; (void)crtc;
    XRRPanning *__single p = ((XRRPanning *__single)(calloc(1, sizeof *p)));
    if (!p) return NULL;
    p->timestamp = mw_now();
    return p;
}

void XRRFreePanning(XRRPanning *panning) { free(panning); }

Status XRRSetPanning(Display *dpy, XRRScreenResources *resources, RRCrtc crtc,
                     XRRPanning *panning)
{
    XRRPanning *__single cur = ((XRRPanning *__single)(XRRGetPanning(dpy, resources, crtc)));
    Status ok = panning && cur &&
        panning->left == cur->left && panning->top == cur->top &&
        panning->width == cur->width && panning->height == cur->height &&
        panning->track_left == 0 && panning->track_top == 0 &&
        panning->track_width == 0 && panning->track_height == 0 &&
        panning->border_left == 0 && panning->border_top == 0 &&
        panning->border_right == 0 && panning->border_bottom == 0;
    XRRFreePanning(cur);
    return ok ? RRSetConfigSuccess : RRSetConfigFailed;
}

/* The RandR 1.0 screen-configuration API: one size (the output), one rate and
 * no rotation.  Setting that configuration succeeds; anything else fails. */
struct _XRRScreenConfiguration {
    XRRScreenSize size;
    short rate;
    Rotation rotation;
    Time timestamp;
    Time config_timestamp;
};

static void current_config(Display *d, XRRScreenConfiguration *c)
{
    int ow = 0, oh = 0, mm_w = 0, mm_h = 0;
    mw_output_metrics(d, &ow, &oh, &mm_w, &mm_h, NULL, NULL, NULL);
    *c = (XRRScreenConfiguration){0};
    c->size.width = ow;
    c->size.height = oh;
    c->size.mwidth = mm_w;
    c->size.mheight = mm_h;
    c->rate = screen_rate(d);
    c->rotation = RR_Rotate_0;
    c->timestamp = c->config_timestamp = mw_now();
}

XRRScreenConfiguration * _Nullable XRRGetScreenInfo(Display *dpy, Window window)
{
    (void)window;
    XRRScreenConfiguration *__single c = ((XRRScreenConfiguration *__single)(malloc(sizeof *c)));
    if (c) current_config(dpy, c);
    return c;
}

void XRRFreeScreenConfigInfo(XRRScreenConfiguration *config) { free(config); }

Rotation XRRConfigRotations(XRRScreenConfiguration *config, Rotation *current_rotation)
{
    if (current_rotation) *current_rotation = config ? config->rotation : RR_Rotate_0;
    return MW_RR_ROTATIONS;
}

Time XRRConfigTimes(XRRScreenConfiguration *config, Time *config_timestamp)
{
    if (config_timestamp) *config_timestamp = config ? config->config_timestamp : 0;
    return config ? config->timestamp : 0;
}

XRRScreenSize *_Nullable XRRConfigSizes(XRRScreenConfiguration *config, int *_Nullable nsizes)
{
    if (nsizes) *nsizes = config ? 1 : 0;
    return config ? &config->size : NULL;
}

short *_Nullable XRRConfigRates(XRRScreenConfiguration *config, int sizeID, int *_Nullable nrates)
{
    if (!config || sizeID != 0) {
        if (nrates) *nrates = 0;
        return NULL;
    }
    if (nrates) *nrates = 1;
    return &config->rate;
}

SizeID XRRConfigCurrentConfiguration(XRRScreenConfiguration *config, Rotation *rotation)
{
    if (rotation) *rotation = config ? config->rotation : RR_Rotate_0;
    return 0;
}

short XRRConfigCurrentRate(XRRScreenConfiguration *config)
{ return config ? config->rate : 0; }

Status XRRSetScreenConfigAndRate(Display *dpy, XRRScreenConfiguration *config,
                                 Drawable draw, int size_index, Rotation rotation,
                                 short rate, Time timestamp)
{
    (void)draw; (void)timestamp;
    if (!config) return RRSetConfigFailed;
    XRRScreenConfiguration cur;
    current_config(dpy, &cur);
    if (size_index != 0 || rotation != cur.rotation ||
        (rate != 0 && rate != cur.rate))
        return RRSetConfigFailed;
    return RRSetConfigSuccess;
}

Status XRRSetScreenConfig(Display *dpy, XRRScreenConfiguration *config,
                          Drawable draw, int size_index, Rotation rotation,
                          Time timestamp)
{
    return XRRSetScreenConfigAndRate(dpy, config, draw, size_index, rotation, 0,
                                     timestamp);
}

/* The per-screen shortcuts.  Xorg caches the configuration in the display and
 * returns pointers into it; the one-output configuration is kept here. */
static _Thread_local XRRScreenConfiguration screen_cache;

XRRScreenSize *_Nullable XRRSizes(Display *dpy, int screen, int *nsizes)
{
    (void)screen;
    current_config(dpy, &screen_cache);
    return XRRConfigSizes(&screen_cache, nsizes);
}

short *_Nullable XRRRates(Display *dpy, int screen, int sizeID, int *nrates)
{
    (void)screen;
    current_config(dpy, &screen_cache);
    return XRRConfigRates(&screen_cache, sizeID, nrates);
}

Rotation XRRRotations(Display *dpy, int screen, Rotation *current_rotation)
{
    (void)screen;
    current_config(dpy, &screen_cache);
    return XRRConfigRotations(&screen_cache, current_rotation);
}

Time XRRTimes(Display *dpy, int screen, Time *config_timestamp)
{
    (void)screen;
    current_config(dpy, &screen_cache);
    return XRRConfigTimes(&screen_cache, config_timestamp);
}
