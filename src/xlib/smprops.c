/* smprops.c — share the session manager's root/window properties.
 *
 * A different facet of the same problem as broker.c: each shim process is its
 * own X server, so properties the session manager puts on its root window and on
 * its top-level window are invisible to every other client.  dtstyle's Style
 * Manager reads _DT_SM_WINDOW_INFO off the root and then _DT_SM_STATE_INFO /
 * _DT_SM_SAVER_INFO off that window; with nothing there it warns that it could
 * not obtain screen-saver information from the session manager.
 *
 * When XLIB_WAYLAND_SHARE_PROPERTIES is set (a comma-separated list of property
 * name prefixes, e.g. "_DT_SM_"), a client that writes such a property also
 * publishes it to a small file under XDG_RUNTIME_DIR, and any client that reads
 * a shared property it does not have locally is served from that file.  The
 * _DT_SM_WINDOW_INFO value carries the manager's window id, which is meaningless
 * in another process, so it is replaced with a local hidden window.
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#define SMP_MAX       65536              /* largest property value, bytes */
#define SMP_FILE_MAX  (8u << 20)         /* largest store file read */

/* The store's path in the validated runtime directory; false if none. */
static bool smp_path(char *__counted_by(n) buf, size_t n)
{
    char dir[200];
    if (!mw_runtime_dir(dir, sizeof dir)) return false;
    int w = snprintf(buf, n, "%s/smprops", dir);
    return w > 0 && (size_t)w < n;
}


/* The whole store, NUL-terminated, read under a shared lock (a writer
 * truncates and rewrites it under an exclusive one).  NULL if absent. */
static char *__null_terminated _Nullable smp_read_all(void)
{
    char path[256];
    if (!smp_path(path, sizeof path)) return NULL;
    int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
    if (fd < 0) return NULL;
    char *__null_terminated _Nullable text = mw_state_read(fd, SMP_FILE_MAX, NULL);
    flock(fd, LOCK_UN);
    close(fd);
    return text;
}


static bool smp_interest(const char *__null_terminated name)
{
    const char *env = getenv("XLIB_WAYLAND_SHARE_PROPERTIES");
    if (!env || !*env || !name) return false;
    const char *__bidi_indexable nm = __null_terminated_to_indexable(name);
    const char *__bidi_indexable ep = __null_terminated_to_indexable(env);
    size_t len = strlen(name);
    size_t i = 0;
    while (ep[i]) {
        while (ep[i] == ' ' || ep[i] == ',') i++;
        if (!ep[i]) break;
        size_t start = i;
        while (ep[i] && ep[i] != ',') i++;
        size_t end = i;
        while (end > start && ep[end - 1] == ' ') end--;
        size_t l = end - start;
        if (l > 0 && len >= l) {
            size_t j = 0;
            while (j < l && nm[j] == ep[start + j]) j++;
            if (j == l) return true;
        }
    }
    return false;
}


bool mw_smprop_is_shared(Display *d, Atom prop)
{
    const char *env = getenv("XLIB_WAYLAND_SHARE_PROPERTIES");
    if (!env || !*env) return false;
    const char *__null_terminated _Nullable name = mw_atom_name(d, prop);
    return name ? smp_interest(name) : false;
}


void mw_smprop_publish(Display *d, Atom prop, Atom type, int format,
                       const unsigned char *_Nullable data, unsigned long nitems)
{
    if (!data || !mw_smprop_is_shared(d, prop)) return;
    if (format != 8 && format != 16 && format != 32) return;
    char *__single _Nullable pn_raw = XGetAtomName(d, prop);
    char *__single _Nullable tn_raw = XGetAtomName(d, type);
    const char *__null_terminated _Nullable pname = pn_raw ?
        MW_FORGE_PTR(const char *__null_terminated, pn_raw) : NULL;
    const char *__null_terminated _Nullable tname = tn_raw ?
        MW_FORGE_PTR(const char *__null_terminated, tn_raw) : NULL;
    if (!pname || strpbrk(pname, "\t\r\n") ||
        (tname && strpbrk(tname, "\t\r\n"))) {
        if (pn_raw) XFree(pn_raw);
        if (tn_raw) XFree(tn_raw);
        return;
    }
    size_t unit = (size_t)format / 8;
    if (nitems > (SMP_MAX / 2) / unit) {
        XFree(pn_raw);
        if (tn_raw) XFree(tn_raw);
        return;
    }
    size_t bytes = unit * nitems;

    char *__bidi_indexable hex = malloc(bytes * 2 + 1);
    size_t line_cap = strlen(pname) + strlen(tname ? tname : "") + bytes * 2 + 64;
    char *__bidi_indexable line = malloc(line_cap);
    if (!hex || !line) {
        free(hex); free(line);
        XFree(pn_raw); if (tn_raw) XFree(tn_raw);
        return;
    }
    mw_hex_encode(data, bytes, hex);
    int ll = snprintf(line, line_cap, "%s\t%s\t%d\t%lu\t%s\n", pname,
                      tname ? tname : "", format, nitems, hex);
    if (ll < 0 || (size_t)ll >= line_cap) ll = 0;

    char path[256];
    int fd = smp_path(path, sizeof path)
             ? open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd >= 0) {
        flock(fd, LOCK_EX);
        char *__bidi_indexable _Nullable text = malloc(1);
        if (!text) {
            (void)flock(fd, LOCK_UN);
            close(fd);
            free(hex); free(line);
            XFree(pn_raw); if (tn_raw) XFree(tn_raw);
            return;
        }
        text[0] = 0;
        size_t cap = 0, len = 0;
        char chunk[512];
        ssize_t n;
        bool oom = false;
        while ((n = read(fd, chunk, sizeof chunk)) > 0) {
            if (len + (size_t)n + 1 > SMP_FILE_MAX) { oom = true; break; }
            if (len + (size_t)n + 1 > cap) {
                size_t ncap = (len + (size_t)n + 1) * 2;
                char *__bidi_indexable nt = malloc(ncap);
                if (!nt) { oom = true; break; }
                for (size_t k = 0; k < len; k++) nt[k] = text[k];
                free(text);
                text = nt;
                cap = ncap;
            }
            for (ssize_t k = 0; k < n; k++)
                text[len + (size_t)k] = *MW_AT(const char, chunk, (size_t)k);
            len += (size_t)n;
        }
        if (oom) { free(text); text = NULL; }
        if (text) {
            text[len] = 0;
            size_t pn = strlen(pname);
            char *__bidi_indexable out = malloc(len + (size_t)ll + 1);
            size_t olen = 0;
            if (out) {
                size_t poff = 0;
                while (poff < len && text[poff]) {
                    size_t nl = poff;
                    while (nl < len && text[nl] != '\n') nl++;
                    size_t sl = nl - poff;
                    int match = sl > pn;
                    for (size_t j = 0; match && j < pn; j++)
                        if (text[poff + j] != *MW_AT(const char, pname, j)) match = 0;
                    if (match && text[poff + pn] != '\t') match = 0;
                    if (!match) {
                        for (size_t k = 0; k < sl; k++)
                            out[olen++] = text[poff + k];
                        out[olen++] = '\n';
                    }
                    poff = (nl < len) ? nl + 1 : nl;
                }
                for (int k = 0; k < ll; k++) out[olen++] = line[k];
                (void)ftruncate(fd, 0);
                (void)lseek(fd, 0, SEEK_SET);
                ssize_t wn = write(fd, out, olen);
                (void)wn;
                free(out);
            }
            free(text);
        }
        (void)flock(fd, LOCK_UN);
        close(fd);
    }
    free(hex);
    free(line);
    XFree(pn_raw);
    if (tn_raw) XFree(tn_raw);
}

/* Does the store text hold a value for this property name? */
static bool smp_has(const char *__null_terminated text,
                    const char *__null_terminated name)
{
    const char *__bidi_indexable tp = __null_terminated_to_indexable(text);
    const char *__bidi_indexable nm = __null_terminated_to_indexable(name);
    size_t nl = strlen(name);
    size_t pos = 0;
    while (tp[pos]) {
        size_t start = pos;
        while (tp[pos] && tp[pos] != '\n') pos++;
        size_t end = pos;
        if (end - start > nl && tp[start + nl] == '\t') {
            size_t j = 0;
            while (j < nl && nm[j] == tp[start + j]) j++;
            if (j == nl) return true;
        }
        if (tp[pos] == '\n') pos++;
    }
    return false;
}


/* Look up a shared property.  On success the caller owns *data (XFree it). */
bool mw_smprop_lookup(Display *d, Atom prop, Atom *type, int *format,
                      unsigned long *nitems,
                      unsigned char *_Unchecked _Nullable *data)
{
    if (!mw_smprop_is_shared(d, prop)) return false;
    char *__single _Nullable pn_raw = XGetAtomName(d, prop);
    if (!pn_raw) return false;
    const char *__null_terminated pname =
        MW_FORGE_PTR(const char *__null_terminated, pn_raw);
    char *__null_terminated _Nullable buf = smp_read_all();
    bool found = false;
    size_t pn = strlen(pname);
    if (buf) {
        const char *__bidi_indexable bi = __null_terminated_to_indexable(buf);
        size_t blen = strlen(buf);
        size_t pos = 0;
        while (pos < blen) {
            size_t nl = pos;
            while (nl < blen && bi[nl] != '\n') nl++;
            size_t sl = nl - pos;
            int match = sl > pn;
            for (size_t j = 0; match && j < pn; j++)
                if (bi[pos + j] != *MW_AT(const char, pname, j)) match = 0;
            if (match && bi[pos + pn] != '\t') match = 0;
            if (!match) {
                pos = (nl < blen) ? nl + 1 : nl;
                continue;
            }
            size_t fstart = pos + pn + 1;
            size_t tn_s = fstart, tn_e = tn_s;
            while (tn_e < nl && bi[tn_e] != '\t') tn_e++;
            if (tn_e >= nl) break;
            size_t fm_s = tn_e + 1, fm_e = fm_s;
            while (fm_e < nl && bi[fm_e] != '\t') fm_e++;
            if (fm_e >= nl) break;
            size_t ni_s = fm_e + 1, ni_e = ni_s;
            while (ni_e < nl && bi[ni_e] != '\t') ni_e++;
            if (ni_e >= nl) break;
            size_t hx_s = ni_e + 1, hx_e = nl;

            int fmt = 0;
            int valid = fm_e > fm_s;
            for (size_t k = fm_s; valid && k < fm_e; k++) {
                char c = bi[k];
                if (c < '0' || c > '9') valid = 0;
                else {
                    fmt = fmt * 10 + (c - '0');
                    if (fmt > 1000) valid = 0;
                }
            }
            if (!valid || (fmt != 8 && fmt != 16 && fmt != 32)) break;
            unsigned long nit = 0;
            valid = ni_e > ni_s;
            for (size_t k = ni_s; valid && k < ni_e; k++) {
                char c = bi[k];
                if (c < '0' || c > '9') { valid = 0; break; }
                unsigned long digit = (unsigned long)(c - '0');
                if (nit > (SMP_MAX - digit) / 10) { valid = 0; break; }
                nit = nit * 10 + digit;
            }
            if (!valid || nit > SMP_MAX) break;
            size_t bytes = (size_t)fmt / 8 * (size_t)nit;
            size_t hlen = hx_e - hx_s;
            if (bytes > SMP_MAX || hlen != bytes * 2) break;
            char *__bidi_indexable hx = malloc(hlen + 1);
            if (!hx) break;
            for (size_t k = 0; k < hlen; k++)
                hx[k] = (char)bi[hx_s + k];
            hx[hlen] = 0;
            unsigned char *__single _Nullable out_raw =
                malloc(bytes ? bytes : 1);
            if (!out_raw) { free(hx); break; }
            unsigned char *out = MW_FORGE_PTR(unsigned char *, out_raw);
            char *__null_terminated hx_term =
                MW_FORGE_PTR(char *__null_terminated, hx);
            size_t got = mw_hex_decode(hx_term, out, bytes);
            free(hx);
            if (got != bytes) { free(out); break; }
            if (type) {
                if (tn_e > tn_s) {
                    size_t tlen = tn_e - tn_s;
                    char *__bidi_indexable tstr = malloc(tlen + 1);
                    if (!tstr) { free(out); break; }
                    for (size_t k = 0; k < tlen; k++)
                        tstr[k] = (char)bi[tn_s + k];
                    tstr[tlen] = 0;
                    char *__null_terminated tstr_term =
                        MW_FORGE_PTR(char *__null_terminated, tstr);
                    *type = XInternAtom(d, tstr_term, False);
                    free(tstr);
                } else {
                    *type = None;
                }
            }
            if (format) *format = fmt;
            if (nitems) *nitems = nit;
            *data = MW_FORGE_PTR(unsigned char *, out);
            found = true;
            break;
        }
    }
    if (found) {
        if (!buf || !mw_cde_smprop_ready(pname, buf, smp_has)) {
            unsigned char *out = *data;
            if (out) free(out);
            *data = NULL;
            found = false;
        }
    }
    free(buf);
    XFree(pn_raw);
    return found;
}

/* A hidden local window to stand in for the session manager's window. */
Window mw_smprop_proxy_window(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    if (dp->sm_window == None)
        dp->sm_window = XCreateSimpleWindow(d, XDefaultRootWindow(d),
                                            0, 0, 1, 1, 0, 0, 0);
    return dp->sm_window;
}

