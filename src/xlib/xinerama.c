/* xinerama.c — the monitor list behind the libXinerama facade.
 *
 * Xinerama exposes each monitor's geometry in root-window coordinates.  The
 * shim derives its screen from the Wayland wl_output, and tracks one output, so
 * this reports a single screen covering the root.  (The libXrandr facade
 * reports the same output; RandR is the modern channel and GDK prefers it, but
 * old clients call XineramaQueryScreens directly.)
 */
#include "mw_safe.h"
#include "internal.h"

int mw_xinerama_count(Display *d)
{__unsafe { 
    (void)d;
    return 1;
 }}

void mw_xinerama_screen(Display *d, int i, int *x, int *y, int *w, int *h)
{__unsafe { 
    if (i != 0) return;
    Screen *__single scr = ((Screen *__single)(MWSCR(d)));
    if (x) *x = 0;
    if (y) *y = 0;
    if (w) *w = scr->width  > 0 ? scr->width  : MW_DEFAULT_W;
    if (h) *h = scr->height > 0 ? scr->height : MW_DEFAULT_H;
 }}

void mw_output_metrics(Display *d, int *w, int *h,
                       int *mm_w, int *mm_h, int *refresh_mhz,
                       char *_Unchecked *mode_name_buf, size_t *mode_name_sz)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int ow = dp->output_w > 0 ? dp->output_w : MW_DEFAULT_W;
    int oh = dp->output_h > 0 ? dp->output_h : MW_DEFAULT_H;
    if (w) *w = ow;
    if (h) *h = oh;
    if (mm_w) *mm_w = dp->output_pw > 0 ? dp->output_pw
                                        : (int)(ow * 25.4 / MW_DEFAULT_DPI);
    if (mm_h) *mm_h = dp->output_ph > 0 ? dp->output_ph
                                        : (int)(oh * 25.4 / MW_DEFAULT_DPI);
    if (refresh_mhz) *refresh_mhz = dp->output_refresh_mhz > 0
                                  ? dp->output_refresh_mhz : 60000;
    if (mode_name_buf) *mode_name_buf = dp->rr_mode_name;
    if (mode_name_sz)  *mode_name_sz  = sizeof dp->rr_mode_name;
 }}

void mw_output_set_size(Display *d, int w, int h)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->output_w = w;
    dp->output_h = h;
    if (dp->screens) {
        ((Screen *__unsafe_indexable)(dp->screens))[0].width = w;
        ((Screen *__unsafe_indexable)(dp->screens))[0].height = h;
    }
 }}
