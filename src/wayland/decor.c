/* decor.c — Motif decoration hints, xdg-decoration listener and CSD titlebar. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include "wl_protos.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------- decorations */

/* Full _MOTIF_WM_HINTS decoding (Xm/MwmUtil.h).  Both MWM_FUNC_ALL and
 * MWM_DECOR_ALL invert the meaning of the remaining bits (listed bits are
 * excluded rather than included). */
#define MWM_HINTS_FUNCTIONS   (1u << 0)
#define MWM_HINTS_DECORATIONS (1u << 1)
#define MWM_HINTS_INPUT_MODE  (1u << 2)
#define MWM_HINTS_STATUS      (1u << 3)

#define MWM_FUNC_ALL          (1u << 0)
#define MWM_FUNC_RESIZE       (1u << 1)
#define MWM_FUNC_MOVE         (1u << 2)
#define MWM_FUNC_MINIMIZE     (1u << 3)
#define MWM_FUNC_MAXIMIZE     (1u << 4)
#define MWM_FUNC_CLOSE        (1u << 5)

#define MWM_DECOR_ALL         (1u << 0)
#define MWM_DECOR_BORDER      (1u << 1)
#define MWM_DECOR_RESIZEH     (1u << 2)
#define MWM_DECOR_TITLE       (1u << 3)
#define MWM_DECOR_MENU        (1u << 4)
#define MWM_DECOR_MINIMIZE    (1u << 5)
#define MWM_DECOR_MAXIMIZE    (1u << 6)

static uint32_t motif_prop_word(const MwProp *p, size_t index)
{
    size_t off = index * sizeof(uint32_t);
    uint32_t v = 0;
    if (!p->data || off + sizeof v > p->nbytes) return 0;
    memcpy(&v, p->data + off, sizeof v);
    return v;
}

static bool mw_motif_decorations(Display *d, Window id, uint32_t *present)
{
    MwWindow *__single _Nullable win = mw_window(d, id);
    if (!win)
        return false;
    MwProp *p = mw_get_prop(d, win,
                            mw_intern_atom(d, "_MOTIF_WM_HINTS", False));
    if (!p || p->format != 32 || p->nitems < 3 || !p->data)
        return false;
    uint32_t flags = motif_prop_word(p, 0);
    uint32_t decorations = motif_prop_word(p, 2);
    if (!(flags & MWM_HINTS_DECORATIONS))
        return false;
    if (decorations == 0) {
        *present = 0;
        return true;
    }
    *present = (decorations & MWM_DECOR_ALL) ? ~decorations : decorations;
    return true;
}

/* True if the client asked for a window with neither border nor titlebar via
 * _MOTIF_WM_HINTS (e.g. decorations == 0, or MWM_DECOR_ALL removing both). */
bool mw_motif_undecorated(Display *d, Window id)
{
    uint32_t present;
    return mw_motif_decorations(d, id, &present) &&
           !(present & (MWM_DECOR_BORDER | MWM_DECOR_TITLE));
}

/* Decode the functions the client allows, from _MOTIF_WM_HINTS.  Motif's
 * MWM_FUNC_ALL means the listed bits are the functions to *remove*; without it
 * the bits are the functions that are *present*.  Returns false when the
 * property is absent or says nothing about functions. */
static bool mw_motif_functions(Display *d, Window id, uint32_t *present)
{
    MwWindow *__single _Nullable win = mw_window(d, id);
    if (!win)
        return false;
    MwProp *p = mw_get_prop(d, win,
                            mw_intern_atom(d, "_MOTIF_WM_HINTS", False));
    if (!p || p->format != 32 || p->nitems < 2 || !p->data)
        return false;
    uint32_t flags = motif_prop_word(p, 0);
    uint32_t functions = motif_prop_word(p, 1);
    if (!(flags & MWM_HINTS_FUNCTIONS) || functions == 0)
        return false;
    *present = (functions & MWM_FUNC_ALL) ? ~functions : functions;
    return true;
}

bool mw_motif_no_resize(Display *d, Window id)
{
    uint32_t present;
    return mw_motif_functions(d, id, &present) && !(present & MWM_FUNC_RESIZE);
}

bool mw_motif_no_move(Display *d, Window id)
{
    uint32_t present;
    return mw_motif_functions(d, id, &present) && !(present & MWM_FUNC_MOVE);
}

/* Close is the one function the client owns under Wayland: the compositor asks
 * with xdg_toplevel.close and the client acts.  If the client disabled it, the
 * window manager's close button must not close the window, so ignore it. */
bool mw_motif_no_close(Display *d, Window id)
{
    uint32_t present;
    return mw_motif_functions(d, id, &present) && !(present & MWM_FUNC_CLOSE);
}

/* Keep Wayland-side min/max size and decoration mode in sync with
 * _MOTIF_WM_HINTS, and forward optional profile hints through cde.c. */
void mw_apply_motif_functions(Display *d, MwWindow *win)
{
    if (!win || !win->tl || !win->tl->xdg_toplevel || win->override_redirect)
        return;

    MwToplevel *tl = win->tl;
    uint32_t fn = 0, dec = 0;
    bool has_fn = mw_motif_functions(d, win->id, &fn);
    bool has_dec = mw_motif_decorations(d, win->id, &dec);

    /* Keep Wayland-side resize and undecorated state in sync when _MOTIF_WM_HINTS
     * is updated after the toplevel has been created. */
    if (has_fn) {
        if (!(fn & MWM_FUNC_RESIZE)) {
            int cw = win->w > 0 ? win->w : tl->width;
            int ch = win->h > 0 ? win->h : tl->height;
            if (cw > 0 && ch > 0) {
                xdg_toplevel_set_min_size(tl->xdg_toplevel, cw, ch);
                xdg_toplevel_set_max_size(tl->xdg_toplevel, cw, ch);
            }
        } else {
            xdg_toplevel_set_min_size(tl->xdg_toplevel, 0, 0);
            xdg_toplevel_set_max_size(tl->xdg_toplevel, 0, 0);
        }
    }
    if (has_dec) {
        bool undec = !(dec & (MWM_DECOR_BORDER | MWM_DECOR_TITLE));
        if (undec != tl->undecorated) {
            tl->undecorated = undec;
            if (tl->deco) {
                zxdg_toplevel_decoration_v1_set_mode(tl->deco,
                    undec ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                          : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
            }
        }
    }

    if (!has_fn && !has_dec)
        return;

    uint32_t mask = 0;
    if (has_dec && !(dec & MWM_DECOR_BORDER))                      mask |= (1u << 0);
    if (has_dec && !(dec & MWM_DECOR_TITLE))                       mask |= (1u << 1);
    if (has_dec && !(dec & MWM_DECOR_MENU))                        mask |= (1u << 2);
    if ((has_fn && !(fn & MWM_FUNC_MINIMIZE)) ||
        (has_dec && !(dec & MWM_DECOR_MINIMIZE)))                  mask |= (1u << 3);
    if ((has_fn && !(fn & MWM_FUNC_MAXIMIZE)) ||
        (has_dec && !(dec & MWM_DECOR_MAXIMIZE)))                  mask |= (1u << 4);

    mw_cde_apply_motif_profiles(win->id, tl->title, tl->app_id, mask,
                                &tl->motif_functions_sent,
                                &tl->motif_profiles_mask);
}

static void deco_configure(void *data, struct zxdg_toplevel_decoration_v1 *d,
                           uint32_t mode)
{
    (void)d;
    MwToplevel *tl = mw_wl_cb_toplevel(data);
    if (!tl->win) return;
    if (MW_TRACE())
        fprintf(stderr, "MW: deco configure 0x%lx mode=%u (undecorated=%d)\n",
                tl->win ? tl->win->id : 0, mode, tl->undecorated);
    bool want_csd = (mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE)
                    && !tl->undecorated;
    if (want_csd != tl->csd) {
        tl->csd = want_csd;
        tl->tb_h = want_csd ? MW_TITLEBAR_H : 0;
        mw_toplevel_set_size(tl, tl->win->w, tl->win->h);
        mw_toplevel_damage(tl);
        if (tl->configured) mw_toplevel_render(tl);
    }
}

const struct zxdg_toplevel_decoration_v1_listener mw_deco_listener = {
    .configure = deco_configure,
};


/* ------------------------------------------------------- client-side deco */

void mw_decor_draw_titlebar(MwToplevel *tl)
{
    if (!tl->csd || !tl->frame) return;
    if (!tl->win) return;
    Display *d = tl->win->d;
    XDisplayImpl *dp = d ? MWD(d) : NULL;
    MwFont *font = dp ? dp->csd_font : NULL;
    if (!font && dp) {
        font = mw_font_create("sans", 13);
        dp->csd_font = font;
    }

    int w = tl->width;
    MwCanvas *c = mw_canvas_begin(tl->frame, NULL, 0, 0, 0);
    if (!c) return;
    mw_set_operator(c, GXcopy);
    /* titlebar background */
    mw_set_source_argb(c, 0xff3b3f46);
    mw_rect(c, 0, 0, w, tl->tb_h);
    mw_fill_path(c);
    /* bottom border */
    mw_set_source_argb(c, 0xff20232a);
    mw_rect(c, 0, tl->tb_h - 1, w, 1);
    mw_fill_path(c);
    /* close button */
    mw_set_source_argb(c, 0xffb0433a);
    mw_rect(c, w - MW_CLOSE_W + 3, 3, MW_CLOSE_W - 6, tl->tb_h - 6);
    mw_fill_path(c);
    mw_set_source_argb(c, 0xffffffff);
    mw_set_line(c, 2, LineSolid, CapButt, JoinMiter, 0, NULL, 0);
    XSegment xs[2] = {
        { (short)(w - 15), 8, (short)(w - 7), 16 },
        { (short)(w - 7),  8, (short)(w - 15), 16 }
    };
    mw_segments(c, xs, 2);
    mw_stroke_path(c);
    /* title text */
    char title[64];
    snprintf(title, sizeof title, "%s", "Motif");
    int title_len = 5;
    Atom wmname = d ? mw_intern_atom(d, "WM_NAME", True) : None;
    MwProp *p = (d && wmname) ? mw_get_prop(d, tl->win, wmname) : NULL;
    if (p && p->data && p->format == 8) {
        size_t n = strnlen((const char *)p->data, p->nbytes);
        if (n >= sizeof title) n = sizeof title - 1;
        memcpy(title, p->data, n);
        title[n] = 0;
        title_len = (int)n;
    }
    mw_set_source_argb(c, 0xffe8e8e8);
    if (font) mw_show_utf8(c, font, title, title_len, 8, tl->tb_h - 7);
    mw_canvas_end(c);
}

