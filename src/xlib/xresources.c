/* xresources.c — build the X resource database from the standard sources and
 * publish it as the root window's RESOURCE_MANAGER property.
 *
 * X clients get their defaults from the RESOURCE_MANAGER property (XV reads it
 * directly) and from XResourceManagerString (which Xt/Motif use).  With no X
 * server and no xrdb, nothing populates it, so applications lose all their
 * resource-driven configuration.  We synthesise it from the usual files.
 */
#include "mw_safe.h"
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <limits.h>

static bool xres_reserve(char *__bidi_indexable _Nullable *buf, size_t *len,
                         size_t *cap, size_t need)
{
    if (need <= *cap && *buf) return true;
    size_t ncap = *cap ? *cap : 4096;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) { ncap = need; break; }
        ncap *= 2;
    }
    if (ncap < need || ncap == 0) return false;
    char *__bidi_indexable nb = malloc(ncap);
    if (!nb) return false;
    if (*buf)
        for (size_t i = 0; i < *len; i++) nb[i] = (*buf)[i];
    free(*buf);
    *buf = nb;
    *cap = ncap;
    return true;
}

/* Append n bytes, then a newline unless they already end with one. */
static void append_str(char *__bidi_indexable _Nullable *buf, size_t *len,
                       size_t *cap, const char *__bidi_indexable s, size_t n)
{
    if (n > SIZE_MAX - 2 || *len > SIZE_MAX - n - 2) return;
    if (!xres_reserve(buf, len, cap, *len + n + 2)) return;
    char *__bidi_indexable b = *buf;
    if (!b) return;
    for (size_t i = 0; i < n; i++)
        b[*len + i] = s[i];
    *len += n;
    if (n == 0 || s[n - 1] != '\n')
        b[(*len)++] = '\n';
    b[*len] = 0;
}

/* A resource file goes in as it is.  Reading it line by line and adding a
 * newline to each (fgets keeps its own) turned "...\\<newline>" into a
 * continuation onto an empty line, cutting every multi-line resource (Motif
 * translation tables) short, and split lines longer than the buffer. */
#define XRES_FILE_MAX ((size_t)4 << 20)

static void append_file(char *__bidi_indexable _Nullable *buf, size_t *len,
                        size_t *cap, const char *__null_terminated path)
{
    if (!path || !*path) return;
    FILE *__single f = ((FILE *__single)(fopen(path, "r")));
    if (!f) return;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
        fclose(f);
        return;
    }
    char *__bidi_indexable text = malloc(65536);
    if (!text) { fclose(f); return; }
    size_t tl = 0, tc = 65536;
    for (;;) {
        if (tl >= XRES_FILE_MAX) break;
        if (tl == tc) {
            size_t nc = tc * 2;
            if (nc > XRES_FILE_MAX) nc = XRES_FILE_MAX;
            char *__bidi_indexable nt = malloc(nc);
            if (!nt) { free(text); fclose(f); return; }
            for (size_t i = 0; i < tl; i++) nt[i] = text[i];
            free(text);
            text = nt;
            tc = nc;
        }
        _Slice(char, space, text, tl, tc - tl);
        (void)space_n;
        size_t n = fread(space, 1, space_n, f);
        if (n == 0) break;
        tl += n;
    }
    fclose(f);
    if (tl) append_str(buf, len, cap, text, tl);
    free(text);
}

struct XresName {
    char *__null_terminated name;
    struct XresName *_Nullable next;
};

static struct XresName *_Nullable
names_add(struct XresName *_Nullable head, const char *__counted_by(n) name, size_t n)
{
    char *__null_terminated copy = mw_strdup_bounded(name, n);
    if (!copy) return head;
    struct XresName *node = calloc(1, sizeof *node);
    if (!node) { free(copy); return head; }
    node->name = copy;
    if (!head || strcmp(node->name, head->name) < 0) {
        node->next = head;
        return node;
    }
    struct XresName *cur = head;
    while (cur->next && strcmp(node->name, cur->next->name) >= 0)
        cur = cur->next;
    node->next = cur->next;
    cur->next = node;
    return head;
}

static void append_dir(char *__bidi_indexable _Nullable *buf, size_t *len,
                       size_t *cap, const char *__null_terminated dir)
{
    if (!dir) return;
    struct stat st;
    if (stat(dir, &st) != 0) return;
    if (S_ISREG(st.st_mode)) { append_file(buf, len, cap, dir); return; }
    if (!S_ISDIR(st.st_mode)) return;
    char *dir_s = mw_abi_str(dir);
    if (!dir_s) return;
    DIR *__single _Nullable d = opendir(dir_s);
    if (!d) return;
    struct XresName *_Nullable names = NULL;
    for (;;) {
        struct dirent *_Nullable ent = readdir(d);
        if (!ent) break;
        if (ent->d_name[0] == '.') continue;
        size_t n = 0;
        while (n < sizeof ent->d_name && ent->d_name[n]) n++;
        if (n == 0 || n >= sizeof ent->d_name) continue;
        names = names_add(names, ent->d_name, n);
    }
    closedir(d);
    const char *__bidi_indexable dv = __null_terminated_to_indexable(dir);
    char path[PATH_MAX];
    for (struct XresName *it = names; it; ) {
        struct XresName *next = it->next;
        const char *__bidi_indexable nm = __null_terminated_to_indexable(it->name);
        size_t di = 0;
        while (dv[di] && di + 1 < sizeof path)
            path[di] = dv[di], di++;
        if (di + 1 < sizeof path)
            path[di++] = '/';
        for (size_t j = 0; nm[j] && di + 1 < sizeof path; j++)
            path[di++] = nm[j];
        path[di] = 0;
        struct stat es;
        if (stat(path, &es) == 0 && S_ISREG(es.st_mode))
            append_file(buf, len, cap, path);
        free(it->name);
        free(it);
        it = next;
    }
}
void mw_load_resources(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char *__bidi_indexable _Nullable buf = NULL;
    size_t len = 0, cap = 0;

    char path[PATH_MAX];
    const char *__null_terminated _Nullable home = mw_getenv("HOME");
    const char *__null_terminated _Nullable xenv =
        mw_secure_getenv("XENVIRONMENT");

    /* System-wide defaults first, then per-user (later entries win on
     * conflicting resources in Xrm's last-write-wins model). */
    append_dir(&buf, &len, &cap, "/etc/X11/Xresources");
    append_dir(&buf, &len, &cap, "/usr/share/X11/Xresources");

    if (home) {
        snprintf(path, sizeof path, "%s/.Xresources", home);
        append_file(&buf, &len, &cap, path);
    }
    if (xenv) {
        append_file(&buf, &len, &cap, xenv);
    } else if (home) {
        snprintf(path, sizeof path, "%s/.Xdefaults", home);
        append_file(&buf, &len, &cap, path);
    }

    /* A session resource file that does not depend on the environment of the
     * client.  Every client has its own private display/database here, so a
     * process started without XENVIRONMENT (e.g. an action launched from a
     * File Manager menu) would otherwise lose the session's defaults -- which
     * is what made DtTerm fall back to a single core font and draw only a
     * quarter of each multibyte string.  Applied last so the session wins over
     * the user's generic files. */
    append_file(&buf, &len, &cap, "/etc/xlib-wayland/Xresources");
    append_dir(&buf, &len, &cap, "/usr/share/xlib-wayland/Xresources");
    const char *__null_terminated _Nullable xdg = mw_getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        snprintf(path, sizeof path, "%s/xlib-wayland/Xresources", xdg);
        append_file(&buf, &len, &cap, path);
    } else if (home) {
        snprintf(path, sizeof path, "%s/.config/xlib-wayland/Xresources", home);
        append_file(&buf, &len, &cap, path);
    }

    if (!buf) {
        char *__bidi_indexable dup = malloc(1);
        if (dup) dup[0] = 0;
        buf = dup;
        len = 0;
        cap = 1;
    }

    /* The session manager's colour server (dtsession) publishes the CDE palette
     * as RESOURCE_MANAGER.  Every client here runs its own X server, so that
     * write is invisible to the others; it reaches them through the shared
     * property store (see smprops.c).  Merged after the files so the palette
     * wins over the file defaults on conflicting resources, while everything
     * the files set (fonts, per-application defaults) is kept. */
    Atom rm = mw_intern_atom(d, "RESOURCE_MANAGER", False);
    if (mw_smprop_is_shared(d, rm)) {
        Atom st = None;
        int sf = 0;
        unsigned long sn = 0;
        unsigned char *__single sd = ((unsigned char *__single)(NULL));
        if (mw_smprop_lookup(d, rm, &st, &sf, &sn, &sd)) {
            if (sd && sn > 0) {
                const char *__bidi_indexable sdv =
                    (const char *)mw_xlib_text_bytes(sd, (size_t)sn);
                append_str(&buf, &len, &cap, sdv, (size_t)sn);
            }
            free(sd);
        }
    }

    free(dp->xdefaults);
    dp->xdefaults = buf;

    /* Publish as RESOURCE_MANAGER on the root window (what clients read). */
    Window root = MWSCR(d)->root;
    if (root) {
        Atom ra = mw_intern_atom(d, "RESOURCE_MANAGER", False);
        const unsigned char *__bidi_indexable raw =
            buf ? mw_xlib_text_bytes(buf, len) : NULL;
        MwWindow *__single _Nullable root_win = mw_window(d, root);
        if (root_win)
            mw_set_prop(d, root_win, ra, XA_STRING, 8,
                        raw, (unsigned long)len);
    }
}
