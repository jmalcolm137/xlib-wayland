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
{__unsafe { 
    return (uint32_t)((const unsigned char *__unsafe_indexable)(p))[0]
         | ((uint32_t)((const unsigned char *__unsafe_indexable)(p))[1] << 8)
         | ((uint32_t)((const unsigned char *__unsafe_indexable)(p))[2] << 16)
         | ((uint32_t)((const unsigned char *__unsafe_indexable)(p))[3] << 24);
 }}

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
static inline FILE *mw_xcur_scan_theme(const char *theme, const char *name,
                                       const char *search_path, int depth)
{__unsafe { 
    if (!theme || !*theme || !name || !*name || depth > 16) return NULL;
    if (strchr(theme, '/') || strchr(name, '/') ||
        strcmp(theme, "..") == 0 || strcmp(name, "..") == 0 ||
        strcmp(theme, ".") == 0 || strcmp(name, ".") == 0)
        return NULL;
    if (!search_path || !*search_path) search_path = mw_xcur_default_path();

    FILE *__single f = ((FILE *__single)(NULL));
    char *__null_terminated _Nullable inherits = NULL;
    const char *__single p = mw_cstr(search_path);
    while (!f && p) {
        const char *__single colon = mw_cstr(strchr(p, ':'));
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len) {
            char *__single full = mw_cstr(mw_xcur_path_join(p, len, theme, "/cursors/", name));
            if (full) { f = fopen(full, "rb"); free(full); }
            if (!f && !inherits)
                inherits = mw_xcur_theme_inherits(p, len, theme);
        }
        p = colon ? ((const char *)mw_forge((( (const char *__unsafe_indexable)(colon)) + (1)))) : NULL;
    }
    for (char *__single s = mw_cstr(inherits ? inherits : ""), *tok;
         !f && s && (tok = strtok_r(s, ",; \t", &s)); ) {
        if (strcmp(tok, theme) != 0)
            f = mw_xcur_scan_theme(tok, name, search_path, depth + 1);
    }
    free(inherits);
    return f;
 }}

/* Read the first image of the nominal size nearest `size` from an open Xcursor
 * file.  Returns a malloc'd ARGB pixel array, or NULL on error. */
static inline uint32_t *mw_xcur_read_best_image(FILE *f, int size,
                                                int *w, int *h,
                                                int *xhot, int *yhot)
{__unsafe { 
    if (!f) return NULL;
    unsigned char *__single buf = ((unsigned char *__single)(NULL));
    size_t len = 0;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n > (long)MW_XCUR_HEADER_LEN && n < (16l << 20) &&
            fseek(f, 0, SEEK_SET) == 0 &&
            (buf = malloc((size_t)n)) &&
            fread(buf, 1, (size_t)n, f) == (size_t)n)
            len = (size_t)n;
    }
    uint32_t *__single out = ((uint32_t *__single)(NULL));
    if (!len || mw_xcur_rd32(buf) != MW_XCUR_MAGIC) goto done;
    uint32_t hdr = mw_xcur_rd32(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (4)))));
    uint32_t ntoc = mw_xcur_rd32(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (12)))));
    if (hdr < MW_XCUR_HEADER_LEN || hdr > len ||
        ntoc > MW_XCUR_MAX_TOC || ntoc > (len - hdr) / 12)
        goto done;
    uint32_t target = size > 0 ? (uint32_t)size : 0;
    uint32_t best = 0, best_dist = UINT32_MAX, pos = 0;
    for (uint32_t i = 0; i < ntoc; i++) {
        const unsigned char *t = ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (hdr)))))) + (i * 12))));
        if (mw_xcur_rd32(t) != MW_XCUR_IMAGE_TYPE) continue;
        uint32_t sub = mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(t)) + (4)))));
        uint32_t dist = sub > target ? sub - target : target - sub;
        if (!pos || dist < best_dist) {
            best = sub;
            best_dist = dist;
            pos = mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(t)) + (8)))));
        }
    }
    (void)best;
    if (!pos || pos > len || len - pos < MW_XCUR_IMAGE_HEADER_LEN) goto done;
    const unsigned char *c = ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (pos))));
    uint32_t cw = mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (16))))), ch = mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (20)))));
    if (mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (4))))) != MW_XCUR_IMAGE_TYPE || cw == 0 || ch == 0 ||
        cw > MW_XCUR_IMAGE_MAX_SIZE || ch > MW_XCUR_IMAGE_MAX_SIZE ||
        (len - pos - MW_XCUR_IMAGE_HEADER_LEN) / 4 / cw < ch)
        goto done;
    out = malloc((size_t)cw * ch * 4);
    if (!out) goto done;
    for (size_t i = 0; i < (size_t)cw * ch; i++)
        ((uint32_t *__unsafe_indexable)(out))[i] = mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (MW_XCUR_IMAGE_HEADER_LEN)))))) + (i * 4)))));
    *w = (int)cw;
    *h = (int)ch;
    *xhot = (int)mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (24)))));
    *yhot = (int)mw_xcur_rd32(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(c)) + (28)))));
done:
    free(buf);
    return out;
 }}

#endif /* MW_XCURSOR_IO_H */
