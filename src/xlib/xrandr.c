/* xrandr.c — a single-output XRandR facade over wl_output. */
#include "internal.h"
#include <stdio.h>

#include <X11/extensions/Xrandr.h>
#include <stdlib.h>
#include <string.h>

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

static int screen_w(Display *d)
{ return MWD(d)->output_w > 0 ? MWD(d)->output_w : MW_DEFAULT_W; }

static int screen_h(Display *d)
{ return MWD(d)->output_h > 0 ? MWD(d)->output_h : MW_DEFAULT_H; }

static short screen_rate(Display *d)
{
    int mhz = MWD(d)->output_refresh_mhz;
    return (short)(mhz > 0 ? (mhz + 500) / 1000 : 60);
}

static void fill_mode(Display *d, XRRModeInfo *m)
{
    XDisplayImpl *dp = MWD(d);
    memset(m, 0, sizeof *m);
    m->id = 1;
    m->width = (unsigned)screen_w(d);
    m->height = (unsigned)screen_h(d);
    /* Clients derive the refresh rate as dotClock / (hTotal * vTotal). */
    unsigned long mhz = dp->output_refresh_mhz > 0 ? (unsigned long)dp->output_refresh_mhz
                                                   : 60000UL;
    m->dotClock = (unsigned long)m->width * m->height * mhz / 1000;
    m->hSyncStart = m->width;
    m->hSyncEnd = m->width;
    m->hTotal = m->width;
    m->vSyncStart = m->height;
    m->vSyncEnd = m->height;
    m->vTotal = m->height;
    /* libXrandr always supplies a NUL-terminated name ("1920x1080");
     * clients print and compare it.  It lives with the display. */
    snprintf(dp->rr_mode_name, sizeof dp->rr_mode_name, "%ux%u", m->width, m->height);
    m->name = dp->rr_mode_name;
    m->nameLength = (unsigned)strlen(dp->rr_mode_name);
    m->modeFlags = RR_HSyncPositive | RR_VSyncPositive;
}

XRRScreenResources *XRRGetScreenResources(Display *d, Window w)
{
    (void)w;
    XRRScreenResources *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->crtcs = malloc(sizeof(RRCrtc));
    r->outputs = malloc(sizeof(RROutput));
    r->modes = malloc(sizeof(XRRModeInfo));
    if (!r->crtcs || !r->outputs || !r->modes) {
        XRRFreeScreenResources(r);
        return NULL;
    }
    r->timestamp = mw_now();
    r->configTimestamp = r->timestamp;
    r->ncrtc = 1;
    r->crtcs[0] = 2;
    r->noutput = 1;
    r->outputs[0] = 3;
    r->nmode = 1;
    fill_mode(d, &r->modes[0]);
    return r;
}

XRRScreenResources *XRRGetScreenResourcesCurrent(Display *d, Window w)
{ return XRRGetScreenResources(d, w); }

void XRRFreeScreenResources(XRRScreenResources *r)
{
    if (!r) return;
    free(r->crtcs); free(r->outputs); free(r->modes);
    free(r);
}

XRRModeInfo *XRRAllocModeInfo(const char *name, int nameLength)
{
    if (nameLength < 0) return NULL;
    XRRModeInfo *m = calloc(1, sizeof *m + (size_t)nameLength + 1);
    if (!m) return NULL;
    m->name = (char *)(m + 1);
    m->nameLength = (unsigned)nameLength;
    if (name && nameLength) memcpy(m->name, name, (size_t)nameLength);
    return m;
}

void XRRFreeModeInfo(XRRModeInfo *m) { free(m); }

XRROutputInfo *XRRGetOutputInfo(Display *d, XRRScreenResources *res, RROutput out)
{
    (void)res;
    XRROutputInfo *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    o->name = strdup("WAYLAND-1");
    o->crtcs = malloc(sizeof(RRCrtc));
    o->modes = malloc(sizeof(RRMode));
    if (!o->name || !o->crtcs || !o->modes) {
        XRRFreeOutputInfo(o);
        return NULL;
    }
    o->timestamp = mw_now();
    o->crtc = out == 3 ? 2 : 0;
    o->nameLen = (int)strlen(o->name);
    /* Prefer the compositor's physical size (wl_output.geometry); fall back to
     * a 96-dpi guess only when it does not report one.  GDK turns pixel size
     * plus millimetres into a real DPI, which applications such as GIMP use. */
    o->mm_width  = MWD(d)->output_pw > 0
                   ? (unsigned)MWD(d)->output_pw
                   : (unsigned)(MWD(d)->output_w * 25.4 / MW_DEFAULT_DPI);
    o->mm_height = MWD(d)->output_ph > 0
                   ? (unsigned)MWD(d)->output_ph
                   : (unsigned)(MWD(d)->output_h * 25.4 / MW_DEFAULT_DPI);
    o->connection = RR_Connected;
    o->subpixel_order = SubPixelUnknown;
    o->ncrtc = 1;
    o->crtcs[0] = 2;
    o->nclone = 0;
    o->nmode = 1;
    o->npreferred = 1;
    o->modes[0] = 1;
    return o;
}

void XRRFreeOutputInfo(XRROutputInfo *o)
{
    if (!o) return;
    free(o->name); free(o->crtcs); free(o->clones); free(o->modes);
    free(o);
}

XRRCrtcInfo *XRRGetCrtcInfo(Display *d, XRRScreenResources *res, RRCrtc crtc)
{
    (void)res; (void)crtc;
    XRRCrtcInfo *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->outputs = malloc(sizeof(RROutput));
    c->possible = malloc(sizeof(RROutput));
    if (!c->outputs || !c->possible) {
        free(c->outputs); free(c->possible); free(c);
        return NULL;
    }
    XDisplayImpl *dp = MWD(d);
    c->timestamp = mw_now();
    c->x = 0; c->y = 0;
    c->width = (unsigned)(dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W);
    c->height = (unsigned)(dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H);
    c->mode = 1;
    c->rotation = RR_Rotate_0;
    c->noutput = 1;
    c->outputs[0] = 3;
    c->rotations = RR_Rotate_0;
    c->npossible = 1;
    c->possible[0] = 3;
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
    XDisplayImpl *dp = MWD(d);
    *minWidth = *minHeight = 1;
    *maxWidth = dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W;
    *maxHeight = dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H;
    return 1;
}

void XRRSetScreenSize(Display *d, Window w, int width, int height,
                      int mmWidth, int mmHeight)
{
    (void)w; (void)mmWidth; (void)mmHeight;
    XDisplayImpl *dp = MWD(d);
    dp->output_w = width;
    dp->output_h = height;
    if (dp->screens) {
        dp->screens[0].width = width;
        dp->screens[0].height = height;
    }
}

/* RandR 1.5 monitors.  We advertise 1.4, so GDK takes the 1.3 path
 * (XRRGetOutputInfo); these exist so a program that links libXrandr finds the
 * symbols, and so advertising 1.5 later is a one-line change. */
XRRMonitorInfo *XRRGetMonitors(Display *d, Window w, Bool get_active,
                               int *nmonitors)
{
    (void)w; (void)get_active;
    XDisplayImpl *dp = MWD(d);
    XRRMonitorInfo *m = XRRAllocateMonitor(d, 1);
    if (!m) { if (nmonitors) *nmonitors = 0; return NULL; }
    m->name = None;
    m->primary = True;
    m->automatic = False;
    m->x = 0;
    m->y = 0;
    m->width  = screen_w(d);
    m->height = screen_h(d);
    m->mwidth  = dp->output_pw > 0 ? dp->output_pw
                 : (int)(m->width * 25.4 / MW_DEFAULT_DPI);
    m->mheight = dp->output_ph > 0 ? dp->output_ph
                 : (int)(m->height * 25.4 / MW_DEFAULT_DPI);
    m->outputs[0] = 3;
    if (nmonitors) *nmonitors = 1;
    return m;
}

/* As in Xorg, a monitor and its outputs are one allocation, so either
 * XRRFreeMonitors or XFree releases it. */
XRRMonitorInfo *XRRAllocateMonitor(Display *dpy, int noutput)
{
    (void)dpy;
    if (noutput < 0) return NULL;
    XRRMonitorInfo *m = calloc(1, sizeof *m + (size_t)noutput * sizeof(RROutput));
    if (!m) return NULL;
    m->outputs = (RROutput *)(m + 1);
    m->noutput = noutput;
    return m;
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

XRRCrtcGamma *XRRAllocGamma(int size)
{
    XRRCrtcGamma *g = malloc(sizeof *g);
    if (!g) return NULL;
    g->size = size;
    g->red   = calloc((size_t)size, sizeof(unsigned short));
    g->green = calloc((size_t)size, sizeof(unsigned short));
    g->blue  = calloc((size_t)size, sizeof(unsigned short));
    if (!g->red || !g->green || !g->blue) { XRRFreeGamma(g); return NULL; }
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

XRRCrtcGamma *XRRGetCrtcGamma(Display *d, RRCrtc crtc)
{
    (void)d; (void)crtc;
    XRRCrtcGamma *g = XRRAllocGamma(GAMMA_SIZE);
    if (!g) return NULL;
    for (int i = 0; i < GAMMA_SIZE; i++)
        g->red[i] = g->green[i] = g->blue[i] =
            (unsigned short)(i * 65535 / (GAMMA_SIZE - 1));
    return g;
}

void XRRSetCrtcGamma(Display *d, RRCrtc crtc, XRRCrtcGamma *gamma)
{ (void)d; (void)crtc; (void)gamma; }

int XRRGetOutputProperty(Display *dpy, RROutput output, Atom property,
                         long offset, long length, Bool delete, Bool pending,
                         Atom req_type, Atom *actual_type, int *actual_format,
                         unsigned long *nitems, unsigned long *bytes_after,
                         unsigned char **prop)
{
    (void)dpy; (void)output; (void)property; (void)offset; (void)length;
    (void)delete; (void)pending; (void)req_type;
    if (actual_type)   *actual_type = None;
    if (actual_format) *actual_format = 0;
    if (nitems)        *nitems = 0;
    if (bytes_after)   *bytes_after = 0;
    if (prop)          *prop = NULL;
    return BadName;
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
XRRProviderResources *XRRGetProviderResources(Display *d, Window w)
{
    (void)d; (void)w;
    XRRProviderResources *r = calloc(1, sizeof *r);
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

XRRProviderInfo *XRRGetProviderInfo(Display *d, XRRScreenResources *res,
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
Atom *XRRListOutputProperties(Display *dpy, RROutput output, int *nprop)
{
    (void)dpy; (void)output;
    if (nprop) *nprop = 0;
    return NULL;
}

XRRPropertyInfo *XRRQueryOutputProperty(Display *dpy, RROutput output, Atom property)
{ (void)dpy; (void)output; (void)property; return NULL; }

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

Atom *XRRListProviderProperties(Display *dpy, RRProvider provider, int *nprop)
{
    (void)dpy; (void)provider;
    if (nprop) *nprop = 0;
    return NULL;
}

XRRPropertyInfo *XRRQueryProviderProperty(Display *dpy, RRProvider provider,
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
                           XRRCrtcTransformAttributes **attributes)
{
    (void)dpy; (void)crtc;
    if (!attributes) return False;
    XRRCrtcTransformAttributes *a = calloc(1, sizeof *a + 1);
    if (!a) return False;
    char *empty = (char *)(a + 1);
    for (int i = 0; i < 3; i++) {
        a->pendingTransform.matrix[i][i] = XDoubleToFixed(1);
        a->currentTransform.matrix[i][i] = XDoubleToFixed(1);
    }
    a->pendingFilter = a->currentFilter = empty;
    a->pendingParams = a->currentParams = (XFixed *)NULL;
    *attributes = a;
    return True;
}

void XRRSetCrtcTransform(Display *dpy, RRCrtc crtc, XTransform *transform,
                         _Xconst char *filter, XFixed *params, int nparams)
{ (void)dpy; (void)crtc; (void)transform; (void)filter; (void)params; (void)nparams; }

/* Panning: the panning area is the CRTC itself, with no tracking or borders. */
XRRPanning *XRRGetPanning(Display *dpy, XRRScreenResources *resources, RRCrtc crtc)
{
    /* Panning is off: an all-zero area, as an X server reports it. */
    (void)dpy; (void)resources; (void)crtc;
    XRRPanning *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->timestamp = mw_now();
    return p;
}

void XRRFreePanning(XRRPanning *panning) { free(panning); }

Status XRRSetPanning(Display *dpy, XRRScreenResources *resources, RRCrtc crtc,
                     XRRPanning *panning)
{
    XRRPanning *cur = XRRGetPanning(dpy, resources, crtc);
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
    XDisplayImpl *dp = MWD(d);
    memset(c, 0, sizeof *c);
    c->size.width = screen_w(d);
    c->size.height = screen_h(d);
    c->size.mwidth = dp->output_pw > 0 ? dp->output_pw
                     : (int)(c->size.width * 25.4 / MW_DEFAULT_DPI);
    c->size.mheight = dp->output_ph > 0 ? dp->output_ph
                      : (int)(c->size.height * 25.4 / MW_DEFAULT_DPI);
    c->rate = screen_rate(d);
    c->rotation = RR_Rotate_0;
    c->timestamp = c->config_timestamp = mw_now();
}

XRRScreenConfiguration *XRRGetScreenInfo(Display *dpy, Window window)
{
    (void)window;
    XRRScreenConfiguration *c = malloc(sizeof *c);
    if (c) current_config(dpy, c);
    return c;
}

void XRRFreeScreenConfigInfo(XRRScreenConfiguration *config) { free(config); }

Rotation XRRConfigRotations(XRRScreenConfiguration *config, Rotation *current_rotation)
{
    if (current_rotation) *current_rotation = config ? config->rotation : RR_Rotate_0;
    return RR_Rotate_0;
}

Time XRRConfigTimes(XRRScreenConfiguration *config, Time *config_timestamp)
{
    if (config_timestamp) *config_timestamp = config ? config->config_timestamp : 0;
    return config ? config->timestamp : 0;
}

XRRScreenSize *XRRConfigSizes(XRRScreenConfiguration *config, int *nsizes)
{
    if (nsizes) *nsizes = config ? 1 : 0;
    return config ? &config->size : NULL;
}

short *XRRConfigRates(XRRScreenConfiguration *config, int sizeID, int *nrates)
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
static XRRScreenConfiguration screen_cache;

XRRScreenSize *XRRSizes(Display *dpy, int screen, int *nsizes)
{
    (void)screen;
    current_config(dpy, &screen_cache);
    return XRRConfigSizes(&screen_cache, nsizes);
}

short *XRRRates(Display *dpy, int screen, int sizeID, int *nrates)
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
