/* cde.h — CDE / Motif desktop integration hooks.
 *
 * Isolates CDE-specific synthetic WM / workspace / ToolTalk root properties
 * from the core Xlib window and property code.
 */
#ifndef MW_CDE_H
#define MW_CDE_H

#include <stdbool.h>
#include <X11/Xlib.h>

typedef struct MwWindow MwWindow;

/* Initialise synthetic WM / CDE workspace / ToolTalk / EWMH root properties. */
void mw_init_wm_window(Display *d);

/* Refresh _DT_WORKSPACE_LIST / _DT_WORKSPACE_CURRENT on a synthetic WM window
 * when queried through XGetWindowProperty. */
void mw_refresh_workspace_props(Display *d, MwWindow *win);

/* Hook called before reading a window property (refreshes CDE workspace props). */
void mw_cde_before_prop_get(Display *d, MwWindow *win, Atom property);

/* Hook called after reading a shared SM property (patches _DT_SM_WINDOW_INFO). */
void mw_cde_patch_smprop(Display *d, Atom property, int format,
                         unsigned long nitems, unsigned char *_Nullable data);

/* Hook deciding whether a shared SM property is complete enough to expose. */
bool mw_cde_smprop_ready(const char *__null_terminated pname,
                         const char *__null_terminated store_buf,
                         bool (*has_prop)(const char *, const char *));

/* Path to the optional CDE Motif decoration helper (NULL if unset). */
const char *__null_terminated _Nullable mw_cde_motif_helper(void);

/* Relay Motif decoration/function profile mask to the CDE WM helper (no-op
 * when CDE integration is disabled or CDE_MOTIF_HELPER is unset). */
void mw_cde_apply_motif_profiles(unsigned long win_id,
                                 const char *__null_terminated _Nullable title,
                                 const char *__null_terminated _Nullable app_id,
                                 uint32_t mask, bool *sent, uint32_t *prev_mask);

#endif /* MW_CDE_H */
