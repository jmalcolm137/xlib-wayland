/* cde.c — CDE / Motif desktop integration hooks (synthetic WM window,
 * workspace list/current state file, ToolTalk session advertisement).
 */
#include "internal.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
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
    int fd = mw_state_open(state, O_RDONLY, LOCK_SH);
    if (fd >= 0) {
        size_t len = 0;
        char *buf = mw_state_read(fd, 64 * 1024, &len);
        flock(fd, LOCK_UN);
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
    XDisplayImpl *dp = MWD(d);
    if (dp->cde_ws_list == None)
        dp->cde_ws_list = mw_intern_atom(d, "_DT_WORKSPACE_LIST", false);
    if (mw_get_prop(d, win, dp->cde_ws_list))
        mw_set_workspace_props(d, win);
}

void mw_cde_before_prop_get(Display *d, MwWindow *win, Atom property)
{
    XDisplayImpl *dp = MWD(d);
    if ((dp->cde_ws_list != None && property == dp->cde_ws_list) ||
        (dp->cde_ws_cur != None && property == dp->cde_ws_cur))
        mw_refresh_workspace_props(d, win);
}

void mw_cde_patch_smprop(Display *d, Atom property, int format,
                         unsigned long nitems, unsigned char *data)
{
    XDisplayImpl *dp = MWD(d);
    if (dp->cde_sm_win_info == None)
        dp->cde_sm_win_info = mw_intern_atom(d, "_DT_SM_WINDOW_INFO", true);
    if (dp->cde_sm_win_info != None && property == dp->cde_sm_win_info &&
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

static int g_no_wm_info;
static pthread_once_t g_wm_info_once = PTHREAD_ONCE_INIT;

static void check_no_wm_info(void)
{
    /* Read once without calling unsetenv() (which races with concurrent
     * getenv() calls in multi-threaded processes). */
    const char *e = getenv("CDE_NO_WM_INFO");
    g_no_wm_info = (e && *e) ? 1 : 0;
}

void mw_init_wm_window(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    MwWindow *root = mw_window(d, MWSCR(d)->root);
    if (!root) return;

    /* Minimal EWMH identification is always published (independent of CDE
     * opt-outs) so toolkits enable _NET_WM_MOVERESIZE and _NET_WM_STATE. */
    MwWindow *wm = mw_create_window(d, root->id, 0, 0, 1, 1, 0, 24,
                                    InputOutput, &dp->visual, 0, NULL);
    if (!wm) return;

    {
        Atom supported = mw_intern_atom(d, "_NET_SUPPORTED", false);
        Atom check     = mw_intern_atom(d, "_NET_SUPPORTING_WM_CHECK", false);
        unsigned long atoms[16];
        int n = 0;
        atoms[n++] = supported;
        atoms[n++] = check;
        atoms[n++] = mw_intern_atom(d, "_NET_WM_NAME", false);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_MOVERESIZE", false);
        atoms[n++] = mw_intern_atom(d, "_NET_CLOSE_WINDOW", false);
        atoms[n++] = mw_intern_atom(d, "_NET_ACTIVE_WINDOW", false);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE", false);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_FULLSCREEN", false);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_VERT", false);
        atoms[n++] = mw_intern_atom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", false);
        XChangeProperty(d, root->id, supported, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)atoms, n);
        unsigned long wid = wm->id;
        XChangeProperty(d, root->id, check, XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wid, 1);
        XChangeProperty(d, wm->id, check, XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wid, 1);
        const char *name = "xlib-wayland";
        XChangeProperty(d, wm->id, mw_intern_atom(d, "_NET_WM_NAME", false),
                        mw_intern_atom(d, "UTF8_STRING", false), 8,
                        PropModeReplace, (const unsigned char *)name,
                        (int)strlen(name));
    }

    /* Advertise the ToolTalk session on the root window, as a real X server's
     * session manager does. */
    {
        const char *tt = getenv("TT_SESSION");
        if (tt && *tt) {
            Atom a1 = mw_intern_atom(d, "_SUN_TT_SESSION", false);
            Atom a2 = mw_intern_atom(d, "TT_SESSION", false);
            mw_set_prop(d, root, a1, XA_STRING, 8,
                        (const unsigned char *)tt, strlen(tt));
            mw_set_prop(d, root, a2, XA_STRING, 8,
                        (const unsigned char *)tt, strlen(tt));
        }
    }

    pthread_once(&g_wm_info_once, check_no_wm_info);
    if (g_no_wm_info) return;

    Atom mwm_info = mw_intern_atom(d, "_MOTIF_WM_INFO", false);
    uint32_t info[2];
    info[0] = 1;                  /* flags */
    info[1] = (uint32_t)wm->id;   /* wmWindow */
    mw_set_prop(d, root, mwm_info, mwm_info, 32, (const unsigned char *)info, 2);

    dp->cde_ws_list = mw_intern_atom(d, "_DT_WORKSPACE_LIST", false);
    dp->cde_ws_cur  = mw_intern_atom(d, "_DT_WORKSPACE_CURRENT", false);
    mw_set_workspace_props(d, wm);
}
