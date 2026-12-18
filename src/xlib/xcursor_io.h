/* xcursor_io.h — shared Xcursor file & theme lookup helpers.
 *
 * Included by both src/xlib/cursor.c (for XFixesGetCursorImage) and
 * src/xcursor/xcursor.c (libXcursor) so the Xcursor binary format and
 * XCURSOR_PATH / index.theme Inherits= walker exist in one place without
 * adding private exports to libX11.so.6.
 */
#ifndef MW_XCURSOR_IO_H
#define MW_XCURSOR_IO_H

#include "mw_safe.h"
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
    return (uint32_t)*MW_AT(const unsigned char, p, 0)
         | ((uint32_t)*MW_AT(const unsigned char, p, 1) << 8)
         | ((uint32_t)*MW_AT(const unsigned char, p, 2) << 16)
         | ((uint32_t)*MW_AT(const unsigned char, p, 3) << 24);
}

static inline const char *__null_terminated _Nullable mw_xcur_default_path(void)
{
    const char *__null_terminated _Nullable env = getenv("XCURSOR_PATH");
    return (env && env[0])
        ? env
        : "~/.local/share/icons:~/.icons:/usr/share/icons:/usr/share/pixmaps";
 }

/* Join dir (len bytes, "~" expanded) + "/" + a + b + c, or NULL. */
static inline char *__null_terminated _Nullable mw_xcur_path_join(
    const char *__sized_by(len) dir, size_t len,
    const char *__null_terminated a, const char *__null_terminated b,
    const char *__null_terminated c)
{
    const char *__null_terminated home = "";
    if (len && dir[0] == '~' && (len == 1 || dir[1] == '/')) {
        const char *__null_terminated _Nullable h = getenv("HOME");
        if (!h) return NULL;
        home = h;
        dir = dir + 1;
        len--;
    }
    size_t hl = strlen(home), al = strlen(a), bl = strlen(b), cl = strlen(c);
    size_t n = hl + len + al + bl + cl + 2;
    char *__bidi_indexable s = malloc(n);
    if (!s) return NULL;
    size_t o = 0;
    const char *__bidi_indexable hi = __null_terminated_to_indexable(home);
    for (size_t i = 0; i < hl; i++) s[o++] = hi[i];
    for (size_t i = 0; i < len; i++) s[o++] = dir[i];
    s[o++] = '/';
    const char *__bidi_indexable ai = __null_terminated_to_indexable(a);
    for (size_t i = 0; i < al; i++) s[o++] = ai[i];
    const char *__bidi_indexable bi = __null_terminated_to_indexable(b);
    for (size_t i = 0; i < bl; i++) s[o++] = bi[i];
    const char *__bidi_indexable ci = __null_terminated_to_indexable(c);
    for (size_t i = 0; i < cl; i++) s[o++] = ci[i];
    s[o] = 0;
    char *result = strndup(s, o);
    free(s);
    return result;
 }

/* Read the Inherits= value from dir/theme/index.theme, or NULL. */
static inline char *__null_terminated _Nullable mw_xcur_theme_inherits(
    const char *__sized_by(len) dir, size_t len,
    const char *__null_terminated theme)
{
    char *__null_terminated _Nullable path = mw_xcur_path_join(dir, len, theme, "/index.theme", "");
    FILE *__single f = ((FILE *__single)(path ? fopen(path, "r") : NULL));
    free(path);
    if (!f) return NULL;
    char line[1024];
    char *__null_terminated _Nullable result = NULL;
    while (!result && fgets(line, sizeof line, f)) {
        if (strncmp(line, "Inherits", 8) != 0) continue;
        char *__bidi_indexable p = line;
        size_t off = 8;
        while (p[off] == ' ' || p[off] == '\t') off++;
        if (p[off] != '=') continue;
        off++;
        size_t end = off;
        while (p[end] && p[end] != '\r' && p[end] != '\n') end++;
        char val[1024];
        size_t vlen = end - off;
        if (vlen >= sizeof val) vlen = sizeof val - 1;
        for (size_t i = 0; i < vlen; i++) val[i] = p[off + i];
        val[vlen] = 0;
        result = strdup(val);
    }
    fclose(f);
    return result;
 }

/* Open <dir>/<theme>/cursors/<name> along `search_path`, recursively
 * following `Inherits=` in index.theme up to `depth`. */
static inline FILE *__single _Nullable mw_xcur_scan_theme(
    const char *__null_terminated _Nullable theme,
    const char *__null_terminated _Nullable name,
    const char *__null_terminated _Nullable search_path, int depth)
{
    if (!theme || !*theme || !name || !*name || depth > 16) return NULL;
    if (strchr(theme, '/') || strchr(name, '/') ||
        strcmp(theme, "..") == 0 || strcmp(name, "..") == 0 ||
        strcmp(theme, ".") == 0 || strcmp(name, ".") == 0)
        return NULL;
    const char *__null_terminated _Nullable effective = search_path;
    if (!effective || !*effective) effective = mw_xcur_default_path();
    if (!effective) return NULL;
    const char *__null_terminated spath = effective;

    FILE *__single _Nullable f = NULL;
    char *__null_terminated _Nullable inherits = NULL;
    const char *__bidi_indexable sp = __null_terminated_to_indexable(spath);
    size_t pos = 0;
    while (!f && sp[pos]) {
        size_t start = pos;
        while (sp[pos] && sp[pos] != ':') pos++;
        size_t len = pos - start;
        if (len) {
            char *__bidi_indexable dir = malloc(len + 1);
            if (dir) {
                for (size_t i = 0; i < len; i++) dir[i] = sp[start + i];
                dir[len] = 0;
                char *__null_terminated _Nullable full =
                    mw_xcur_path_join(dir, len, theme, "/cursors/", name);
                if (full) { f = fopen(full, "rb"); free(full); }
                if (!f && !inherits)
                    inherits = mw_xcur_theme_inherits(dir, len, theme);
                free(dir);
            }
        }
        if (sp[pos] == ':') pos++;
    }

    if (inherits) {
        char *__bidi_indexable inh = __null_terminated_to_indexable(inherits);
        size_t ip = 0;
        char tok[512];
        while (!f && inh[ip]) {
            while (inh[ip] &&
                   (inh[ip] == ',' || inh[ip] == ';' ||
                    inh[ip] == ' ' || inh[ip] == '\t')) ip++;
            if (!inh[ip]) break;
            size_t start = ip;
            while (inh[ip] && inh[ip] != ',' && inh[ip] != ';' &&
                   inh[ip] != ' ' && inh[ip] != '\t') ip++;
            size_t tlen = ip - start;
            if (tlen >= sizeof tok) tlen = sizeof tok - 1;
            for (size_t i = 0; i < tlen; i++) tok[i] = inh[start + i];
            tok[tlen] = 0;
            const char *__null_terminated tok_s =
                MW_FORGE_PTR(const char *__null_terminated, tok);
            if (strcmp(tok_s, theme) != 0)
                f = mw_xcur_scan_theme(tok_s, name, spath, depth + 1);
        }
    }
    free(inherits);
    return f;
}

/* Read the first image of the nominal size nearest `size` from an open Xcursor
 * file.  Returns a malloc'd ARGB pixel array, or NULL on error. */
static inline uint32_t *__single _Nullable mw_xcur_read_best_image(
    FILE *f, int size, int *w, int *h, int *xhot, int *yhot)
{
    if (!f) return NULL;
    unsigned char *__bidi_indexable buf = NULL;
    size_t len = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > (long)MW_XCUR_HEADER_LEN && n < (16l << 20) &&
            fseek(f, 0, SEEK_SET) == 0) {
            unsigned char *__bidi_indexable nb = malloc((size_t)n);
            if (nb && fread(nb, 1, (size_t)n, f) == (size_t)n) {
                buf = nb;
                len = (size_t)n;
            } else {
                free(nb);
            }
        }
    }
    uint32_t *__single _Nullable out = NULL;
    if (!len || !buf ||
        mw_xcur_rd32(MW_AT(const unsigned char, buf, 0)) != MW_XCUR_MAGIC)
        goto done;
    uint32_t hdr = mw_xcur_rd32(MW_AT(const unsigned char, buf, 4));
    uint32_t ntoc = mw_xcur_rd32(MW_AT(const unsigned char, buf, 12));
    if (hdr < MW_XCUR_HEADER_LEN || hdr > len ||
        ntoc > MW_XCUR_MAX_TOC || ntoc > (len - hdr) / 12)
        goto done;
    uint32_t target = size > 0 ? (uint32_t)size : 0;
    uint32_t best = 0, best_dist = UINT32_MAX, pos = 0;
    for (uint32_t i = 0; i < ntoc; i++) {
        size_t toff = (size_t)hdr + (size_t)i * 12;
        if (mw_xcur_rd32(MW_AT(const unsigned char, buf, toff)) !=
            MW_XCUR_IMAGE_TYPE) continue;
        uint32_t sub = mw_xcur_rd32(MW_AT(const unsigned char, buf, toff + 4));
        uint32_t dist = sub > target ? sub - target : target - sub;
        if (!pos || dist < best_dist) {
            best = sub;
            best_dist = dist;
            pos = mw_xcur_rd32(MW_AT(const unsigned char, buf, toff + 8));
        }
    }
    (void)best;
    if (!pos || pos > len || len - pos < MW_XCUR_IMAGE_HEADER_LEN) goto done;
    uint32_t cw = mw_xcur_rd32(MW_AT(const unsigned char, buf, (size_t)pos + 16));
    uint32_t ch = mw_xcur_rd32(MW_AT(const unsigned char, buf, (size_t)pos + 20));
    if (mw_xcur_rd32(MW_AT(const unsigned char, buf, (size_t)pos + 4)) !=
            MW_XCUR_IMAGE_TYPE || cw == 0 || ch == 0 ||
        cw > MW_XCUR_IMAGE_MAX_SIZE || ch > MW_XCUR_IMAGE_MAX_SIZE ||
        (len - pos - MW_XCUR_IMAGE_HEADER_LEN) / 4 / cw < ch)
        goto done;
    out = malloc((size_t)cw * ch * 4);
    if (!out) goto done;
    for (size_t i = 0; i < (size_t)cw * ch; i++) {
        size_t off = (size_t)pos + MW_XCUR_IMAGE_HEADER_LEN + i * 4;
        *MW_AT(uint32_t, out, i) = mw_xcur_rd32(MW_AT(const unsigned char, buf, off));
    }
    *w = (int)cw;
    *h = (int)ch;
    *xhot = (int)mw_xcur_rd32(MW_AT(const unsigned char, buf, (size_t)pos + 24));
    *yhot = (int)mw_xcur_rd32(MW_AT(const unsigned char, buf, (size_t)pos + 28));
done:
    free(buf);
    return out;
}

#endif /* MW_XCURSOR_IO_H */
