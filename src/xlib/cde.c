/* cde.c — CDE / Motif desktop integration hooks (synthetic WM window,
 * workspace list/current state file, ToolTalk session advertisement).
 */
#include "internal.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Read the Workspace Manager state: workspace names (comma separated) and the
 * current index.  Precedence is the runtime state file written by the WSM
 * bridge, then the CDE_WS_* environment, then the CDE default of four
 * workspaces. */
static void mw_read_workspace_state(char *names, size_t namesz, int *current)
{
    snprintf(names, namesz, "ws0,ws1,ws2,ws3");
    *current = 0;

    const char *state = mw_secure_getenv("CDE_WSM_STATE");
    char path[1024];
    if (!state || !*state) {
        const char *rt = mw_secure_getenv("XDG_RUNTIME_DIR");
        snprintf(path, sizeof path, "%s/cde-wayland/workspace",
                 (rt && *rt) ? rt : "/tmp");
        state = path;
    }
    int fd = mw_state_open(state, O_RDONLY, 0);
    if (fd >= 0) {
        size_t len = 0;
        char *buf = mw_state_read(fd, 64 * 1024, &len);
        close(fd);
        if (buf) {
            for (char *p = buf; *p; ) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                if (strncmp(p, "names=", 6) == 0) {
                    size_t n = strcspn(p + 6, "\r\n");
                    if (n >= namesz) n = namesz - 1;
                    memcpy(names, p + 6, n);
                    names[n] = 0;
                } else if (strncmp(p, "current=", 8) == 0) {
                    *current = atoi(p + 8);
                }
                p = nl ? nl + 1 : p + strlen(p);
            }
            free(buf);
        }
    }

    const char *env = getenv("CDE_WS_NAMES");
    if (env && *env) {
        size_t n = strlen(env);
        if (n >= namesz) n = namesz - 1;
        memcpy(names, env, n);
        names[n] = 0;
    }
    env = getenv("CDE_WS_CURRENT");
    if (env && *env) *current = atoi(env);
}

/* Publish the workspace list and current workspace onto a synthetic WM
 * window. */
static void mw_set_workspace_props(Display *d, MwWindow *wm)
{
    char names_buf[512];
    int current = 0;
    mw_read_workspace_state(names_buf, sizeof names_buf, &current);

    char *names = strdup(names_buf);
    if (!names) return;
    Atom ws[64];
    int nws = 0;
    char *save_tok = NULL;
    for (char *tok = strtok_r(names, ",", &save_tok); tok && nws < 64;
         tok = strtok_r(NULL, ",", &save_tok)) {
        while (*tok == ' ' || *tok == '\t') tok++;
        if (*tok) ws[nws++] = mw_intern_atom(d, tok, False);
    }
    free(names);
    if (current < 0 || current >= nws) current = 0;
    if (nws <= 0) return;

    uint32_t list[64];
    for (int i = 0; i < nws; i++) list[i] = (uint32_t)ws[i];
    Atom pl = mw_intern_atom(d, "_DT_WORKSPACE_LIST", False);
    mw_set_prop(d, wm, pl, XA_ATOM, 32, (const unsigned char *)list,
                (unsigned long)nws);

    uint32_t cur = (uint32_t)ws[current];
    Atom pc = mw_intern_atom(d, "_DT_WORKSPACE_CURRENT", False);
    mw_set_prop(d, wm, pc, XA_ATOM, 32, (const unsigned char *)&cur, 1);
}

/* Refresh a synthetic WM window's workspace properties from the current WSM
 * state.  Only a window carrying the synthetic list is the WM window. */
void mw_refresh_workspace_props(Display *d, MwWindow *win)
{
    Atom pl = mw_intern_atom(d, "_DT_WORKSPACE_LIST", false);
    if (mw_get_prop(d, win, pl))
        mw_set_workspace_props(d, win);
}

void mw_cde_before_prop_get(Display *d, MwWindow *win, Atom property)
{
    Atom ws_list = mw_intern_atom(d, "_DT_WORKSPACE_LIST", true);
    Atom ws_cur  = mw_intern_atom(d, "_DT_WORKSPACE_CURRENT", true);
    if ((ws_list != None && property == ws_list) ||
        (ws_cur != None && property == ws_cur))
        mw_refresh_workspace_props(d, win);
}

void mw_cde_patch_smprop(Display *d, Atom property, int format,
                         unsigned long nitems, unsigned char *data)
{
    if (property == mw_intern_atom(d, "_DT_SM_WINDOW_INFO", false) &&
        format == 32 && nitems >= 2 && data) {
        /* Substitute our local proxy window for the manager's. */
        uint32_t v = (uint32_t)mw_smprop_proxy_window(d);
        memcpy(data + 4, &v, 4);                /* element 1 == smWindow */
    }
}

bool mw_cde_smprop_ready(const char *pname, const char *store_buf,
                         bool (*has_prop)(const char *, const char *))
{
    /* dtstyle treats a present _DT_SM_WINDOW_INFO as "the session manager is
     * here", then insists on its state and screen-saver settings and exits if
     * they are missing.  A manager that has not published those is worse than
     * none, so do not offer the window until it has. */
    if (strcmp(pname, "_DT_SM_WINDOW_INFO") == 0 &&
        (!has_prop(store_buf, "_DT_SM_STATE_INFO") ||
         !has_prop(store_buf, "_DT_SM_SAVER_INFO")))
        return false;
    return true;
}

const char *mw_cde_motif_helper(void)
{
    const char *helper = mw_secure_getenv("CDE_MOTIF_HELPER");
    return (helper && *helper) ? helper : NULL;
}

void mw_init_wm_window(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    MwWindow *root = mw_window(d, MWSCR(d)->root);
    if (!root) return;

    /* Advertise the ToolTalk session on the root window, as a real X server's
     * session manager does. */
    {
        const char *tt = getenv("TT_SESSION");
        if (tt && *tt) {
            Atom a1 = mw_intern_atom(d, "_SUN_TT_SESSION", False);
            Atom a2 = mw_intern_atom(d, "TT_SESSION", False);
            mw_set_prop(d, root, a1, XA_STRING, 8,
                        (const unsigned char *)tt, strlen(tt));
            mw_set_prop(d, root, a2, XA_STRING, 8,
                        (const unsigned char *)tt, strlen(tt));
        }
    }

    /* Consume CDE_NO_WM_INFO once so dtwm can claim the screen without passing
     * the opt-out on to child apps it launches. */
    static int no_wm_info = -1;
    if (no_wm_info < 0) {
        no_wm_info = getenv("CDE_NO_WM_INFO") ? 1 : 0;
        if (no_wm_info)
            unsetenv("CDE_NO_WM_INFO");
    }
    if (no_wm_info) return;

    MwWindow *wm = mw_create_window(d, root->id, 0, 0, 1, 1, 0, 24,
                                    InputOutput, &dp->visual, 0, NULL);
    if (!wm) return;

    Atom mwm_info = mw_intern_atom(d, "_MOTIF_WM_INFO", False);
    uint32_t info[2];
    info[0] = 1;                  /* flags */
    info[1] = (uint32_t)wm->id;   /* wmWindow */
    mw_set_prop(d, root, mwm_info, mwm_info, 32, (const unsigned char *)info, 2);

    mw_set_workspace_props(d, wm);

    /* Minimal EWMH identification so toolkits enable _NET_WM_MOVERESIZE etc. */
    {
        Atom supported = mw_intern_atom(d, "_NET_SUPPORTED", False);
        Atom check     = mw_intern_atom(d, "_NET_SUPPORTING_WM_CHECK", False);
        unsigned long atoms[16];
        int n = 0;
        atoms[n++] = supported;
        atoms[n++] = check;
        atoms[n++] = mw_intern_atom(d, "_NET_WM_NAME", False);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_MOVERESIZE", False);
        atoms[n++] = mw_intern_atom(d, "_NET_CLOSE_WINDOW", False);
        atoms[n++] = mw_intern_atom(d, "_NET_ACTIVE_WINDOW", False);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE", False);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", False);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", False);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
        XChangeProperty(d, root->id, supported, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)atoms, n);
        unsigned long wid = wm->id;
        XChangeProperty(d, root->id, check, XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wid, 1);
        XChangeProperty(d, wm->id, check, XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wid, 1);
        const char *name = "xlib-wayland";
        XChangeProperty(d, wm->id, mw_intern_atom(d, "_NET_WM_NAME", False),
                        mw_intern_atom(d, "UTF8_STRING", False), 8,
                        PropModeReplace, (const unsigned char *)name,
                        (int)strlen(name));
    }
}
