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
{
    (void)d;
    return 1;
}

void mw_xinerama_screen(Display *d, int i,
                        int *_Nullable x, int *_Nullable y,
                        int *_Nullable w, int *_Nullable h)
{
    if (i != 0) return;
    Screen *scr = MWSCR(d);
    if (x) *x = 0;
    if (y) *y = 0;
    if (w) *w = scr->width  > 0 ? scr->width  : MW_DEFAULT_W;
    if (h) *h = scr->height > 0 ? scr->height : MW_DEFAULT_H;
}

void mw_output_metrics(Display *d, int *_Nullable w, int *_Nullable h,
                       int *_Nullable mm_w, int *_Nullable mm_h,
                       int *_Nullable refresh_mhz,
                       char *__single _Nullable *_Nullable mode_name_buf,
                       size_t *_Nullable mode_name_sz)
{
    XDisplayImpl *dp = MWD(d);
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
}

void mw_output_set_size(Display *d, int w, int h)
{
    XDisplayImpl *dp = MWD(d);
    dp->output_w = w;
    dp->output_h = h;
    if (dp->screens) {
        dp->screens[0].width = w;
        dp->screens[0].height = h;
    }
}
