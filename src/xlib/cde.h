/* cde.h — CDE / Motif desktop integration hooks.
 *
 * Isolates CDE-specific synthetic WM / workspace / ToolTalk root properties
 * from the core Xlib window and property code.
 */
#ifndef MW_CDE_H
#define MW_CDE_H

#include <X11/Xlib.h>

typedef struct MwWindow MwWindow;

/* Initialise synthetic WM / CDE workspace / ToolTalk / EWMH root properties. */
void mw_init_wm_window(Display *d);

/* Refresh _DT_WORKSPACE_LIST / _DT_WORKSPACE_CURRENT on a synthetic WM window
 * when queried through XGetWindowProperty. */
void mw_refresh_workspace_props(Display *d, MwWindow *win);

#endif /* MW_CDE_H */
