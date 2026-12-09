/* xcursor_io.h — shared Xcursor file & theme lookup helpers.
 *
 * Included by both src/xlib/cursor.c (for XFixesGetCursorImage) and
 * src/xcursor/xcursor.c (libXcursor) so the Xcursor binary format and
 * XCURSOR_PATH / index.theme Inherits= walker exist in one place without
 * adding private exports to libX11.so.6.
 */
#ifndef MW_XCURSOR_IO_H
#define MW_XCURSOR_IO_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MW_XCUR_MAGIC            0x72756358u /* "Xcur" */
#define MW_XCUR_IMAGE_TYPE       0xfffd0002u
#define MW_XCUR_HEADER_LEN       16u
#define MW_XCUR_IMAGE_HEADER_LEN 36u
#define MW_XCUR_IMAGE_MAX_SIZE   0x7fffu
#define MW_XCUR_MAX_TOC          0x10000u

static inline uint32_t mw_xcur_rd32(const unsigned char *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static inline const char *mw_xcur_default_path(void)
{
    const char *env = getenv("XCURSOR_PATH");
    return (env && *env)
        ? env
        : "~/.local/share/icons:~/.icons:/usr/share/icons:/usr/share/pixmaps";
}

/* Join dir (len bytes, "~" expanded) + "/" + a + b + c, or NULL. */
static inline char *mw_xcur_path_join(const char *dir, size_t len,
                                      const char *a, const char *b,
                                      const char *c)
{
    const char *home = "";
    if (len && dir[0] == '~' && (len == 1 || dir[1] == '/')) {
        home = getenv("HOME");
        if (!home) return NULL;
        dir++;
        len--;
    }
    size_t n = strlen(home) + len + strlen(a) + strlen(b) + strlen(c) + 2;
    char *s = malloc(n);
    if (s) snprintf(s, n, "%s%.*s/%s%s%s", home, (int)len, dir, a, b, c);
    return s;
}

/* Read the Inherits= value from dir/theme/index.theme, or NULL. */
static inline char *mw_xcur_theme_inherits(const char *dir, size_t len,
                                           const char *theme)
{
    char *path = mw_xcur_path_join(dir, len, theme, "/index.theme", "");
    FILE *f = path ? fopen(path, "r") : NULL;
    free(path);
    if (!f) return NULL;
    char line[1024], *result = NULL;
    while (!result && fgets(line, sizeof line, f)) {
        if (strncmp(line, "Inherits", 8) != 0) continue;
        char *p = line + 8;
        while (*p == ' ' || *p == '\t') p++;
        if (*p++ != '=') continue;
        p[strcspn(p, "\r\n")] = 0;
        result = strdup(p);
    }
    fclose(f);
    return result;
}

/* Open <dir>/<theme>/cursors/<name> along `search_path`, recursively
 * following `Inherits=` in index.theme up to `depth`. */
static inline FILE *mw_xcur_scan_theme(const char *theme, const char *name,
                                       const char *search_path, int depth)
{
    if (!theme || !*theme || !name || !*name || depth > 16) return NULL;
    if (strchr(theme, '/') || strchr(name, '/') ||
        strcmp(theme, "..") == 0 || strcmp(name, "..") == 0 ||
        strcmp(theme, ".") == 0 || strcmp(name, ".") == 0)
        return NULL;
    if (!search_path || !*search_path) search_path = mw_xcur_default_path();

    FILE *f = NULL;
    char *inherits = NULL;
    const char *p = search_path;
    while (!f && p) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len) {
            char *full = mw_xcur_path_join(p, len, theme, "/cursors/", name);
            if (full) { f = fopen(full, "rb"); free(full); }
            if (!f && !inherits)
                inherits = mw_xcur_theme_inherits(p, len, theme);
        }
        p = colon ? colon + 1 : NULL;
    }
    for (char *s = inherits, *tok;
         !f && s && (tok = strtok_r(s, ",; \t", &s)); ) {
        if (strcmp(tok, theme) != 0)
            f = mw_xcur_scan_theme(tok, name, search_path, depth + 1);
    }
    free(inherits);
    return f;
}

/* Read the first image of the nominal size nearest `size` from an open Xcursor
 * file.  Returns a malloc'd ARGB pixel array, or NULL on error. */
static inline uint32_t *mw_xcur_read_best_image(FILE *f, int size,
                                                int *w, int *h,
                                                int *xhot, int *yhot)
{
    if (!f) return NULL;
    unsigned char *buf = NULL;
    size_t len = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > (long)MW_XCUR_HEADER_LEN && n < (16l << 20) &&
            fseek(f, 0, SEEK_SET) == 0 &&
            (buf = malloc((size_t)n)) &&
            fread(buf, 1, (size_t)n, f) == (size_t)n)
            len = (size_t)n;
    }
    uint32_t *out = NULL;
    if (!len || mw_xcur_rd32(buf) != MW_XCUR_MAGIC) goto done;
    uint32_t hdr = mw_xcur_rd32(buf + 4);
    uint32_t ntoc = mw_xcur_rd32(buf + 12);
    if (hdr < MW_XCUR_HEADER_LEN || hdr > len ||
        ntoc > MW_XCUR_MAX_TOC || ntoc > (len - hdr) / 12)
        goto done;
    uint32_t target = size > 0 ? (uint32_t)size : 0;
    uint32_t best = 0, best_dist = UINT32_MAX, pos = 0;
    for (uint32_t i = 0; i < ntoc; i++) {
        const unsigned char *t = buf + hdr + i * 12;
        if (mw_xcur_rd32(t) != MW_XCUR_IMAGE_TYPE) continue;
        uint32_t sub = mw_xcur_rd32(t + 4);
        uint32_t dist = sub > target ? sub - target : target - sub;
        if (!pos || dist < best_dist) {
            best = sub;
            best_dist = dist;
            pos = mw_xcur_rd32(t + 8);
        }
    }
    (void)best;
    if (!pos || pos > len || len - pos < MW_XCUR_IMAGE_HEADER_LEN) goto done;
    const unsigned char *c = buf + pos;
    uint32_t cw = mw_xcur_rd32(c + 16), ch = mw_xcur_rd32(c + 20);
    if (mw_xcur_rd32(c + 4) != MW_XCUR_IMAGE_TYPE || cw == 0 || ch == 0 ||
        cw > MW_XCUR_IMAGE_MAX_SIZE || ch > MW_XCUR_IMAGE_MAX_SIZE ||
        (len - pos - MW_XCUR_IMAGE_HEADER_LEN) / 4 / cw < ch)
        goto done;
    out = malloc((size_t)cw * ch * 4);
    if (!out) goto done;
    for (size_t i = 0; i < (size_t)cw * ch; i++)
        out[i] = mw_xcur_rd32(c + MW_XCUR_IMAGE_HEADER_LEN + i * 4);
    *w = (int)cw;
    *h = (int)ch;
    *xhot = (int)mw_xcur_rd32(c + 24);
    *yhot = (int)mw_xcur_rd32(c + 28);
done:
    free(buf);
    return out;
}

#endif /* MW_XCURSOR_IO_H */
