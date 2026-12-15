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
static bool smp_path(char *buf, size_t n)
{__unsafe { 
    char dir[200];
    if (!mw_runtime_dir(dir, sizeof dir)) return false;
    int w = snprintf(buf, n, "%s/smprops", dir);
    return w > 0 && (size_t)w < n;
 }}

/* The whole store, NUL-terminated, read under a shared lock (a writer
 * truncates and rewrites it under an exclusive one).  NULL if absent. */
static char *smp_read_all(void)
{__unsafe { 
    char path[256];
    if (!smp_path(path, sizeof path)) return NULL;
    int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
    if (fd < 0) return NULL;
    char *__single text = mw_cstr(mw_state_read(fd, SMP_FILE_MAX, NULL));
    flock(fd, LOCK_UN);
    close(fd);
    return text;
 }}

static bool smp_interest(const char *name)
{__unsafe { 
    const char *__single env = mw_cstr(mw_getenv("XLIB_WAYLAND_SHARE_PROPERTIES"));
    if (!env || !*env || !name) return false;
    size_t len = strlen(name);
    const char *__single p = mw_cstr(env);
    while (*p) {
        while (*p == ' ' || *p == ',') ({ const char * __mw_old = (p); (p) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (1)))); __mw_old; });
        if (!*p) break;
        const char *__single q = mw_cstr(p);
        while (*q && *q != ',') ({ const char * __mw_old = (q); (q) = ((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))); __mw_old; });
        size_t l = (size_t)(q - p);
        while (l > 0 && ((const char *__unsafe_indexable)(p))[l - 1] == ' ') l--;
        if (l > 0 && len >= l && strncmp(name, p, l) == 0) return true;
        p = *q ? ((const char *)mw_forge((( (const char *__unsafe_indexable)(q)) + (1)))) : q;
    }
    return false;
 }}

bool mw_smprop_is_shared(Display *d, Atom prop)
{__unsafe { 
    const char *__single env = mw_cstr(mw_getenv("XLIB_WAYLAND_SHARE_PROPERTIES"));
    if (!env || !*env) return false;
    const char *__single name = mw_cstr(mw_atom_name(d, prop));
    return name ? smp_interest(name) : false;
 }}


void mw_smprop_publish(Display *d, Atom prop, Atom type, int format,
                       const unsigned char *data, unsigned long nitems)
{__unsafe { 
    if (!data || !mw_smprop_is_shared(d, prop)) return;
    if (format != 8 && format != 16 && format != 32) return;
    const char *__single pname = mw_cstr(XGetAtomName(d, prop));
    const char *__single tname = mw_cstr(XGetAtomName(d, type));
    if (!pname || strpbrk(pname, "\t\r\n") ||
        (tname && strpbrk(tname, "\t\r\n"))) {
        if (pname) XFree((char *)pname);
        if (tname) XFree((char *)tname);
        return;
    }
    size_t unit = (size_t)format / 8;
    if (nitems > (SMP_MAX / 2) / unit) { XFree((char *)pname); if (tname) XFree((char *)tname); return; }
    size_t bytes = unit * nitems;

    char  *__single hex = mw_v(malloc(bytes * 2 + 1));
    size_t line_cap = strlen(pname) + strlen(tname ? tname : "") + bytes * 2 + 64;
    char  *__single line = mw_v(malloc(line_cap));
    if (!hex || !line) { free(hex); free(line); XFree((char *)pname); if (tname) XFree((char *)tname); return; }
    mw_hex_encode(data, bytes, hex);
    int ll = snprintf(line, line_cap, "%s\t%s\t%d\t%lu\t%s\n", pname, tname ? tname : "",
                      format, nitems, hex);
    if (ll < 0 || (size_t)ll >= line_cap) ll = 0;

    char path[256];
    int fd = smp_path(path, sizeof path)
             ? open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd >= 0) {
        flock(fd, LOCK_EX);
        char  *__single text = mw_cstr(NULL);
        size_t cap = 0, len = 0;
        char   chunk[512];
        ssize_t n;
        bool oom = false;
        while ((n = read(fd, chunk, sizeof chunk)) > 0) {
            if (len + (size_t)n + 1 > SMP_FILE_MAX) { oom = true; break; }
            if (len + (size_t)n + 1 > cap) {
                cap = (len + (size_t)n + 1) * 2;
                char *__single t = mw_v(realloc(text, cap));
                if (!t) { oom = true; break; }
                text = t;
            }
            mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(text)) + (len)))), chunk, (size_t)n);
            len += (size_t)n;
        }
        if (oom) { free(text); text = NULL; }
        else if (!text) { text = malloc(1); }
        if (text) {
            ((char *__unsafe_indexable)(text))[len] = 0;
            size_t pn = strlen(pname);
            char  *__single out = mw_v(malloc(len + (size_t)ll + 1));
            size_t olen = 0;
            if (out) {
                char *__single p = mw_cstr(text);
                while (*p) {
                    char *__single nl = mw_cstr(strchr(p, '\n'));
                    size_t sl = nl ? (size_t)(nl - p) : strlen(p);
                    if (!(sl > pn && ((char *__unsafe_indexable)(p))[pn] == '\t' && strncmp(p, pname, pn) == 0)) {
                        mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(out)) + (olen)))), p, sl);
                        olen += sl;
                        ((char *__unsafe_indexable)(out))[olen++] = '\n';
                    }
                    p = nl ? ((char *)mw_forge((( (char *__unsafe_indexable)(nl)) + (1)))) : ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (sl))));
                }
                mw_memcpy(((char *)mw_forge((( (char *__unsafe_indexable)(out)) + (olen)))), line, (size_t)ll);
                olen += (size_t)ll;
                ftruncate(fd, 0);
                lseek(fd, 0, SEEK_SET);
                ssize_t wn = write(fd, out, olen);
                (void)wn;
                free(out);
            }
            free(text);
        }
        flock(fd, LOCK_UN);
        close(fd);
    }
    free(hex);
    free(line);
    XFree((char *)pname);
    if (tname) XFree((char *)tname);
 }}

/* Does the store text hold a value for this property name? */
static bool smp_has(const char *text, const char *name)
{__unsafe { 
    size_t nl = strlen(name);
    for (const char *__single p = mw_cstr(text); p && *p; ) {
        const char *__single e = mw_cstr(strchr(p, '\n'));
        size_t sl = e ? (size_t)(e - p) : strlen(p);
        if (sl > nl && ((const char *__unsafe_indexable)(p))[nl] == '\t' && strncmp(p, name, nl) == 0) return true;
        p = e ? ((const char *)mw_forge((( (const char *__unsafe_indexable)(e)) + (1)))) : ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (sl))));
    }
    return false;
 }}

/* Look up a shared property.  On success the caller owns *data (XFree it). */
bool mw_smprop_lookup(Display *d, Atom prop, Atom *type, int *format,
                      unsigned long *nitems, unsigned char *_Unchecked *data)
{__unsafe { 
    if (!mw_smprop_is_shared(d, prop)) return false;
    const char *__single pname = mw_cstr(XGetAtomName(d, prop));
    if (!pname) return false;
    char *__single buf = mw_cstr(smp_read_all());
    bool found = false;
    size_t pn = strlen(pname);
    for (char *__single p = mw_cstr(buf); p && *p; ) {
        char *__single nl = mw_cstr(strchr(p, '\n'));
        size_t sl = nl ? (size_t)(nl - p) : strlen(p);
        if (!(sl > pn && ((char *__unsafe_indexable)(p))[pn] == '\t' && strncmp(p, pname, pn) == 0)) {
            p = nl ? ((char *)mw_forge((( (char *__unsafe_indexable)(nl)) + (1)))) : ((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (sl))));
            continue;
        }
        ((char *__unsafe_indexable)(p))[sl] = 0;
        char *__single f = mw_cstr(((char *)mw_forge((( (char *__unsafe_indexable)(((char *)mw_forge((( (char *__unsafe_indexable)(p)) + (pn)))))) + (1)))));
        char *__single tn = mw_cstr(strsep(&f, "\t"));
        char *__single fm = mw_cstr(strsep(&f, "\t"));
        char *__single ni = mw_cstr(strsep(&f, "\t"));
        char *__single hx = mw_cstr(f);
        if (!tn || !fm || !ni || !hx) break;
        /* The file is input: the format must be a real one and the item
         * count must describe exactly the hex that follows (a wrapped size
         * computation used to be accepted and overflowed the reader). */
        int fmt = mw_parse_int(fm);
        char *__single end;
        unsigned long nit = strtoul(ni, &end, 10);
        if ((fmt != 8 && fmt != 16 && fmt != 32) || *end || nit > SMP_MAX)
            break;
        size_t bytes = (size_t)fmt / 8 * nit;
        if (bytes > SMP_MAX || strlen(hx) != bytes * 2) break;
        unsigned char *__single out = (unsigned char *)mw_v(malloc(bytes ? bytes : 1));
        if (!out) break;
        if (mw_hex_decode(hx, out, bytes) != bytes) { free(out); break; }
        if (type) *type = ((char *__unsafe_indexable)(tn))[0] ? XInternAtom(d, tn, False) : None;
        if (format) *format = fmt;
        if (nitems) *nitems = nit;
        *data = out;
        found = true;
        break;
    }
    if (found && !mw_cde_smprop_ready(pname, buf, smp_has)) {
        free(*data);
        *data = NULL;
        found = false;
    }
    free(buf);
    XFree((char *)pname);
    return found;
 }}

/* A hidden local window to stand in for the session manager's window. */
Window mw_smprop_proxy_window(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (dp->sm_window == None)
        dp->sm_window = XCreateSimpleWindow(d, XDefaultRootWindow(d),
                                            0, 0, 1, 1, 0, 0, 0);
    return dp->sm_window;
 }}
