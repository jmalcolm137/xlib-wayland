#define _GNU_SOURCE 1
/* cde.c — CDE / Motif desktop integration hooks (synthetic WM window,
 * workspace list/current state file, ToolTalk session advertisement).
 */
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdatomic.h>

#ifndef MW_ENABLE_CDE
#define MW_ENABLE_CDE 1
#endif

#if MW_ENABLE_CDE
/* Read the Workspace Manager state: workspace names (comma separated) and the
 * current index.  Precedence is the runtime state file written by the WSM
 * bridge, then the CDE_WS_* environment, then the CDE default of four
 * workspaces. */
static void mw_read_workspace_state(char *__counted_by(namesz) names, size_t namesz,
                                   int *current)
{
    snprintf(names, namesz, "ws0,ws1,ws2,ws3");
    *current = 0;

    const char *__null_terminated state;
    const char *__null_terminated _Nullable env_state =
        mw_secure_getenv("CDE_WSM_STATE");
    char path[1024];
    if (env_state && env_state[0]) {
        state = env_state;
    } else {
        const char *__null_terminated _Nullable rt =
            mw_secure_getenv("XDG_RUNTIME_DIR");
        snprintf(path, sizeof path, "%s/cde-wayland/workspace",
                 (rt && rt[0]) ? rt : "/tmp");
        state = MW_FORGE_PTR(const char *__null_terminated, path);
    }
    int fd = mw_state_open(state, O_RDONLY, LOCK_SH);
    if (fd >= 0) {
        size_t len = 0;
        char *__null_terminated _Nullable buf = mw_state_read(fd, 64 * 1024, &len);
        flock(fd, LOCK_UN);
        close(fd);
        if (buf) {
            const char *__bidi_indexable bi = __null_terminated_to_indexable(buf);
            size_t pos = 0;
            while (bi[pos]) {
                size_t line_start = pos;
                while (bi[pos] && bi[pos] != '\n') pos++;
                size_t line_end = pos;
                size_t line_len = line_end - line_start;
                if (line_len >= 6 &&
                    bi[line_start] == 'n' && bi[line_start + 1] == 'a' &&
                    bi[line_start + 2] == 'm' && bi[line_start + 3] == 'e' &&
                    bi[line_start + 4] == 's' && bi[line_start + 5] == '=') {
                    size_t v_start = line_start + 6;
                    size_t v_end = v_start;
                    while (v_end < line_end && bi[v_end] != '\r') v_end++;
                    size_t n = v_end - v_start;
                    if (n >= namesz) n = namesz - 1;
                    for (size_t i = 0; i < n; i++)
                        *MW_AT(char, names, i) = bi[v_start + i];
                    *MW_AT(char, names, n) = 0;
                } else if (line_len >= 8 &&
                           bi[line_start] == 'c' && bi[line_start + 1] == 'u' &&
                           bi[line_start + 2] == 'r' && bi[line_start + 3] == 'r' &&
                           bi[line_start + 4] == 'e' && bi[line_start + 5] == 'n' &&
                           bi[line_start + 6] == 't' && bi[line_start + 7] == '=') {
                    char num[64];
                    size_t v_start = line_start + 8;
                    size_t v_end = v_start;
                    while (v_end < line_end && bi[v_end] != '\r') v_end++;
                    size_t n = v_end - v_start;
                    if (n >= sizeof num) n = sizeof num - 1;
                    for (size_t i = 0; i < n; i++)
                        *MW_AT(char, num, i) = bi[v_start + i];
                    *MW_AT(char, num, n) = 0;
                    *current = mw_parse_int(MW_FORGE_PTR(const char *, num));
                }
                if (bi[pos] == '\n') pos++;
            }
            free(buf);
        }
    }

    const char *__single _Nullable env_raw = mw_getenv("CDE_WS_NAMES");
    const char *__null_terminated _Nullable env = env_raw ?
        MW_FORGE_PTR(const char *__null_terminated, env_raw) : NULL;
    if (env && *env) {
        const char *__bidi_indexable ev = __null_terminated_to_indexable(env);
        size_t n = strlen(env);
        if (n >= namesz) n = namesz - 1;
        for (size_t i = 0; i < n; i++)
            *MW_AT(char, names, i) = ev[i];
        *MW_AT(char, names, n) = 0;
    }
    env_raw = mw_getenv("CDE_WS_CURRENT");
    env = env_raw ?
        MW_FORGE_PTR(const char *__null_terminated, env_raw) : NULL;
    if (env && *env) *current = mw_parse_int(env);
}
/* Publish the workspace list and current workspace onto a synthetic WM
 * window. */
static void mw_set_workspace_props(Display *d, MwWindow *wm)
{
    char names_buf[512];
    int current = 0;
    mw_read_workspace_state(names_buf, sizeof names_buf, &current);

    Atom ws[64];
    int nws = 0;
    size_t pos = 0;
    char token[512];
    while (names_buf[pos] && nws < 64) {
        size_t start = pos;
        while (names_buf[pos] && names_buf[pos] != ',') pos++;
        size_t end = pos;
        if (names_buf[pos] == ',') pos++;
        while (start < end &&
               (names_buf[start] == ' ' || names_buf[start] == '\t')) start++;
        if (start < end) {
            size_t tlen = end - start;
            if (tlen >= sizeof token) tlen = sizeof token - 1;
            for (size_t i = 0; i < tlen; i++)
                *MW_AT(char, token, i) = names_buf[start + i];
            *MW_AT(char, token, tlen) = 0;
            const char *__null_terminated tok =
                MW_FORGE_PTR(const char *__null_terminated, token);
            *MW_AT(Atom, ws, (size_t)nws) = mw_intern_atom(d, tok, False);
            nws++;
        }
    }
    if (current < 0 || current >= nws) current = 0;
    if (nws <= 0) return;

    uint32_t list[64];
    for (int i = 0; i < nws; i++)
        *MW_AT(uint32_t, list, (size_t)i) = (uint32_t)*MW_AT(Atom, ws, (size_t)i);
    Atom pl = mw_intern_atom(d, "_DT_WORKSPACE_LIST", False);
    mw_set_prop(d, wm, pl, XA_ATOM, 32,
                MW_FORGE_PTR(const unsigned char *, list), (unsigned long)nws);

    uint32_t cur = (uint32_t)*MW_AT(Atom, ws, (size_t)current);
    Atom pc = mw_intern_atom(d, "_DT_WORKSPACE_CURRENT", False);
    mw_set_prop(d, wm, pc, XA_ATOM, 32,
                MW_FORGE_PTR(const unsigned char *, &cur), 1);
}
#endif /* MW_ENABLE_CDE */

/* Refresh a synthetic WM window's workspace properties from the current WSM
 * state.  Only a window carrying the synthetic list is the WM window. */
void mw_refresh_workspace_props(Display *d, MwWindow *win)
{
#if MW_ENABLE_CDE
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cde.ws_list == None)
        dp->cde.ws_list = mw_intern_atom(d, "_DT_WORKSPACE_LIST", false);
    if (mw_get_prop(d, win, dp->cde.ws_list))
        mw_set_workspace_props(d, win);
#else
    (void)d; (void)win;
#endif
 }

void mw_cde_before_prop_get(Display *d, MwWindow *win, Atom property)
{
#if MW_ENABLE_CDE
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if ((dp->cde.ws_list != None && property == dp->cde.ws_list) ||
        (dp->cde.ws_cur != None && property == dp->cde.ws_cur))
        mw_refresh_workspace_props(d, win);
#else
    (void)d; (void)win; (void)property;
#endif
 }

void mw_cde_patch_smprop(Display *d, Atom property, int format,
                         unsigned long nitems, unsigned char *_Nullable data)
{
#if MW_ENABLE_CDE
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->cde.sm_win_info == None)
        dp->cde.sm_win_info = mw_intern_atom(d, "_DT_SM_WINDOW_INFO", true);
    if (dp->cde.sm_win_info != None && property == dp->cde.sm_win_info &&
        format == 32 && nitems >= 2 && data) {
        /* Substitute our local proxy window for the manager's. */
        uint32_t v = (uint32_t)mw_smprop_proxy_window(d);
        *MW_AT(unsigned char, data, 4) = (unsigned char)(v & 0xffu);
        *MW_AT(unsigned char, data, 5) = (unsigned char)((v >> 8) & 0xffu);
        *MW_AT(unsigned char, data, 6) = (unsigned char)((v >> 16) & 0xffu);
        *MW_AT(unsigned char, data, 7) = (unsigned char)((v >> 24) & 0xffu);
    }
#else
    (void)d; (void)property; (void)format; (void)nitems; (void)data;
#endif
}

bool mw_cde_smprop_ready(const char *__null_terminated pname,
                         const char *__null_terminated store_buf,
                         bool (*has_prop)(const char *, const char *))
{
#if MW_ENABLE_CDE
    /* dtstyle treats a present _DT_SM_WINDOW_INFO as "the session manager is
     * here", then insists on its state and screen-saver settings and exits if
     * they are missing.  A manager that has not published those is worse than
     * none, so do not offer the window until it has. */
    if (strcmp(pname, "_DT_SM_WINDOW_INFO") == 0 &&
        (!has_prop(store_buf, "_DT_SM_STATE_INFO") ||
         !has_prop(store_buf, "_DT_SM_SAVER_INFO")))
        return false;
#else
    (void)pname; (void)store_buf; (void)has_prop;
#endif
    return true;
 }

const char *__null_terminated _Nullable mw_cde_motif_helper(void)
{
#if MW_ENABLE_CDE
    const char *__null_terminated _Nullable helper = mw_secure_getenv("CDE_MOTIF_HELPER");
    return (helper && helper[0]) ? helper : NULL;
#else
    return NULL;
#endif
 }

#if MW_ENABLE_CDE
static void spawn_motif_helper(const char *__null_terminated helper,
                               const char *__null_terminated profile,
                               const char *__null_terminated target _Noescape)
{
    pid_t mid = fork();
    if (mid == 0) {
        pid_t pid;
        int rc = mw_posix_spawn_motif(&pid, helper, profile, target);
        _exit(rc == 0 ? 0 : 1);
    }
    if (mid > 0)
        while (waitpid(mid, NULL, 0) < 0 && errno == EINTR) {}
}
#endif

void mw_cde_apply_motif_profiles(unsigned long win_id,
                                 const char *__null_terminated _Nullable title,
                                 const char *__null_terminated _Nullable app_id,
                                 uint32_t mask, bool *sent, uint32_t *prev_mask)
{
#if MW_ENABLE_CDE
    const char *__null_terminated _Nullable helper = mw_cde_motif_helper();
    if (!helper) return;
    if (*sent && mask == *prev_mask) return;
    if (!*sent && mask == 0) {
        *sent = true;
        *prev_mask = 0;
        return;
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: apply_motif 0x%lx mask=0x%x title=%s\n",
                win_id, mask, title ? title : "(none)");

    char target[512];
    if (title && title[0])
        snprintf(target, sizeof target, "/%s", title);
    else if (app_id && app_id[0])
        snprintf(target, sizeof target, "%%%s", app_id);
    else
        return;

    static const char *const prof_names[5] = {
        "cde-decor-noborder",
        "cde-decor-notitle",
        "cde-decor-nomenu",
        "cde-func-min",
        "cde-func-max",
    };

    if (*sent && (*prev_mask & ~mask) != 0)
        spawn_motif_helper(helper, "default", target);
    for (int i = 0; i < 5; i++) {
        if (mask & (1u << i))
            spawn_motif_helper(helper, prof_names[i], target);
    }
    *sent = true;
    *prev_mask = mask;
#else
    (void)win_id; (void)title; (void)app_id; (void)mask;
    (void)sent; (void)prev_mask;
#endif
 }
#if MW_ENABLE_CDE
static _Atomic int g_no_wm_info;
static pthread_once_t g_wm_info_once = PTHREAD_ONCE_INIT;

static void check_no_wm_info(void)
{
    /* Read once without calling unsetenv() (which races with concurrent
     * mw_getenv() calls in multi-threaded processes). */
    const char *__null_terminated _Nullable e = mw_secure_getenv("CDE_NO_WM_INFO");
    atomic_store_explicit(&g_no_wm_info, (e && e[0]) ? 1 : 0,
                          memory_order_relaxed);
 }
#endif

void mw_init_wm_window(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwWindow *__single root = mw_window(d, MWSCR(d)->root);
    if (!root) return;

    /* Minimal EWMH identification is always published (independent of CDE
     * opt-outs) so toolkits enable _NET_WM_MOVERESIZE and _NET_WM_STATE. */
    MwWindow *__single wm = ((MwWindow *__single)(mw_create_window(d, root->id, 0, 0, 1, 1, 0, 24,
                                    InputOutput, &dp->visual, 0, NULL)));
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
                        (const unsigned char *)atoms, n);
        unsigned long wid = wm->id;
        XChangeProperty(d, root->id, check, XA_WINDOW, 32, PropModeReplace,
                        (const unsigned char *)&wid, 1);
        XChangeProperty(d, wm->id, check, XA_WINDOW, 32, PropModeReplace,
                        (const unsigned char *)&wid, 1);
        const char *__null_terminated name = "xlib-wayland";
        XChangeProperty(d, wm->id, mw_intern_atom(d, "_NET_WM_NAME", false),
                        mw_intern_atom(d, "UTF8_STRING", false), 8,
                        PropModeReplace,
                        (const unsigned char *)__null_terminated_to_indexable(name),
                        (int)strlen(name));
    }

#if MW_ENABLE_CDE
    /* Advertise the ToolTalk session on the root window, as a real X server's
     * session manager does. */
    {
        const char *__null_terminated _Nullable tt = mw_secure_getenv("TT_SESSION");
        if (tt && tt[0]) {
            Atom a1 = mw_intern_atom(d, "_SUN_TT_SESSION", false);
            Atom a2 = mw_intern_atom(d, "TT_SESSION", false);
            mw_set_prop(d, root, a1, XA_STRING, 8,
                        (const unsigned char *)__null_terminated_to_indexable(tt),
                        (unsigned long)strlen(tt));
            mw_set_prop(d, root, a2, XA_STRING, 8,
                        (const unsigned char *)__null_terminated_to_indexable(tt),
                        (unsigned long)strlen(tt));
        }
    }

    pthread_once(&g_wm_info_once, check_no_wm_info);
    if (atomic_load_explicit(&g_no_wm_info, memory_order_relaxed)) return;

    Atom mwm_info = mw_intern_atom(d, "_MOTIF_WM_INFO", false);
    uint32_t info[2];
    info[0] = 1;                  /* flags */
    info[1] = (uint32_t)wm->id;   /* wmWindow */
    mw_set_prop(d, root, mwm_info, mwm_info, 32,
                (const unsigned char *)info, 2);

    dp->cde.ws_list = mw_intern_atom(d, "_DT_WORKSPACE_LIST", false);
    dp->cde.ws_cur  = mw_intern_atom(d, "_DT_WORKSPACE_CURRENT", false);
    mw_set_workspace_props(d, wm);
#endif
 }