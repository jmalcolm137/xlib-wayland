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

/* Append n bytes, then a newline unless they already end with one. */
static void append_str(char *_Nullable *buf, size_t *len, size_t *cap,
                       const char *s _Noescape, size_t n)
{
    if (n > SIZE_MAX - 2 || *len > SIZE_MAX - n - 2) return;
    if (!MW_GROW(*buf, *cap, *len + n + 2)) return;
    char *b = MW_FORGE_PTR(char *, *buf);
    for (size_t i = 0; i < n; i++)
        *MW_AT(char, b, *len + i) = *MW_AT(const char, s, i);
    *len += n;
    if (n == 0 || *MW_AT(const char, s, n - 1) != '\n')
        *MW_AT(char, b, (*len)++) = '\n';
    *MW_AT(char, b, *len) = 0;
}

/* A resource file goes in as it is.  Reading it line by line and adding a
 * newline to each (fgets keeps its own) turned "...\\<newline>" into a
 * continuation onto an empty line, cutting every multi-line resource (Motif
 * translation tables) short, and split lines longer than the buffer. */
#define XRES_FILE_MAX ((size_t)4 << 20)

static void append_file(char *_Nullable *buf, size_t *len, size_t *cap,
                        const char *__null_terminated path)
{
    if (!path || !*path) return;
    FILE *__single f = ((FILE *__single)(fopen(path, "r")));
    if (!f) return;
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || !S_ISREG(st.st_mode)) {
        fclose(f);
        return;
    }
    char *__single _Nullable text_raw = malloc(65536);
    if (!text_raw) { fclose(f); return; }
    char *text = MW_FORGE_PTR(char *, text_raw);
    size_t tl = 0, tc = 65536;
    for (;;) {
        if (tl >= XRES_FILE_MAX) break;
        if (tl == tc) {
            size_t nc = tc * 2;
            if (nc > XRES_FILE_MAX) nc = XRES_FILE_MAX;
            char *__single _Nullable nt_raw = malloc(nc);
            if (!nt_raw) { free(text); fclose(f); return; }
            for (size_t i = 0; i < tl; i++)
                *MW_AT(char, nt_raw, i) = *MW_AT(const char, text, i);
            free(text);
            text = MW_FORGE_PTR(char *, nt_raw);
            tc = nc;
        }
        size_t n = fread(MW_AT(char, text, tl), 1, tc - tl, f);
        if (n == 0) break;
        tl += n;
    }
    fclose(f);
    if (tl) append_str(buf, len, cap, text, tl);
    free(text);
}

static int xres_alphasort(const struct dirent **a, const struct dirent **b)
{
    return alphasort(a, b);
}

static void append_dir(char *_Nullable *buf, size_t *len, size_t *cap,
                       const char *__null_terminated dir)
{
    if (!dir) return;
    struct stat st;
    if (stat(dir, &st) != 0) return;
    if (S_ISREG(st.st_mode)) { append_file(buf, len, cap, dir); return; }
    if (!S_ISDIR(st.st_mode)) return;
    struct dirent **__single _Nullable list = NULL;
    int n = scandir(dir, &list, NULL, xres_alphasort);
    if (n < 0) return;
    char path[PATH_MAX];
    for (int i = 0; i < n; i++) {
        struct dirent *ent = *MW_AT(struct dirent *, list, (size_t)i);
        if (*MW_AT(const char, ent->d_name, 0) != '.') {
            const char *__bidi_indexable dv = __null_terminated_to_indexable(dir);
            size_t di = 0;
            while (dv[di] && di + 1 < sizeof path)
                path[di] = dv[di], di++;
            if (di + 1 < sizeof path)
                path[di++] = '/';
            for (size_t j = 0;
                 *MW_AT(const char, ent->d_name, j) && di + 1 < sizeof path;
                 j++)
                path[di++] = *MW_AT(const char, ent->d_name, j);
            path[di] = 0;
            struct stat es;
            if (stat(path, &es) == 0 && S_ISREG(es.st_mode))
                append_file(buf, len, cap, path);
        }
        free(*MW_AT(struct dirent *, list, (size_t)i));
    }
    free(list);
}

void mw_load_resources(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char *__single _Nullable buf = NULL;
    size_t len = 0, cap = 0;

    char path[PATH_MAX];
    const char *__single _Nullable home_raw = mw_getenv("HOME");
    const char *__null_terminated _Nullable home =
        home_raw ? MW_FORGE_PTR(const char *__null_terminated, home_raw) : NULL;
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
    const char *__single _Nullable xdg_raw = mw_getenv("XDG_CONFIG_HOME");
    const char *__null_terminated _Nullable xdg =
        xdg_raw ? MW_FORGE_PTR(const char *__null_terminated, xdg_raw) : NULL;
    if (xdg && *xdg) {
        snprintf(path, sizeof path, "%s/xlib-wayland/Xresources", xdg);
        append_file(&buf, &len, &cap, path);
    } else if (home) {
        snprintf(path, sizeof path, "%s/.config/xlib-wayland/Xresources", home);
        append_file(&buf, &len, &cap, path);
    }

    if (!buf) {
        char *dup = strdup("");
        buf = dup ? MW_FORGE_PTR(char *, dup) : NULL;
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
            if (sd && sn > 0)
                append_str(&buf, &len, &cap,
                           MW_FORGE_PTR(const char *, sd),
                           (size_t)sn);
            free(sd);
        }
    }

    free(dp->xdefaults);
    dp->xdefaults = buf;

    /* Publish as RESOURCE_MANAGER on the root window (what clients read). */
    Window root = MWSCR(d)->root;
    if (root) {
        Atom ra = mw_intern_atom(d, "RESOURCE_MANAGER", False);
        mw_set_prop(d, mw_window(d, root), ra, XA_STRING, 8,
                    MW_FORGE_PTR(const unsigned char *, buf), (unsigned long)len);
    }
}
