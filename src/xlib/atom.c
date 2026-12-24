/* atom.c — atoms, window properties, ICCCM WM hints, text properties. */
#include "mw_safe.h"
#include "internal.h"
#include <X11/Xproto.h>

#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/file.h>

/* Predefined atoms 1..68, indexed by value (see X11/Xatom.h). */
static const char *predef[] = {
    NULL,
    "PRIMARY", "SECONDARY", "ARC", "ATOM", "BITMAP", "CARDINAL", "COLORMAP",
    "CURSOR", "CUT_BUFFER0", "CUT_BUFFER1", "CUT_BUFFER2", "CUT_BUFFER3",
    "CUT_BUFFER4", "CUT_BUFFER5", "CUT_BUFFER6", "CUT_BUFFER7", "DRAWABLE",
    "FONT", "INTEGER", "PIXMAP", "POINT", "RECTANGLE", "RESOURCE_MANAGER",
    "RGB_COLOR_MAP", "RGB_BEST_MAP", "RGB_BLUE_MAP", "RGB_DEFAULT_MAP",
    "RGB_GRAY_MAP", "RGB_GREEN_MAP", "RGB_RED_MAP", "STRING", "VISUALID",
    "WINDOW", "WM_COMMAND", "WM_HINTS", "WM_CLIENT_MACHINE", "WM_ICON_NAME",
    "WM_ICON_SIZE", "WM_NAME", "WM_NORMAL_HINTS", "WM_SIZE_HINTS",
    "WM_ZOOM_HINTS", "MIN_SPACE", "NORM_SPACE", "MAX_SPACE", "END_SPACE",
    "SUPERSCRIPT_X", "SUPERSCRIPT_Y", "SUBSCRIPT_X", "SUBSCRIPT_Y",
    "UNDERLINE_POSITION", "UNDERLINE_THICKNESS", "STRIKEOUT_ASCENT",
    "STRIKEOUT_DESCENT", "ITALIC_ANGLE", "X_HEIGHT", "QUAD_WIDTH", "WEIGHT",
    "POINT_SIZE", "RESOLUTION", "COPYRIGHT", "NOTICE", "FONT_NAME",
    "FAMILY_NAME", "FULL_NAME", "CAP_HEIGHT", "WM_CLASS", "WM_TRANSIENT_FOR"
};

/* The display's atom-name table is a raw _Unchecked char** allocation whose
 * entries are always NUL-terminated strdup'd/predefined strings; access it
 * through these small audited helpers. */
static char *__null_terminated _Nullable atom_name_at(XDisplayImpl *dp, int i)
{
    if (!dp->atom_names || i < 0 || i >= dp->atoms_cap) return NULL;
    return dp->atom_names[i];
}

static void atom_name_set(XDisplayImpl *dp, int i,
                          char *__null_terminated _Nullable v)
{
    if (!dp->atom_names || i < 0 || i >= dp->atoms_cap) return;
    dp->atom_names[i] = v;
}

/* Format-32 Xlib property data is a legacy long array carried behind the
 * ABI's unsigned char* data pointer; recover the typed view here. */
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__)
#define ATOM_HOST_BIG_ENDIAN (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#else
#define ATOM_HOST_BIG_ENDIAN 0
#endif

static const long *__counted_by(n) prop_long_view(const unsigned char *data,
                                                  unsigned long n)
{
    return mw_xlib_long_view(data, n);
}

/* Mutable view of a format-32 property buffer for APIs that return the
 * caller-owned long array as Atom or Window array storage. */
static long *__counted_by(n) prop_long_mut(unsigned char *data,
                                           unsigned long n)
{
    return mw_xlib_long_mut(data, n);
}

/* Custom atoms must be stable across processes: the shim gives every client its
 * own private server, so an atom id that a client receives (e.g. from a
 * workspace list) then passes to another process (dtwm, say) has to mean the
 * same name there.  A per-process sequential table makes "Three" 0x47 here and
 * "Custom Data" there.  Share a name<->id table in the runtime directory so
 * every client agrees. */
/* Resolves the shared atom-file path from the environment; env string copies
 * and the legacy pointer checks stay at this audited config boundary. */
static bool atom_file_path(char *__counted_by(sz) path, size_t sz)
{
    const char *__null_terminated _Nullable p = mw_secure_getenv("XLIB_WAYLAND_ATOMS");
    if (p && p[0]) {
        int n = snprintf(path, sz, "%s", p);
        return n > 0 && (size_t)n < sz;
    }
    const char *__null_terminated _Nullable rt = mw_secure_getenv("XDG_RUNTIME_DIR");
    if (!rt || rt[0] != '/') return false;     /* must be absolute (XDG spec) */
    int n = snprintf(path, sz, "%s/xlib-wayland-atoms", rt);
    return n > 0 && (size_t)n < sz;
 }

static char *__null_terminated _Nullable raw_copy_n(const char *__counted_by(n) s, size_t n);

#define MW_ATOM_ID_MAX 65536
/* XA_LAST_PREDEFINED is an Atom (unsigned); the ids here are signed. */
#define MW_ATOM_LAST_PREDEF ((int)XA_LAST_PREDEFINED)

/* Grows the display's raw _Unchecked char** atom-name array with explicit
 * reallocation and NULL slot initialisation. */
static bool atom_table_ensure(Display *d, int id)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (id < 0 || id >= MW_ATOM_ID_MAX) return false;
    if (id < dp->atoms_cap) return true;
    int cap = dp->atoms_cap > 0 ? dp->atoms_cap : 512;
    while (id >= cap && cap < MW_ATOM_ID_MAX) cap *= 2;
    if (cap > MW_ATOM_ID_MAX) cap = MW_ATOM_ID_MAX;
    char *__null_terminated _Nullable *__bidi_indexable nb =
        calloc((size_t)cap, sizeof(char *));
    if (!nb) return false;
    int oldcap = dp->atoms_cap;
    if (dp->atom_names)
        for (int i = 0; i < oldcap; i++)
            nb[i] = dp->atom_names[i];
    free(dp->atom_names);
    _Set(dp->atom_names, dp->atoms_cap, nb, cap);
    for (int i = oldcap; i < cap; i++) atom_name_set(dp, i, NULL);
    return true;
}
/* Loads the shared atom table file; line parsing, strchr/strcspn scans and
 * raw name-slot writes stay together in this audited file-format boundary. */
static void atom_file_load(Display *d)
{
    char path[1024];
    if (!atom_file_path(path, sizeof path)) return;
    int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
    if (fd < 0) return;
    FILE *__single f = fdopen(fd, "r");
    if (!f) { flock(fd, LOCK_UN); close(fd); return; }
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        size_t sp = 0;
        while (line[sp] && line[sp] != ' ') sp++;
        if (!line[sp] || sp == 0) continue;
        long id = 0;
        bool ok = true;
        for (size_t i = 0; i < sp; i++) {
            char c = line[i];
            if (c < '0' || c > '9') { ok = false; break; }
            if (id > (MW_ATOM_ID_MAX - (c - '0')) / 10) { ok = false; break; }
            id = id * 10 + (c - '0');
        }
        if (!ok) continue;
        size_t n0 = sp + 1;
        size_t nlen = n0;
        while (line[nlen] && line[nlen] != '\r' && line[nlen] != '\n') nlen++;
        if (id <= MW_ATOM_LAST_PREDEF || id >= MW_ATOM_ID_MAX || nlen == n0) continue;
        if (!atom_table_ensure(d, (int)id)) continue;
        if (!atom_name_at(dp, (int)id)) {
            _Slice(const char, name_slice, line, n0, nlen - n0);
            char *__null_terminated _Nullable copy =
                raw_copy_n(name_slice, name_slice_n);
            if (copy) atom_name_set(dp, (int)id, copy);
        }
        if ((int)id >= dp->natoms) dp->natoms = (int)id + 1;
    }
    flock(fd, LOCK_UN);
    fclose(f);
}

/* Return the shared id for a name, or 0 if it has none.  */
/* Scans the shared atom table file for a name; audited line-format parser. */
static int atom_file_lookup(const char *__null_terminated name)
{
    char path[1024];
    if (!atom_file_path(path, sizeof path)) return 0;
    int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
    if (fd < 0) return 0;
    FILE *__single f = fdopen(fd, "r");
    if (!f) { flock(fd, LOCK_UN); close(fd); return 0; }
    char line[1024];
    const char *__bidi_indexable np = __null_terminated_to_indexable(name);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        size_t sp = 0;
        while (line[sp] && line[sp] != ' ') sp++;
        if (!line[sp] || sp == 0) continue;
        long id = 0;
        bool ok = true;
        for (size_t i = 0; i < sp; i++) {
            char c = line[i];
            if (c < '0' || c > '9') { ok = false; break; }
            if (id > (MW_ATOM_ID_MAX - (c - '0')) / 10) { ok = false; break; }
            id = id * 10 + (c - '0');
        }
        if (!ok) continue;
        size_t n0 = sp + 1;
        size_t nlen = n0;
        while (line[nlen] && line[nlen] != '\r' && line[nlen] != '\n') nlen++;
        if (id > MW_ATOM_LAST_PREDEF && id < MW_ATOM_ID_MAX) {
            size_t j = 0;
            while (n0 + j < nlen && np[j] && line[n0 + j] == np[j]) j++;
            if (n0 + j == nlen && np[j] == 0) { found = (int)id; break; }
        }
    }
    flock(fd, LOCK_UN);
    fclose(f);
    return found;
}

/* Allocate the shared id for a name (adding it if new).  Returns 0 on failure
 * (e.g. no runtime dir), in which case the caller falls back to a local id. */
/* Reads/updates the shared atom table file under an advisory lock; audited
 * file I/O and line-format boundary. */
static int atom_file_add(const char *__null_terminated name)
{
    const char *__bidi_indexable np = __null_terminated_to_indexable(name);
    size_t namelen = 0;
    while (np[namelen]) namelen++;
    if (!name || !*name || namelen > 900) return 0;
    for (size_t i = 0; i < namelen; i++)
        if (np[i] == '\r' || np[i] == '\n') return 0;
    char path[1024];
    if (!atom_file_path(path, sizeof path)) return 0;
    int fd = mw_state_open(path, O_RDWR | O_CREAT, LOCK_EX);
    if (fd < 0) return 0;
    FILE *__single f = fdopen(fd, "r+");
    if (!f) { flock(fd, LOCK_UN); close(fd); return 0; }
    char line[1024];
    int maxid = XA_LAST_PREDEFINED, found = 0;
    while (fgets(line, sizeof line, f)) {
        size_t sp = 0;
        while (line[sp] && line[sp] != ' ') sp++;
        if (!line[sp] || sp == 0) continue;
        long id = 0;
        bool ok = true;
        for (size_t i = 0; i < sp; i++) {
            char c = line[i];
            if (c < '0' || c > '9') { ok = false; break; }
            if (id > (MW_ATOM_ID_MAX - (c - '0')) / 10) { ok = false; break; }
            id = id * 10 + (c - '0');
        }
        if (!ok) continue;
        size_t n0 = sp + 1;
        size_t nlen = n0;
        while (line[nlen] && line[nlen] != '\r' && line[nlen] != '\n') nlen++;
        if (id > maxid && id < MW_ATOM_ID_MAX) maxid = (int)id;
        if (nlen - n0 == namelen) {
            size_t j = 0;
            while (j < namelen && line[n0 + j] == np[j]) j++;
            if (j == namelen) { found = (int)id; break; }
        }
    }
    if (found <= MW_ATOM_LAST_PREDEF || found >= MW_ATOM_ID_MAX) found = 0;
    if (!found && maxid + 1 < MW_ATOM_ID_MAX) {
        found = maxid + 1;
        fseek(f, 0, SEEK_END);
        fprintf(f, "%d %s\n", found, name);
        fflush(f);
        fsync(fileno(f));
    }
    fclose(f);   /* releases the flock */
    return found;
}

/* Initialises the raw atom-name table and seeds predefined names; audited
 * array allocation and predefined-string duplication boundary. */
void mw_init_atoms(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    char *__null_terminated _Nullable *__single names =
        ((char *__null_terminated _Nullable *__single)(calloc(512, sizeof(char *))));
    if (!names) {
        dp->atoms_cap = dp->atoms_cap;
        dp->atom_names = dp->atom_names;
        dp->natoms = 0;
        return;
    }
    dp->atoms_cap = 512;
    dp->atom_names = names;
    for (int i = 1; i <= MW_ATOM_LAST_PREDEF; i++) {
        const char *s = predef[i] ? predef[i] : "";
        atom_name_set(dp, i, mw_strdup_term(s));
    }
    dp->natoms = XA_LAST_PREDEFINED + 1;
    atom_file_load(d);
 }

/* Local-only lookup: never hits the shared atom file on disk. */
static Atom atom_find_local(Display *d, const char *__null_terminated _Nullable name)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!name || !dp->atom_names) return None;
    for (int i = 1; i < dp->natoms; i++) {
        const char *__null_terminated _Nullable n = atom_name_at(dp, i);
        if (n && strcmp(n, name) == 0) return (Atom)i;
    }
    return None;
 }

Atom mw_intern_atom(Display *d, const char *__null_terminated _Nullable name,
                     bool only_if_exists)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!name) return None;
    Atom local = atom_find_local(d, name);
    if (local != None) return local;

    /* Not known locally: consult the shared table so all clients agree. */
    {
        int gid = atom_file_lookup(name);
        if (!gid && !only_if_exists) gid = atom_file_add(name);
        if (gid) {
            atom_table_ensure(d, gid);
            if (dp->atom_names && gid < dp->atoms_cap) {
                if (!atom_name_at(dp, gid))
                    atom_name_set(dp, gid, mw_strdup_term(name));
                if (gid >= dp->natoms) dp->natoms = gid + 1;
                return (Atom)gid;
            }
        }
    }
    if (only_if_exists) return None;
    if (!atom_table_ensure(d, dp->natoms)) return None;
    int id = dp->natoms++;
    atom_name_set(dp, id, mw_strdup_term(name));
    return (Atom)id;
 }

/* Resolve an id added by another process after this one loaded the table. */
/* Resolves an atom id through the shared file; audited line-format parser. */
static char *__null_terminated _Nullable atom_file_lookup_id(int id)
{
    char path[1024];
    if (!atom_file_path(path, sizeof path)) return NULL;
    int fd = mw_state_open(path, O_RDONLY, LOCK_SH);
    if (fd < 0) return NULL;
    FILE *__single f = fdopen(fd, "r");
    if (!f) { flock(fd, LOCK_UN); close(fd); return NULL; }
    char line[1024];
    char *__null_terminated _Nullable result = NULL;
    while (fgets(line, sizeof line, f)) {
        size_t sp = 0;
        while (line[sp] && line[sp] != ' ') sp++;
        if (!line[sp] || sp == 0) continue;
        long parsed = 0;
        bool ok = true;
        for (size_t i = 0; i < sp; i++) {
            char c = line[i];
            if (c < '0' || c > '9') { ok = false; break; }
            if (parsed > (MW_ATOM_ID_MAX - (c - '0')) / 10) { ok = false; break; }
            parsed = parsed * 10 + (c - '0');
        }
        if (!ok || parsed != id) continue;
        size_t n0 = sp + 1;
        size_t nlen = n0;
        while (line[nlen] && line[nlen] != '\r' && line[nlen] != '\n') nlen++;
        size_t len = nlen - n0;
        char *__single _Nullable out = malloc(len + 1);
        if (!out) break;
        unsigned char *__bidi_indexable ov = mw_xlib_bytes_mut(out, len + 1);
        for (size_t j = 0; j < len; j++)
            ov[j] = (unsigned char)line[n0 + j];
        ov[len] = 0;
        result = mw_xlib_cstr(out);
        break;
    }
    fclose(f);
    return result;
}

char *__null_terminated _Nullable mw_atom_name(Display *d, Atom a)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if ((int)a <= 0) return NULL;
    if ((int)a < dp->natoms) {
        char *__null_terminated _Nullable n = atom_name_at(dp, (int)a);
        if (n) return n;
    }
    if ((int)a > MW_ATOM_LAST_PREDEF) {
        char *__null_terminated _Nullable nm = atom_file_lookup_id((int)a);
        if (nm) {
            atom_table_ensure(d, (int)a);
            char *__null_terminated _Nullable cur = atom_name_at(dp, (int)a);
            if (!cur) { atom_name_set(dp, (int)a, nm); cur = nm; }
            else free(nm);
            if ((int)a >= dp->natoms) dp->natoms = (int)a + 1;
            return cur;
        }
    }
    return NULL;
 }

Atom XInternAtom(Display *d, _Xconst char *__null_terminated name, Bool only_if_exists)
{
    return mw_intern_atom(d, name, only_if_exists);
 }

/* Interns a caller-supplied raw char** list into a raw Atom array. */
Status XInternAtoms(Display *d,
                    char *__null_terminated _Nullable *__counted_by(count) names,
                    int count, Bool only_if_exists,
                    Atom *__counted_by(count) atoms_return)
{
    if (count < 0) return 0;
    for (int i = 0; i < count; i++)
        atoms_return[i] = mw_intern_atom(d, names[i], only_if_exists);
    return 1;
 }

/* Returns a caller-owned copy of the atom name; string lifetime/copying
 * stays at this audited Xlib allocation boundary. */
char *_Nullable XGetAtomName(Display *d, Atom a)
{
    char *__null_terminated _Nullable n = mw_atom_name(d, a);
    if (!n) {
        mw_bad_resource(d, BadAtom, X_GetAtomName, a);
        return NULL;
    }
    return mw_abi_str(mw_strdup(n));
 }

/* Builds a caller-owned raw char** name list from an Atom array. */
Status XGetAtomNames(Display *d, Atom *__counted_by(count) atoms, int count,
                     char *__null_terminated _Nullable *__counted_by(count) names_return)
{
    if (count < 0) return 0;
    for (int i = 0; i < count; i++) {
        char *__null_terminated _Nullable n = mw_atom_name(d, atoms[i]);
        char *__null_terminated _Nullable copy = mw_strdup_term(n);
        if (!copy) {
            for (int j = 0; j < i; j++) { free(names_return[j]); names_return[j] = NULL; }
            return 0;
        }
        names_return[i] = copy;
    }
    return 1;
 }

/* ------------------------------------------------------------- properties */

MwProp *_Nullable mw_get_prop(Display *d, MwWindow *win, Atom a)
{
    (void)d;
    for (MwProp *__single p = ((MwProp *__single)(win->props)); p; p = p->next)
        if (p->atom == a) return p;
    return NULL;
 }

unsigned char *_Nullable mw_prop_get(Display *d, Window w, Atom prop,
                                     Atom req_type, int expected_fmt,
                                     unsigned long *_Nullable nitems_out)
{
    if (nitems_out) *nitems_out = 0;
    Atom actual_type = None;
    int actual_fmt = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *__single _Nullable data = NULL;
    if (XGetWindowProperty(d, w, prop, 0, 0x7fffffffL, False, req_type,
                           &actual_type, &actual_fmt, &nitems, &bytes_after,
                           &data) != Success || !data)
        return NULL;
    if ((req_type != AnyPropertyType && actual_type != req_type) ||
        (expected_fmt != 0 && actual_fmt != expected_fmt)) {
        free(data);
        return NULL;
    }
    if (nitems_out) *nitems_out = nitems;
    return data;
 }

/* Stores a copy of raw property bytes with an extra NUL terminator for
 * legacy internal string readers; audited byte-buffer ownership boundary. */
int mw_set_prop(Display *d, MwWindow *win, Atom a, Atom type, int format,
                const unsigned char *_Nullable data, unsigned long nitems)
{
    size_t unit = format == 8 ? 1 : format == 16 ? 2 : 4;
    if (nitems > (SIZE_MAX - 1) / unit) return 0;
    size_t nbytes = (size_t)nitems * unit;
    unsigned char *__single _Nullable copy = NULL;
    if (data && nbytes) {
        /* One extra NUL, so internal readers of string properties (the CSD
         * titlebar reads WM_NAME) never run off the end. */
        copy = malloc(nbytes + 1);
        if (!copy) return 0;
        unsigned char *__bidi_indexable cv = mw_xlib_bytes_mut(copy, nbytes + 1);
        const unsigned char *__bidi_indexable dv =
            mw_xlib_text_bytes(data, nbytes);
        for (size_t i = 0; i < nbytes; i++) cv[i] = dv[i];
        cv[nbytes] = 0;
    }
    MwProp *__single _Nullable p = mw_get_prop(d, win, a);
    if (p) {
        free(p->data);
    } else {
        p = calloc(1, sizeof *p);
        if (!p) { free(copy); return 0; }
        p->atom = a;
        p->next = win->props;
        win->props = p;
    }
    p->type = type;
    p->format = format;
    p->nitems = nitems;
    p->nbytes = nbytes;
    p->data = copy;
    return 1;
}

int mw_del_prop(Display *d, MwWindow *win, Atom a)
{
    (void)d;
    MwProp *__single prev = NULL;
    MwProp *__single p = ((MwProp *__single)(win->props));
    while (p) {
        MwProp *__single next = ((MwProp *__single)(p->next));
        if (p->atom == a) {
            if (prev) prev->next = next;
            else win->props = next;
            free(p->data);
            free(p);
            return 1;
        }
        prev = p;
        p = next;
    }
    return 0;
 }

/* Assembles XPropertyEvent inside the untagged XEvent union. */
static void prop_notify(Display *d, MwWindow *win, Atom a, int state)
{

    if (win->event_mask & PropertyChangeMask) {
        XPropertyEvent pe;
        memset(&pe, 0, sizeof pe);
        pe.type = PropertyNotify; pe.display = d; pe.window = win->id;
        pe.atom = a; pe.state = state; pe.time = mw_now();
        mw_put_event(d, mw_event_from_member(&pe));
    }
 }

/* Legacy property codec: packs format-32 long arrays to wire words, merges
 * prepend/append buffers and forwards raw property bytes; audited boundary. */
int XChangeProperty(Display *d, Window w, Atom property, Atom type, int format,
                    int mode, _Xconst unsigned char *data, int nelements)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_ChangeProperty, w);
        return 1;
    }
    if ((format != 8 && format != 16 && format != 32) || nelements < 0) {
        /* Real libX11 queues the server BadValue and returns 1. */
        mw_deliver_error(d, BadValue, X_ChangeProperty, 0,
                         (XID)(unsigned long)format, 0);
        return 1;
    }

    /* Appending or prepending with another type or format is BadMatch: the
     * server leaves the property alone (and the old data has a different
     * unit size, so merging would read past it). */
    if (mode == PropModePrepend || mode == PropModeAppend) {
        MwProp *__single _Nullable old = mw_get_prop(d, win, property);
        if (old && (old->type != type || old->format != format)) {
            mw_deliver_error(d, BadMatch, X_ChangeProperty, 0, w, 0);
            return 1;
        }
    }

    /* On a 64-bit server, format-32 property data is an array of longs: the
     * protocol carries only the low 32 bits of each one.  libX11's _XData32()
     * reads one long per element, which is why its internal Xatomtype.h warns
     * "All fields must be longs as the semantics of property routines will
     * handle conversion to and from actual 32 bit objects".  Copying the raw
     * bytes instead truncated the value and, worse, packed the two halves of
     * the first long into two elements -- Motif's clipboard lock record
     * {Window windowId; long lockLevel;} was stored as [windowId_low,
     * windowId_high], so the locked window looked like window 0 and Cut could
     * never take the clipboard lock. */
    unsigned char *__single _Nullable packed = NULL;
    if (format == 32 && data && nelements > 0) {
        if ((size_t)nelements > SIZE_MAX / 4) {
            mw_bad_alloc(d, X_ChangeProperty);
            return 0;
        }
        packed = malloc((size_t)nelements * 4);
        if (!packed) {
            mw_bad_alloc(d, X_ChangeProperty);
            return 0;
        }
        const long *__bidi_indexable src =
            mw_xlib_long_view(data, (unsigned long)nelements);
        unsigned char *__bidi_indexable pv =
            mw_xlib_bytes_mut(packed, (size_t)nelements * 4);
        for (int i = 0; i < nelements; i++) {
            uint32_t v = (uint32_t)(unsigned long)src[i];
            for (size_t j = 0; j < 4; j++) {
                size_t bj = (size_t)i * 4 + (ATOM_HOST_BIG_ENDIAN ? 3 - j : j);
                pv[bj] = (unsigned char)(v >> (8 * j));
            }
        }
        data = packed;
    }

    if (mode == PropModeReplace) {
        mw_set_prop(d, win, property, type, format, data, nelements);
    } else if (mode == PropModePrepend || mode == PropModeAppend) {
        MwProp *__single _Nullable old = mw_get_prop(d, win, property);
        size_t unit = format == 8 ? 1 : format == 16 ? 2 : 4;
        unsigned long oldn = old ? old->nitems : 0;
        unsigned long addn = (unsigned long)nelements;
        if (addn > ULONG_MAX - oldn || (oldn + addn) > (SIZE_MAX - 1) / unit) {
            free(packed);
            mw_bad_alloc(d, X_ChangeProperty);
            return 0;
        }
        size_t total_bytes = (size_t)(oldn + addn) * unit;
        unsigned char *__single _Nullable buf = NULL;
        if (total_bytes) buf = malloc(total_bytes);
        if (total_bytes && !buf) {
            free(packed);
            mw_bad_alloc(d, X_ChangeProperty);
            return 0;
        }
        size_t add_bytes = (size_t)addn * unit;
        size_t old_bytes = (size_t)oldn * unit;
        unsigned char *__bidi_indexable bv =
            (total_bytes && buf) ? mw_xlib_bytes_mut(buf, total_bytes) : NULL;
        const unsigned char *__bidi_indexable dv =
            (data && addn) ? mw_xlib_text_bytes(data, add_bytes) : NULL;
        const unsigned char *__bidi_indexable ov =
            (old && old->data && oldn)
                ? mw_xlib_text_bytes(old->data, old_bytes) : NULL;
        if (bv) {
            if (mode == PropModePrepend) {
                if (dv)
                    for (size_t i = 0; i < add_bytes; i++) bv[i] = dv[i];
                if (ov)
                    for (size_t i = 0; i < old_bytes; i++)
                        bv[add_bytes + i] = ov[i];
            } else {
                if (ov)
                    for (size_t i = 0; i < old_bytes; i++) bv[i] = ov[i];
                if (dv)
                    for (size_t i = 0; i < add_bytes; i++)
                        bv[old_bytes + i] = dv[i];
            }
        }
        mw_set_prop(d, win, property, type, format, buf, oldn + addn);
        free(buf);
    }
    /* If this is the broker's proxy requestor window, remember what the
     * selection converter wrote; the broker forwards it to the remote client
     * (packed is still live here). */
    /* With Append/Prepend the value is the merged property, not the piece
     * just added (the other processes would otherwise see only that). */
    MwProp *__single _Nullable now = mw_get_prop(d, win, property);
    const unsigned char *__single val = ((const unsigned char *__single)(now ? now->data : data));
    unsigned long nval = now ? now->nitems : (unsigned long)nelements;
    mw_broker_capture_prop(d, w, property, type, format, val, nval);
    /* Republish session-manager properties so other shim processes can read
     * them (they have their own X servers). */
    mw_smprop_publish(d, property, type, format, val, nval);
    /* A Motif drag initiator writes _MOTIF_DRAG_INITIATOR_INFO (with the icc
     * handle as the property name) when a drag starts; check locally so non-
     * Motif clients never hit the shared atom file on disk. */
    Atom motif_init = atom_find_local(d, "_MOTIF_DRAG_INITIATOR_INFO");
    if (motif_init != None && type == motif_init)
        mw_dnd_initiator_info(d, w, property, format, data, (unsigned long)nelements);
    free(packed);
    prop_notify(d, win, property, PropertyNewValue);
    mw_window_props_changed(d, win, property);
    return 1;
}

/* Legacy property response codec: walks offsets/counts, widens format-32
 * words into caller-owned long arrays and returns raw property bytes. */
/* Real libX11 initialises every GetProperty output to zero before sending
 * the request and returns 1 when the server reports an error. */
static bool atom_is_known(Display *d, Atom a)
{
    return a != None && mw_atom_name(d, a) != NULL;
}

int XGetWindowProperty(Display *d, Window w, Atom property, long long_offset,
                       long long_length, Bool delete, Atom req_type,
                       Atom *actual_type_return, int *actual_format_return,
                       unsigned long *nitems_return, unsigned long *bytes_after_return,
                       unsigned char *_Nullable *prop_return)
{
    if (actual_type_return) *actual_type_return = None;
    if (actual_format_return) *actual_format_return = 0;
    if (nitems_return) *nitems_return = 0;
    if (bytes_after_return) *bytes_after_return = 0;
    if (prop_return) *prop_return = NULL;
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_GetProperty, w);
        return 1;
    }
    /* The server rejects None or unknown property atoms with BadAtom. */
    if (!atom_is_known(d, property)) {
        mw_deliver_error(d, BadAtom, X_GetProperty, 0, property, 0);
        return 1;
    }
    mw_cde_before_prop_get(d, win, property);
    /* A shared session-manager property we do not hold locally (dtstyle reading
     * the manager dtsession published) is served from the shared store -- on
     * the root and on the stand-in for the manager's window only, and through
     * the same offset/length/type logic as a local property (below). */
    MwProp shared;
    memset(&shared, 0, sizeof shared);
    MwProp *__single _Nullable p = mw_get_prop(d, win, property);
    bool from_store = false;
    if (!p && (!win->parent || (MWD(d)->sm_window != None &&
                                win->id == MWD(d)->sm_window))) {
        Atom st = None; int sf = 0; unsigned long sn = 0;
        unsigned char *__single _Nullable sd = NULL;
        if (mw_smprop_lookup(d, property, &st, &sf, &sn, &sd)) {
            mw_cde_patch_smprop(d, property, sf, sn, sd);
            shared.atom = property;
            shared.type = st;
            shared.format = sf;
            shared.nitems = sn;
            shared.nbytes = sn * (size_t)(sf / 8);
            shared.data = sd;
            p = &shared;
            from_store = true;
        }
    }
    int rc;
    if (!p) {
        if (actual_type_return) *actual_type_return = None;
        if (actual_format_return) *actual_format_return = 0;
        if (nitems_return) *nitems_return = 0;
        if (bytes_after_return) *bytes_after_return = 0;
        if (prop_return) *prop_return = NULL;
        rc = Success; goto done;
    }
    if (req_type != AnyPropertyType && req_type != p->type) {
        if (actual_type_return) *actual_type_return = p->type;
        if (actual_format_return) *actual_format_return = p->format;
        if (nitems_return) *nitems_return = 0;
        /* Real Xorg libX11 reports the property item count in bytes_after
         * for a type mismatch and still returns a 1-byte zeroed buffer. */
        if (bytes_after_return) *bytes_after_return = (unsigned long)p->nitems;
        if (prop_return) {
            unsigned char *__single _Nullable z = calloc(1, 1);
            if (!z) { rc = BadAlloc; goto done; }
            *prop_return = z;
        }
        rc = Success; goto done;
    }
    size_t unit = p->format == 8 ? 1 : p->format == 16 ? 2 : 4;
    /* long_offset and long_length are in 32-bit units per the X protocol. */
    if (long_offset < 0 || (unsigned long)long_offset > p->nbytes / 4 + 1) {
        if (from_store) free(shared.data);
        mw_deliver_error(d, BadValue, X_GetProperty, 0,
                         (XID)(unsigned long)long_offset, 0);
        return 1;
    }
    size_t off_bytes = (size_t)long_offset * 4;
    if (off_bytes > p->nbytes) {
        if (from_store) free(shared.data);
        mw_deliver_error(d, BadValue, X_GetProperty, 0,
                         (XID)(unsigned long)long_offset, 0);
        return 1;
    }
    unsigned long start = off_bytes >= p->nbytes ? p->nitems
                                                 : (unsigned long)(off_bytes / unit);
    unsigned long avail = p->nitems > start ? p->nitems - start : 0;
    /* A zero length returns no data, only the size in bytes_after.  Avoid
     * multiplying huge long_length (e.g. LONG_MAX) by 4. */
    unsigned long max_items = 0;
    if (long_length > 0) {
        unsigned long ll = (unsigned long)long_length;
        max_items = (ll >= avail) ? avail : (ll * 4 / unit);
    }
    unsigned long nret = avail < max_items ? avail : max_items;
    unsigned char *__single _Nullable out = NULL;
    if (prop_return) {
        if (nret > 0) {
            if (p->format == 32) {
                long *__single lout = malloc((size_t)nret * sizeof(long));
                if (!lout) { rc = BadAlloc; goto done; }
                const unsigned char *__bidi_indexable pdata =
                    p->data && p->nbytes
                        ? mw_xlib_text_bytes(p->data, p->nbytes) : NULL;
                long *__bidi_indexable lv = mw_xlib_long_mut(lout, nret);
                for (unsigned long i = 0; i < nret; i++) {
                    size_t off = (start + i) * 4;
                    uint32_t v = 0;
                    for (size_t j = 0; j < 4; j++) {
                        size_t bj = off + (ATOM_HOST_BIG_ENDIAN ? j : 3 - j);
                        v = (v << 8) |
                            (uint32_t)(pdata ? pdata[bj] : 0);
                    }
                    lv[i] = (long)v;
                }
                out = (unsigned char *)lout;
            } else {
                out = calloc(1, nret * unit + unit);
                if (!out) { rc = BadAlloc; goto done; }
                size_t off = start * unit;
                size_t len = (size_t)nret * unit;
                const unsigned char *__bidi_indexable pdata =
                    p->data && p->nbytes
                        ? mw_xlib_text_bytes(p->data, p->nbytes) : NULL;
                unsigned char *__bidi_indexable ov =
                    mw_xlib_bytes_mut(out, nret * unit + unit);
                for (size_t i = 0; i < len; i++)
                    ov[i] = pdata ? pdata[off + i] : 0;
            }
        } else {
            /* Real libX11 allocates at least 1 NUL byte for an existing
             * property even when 0 items are returned. */
            out = calloc(1, 1);
            if (!out) { rc = BadAlloc; goto done; }
        }
    }
    if (actual_type_return) *actual_type_return = p->type;
    if (actual_format_return) *actual_format_return = p->format;
    if (nitems_return) *nitems_return = nret;
    if (bytes_after_return) *bytes_after_return = (unsigned long)((avail - nret) * unit);
    if (prop_return) *prop_return = out;
    /* The protocol deletes only once everything has been read, and reports
     * it (ICCCM INCR transfers wait for that PropertyDelete). */
    /* (a value served from the shared store is not ours to delete) */
    if (delete && !from_store && nret == avail && mw_del_prop(d, win, property))
        prop_notify(d, win, property, PropertyDelete);
    rc = Success;
done:
    if (from_store) free(shared.data);
    return rc;
}

int XDeleteProperty(Display *d, Window w, Atom property)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) {
        mw_bad_resource(d, BadWindow, X_DeleteProperty, w);
        return 1;
    }
    if (mw_del_prop(d, win, property))
        prop_notify(d, win, property, PropertyDelete);
    return 1;
 }

Atom *_Nullable XListProperties(Display *d, Window w, int *_Nullable num_prop_return)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) { if (num_prop_return) *num_prop_return = 0; return NULL; }
    int n = 0;
    for (MwProp *__single p = ((MwProp *__single)(win->props)); p; p = p->next) n++;
    Atom *__bidi_indexable arr = NULL;
    if (n) {
        arr = calloc((size_t)n, sizeof(Atom));
        if (!arr) {
            mw_bad_alloc(d, X_ListProperties);
            if (num_prop_return) *num_prop_return = 0;
            return NULL;
        }
    }
    if (!arr) {
        if (num_prop_return) *num_prop_return = 0;
        return NULL;
    }
    int i = 0;
    for (MwProp *__single p = ((MwProp *__single)(win->props)); p; p = p->next)
        arr[i++] = p->atom;
    if (num_prop_return) *num_prop_return = n;
    return arr;
 }

/* -------------------------------------------------------- text properties */

int XGetTextProperty(Display *d, Window w, XTextProperty *tp, Atom property)
{
    /* The reference implementation always leaves *tp in a safe state, even on
     * failure: callers that only test `rc >= Success` (Success is 0, so a
     * "not found" 0 passes) then hand *tp to XmbTextPropertyToTextList.  CDE's
     * DtWsmGetWorkspaceInfo does exactly that, so without this it read a
     * missing workspace-info property as uninitialised stack and crashed. */
    if (tp) {
        tp->value = NULL;
        tp->encoding = None;
        tp->format = 0;
        tp->nitems = 0;
    }
    Atom at = None; int af = 0; unsigned long ni = 0, ba = 0;
    unsigned char *__single _Nullable data = NULL;
    if (XGetWindowProperty(d, w, property, 0, 0x7fffffff, False,
                           AnyPropertyType, &at, &af, &ni, &ba, &data) != Success)
        return 0;
    if (!data) return 0;
    if (tp) {
        tp->value = data;
        tp->encoding = at;
        tp->format = af;
        tp->nitems = ni;
    }
    return 1;
 }

void XSetTextProperty(Display *d, Window w, XTextProperty *tp, Atom property)
{
    XChangeProperty(d, w, property, tp->encoding, tp->format,
                    PropModeReplace, tp->value, (int)tp->nitems);
 }

Status XGetWMName(Display *d, Window w, XTextProperty *name)
{  return XGetTextProperty(d, w, name, XA_WM_NAME);  }

Status XGetWMIconName(Display *d, Window w, XTextProperty *name)
{  return XGetTextProperty(d, w, name, XA_WM_ICON_NAME);  }

Status XGetWMClientMachine(Display *d, Window w, XTextProperty *name)
{  return XGetTextProperty(d, w, name, XA_WM_CLIENT_MACHINE);  }

/* ------------------------------------------------------------ WM hints */

static void set_string_prop(Display *d, Window w, Atom a,
                            const char *__null_terminated _Nullable s)
{
    if (s) XChangeProperty(d, w, a, XA_STRING, 8, PropModeReplace,
                           (const unsigned char *)__null_terminated_to_indexable(s),
                           (int)strlen(s));
 }

void XSetWMName(Display *d, Window w, XTextProperty *tp)
{  XSetTextProperty(d, w, tp, XA_WM_NAME);  }

void XSetWMIconName(Display *d, Window w, XTextProperty *tp)
{  XSetTextProperty(d, w, tp, XA_WM_ICON_NAME);  }

void XSetWMClientMachine(Display *d, Window w, XTextProperty *tp)
{  XSetTextProperty(d, w, tp, XA_WM_CLIENT_MACHINE);  }

int XSetIconName(Display *d, Window w, _Xconst char *__null_terminated icon_name)
{  set_string_prop(d, w, XA_WM_ICON_NAME, icon_name); return 1;  }

Status XGetIconName(Display *d, Window w, char *_Nullable *icon_name)
{
    unsigned char *_Nullable data = mw_prop_get(d, w, XA_WM_ICON_NAME, XA_STRING, 8, NULL);
    if (data) {
        if (icon_name) *icon_name = (char *)data;
        return 1;
    }
    if (icon_name) *icon_name = NULL;
    return 0;
 }

/* Assembles the NUL-separated WM_COMMAND byte buffer from a raw char** argv. */
int XSetCommand(Display *d, Window w,
                char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                int argc)
{
    /* WM_COMMAND is the strings themselves, each NUL-terminated. */
    size_t n = 0;
    for (int i = 0; i < argc; i++) {
        const char *__null_terminated _Nullable s = argv ? argv[i] : NULL;
        n += s ? strlen(s) + 1 : 1;
    }
    unsigned char *__bidi_indexable buf = malloc(n ? n : 1);
    if (!buf) return 0;
    size_t off = 0;
    for (int i = 0; i < argc; i++) {
        const char *__null_terminated _Nullable s = argv ? argv[i] : NULL;
        if (s) {
            size_t l = strlen(s) + 1;
            const char *__bidi_indexable ap = __null_terminated_to_indexable(s);
            memcpy(&buf[off], ap, l);
            off += l;
        } else {
            buf[off] = 0;
            off += 1;
        }
    }
    XChangeProperty(d, w, XA_WM_COMMAND, XA_STRING, 8, PropModeReplace,
                    buf, (int)n);
    free(buf);
    return 1;
 }
/* Splits the WM_COMMAND property bytes into a caller-owned raw char** argv. */
Status XGetCommand(Display *d, Window w, char **__null_terminated *argv, int *argc)
{
    unsigned long ni = 0;
    unsigned char *__single _Nullable data =
        mw_prop_get(d, w, XA_WM_COMMAND, XA_STRING, 8, &ni);
    if (!data) return 0;
    const unsigned char *__bidi_indexable val =
        mw_xlib_text_bytes(data, ni);
    /* split on NUL like Xlib */
    int n = 0;
    for (unsigned long i = 0; i < ni; i++)
        if (val[i] == 0) n++;
    char *_Nullable *__bidi_indexable v = calloc((size_t)n + 2, sizeof(char *));
    if (!v) { free(data); return 0; }
    int i = 0;
    unsigned long start = 0;
    for (unsigned long k = 0; k <= ni; k++) {
        if (k < ni && val[k] != 0) continue;
        if (k == ni && start == k) break;
        size_t len = (size_t)(k - start);
        char *__single _Nullable s = malloc(len + 1);
        if (!s) {
            for (int j = 0; j < i; j++) free(v[j]);
            free(v);
            free(data);
            return 0;
        }
        unsigned char *__bidi_indexable sv = mw_xlib_bytes_mut(s, len + 1);
        for (size_t j = 0; j < len; j++)
            sv[j] = val[start + j];
        sv[len] = 0;
        v[i++] = s;
        start = k + 1;
    }
    v[i] = NULL;
    *argv = mw_xlib_strlist_nullable(&v[0]);
    *argc = i;
    free(data);
    return 1;
}

/* Builds the WM_CLASS res_name/res_class NUL-separated byte buffer. */
int XSetClassHint(Display *d, Window w, XClassHint *ch)
{
    const char *__null_terminated res =
        ch->res_name ? mw_xlib_cstr(ch->res_name) : "";
    const char *__null_terminated cls =
        ch->res_class ? mw_xlib_cstr(ch->res_class) : "";
    const char *__bidi_indexable rv = __null_terminated_to_indexable(res);
    const char *__bidi_indexable cv = __null_terminated_to_indexable(cls);
    size_t rl = strlen(res), cl = strlen(cls);
    size_t n = rl + 1 + cl + 1;
    unsigned char *__bidi_indexable buf = malloc(n);     /* the name can come from argv/-name */
    if (!buf) return 0;
    for (size_t i = 0; i < rl; i++) buf[i] = (unsigned char)rv[i];
    buf[rl] = 0;
    for (size_t i = 0; i < cl; i++) buf[rl + 1 + i] = (unsigned char)cv[i];
    buf[rl + 1 + cl] = 0;
    XChangeProperty(d, w, XA_WM_CLASS, XA_STRING, 8, PropModeReplace,
                    buf, (int)n);
    free(buf);
    return 1;
}

static char *__null_terminated _Nullable raw_copy_n(const char *__counted_by(n) s, size_t n)
{
    char *__single _Nullable out = malloc(n + 1);
    if (!out) return NULL;
    unsigned char *__bidi_indexable ov = mw_xlib_bytes_mut(out, n + 1);
    for (size_t i = 0; i < n; i++) ov[i] = (unsigned char)s[i];
    ov[n] = 0;
    return mw_xlib_cstr(out);
}

/* Parses the WM_CLASS property into caller-owned class hint strings. */
Status XGetClassHint(Display *d, Window w, XClassHint *ch)
{
    unsigned long ni = 0;
    unsigned char *__single _Nullable data =
        mw_prop_get(d, w, XA_WM_CLASS, XA_STRING, 8, &ni);
    if (!data) return 0;
    const unsigned char *__bidi_indexable val =
        mw_xlib_text_bytes(data, ni);
    const char *__bidi_indexable rdata = (const char *)val;
    size_t rl = 0;
    while (rl < ni && val[rl] != 0) rl++;
    char *__null_terminated _Nullable rn = NULL;
    char *__null_terminated _Nullable rc = NULL;
    _Slice(const char, rn_s, rdata, 0, rl);
    rn = raw_copy_n(rn_s, rn_s_n);
    /* Only one string present: libX11 reports an empty class. */
    if (rl + 1 < ni) {
        _Slice(const char, rc_s, rdata, rl + 1, ni - rl - 1);
        rc = raw_copy_n(rc_s, rc_s_n);
    } else {
        rc = raw_copy_n(rdata, 0);
    }
    free(data);
    if (!rn || !rc) {
        free(rn);
        free(rc);
        return 0;
    }
    ch->res_name = mw_abi_str(rn);
    ch->res_class = mw_abi_str(rc);
    return 1;
}

XClassHint *_Nullable XAllocClassHint(void)
{  return calloc(1, sizeof(XClassHint));  }

void XSetWMProperties(Display *d, Window w, XTextProperty *_Nullable window_name,
                      XTextProperty *_Nullable icon_name,
                      char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                      int argc, XSizeHints *_Nullable normal_hints,
                      XWMHints *_Nullable wm_hints, XClassHint *_Nullable class_hints)
{
    if (window_name) XSetWMName(d, w, window_name);
    if (icon_name) XSetWMIconName(d, w, icon_name);
    if (argv) XSetCommand(d, w, argv, argc);
    if (normal_hints) XSetWMNormalHints(d, w, normal_hints);
    if (wm_hints) XSetWMHints(d, w, wm_hints);
    if (class_hints) XSetClassHint(d, w, class_hints);
 }

/* Legacy ICCCM convenience setter passing string wrappers through legacy
 * XTextProperty and raw argv/character-pointer interfaces. */
/* Historical XSetStandardProperties stores the 15-long WM_NORMAL_HINTS
 * format, matching Xorg's XSetNormalHints rather than XSetWMNormalHints. */
static void set_standard_size_hints(Display *d, Window w, const XSizeHints *h)
{
    long p[15];
    p[0]  = h->flags;
    p[1]  = h->x;            p[2]  = h->y;
    p[3]  = h->width;        p[4]  = h->height;
    p[5]  = h->min_width;    p[6]  = h->min_height;
    p[7]  = h->max_width;    p[8]  = h->max_height;
    p[9]  = h->width_inc;    p[10] = h->height_inc;
    p[11] = h->min_aspect.x; p[12] = h->min_aspect.y;
    p[13] = h->max_aspect.x; p[14] = h->max_aspect.y;
    XChangeProperty(d, w, XA_WM_NORMAL_HINTS, XA_WM_SIZE_HINTS, 32,
                    PropModeReplace, (const unsigned char *)p, 15);
}

int XSetStandardProperties(Display *d, Window w,
                            _Xconst char *__null_terminated _Nullable window_name,
                            _Xconst char *__null_terminated _Nullable icon_name,
                            Pixmap icon_pixmap,
                            char *__null_terminated _Nullable *__counted_by_or_null(argc) argv,
                            int argc, XSizeHints *hints)
{
    (void)icon_pixmap;     /* no icons on Wayland */
    XTextProperty tp;
    const char *__null_terminated title = "";
    if (window_name) title = window_name;
    tp.value = (unsigned char *)mw_abi_str(title);
    tp.encoding = XA_STRING; tp.format = 8;
    tp.nitems = strlen(title);
    if (window_name) XSetWMName(d, w, &tp);
    if (icon_name) XSetIconName(d, w, icon_name);
    if (argv) XSetCommand(d, w, argv, argc);
    if (hints) set_standard_size_hints(d, w, hints);
    return 1;
 }

/* ICCCM WM_NORMAL_HINTS is 18 longs, in this order (libX11's xPropSizeHints).
 * The struct cannot be handed to XChangeProperty directly: property data is a
 * long array, and XSizeHints also holds ints. */
static void size_hints_to_longs(const XSizeHints *h, long *__counted_by(18) p)
{
    p[0]  = h->flags;
    p[1]  = h->x;            p[2]  = h->y;
    p[3]  = h->width;        p[4]  = h->height;
    p[5]  = h->min_width;    p[6]  = h->min_height;
    p[7]  = h->max_width;    p[8]  = h->max_height;
    p[9]  = h->width_inc;    p[10] = h->height_inc;
    p[11] = h->min_aspect.x; p[12] = h->min_aspect.y;
    p[13] = h->max_aspect.x; p[14] = h->max_aspect.y;
    p[15] = h->base_width;   p[16] = h->base_height;
    p[17] = h->win_gravity;
 }

/* Real libX11 requires at least the 15-long ICCCM size-hint format; it
 * loads only the fields present, masks flags to the supported bits, and
 * leaves untouched fields beyond the stored format alone. */
static int size_hints_from_longs(const long *__counted_by(n) p, unsigned long n,
                                 XSizeHints *h, long *supplied)
{
    if (n < 15) return 0;
    h->flags = (long)((unsigned long)p[0] & (n >= 18 ? 0x3ffUL : 0xffUL));
    h->x = (int)p[1];
    h->y = (int)p[2];
    h->width = (int)p[3];
    h->height = (int)p[4];
    h->min_width = (int)p[5];
    h->min_height = (int)p[6];
    h->max_width = (int)p[7];
    h->max_height = (int)p[8];
    h->width_inc = (int)p[9];
    h->height_inc = (int)p[10];
    h->min_aspect.x = (int)p[11];
    h->min_aspect.y = (int)p[12];
    h->max_aspect.x = (int)p[13];
    h->max_aspect.y = (int)p[14];
    if (n >= 18) {
        h->base_width = (int)p[15];
        h->base_height = (int)p[16];
        h->win_gravity = (int)p[17];
    }
    if (supplied) *supplied = (long)(n >= 18 ? 0x3ffUL : 0xffUL);
    return 1;
}

void XSetWMNormalHints(Display *d, Window w, XSizeHints *hints)
{
    long prop[18];
    size_hints_to_longs(hints, prop);
    XChangeProperty(d, w, XA_WM_NORMAL_HINTS, XA_WM_SIZE_HINTS, 32,
                    PropModeReplace, (const unsigned char *)prop, 18);
 }

Status XGetWMNormalHints(Display *d, Window w, XSizeHints *hints,
                         long *_Nullable supplied)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, XA_WM_NORMAL_HINTS,
                                                XA_WM_SIZE_HINTS, 32, &ni);
    if (!data || !hints) { free(data); return 0; }
    const long *p = prop_long_view(data, ni);
    int ok = size_hints_from_longs(p, ni, hints, supplied);
    free(data);
    return ok;
 }

Status XGetNormalHints(Display *d, Window w, XSizeHints *hints)
{  long s; return XGetWMNormalHints(d, w, hints, &s);  }

XSizeHints *_Nullable XAllocSizeHints(void)
{  return calloc(1, sizeof(XSizeHints));  }

int XSetWMHints(Display *d, Window w, XWMHints *hints)
{
    /* WM_HINTS is 9 longs (libX11's xPropWMHints); only some fields are set,
     * matching the flags. */
    long prop[9] = {0};
    prop[0] = hints->flags;
    prop[1] = hints->input;
    prop[2] = hints->initial_state;
    prop[3] = (long)hints->icon_pixmap;
    prop[4] = (long)hints->icon_window;
    prop[5] = hints->icon_x;
    prop[6] = hints->icon_y;
    prop[7] = (long)hints->icon_mask;
    prop[8] = (long)hints->window_group;
    XChangeProperty(d, w, XA_WM_HINTS, XA_WM_HINTS, 32, PropModeReplace,
                    (const unsigned char *)prop, 9);
    return 1;
 }

XWMHints *_Nullable XGetWMHints(Display *d, Window w)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, XA_WM_HINTS, XA_WM_HINTS, 32, &ni);
    if (!data) return NULL;
    const long *p = prop_long_view(data, ni);
    XWMHints *__single h = ((XWMHints *__single)(calloc(1, sizeof(XWMHints))));
    if (!h) { free(data); return NULL; }
    if (ni > 0) h->flags = p[0];
    if (ni > 1) h->input = (Bool)p[1];
    if (ni > 2) h->initial_state = (int)p[2];
    if (ni > 3) h->icon_pixmap = (Pixmap)p[3];
    if (ni > 4) h->icon_window = (Window)p[4];
    if (ni > 5) h->icon_x = (int)p[5];
    if (ni > 6) h->icon_y = (int)p[6];
    if (ni > 7) h->icon_mask = (Pixmap)p[7];
    if (ni > 8) h->window_group = (XID)p[8];
    free(data);
    return h;
 }

XWMHints *_Nullable XAllocWMHints(void)
{  return calloc(1, sizeof(XWMHints));  }

Status XSetWMProtocols(Display *d, Window w, Atom *protocols, int count)
{
    return XChangeProperty(d, w, mw_intern_atom(d, "WM_PROTOCOLS", False),
                           XA_ATOM, 32, PropModeReplace,
                           (const unsigned char *)protocols, count);
 }

Status XGetWMProtocols(Display *d, Window w, Atom *_Nullable *protocols, int *count)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, mw_intern_atom(d, "WM_PROTOCOLS", True),
                                                XA_ATOM, 32, &ni);
    if (!data) {
        /* Real libX11 leaves the caller's outputs untouched when the
         * property is missing or absent, matching XGetWMNormalHints. */
        return 0;
    }
    if (protocols) *protocols = (Atom *)prop_long_mut(data, ni);
    if (count) *count = (int)ni;
    return 1;
 }

int XSetTransientForHint(Display *d, Window w, Window prop_window)
{
    XChangeProperty(d, w, XA_WM_TRANSIENT_FOR, XA_WINDOW, 32, PropModeReplace,
                    (const unsigned char *)&prop_window, 1);
    return 1;
 }

Status XGetTransientForHint(Display *d, Window w, Window *_Nullable prop_window)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, XA_WM_TRANSIENT_FOR, XA_WINDOW,
                                                32, &ni);
    if (!data) return 0;
    if (ni < 1 || !prop_window) { free(data); return 0; }
    const long *p = prop_long_view(data, ni);
    *prop_window = (Window)p[0];
    free(data);
    return 1;
 }

Status XSetWMColormapWindows(Display *d, Window w, Window *cw, int n)
{
    return XChangeProperty(d, w, mw_intern_atom(d, "WM_COLORMAP_WINDOWS", False),
                           XA_WINDOW, 32, PropModeReplace,
                           (const unsigned char *)cw, n);
 }

Status XGetWMColormapWindows(Display *d, Window w,
                             Window *_Nullable *cw, int *n)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, mw_intern_atom(d, "WM_COLORMAP_WINDOWS", True),
                                                XA_WINDOW, 32, &ni);
    if (!data) {
        if (cw) *cw = NULL;
        if (n) *n = 0;
        return 0;
    }
    if (cw) *cw = (Window *)prop_long_mut(data, ni);
    if (n) *n = (int)ni;
    return 1;
 }

void XSetWMSizeHints(Display *d, Window w, XSizeHints *h, Atom a)
{
    long prop[18];
    size_hints_to_longs(h, prop);
    XChangeProperty(d, w, a, XA_WM_SIZE_HINTS, 32, PropModeReplace,
                    (const unsigned char *)prop, 18);
 }

Status XGetWMSizeHints(Display *d, Window w, XSizeHints *h,
                       long *_Nullable s, Atom a)
{
    unsigned long ni = 0;
    unsigned char *_Nullable data = mw_prop_get(d, w, a, XA_WM_SIZE_HINTS, 32, &ni);
    if (!data || !h) { free(data); return 0; }
    const long *p = prop_long_view(data, ni);
    int ok = size_hints_from_longs(p, ni, h, s);
    free(data);
    return ok;
 }

/* Rotates property atoms across a raw caller Atom array and temporary
 * MwProp pointer array. */
int XRotateWindowProperties(Display *d, Window w,
                            Atom *__counted_by(num_prop) properties,
                            int num_prop, int npositions)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win || !properties || num_prop <= 0) return 1;
    int shift = npositions % num_prop;
    if (shift < 0) shift += num_prop;
    if (shift == 0) return 1;

    /* All named properties must exist on the window (otherwise BadMatch). */
    MwProp *_Nullable *__bidi_indexable props = malloc((size_t)num_prop * sizeof *props);
    if (!props) return 0;
    for (int i = 0; i < num_prop; i++) {
        props[i] = mw_get_prop(d, win, properties[i]);
        if (!props[i]) {
            free(props);
            mw_deliver_error(d, BadMatch, X_RotateProperties, 0, w, 0);
            return 1;
        }
    }
    for (int i = 0; i < num_prop; i++) {
        MwProp *__single p = ((MwProp *__single)(props[i]));
        if (p) p->atom = properties[(i + shift) % num_prop];
    }
    for (int i = 0; i < num_prop; i++)
        mw_window_props_changed(d, win, properties[i]);
    free(props);
    return 1;
 }
