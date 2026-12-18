/* broker.c — share X selections between shim processes over a Unix socket.
 *
 * Every shim process is its own X server (see DESIGN.md §3), so an X selection
 * owned by one client is invisible to every other client.  CDE relies on this in
 * a few places: the colour server (dtsession) owns "Customize Data:<screen>" and
 * dtstyle asks for it -- getting no answer, it concludes the colour server is
 * not running and disables the Style Manager's Color module.
 *
 * When enabled (XLIB_WAYLAND_SHARE_SELECTIONS), a shim advertises its ownership
 * of the shared selections in a file under XDG_RUNTIME_DIR and listens on a
 * per-process Unix socket.  A client that wants one of those selections with no
 * local owner connects to the owner's socket and asks it to convert; the owner
 * services the request through its own SelectionRequest path (the converter
 * writes the property and sends the SelectionNotify), captures the result, and
 * returns it, and the requestor posts the SelectionNotify locally -- exactly as
 * if the owner had been in this process.
 *
 * The protocol is a one-shot text exchange (selection/target/property names are
 * hex-encoded because they may contain spaces, e.g. "Customize Data:0"):
 *
 *   requestor -> owner   C <sel> <target> <prop>\n
 *   owner -> requestor   D <sel> <target> <prop> <type> <format> <nitems>
 *                          <nbytes> <hexdata>\n
 *   owner -> requestor   R <sel> <target> <prop>\n
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define MWB_DEADLINE_MS 5000

static int mwb_trace(void)
{ 
    return MW_TRACE_DND();
 }
#define TR(...) do { if (mwb_trace()) { fprintf(stderr, "MWB[%d] ", (int)getpid()); fprintf(stderr, __VA_ARGS__); } } while (0)


/* ------------------------------------------------------------------ utils */

/* Reads CLOCK_MONOTONIC into a timespec through the libc time ABI. */
static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
 }

/* Hex-encodes a legacy C string into a caller buffer through raw char pointers. */
/* Restores the NUL-terminated contract for XGetAtomName's allocated copy. */
static char *__null_terminated _Nullable mwb_atom_name(Display *d, Atom a)
{
    char *n = XGetAtomName(d, a);
    return n ? MW_FORGE_PTR(char *__null_terminated, n) : NULL;
}

/* Returns a prefix-set entry from the raw char** array. */
static const char *__null_terminated _Nullable mwb_set_at(MwBroker *b, int i)
{
    if (!b->sets || i < 0 || i >= b->nsets) return NULL;
    return b->sets[i];
}

static void hexenc_str(const char *__null_terminated _Nullable s,
                       char *__counted_by(outsz) out, size_t outsz)
{
    if (!out || outsz == 0) return;
    if (!s) { out[0] = 0; return; }
    static const char hx[] = "0123456789abcdef";
    const char *__bidi_indexable si = __null_terminated_to_indexable(s);
    size_t n = strlen(s);
    if (n > (outsz - 1) / 2) n = (outsz - 1) / 2;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)si[i];
        out[i * 2] = hx[c >> 4];
        out[i * 2 + 1] = hx[c & 0xf];
    }
    out[n * 2] = 0;
 }

/* ---------------------------------------------------------- shared registry */

/* The registry maps a shared selection name to the pid of the process whose
 * shim owns it.  It is a small line-oriented file written under an flock. */
#define MWB_REG_MAX ((size_t)1 << 20)
#define MWB_PROP_MAX ((size_t)64 << 20)

/* Rewrites the shared selection-registry file under flock using raw file
 * buffers/string scans. */
static void reg_set(MwBroker *b, const char *__null_terminated name, int pid)
{
    if (!name || !*name || strpbrk(name, "\t\r\n")) return;
    int fd = open(b->reg_path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return;
    if (!mw_fd_owned_regular(fd)) { close(fd); return; }
    flock(fd, LOCK_EX);

    /* Read the whole file (bounded). */
    char *__single _Nullable text = NULL;
    size_t cap = 0, len = 0;
    char chunk[512];
    ssize_t n;
    bool oom = false;
    while ((n = read(fd, chunk, sizeof chunk)) > 0) {
        if (len + (size_t)n + 1 > MWB_REG_MAX) { oom = true; break; }
        if (len + (size_t)n + 1 > cap) {
            cap = (len + (size_t)n + 1) * 2;
            char *__single _Nullable nt = realloc(text, cap);
            if (!nt) { oom = true; break; }
            text = nt;
        }
        for (ssize_t i = 0; i < n; i++)
            *MW_AT(char, text, len + (size_t)i) =
                *MW_AT(const char, chunk, i);
        len += (size_t)n;
    }
    if (oom) { free(text); flock(fd, LOCK_UN); close(fd); return; }
    if (!text) {
        text = malloc(1);
        if (!text) { flock(fd, LOCK_UN); close(fd); return; }
    }
    *MW_AT(char, text, len) = 0;

    /* Rewrite it without any existing entry for this name. */
    size_t nlen = strlen(name);
    size_t ocap = len + nlen + 32;
    char *__single _Nullable out = malloc(ocap);
    if (!out) { free(text); flock(fd, LOCK_UN); close(fd); return; }
    size_t olen = 0;
    size_t pos = 0;
    while (pos < len && *MW_AT(char, text, pos)) {
        size_t line_end = pos;
        while (line_end < len &&
               *MW_AT(char, text, line_end) != '\n' &&
               *MW_AT(char, text, line_end) != 0)
            line_end++;
        size_t ll = line_end - pos;
        bool skip = false;
        if (ll > nlen && *MW_AT(char, text, pos + nlen) == '\t') {
            skip = true;
            for (size_t i = 0; i < nlen; i++)
                if (*MW_AT(char, text, pos + i) !=
                    *MW_AT(const char, name, i)) {
                    skip = false;
                    break;
                }
        }
        if (!skip) {
            for (size_t i = 0; i < ll; i++)
                *MW_AT(char, out, olen + i) =
                    *MW_AT(const char, text, pos + i);
            olen += ll;
            *MW_AT(char, out, olen++) = '\n';
        }
        if (line_end < len && *MW_AT(char, text, line_end) == '\n')
            pos = line_end + 1;
        else
            pos = line_end;
    }
    if (pid > 0) {
        char num[32];
        int w = snprintf(num, sizeof num, "%d", pid);
        if (w > 0 && (size_t)w < sizeof num) {
            size_t extra = nlen + 1 + (size_t)w + 1;
            if (extra < ocap - olen) {
                for (size_t i = 0; i < nlen; i++)
                    *MW_AT(char, out, olen++) = *MW_AT(const char, name, i);
                *MW_AT(char, out, olen++) = '\t';
                for (int i = 0; i < w; i++)
                    *MW_AT(char, out, olen++) = *MW_AT(const char, num, i);
                *MW_AT(char, out, olen++) = '\n';
            }
        }
    }
    if (ftruncate(fd, 0) != 0) { /* best effort */ }
    lseek(fd, 0, SEEK_SET);
    ssize_t wn = write(fd, out, olen);
    (void)wn;
    free(out);
    free(text);
    flock(fd, LOCK_UN);
    close(fd);
}

/* Scans the shared selection-registry file using raw line/socket/file
 * parsing. */
static int reg_get(MwBroker *b, const char *name)
{
    int fd = open(b->reg_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return 0;
    if (!mw_fd_owned_regular(fd)) { close(fd); return 0; }
    flock(fd, LOCK_SH);
    FILE *__single f = ((FILE *__single)(fdopen(fd, "r")));
    if (!f) { flock(fd, LOCK_UN); close(fd); return 0; }
    char line[512];
    int  pid = 0;
    size_t nlen = strlen(name);
    if (nlen + 1 < sizeof line) {
        while (fgets(line, sizeof line, f)) {
            bool equal = true;
            for (size_t i = 0; i < nlen; i++)
                if (*MW_AT(const char, line, i) !=
                    *MW_AT(const char, name, i)) {
                    equal = false;
                    break;
                }
            if (equal && *MW_AT(const char, line, nlen) == '\t') {
                const char *__null_terminated rest =
                    MW_FORGE_PTR(const char *__null_terminated,
                                 (uintptr_t)line + nlen + 1);
                pid = mw_parse_int(rest);
                break;
            }
        }
    }
    flock(fd, LOCK_UN);
    fclose(f);
    return pid;
}

/* --------------------------------------------------------------- helpers */

/* Compares selection names against the raw char** prefix set. */
static bool atom_is_shared(MwBroker *b, Display *d, Atom selection)
{
    if (!b->enabled) return false;
    char *__null_terminated _Nullable name = mwb_atom_name(d, selection);
    if (!name) return false;
    bool share = false;
    for (int i = 0; i < b->nsets && !share; i++) {
        const char *s = mwb_set_at(b, i);
        if (!s) continue;
        size_t l = strlen(s);
        if (l && strncmp(name, s, l) == 0) share = true;
    }
    free(name);
    return share;
 }

/* ----------------------------------------------------------- lifecycle */

static void broker_sync_wake(MwBroker *b)
{ 
    if (!b || !b->dp) return;
    int lfd = (!b->serve.active && b->accept_fd < 0) ? b->listen_fd : -1;
    mw_wakeup_watch_broker(b->dp, lfd, b->xfer_fd, b->accept_fd, b->send_fd);
 }

/* Initializes broker state, parses environment prefixes and creates the
 * Unix listener socket from raw string/path buffers. */
void mw_broker_init(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    const char *env = mw_getenv("XLIB_WAYLAND_SHARE_SELECTIONS");
    if (!env || !*env) return;              /* sharing off by default */
    const char *__null_terminated envs =
        MW_FORGE_PTR(const char *__null_terminated, env);

    MwBroker *__single b = ((MwBroker *__single)(calloc(1, sizeof *b)));
    if (!b) return;
    b->dp = dp;
    b->listen_fd = b->xfer_fd = -1;
    b->accept_fd = -1;
    b->send_fd = -1;
    b->enabled = true;
    b->mypid = (int)getpid();
    b->xfer.fd = -1;
    b->serve.fd = -1;

    /* parse the comma-separated prefix list */
    size_t elen = strlen(envs);
    size_t pos = 0;
    while (pos < elen) {
        while (pos < elen && *MW_AT(const char, envs, pos) == ',') pos++;
        if (pos >= elen) break;
        size_t start = pos;
        while (pos < elen && *MW_AT(const char, envs, pos) != ',') pos++;
        size_t tstart = start;
        while (tstart < pos && *MW_AT(const char, envs, tstart) == ' ')
            tstart++;
        if (tstart >= pos) continue;
        size_t tlen = pos - tstart;
        char *__single _Nullable dup = malloc(tlen + 1);
        if (!dup) break;
        for (size_t i = 0; i < tlen; i++)
            *MW_AT(char, dup, i) =
                *MW_AT(const char, envs, tstart + i);
        *MW_AT(char, dup, tlen) = 0;
        char *__null_terminated _Nullable dupt =
            MW_FORGE_PTR(char *__null_terminated, dup);
        char *__null_terminated _Nullable *__single ns =
            MW_FORGE_PTR(char *__null_terminated _Nullable *__single,
                         realloc(b->sets,
                                 sizeof(char *) * (size_t)(b->nsets + 1)));
        if (!ns) { free(dupt); break; }
        *MW_AT(char *__null_terminated _Nullable, ns, b->nsets) = dupt;
        _Set(b->sets, b->nsets, ns, b->nsets + 1);
    }
    if (!mw_runtime_dir(b->dir, sizeof b->dir)) {     /* no safe directory */
        if (b->sets)
            for (int i = 0; i < b->nsets; i++) free(b->sets[i]);
        free(b->sets);
        free(b);
        return;
    }
    const char *__null_terminated dir =
        MW_FORGE_PTR(const char *__null_terminated, b->dir);
    snprintf(b->sock_path, sizeof b->sock_path, "%s/sel-%d.sock", dir, b->mypid);
    snprintf(b->reg_path, sizeof b->reg_path, "%s/selections", dir);

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    size_t spl = strlen(b->sock_path);
    if (spl < sizeof sa.sun_path) {
        for (size_t i = 0; i <= spl; i++)
            *MW_AT(char, sa.sun_path, i) =
                *MW_AT(const char, b->sock_path, i);
        unlink(b->sock_path);
        b->listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (b->listen_fd < 0 ||
            bind(b->listen_fd, MW_FORGE_PTR(struct sockaddr *, &sa), sizeof sa) != 0 ||
            chmod(b->sock_path, 0600) != 0 ||
            listen(b->listen_fd, 8) != 0) {
            if (b->listen_fd >= 0) close(b->listen_fd);
            b->listen_fd = -1;
        }
    }

    TR("init pid=%d sock=%s sets=%d\n", b->mypid, b->sock_path, b->nsets);
    dp->broker = b;
    broker_sync_wake(b);
}

/* Releases raw broker queues, pointer arrays and socket resources. */
void mw_broker_fini(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b) return;
    mw_wakeup_watch_broker(dp, -1, -1, -1, -1);
    if (b->listen_fd >= 0) close(b->listen_fd);
    if (b->xfer_fd >= 0)   close(b->xfer_fd);
    if (b->accept_fd >= 0) close(b->accept_fd);
    if (b->xfer.fd >= 0 && b->xfer.fd != b->xfer_fd) close(b->xfer.fd);
    if (b->serve.fd >= 0 && b->serve.fd != b->accept_fd) close(b->serve.fd);
    free(b->serve.pdata);
    free(b->serve.out);
    free(b->xfer.buf);
    while (b->xfer_queue) {
        MwXferReq *__single r = ((MwXferReq *__single)(b->xfer_queue));
        b->xfer_queue = r->next;
        free(r);
    }
    unlink(b->sock_path);
    if (b->sets)
        for (int i = 0; i < b->nsets; i++) free(b->sets[i]);
    free(b->sets);
    free(b);
    dp->broker = NULL;
 }

static void poke(MwBroker *b)
{ 
    broker_sync_wake(b);
 }

/* ------------------------------------------------------------- ownership */

/* Updates the shared registry through raw atom-name/file operations. */
void mw_broker_owner_changed(Display *d, Atom selection, Window owner)
{
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b || !atom_is_shared(b, d, selection)) return;
    if (mw_dnd_owns_window(d, owner)) return;
    char *__null_terminated _Nullable name = mwb_atom_name(d, selection);
    if (!name) return;
    TR("owner %s -> %s\n", name, owner != None ? "us" : "none");
    reg_set(b, name, owner != None ? b->mypid : 0);
    free(name);
 }

/* ----------------------------------------------------------- requestor */

/* Start the conversion for one request.  Returns true when it is in flight (or
 * was handed off); false when it cannot be served at all (no local/registered
 * owner). */
static void mwb_free_name(char *__null_terminated _Nullable s)
{
    if (s) XFree(MW_FORGE_PTR(XPointer, s));
}

/* Starts an outbound Unix-socket conversion with checked path/sockaddr
 * assembly and owned request buffers. */
static bool xfer_start(Display *d, Atom selection, Atom target, Atom property,
                       Window requestor, Time time)
{
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b || b->xfer.active) return false;

    char *__null_terminated _Nullable selname = mwb_atom_name(d, selection);
    if (!selname) return false;
    int owner_pid = reg_get(b, selname);
    TR("convert begin %s shared=%d owner_pid=%d mypid=%d\n", selname,
       atom_is_shared(b, d, selection), owner_pid, b->mypid);
    if (owner_pid <= 0 || owner_pid == b->mypid) {
        mwb_free_name(selname);
        return false;
    }

    char path[224];
    const char *__null_terminated dir =
        MW_FORGE_PTR(const char *__null_terminated, b->dir);
    int pl = snprintf(path, sizeof path, "%s/sel-%d.sock", dir, owner_pid);
    struct sockaddr_un sa;
    if (pl < 0 || (size_t)pl >= sizeof sa.sun_path) {
        mwb_free_name(selname);
        return false;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { mwb_free_name(selname); return false; }
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    for (int i = 0; i <= pl; i++)
        *MW_AT(char, sa.sun_path, i) = *MW_AT(const char, path, i);
    if (connect(fd, MW_FORGE_PTR(const struct sockaddr *, &sa), sizeof sa) != 0) {
        close(fd);
        mwb_free_name(selname);
        return false;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);

    TR("convert %s: prev active=%d fd=%d newfd=%d\n", selname,
       b->xfer.active, b->xfer.fd, fd);

    char *__null_terminated _Nullable tname = mwb_atom_name(d, target);
    char *__null_terminated _Nullable pname =
        mwb_atom_name(d, property == None ? target : property);
    char hs[512], ht[512], hp[512];
    hexenc_str(selname, hs, sizeof hs);
    hexenc_str(tname, ht, sizeof ht);
    hexenc_str(pname, hp, sizeof hp);
    char msg[1700];
    unsigned id = ++b->xfer_id_seq;
    int  mlen = snprintf(msg, sizeof msg, "C %u %s %s %s\n", id, hs, ht, hp);
    if (mlen < 0 || (size_t)mlen >= sizeof msg) {
        close(fd);
        mwb_free_name(selname);
        mwb_free_name(tname);
        mwb_free_name(pname);
        return false;
    }
    ssize_t wn = send(fd, msg, (size_t)mlen, MSG_NOSIGNAL);
    TR("convert %s -> pid %d\n", selname, owner_pid);
    mwb_free_name(selname);
    mwb_free_name(tname);
    mwb_free_name(pname);
    if (wn != mlen) { close(fd); return false; }

    b->xfer.active = true;
    b->xfer.fd = fd;
    atomic_store_explicit(&b->xfer_fd, fd, memory_order_seq_cst);
    b->xfer.retries = 0;
    b->xfer.id = id;
    b->xfer.selection = selection;
    b->xfer.target = target;
    b->xfer.property = property;
    b->xfer.requestor = requestor;
    b->xfer.time = time;
    b->xfer.len = 0;
    b->xfer.deadline_ms = now_ms() + MWB_DEADLINE_MS;
    mw_io_update_wake(d);
    poke(b);
    return true;
}

/* Start the next queued conversion, or refuse it so the waiting client is not
 * left without a SelectionNotify. */
/* Pops raw queued conversion requests and posts SelectionNotify events
 * through the untagged XEvent union. */
static void xfer_next(Display *d)
{
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b) return;
    while (b->xfer_queue && !b->xfer.active) {
        MwXferReq *__single r = ((MwXferReq *__single)(b->xfer_queue));
        b->xfer_queue = r->next;
        if (xfer_start(d, r->selection, r->target, r->property, r->requestor,
                       r->time)) {
            free(r);
            return;
        }
        XSelectionEvent se;
        memset(&se, 0, sizeof se);
        se.type = SelectionNotify;
        se.display = d;
        se.requestor = r->requestor;
        se.selection = r->selection;
        se.target = r->target;
        se.property = None;
        se.time = r->time;
        mw_put_event(d, MW_FORGE_PTR(XEvent *, &se));
        free(r);
    }
}

bool mw_broker_convert(Display *d, Atom selection, Atom target, Atom property,
                       Window requestor, Time time)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b || !atom_is_shared(b, d, selection)) return false;
    if (!b->xfer.active)
        return xfer_start(d, selection, target, property, requestor, time);

    /* One conversion at a time, but a client can have several outstanding --
     * the colour palette and a drag's file list, say.  Queue rather than drop:
     * a request that never gets a reply stalls the client's transfer (and a
     * failed file transfer is fatal to some CDE applications). */
    MwXferReq *__single r = ((MwXferReq *__single)(calloc(1, sizeof *r)));
    if (!r) return false;
    r->selection = selection;
    r->target = target;
    r->property = property;
    r->requestor = requestor;
    r->time = time;
    MwXferReq **__single pp = ((MwXferReq **__single)(&b->xfer_queue));
    while (*pp) pp = &(*pp)->next;
    *pp = r;
    TR("queued convert %lu (xfer busy)\n", (unsigned long)selection);
    return true;
 }

/* -------------------------------------------------------------- server */

/* Let the thread watch the fds again once the main thread has serviced
 * them -- the listen fd only once a connection can actually be accepted
 * (while a serve is running it stays readable, and re-arming it would bounce
 * wakeups between the two threads until the serve ends). */
static void broker_rearm(MwBroker *b)
{ 
    broker_sync_wake(b);
 }

int mw_broker_out_fd(Display *d)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    return b ? b->send_fd : -1;
 }

/* The serve is over (sent, refused or abandoned): release it. */
static void serve_close(Display *d)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b) return;
    bool motif = b->serve.motif;
    atomic_store_explicit(&b->send_fd, -1, memory_order_seq_cst);
    if (b->serve.fd >= 0) close(b->serve.fd);
    b->serve.fd = -1;
    b->serve.active = false;
    b->serve.sending = false;
    b->serve.got_prop = false;
    b->serve.motif = false;
    free(b->serve.pdata);
    b->serve.pdata = NULL;
    b->serve.pnbytes = b->serve.pnitems = 0;
    free(b->serve.out);
    b->serve.out = NULL;
    b->serve.out_len = b->serve.out_off = 0;
    if (motif) mw_dnd_serve_done(d);
    broker_rearm(b);
    mw_io_update_wake(d);
 }

/* Write as much of the reply as the peer takes now; the rest goes when the
 * socket is writable again (the broker thread wakes us).  Each bit of
 * progress extends the deadline, so only a peer that stops reading
 * altogether is given up on. */
/* Writes raw outgoing reply buffers to the peer socket. */
static void serve_send(Display *d)
{
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b) return;
    if (!b->serve.sending) return;
    if (!b->serve.out) { serve_close(d); return; }
    while (b->serve.out_off < b->serve.out_len) {
        ssize_t n = mw_write_some(b->serve.fd,
                                  MW_AT(const char, b->serve.out, b->serve.out_off),
                                  b->serve.out_len - b->serve.out_off);
        if (n < 0) { serve_close(d); return; }       /* the peer went away */
        if (n == 0) break;                            /* full: wait */
        b->serve.out_off += (size_t)n;
        b->serve.deadline_ms = now_ms() + MWB_DEADLINE_MS;
    }
    if (b->serve.out_off >= b->serve.out_len) {
        TR("serve sent %zu bytes\n", b->serve.out_len);
        serve_close(d);
        return;
    }
    atomic_store_explicit(&b->send_fd, b->serve.fd, memory_order_seq_cst);
    broker_rearm(b);
    mw_io_update_wake(d);
}

/* Build the reply (the data, or a refusal) and start sending it. */
/* Builds the hex-encoded reply from raw property data and atom names. */
static void serve_finish(Display *d, bool refuse)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b || !b->serve.active || b->serve.sending) return;

    /* A conversion for a Motif drag's icc handle: when it is done the
     * destination has the data, so the initiator's own drag can be ended (the
     * source shim defers that until the relay completes). */
    {
        char *__null_terminated _Nullable sn =
            mwb_atom_name(d, b->serve.selection);
        if (sn && strncmp(sn, "_MOTIF_ATOM_", 12) == 0) b->serve.motif = true;
        char *__null_terminated _Nullable tn =
            mwb_atom_name(d, b->serve.target);
        TR("serve finish fd=%d refuse=%d sel=%s tgt=%s bytes=%zu\n",
           b->serve.fd, refuse, sn ? sn : "?", tn ? tn : "?",
           b->serve.pnbytes);
        if (sn) XFree(MW_FORGE_PTR(XPointer, sn));
        if (tn) XFree(MW_FORGE_PTR(XPointer, tn));
    }
    if (b->serve.fd < 0) { serve_close(d); return; }

    char *__null_terminated _Nullable sn =
        mwb_atom_name(d, b->serve.selection);
    char *__null_terminated _Nullable tn =
        mwb_atom_name(d, b->serve.target);
    char *__null_terminated _Nullable pn =
        mwb_atom_name(d, b->serve.property);
    char hs[512], ht[512], hp[512], hy[512] = "";
    hexenc_str(sn, hs, sizeof hs);
    hexenc_str(tn, ht, sizeof ht);
    hexenc_str(pn, hp, sizeof hp);
    if (sn) XFree(MW_FORGE_PTR(XPointer, sn));
    if (tn) XFree(MW_FORGE_PTR(XPointer, tn));
    if (pn) XFree(MW_FORGE_PTR(XPointer, pn));

    char head[1700];
    int hl;
    size_t body = 0;
    if (refuse || !b->serve.got_prop) {
        hl = snprintf(head, sizeof head, "R %u %s %s %s\n", b->serve.id, hs, ht, hp);
    } else {
        char *__null_terminated _Nullable yn =
            mwb_atom_name(d, b->serve.ptype);
        hexenc_str(yn, hy, sizeof hy);
        if (yn) XFree(MW_FORGE_PTR(XPointer, yn));
        hl = snprintf(head, sizeof head, "D %u %s %s %s %s %d %lu %zu\n",
                      b->serve.id, hs, ht, hp, hy, b->serve.pformat,
                      b->serve.pnitems, b->serve.pnbytes);
        body = b->serve.pnbytes * 2 + 1;
    }
    if (hl < 0 || (size_t)hl >= sizeof head) { serve_close(d); return; }
    char *__single _Nullable out = malloc((size_t)hl + body);
    if (!out) { serve_close(d); return; }
    for (int i = 0; i < hl; i++)
        *MW_AT(char, out, i) = *MW_AT(const char, head, i);
    if (body) {
        static const char hx[] = "0123456789abcdef";
        if (b->serve.pdata) {
            for (size_t i = 0; i < b->serve.pnbytes; i++) {
                unsigned char byte =
                    *MW_AT(const unsigned char, b->serve.pdata, i);
                *MW_AT(char, out, (size_t)hl + i * 2) =
                    *MW_AT(const char, hx, (byte >> 4) & 0xf);
                *MW_AT(char, out, (size_t)hl + i * 2 + 1) =
                    *MW_AT(const char, hx, byte & 0xf);
            }
        }
        *MW_AT(char, out, (size_t)hl + b->serve.pnbytes * 2) = '\n';
    }
    free(b->serve.pdata);              /* the reply holds it now */
    b->serve.pdata = NULL;
    b->serve.out = out;
    b->serve.out_len = (size_t)hl + body;
    b->serve.out_off = 0;
    b->serve.sending = true;
    b->serve.deadline_ms = now_ms() + MWB_DEADLINE_MS;
    serve_send(d);
}

/* Reads/parses a raw text CONVERT request from the peer socket. */
static void serve_read(Display *d);

/* Accept a connection and start servicing a CONVERT. */
/* Accepts a peer socket connection for a selection conversion. */
static void serve_accept(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b || b->serve.active || b->accept_fd >= 0) return;
    int fd = accept4(b->listen_fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return;
    if (!mw_peer_is_self(fd)) { close(fd); return; }
    TR("serve_accept fd=%d\n", fd);
    b->accept_fd = fd;
    b->accept_deadline_ms = now_ms() + 3000;
    b->accept_len = 0;
    serve_read(d);
 }

/* Read a request off an accepted connection.  The request may not have arrived
 * yet (the peer connects and then writes): keep the fd and finish on a later
 * pump rather than closing it, which would make the peer's write fail with
 * EPIPE/SIGPIPE and kill it. */
static void serve_read(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b) return;
    int fd = b->accept_fd;
    if (fd < 0) return;

    bool complete = false;
    for (;;) {
        ssize_t n = read(fd, MW_AT(char, b->accept_buf, b->accept_len),
                         sizeof b->accept_buf - 1 - b->accept_len);
        if (n > 0) {
            b->accept_len += (size_t)n;
            *MW_AT(char, b->accept_buf, b->accept_len) = 0;
            bool has_nl = false;
            for (size_t i = 0; i < b->accept_len; i++)
                if (*MW_AT(const char, b->accept_buf, i) == '\n') {
                    has_nl = true;
                    break;
                }
            if (has_nl) { complete = true; break; }
            if (b->accept_len >= sizeof b->accept_buf - 1) { complete = true; break; }
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;  /* wait */
        break;   /* EOF or error */
    }

    if (!complete) {
        atomic_store_explicit(&b->accept_fd, -1, memory_order_seq_cst);
        b->accept_len = 0;
        close(fd);
        return;
    }

    char hs[512] = "", ht[512] = "", hp[512] = "";
    unsigned id = 0;
    bool parsed = false;
    if (*MW_AT(const char, b->accept_buf, 0) == 'C' &&
        *MW_AT(const char, b->accept_buf, 1) == ' ') {
        char req[1700];
        for (size_t i = 2; i <= b->accept_len; i++)
            *MW_AT(char, req, i - 2) =
                *MW_AT(const char, b->accept_buf, i);
        parsed = sscanf(req, "%u %511s %511s %511s",
                        &id, hs, ht, hp) == 4;
    }
    if (!parsed) {
        atomic_store_explicit(&b->accept_fd, -1, memory_order_seq_cst);
        b->accept_len = 0;
        close(fd);
        return;
    }

    char selname[256] = "", tname[256] = "", pname[256] = "";
    mw_hex_decode(hs, (unsigned char *)selname, sizeof selname - 1);
    mw_hex_decode(ht, (unsigned char *)tname, sizeof tname - 1);
    mw_hex_decode(hp, (unsigned char *)pname, sizeof pname - 1);

    /* Only a selection this process already knows can have an owner here, so
     * look it up without creating it: a peer must not be able to grow the
     * shared atom file with arbitrary names. */
    Atom sel = *MW_AT(const char, selname, 0) ?
        XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated, selname), True) : None;
    Atom tgt = None, prop = None;
    if (sel != None) {
        tgt = XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated, tname), False);
        prop = *MW_AT(const char, pname, 0) ?
            XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated, pname), False) : None;
    }
    TR("serve request fd=%d sel=%s tgt=%s prop=%s\n", fd, selname, tname, pname);
    Window owner = sel != None ? XGetSelectionOwner(d, sel) : None;
    if (owner == None || (dp->clip_window != None && owner == dp->clip_window)) {
        /* An explicit refusal, so the requestor need not wait for EOF. */
        char msg[1600];
        int l = snprintf(msg, sizeof msg, "R %u %s %s %s\n", id, hs, ht, hp);
        if (l > 0 && (size_t)l < sizeof msg) mw_write_all(fd, msg, (size_t)l, 1000);
        atomic_store_explicit(&b->accept_fd, -1, memory_order_seq_cst);
        b->accept_len = 0;
        close(fd);
        return;
    }

    if (b->serve.proxy_win == None)
        b->serve.proxy_win = XCreateSimpleWindow(d, XDefaultRootWindow(d),
                                                 0, 0, 1, 1, 0, 0, 0);
    /* Rotate across a fixed ring of 8 property atoms so delayed writes from an
     * earlier conversion cannot collide with the current one without leaking
     * unbounded atoms into the shared atom file. */
    {
        char pn[64];
        snprintf(pn, sizeof pn, "_XLIB_WAYLAND_SEL_%u", (++b->proxy_seq) & 7u);
        b->proxy_prop = XInternAtom(
            d, MW_FORGE_PTR(const char *__null_terminated, pn), False);
        XDeleteProperty(d, b->serve.proxy_win, b->proxy_prop);
    }
    b->serve.pdata = NULL;
    b->serve.pnbytes = 0;

    b->serve.active = true;
    b->serve.fd = fd;
    b->serve.id = id;
    atomic_store_explicit(&b->accept_fd, -1, memory_order_seq_cst); /* ownership moved to serve */
    b->accept_len = 0;
    b->serve.selection = sel;
    b->serve.target = tgt;
    b->serve.property = prop;
    b->serve.got_prop = false;
    b->serve.deadline_ms = now_ms() + MWB_DEADLINE_MS;
    mw_io_update_wake(d);

    /* Ask the local owner for the data through the normal XConvertSelection
     * path -- the same one the clipboard bridge uses -- rather than
     * synthesising a raw SelectionRequestEvent.  The owner is a real X client
     * (Motif's drop converter, the colour server); going through
     * XConvertSelection posts it a SelectionRequest the toolkit actually
     * dispatches, and its reply comes back as a SelectionNotify that
     * mw_broker_serve_notify() completes. */
    TR("posting XConvertSelection sel=%lu target=%lu\n", sel, tgt);
    XConvertSelection(d, sel, tgt, b->proxy_prop, b->serve.proxy_win,
                      CurrentTime);
}

/* The owner's converter wrote the property: capture it. */
/* Copies raw property payload bytes into the pending broker reply. */
bool mw_broker_capture_prop(Display *d, Window w, Atom property, Atom type,
                            int format, const unsigned char *_Nullable data,
                            unsigned long nitems)
{
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b || !b->serve.active || b->serve.sending) return false;
    if (w != b->serve.proxy_win || property != b->proxy_prop) return false;
    free(b->serve.pdata);
    b->serve.pdata = NULL;
    b->serve.pnbytes = 0;
    if (data && (format == 8 || format == 16 || format == 32)) {
        size_t unit = (size_t)format / 8;
        if (nitems <= MWB_PROP_MAX / unit) {
            size_t bytes = unit * nitems;
            unsigned char *__single _Nullable copy = malloc(bytes ? bytes : 1);
            if (copy) {
                for (size_t i = 0; i < bytes; i++)
                    *MW_AT(unsigned char, copy, i) =
                        *MW_AT(const unsigned char, data, i);
                b->serve.pdata = copy;
                b->serve.pnbytes = bytes;
            }
        }
    }
    b->serve.ptype = type;
    b->serve.pformat = format;
    b->serve.pnitems = nitems;
    b->serve.got_prop = true;
    /* Delete the captured property from our proxy window immediately so large
     * payloads do not accumulate in RAM until display close. */
    MwWindow *__single pw = ((MwWindow *__single)(mw_window(d, w)));
    if (pw) mw_del_prop(d, pw, property);
    TR("captured prop w=0x%lx prop=%lu type=%lu fmt=%d n=%lu\n",
       (unsigned long)w, (unsigned long)property, (unsigned long)type, format,
       nitems);
    return true;
}

/* The owner's converter sent the SelectionNotify: finish the transfer. */
bool mw_broker_serve_notify(Display *d, XSelectionEvent *se)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b || !b->serve.active || b->serve.sending) return false;
    if (se->requestor != b->serve.proxy_win) return false;
    bool refuse = (se->property == None);
    TR("serve notify refuse=%d\n", refuse);
    serve_finish(d, refuse);
    return true;
 }

/* A reply (DATA/REFUSE) arrived for our convert request. */
/* Reads/parses raw DATA/REFUSE replies and allocates property/format-32
 * buffers. */
static size_t xfer_find(const char *__single _Nullable buf, size_t len,
                        size_t start, char needle)
{
    if (!buf) return SIZE_MAX;
    for (size_t i = start; i < len; i++) {
        char c = *MW_AT(const char, buf, i);
        if (c == needle) return i;
        if (c == '\0') break;
    }
    return SIZE_MAX;
}

static void xfer_read(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b) return;
    bool eof = false;
    TR("xfer_read fd=%d len=%zu\n", b->xfer.fd, b->xfer.len);
    for (;;) {
        /* The buffer grows with the reply (a fixed 16 KiB one stalled every
         * transfer over ~8 KiB of data until the deadline refused it). */
        if (b->xfer.cap - b->xfer.len < 4096) {
            size_t ncap = b->xfer.cap ? b->xfer.cap * 2 : 16384;
            if (ncap > ((size_t)256 << 20)) break;      /* sanity limit */
            char *__single _Nullable nb = realloc(b->xfer.buf, ncap);
            if (!nb) break;
            b->xfer.buf = nb;
            b->xfer.cap = ncap;
        }
        char *__single _Nullable buf = b->xfer.buf;
        if (!buf) break;
        ssize_t n = read(b->xfer.fd,
                         MW_AT(char, buf, b->xfer.len),
                         b->xfer.cap - 1 - b->xfer.len);
        if (n > 0) {
            b->xfer.len += (size_t)n;
            *MW_AT(char, buf, b->xfer.len) = 0;
            size_t h = xfer_find(buf, b->xfer.len, 0, '\n');
            /* REFUSE is one line; DATA is a header line plus a hex data line,
             * so wait for the second newline before parsing. */
            if (h != SIZE_MAX &&
                (*MW_AT(const char, buf, 0) == 'R' ||
                 xfer_find(buf, b->xfer.len, h + 1, '\n') != SIZE_MAX))
                break;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) eof = true;  /* the owner closed: no more is coming */
        break;              /* EAGAIN: wait for the next pump */
    }
    char *__single _Nullable buf = b->xfer.buf;
    if (!buf) return;

    size_t nl_pos = xfer_find(buf, b->xfer.len, 0, '\n');
    bool complete = nl_pos != SIZE_MAX &&
        (*MW_AT(const char, buf, 0) == 'R' ||
         xfer_find(buf, b->xfer.len, nl_pos + 1, '\n') != SIZE_MAX);
    if (!complete) {
        /* Refused (the owner closed without a full reply) or timed out.
         * Waiting out the deadline on a closed socket spun both threads --
         * it stays readable at EOF -- and delayed the answer by 5 s. */
        if (eof || now_ms() >= b->xfer.deadline_ms) {
            /* Clear xfer_fd before closing so broker_thread cannot poll a
             * reused descriptor. */
            int dead_fd = b->xfer.fd;
            atomic_store_explicit(&b->xfer_fd, -1, memory_order_seq_cst); b->xfer.fd = -1; b->xfer.active = false;
            if (dead_fd >= 0) close(dead_fd);
            mw_send_selection_notify(d, b->xfer.requestor, b->xfer.selection,
                                     b->xfer.target, None, b->xfer.time);
            if (b->xfer.cap > 65536) {
                free(b->xfer.buf);
                b->xfer.buf = NULL;
                b->xfer.cap = 0;
            }
            b->xfer.len = 0;
            xfer_next(d);
        }
        return;
    }

    Atom sel = b->xfer.selection, tgt = b->xfer.target, prop = b->xfer.property;
    Window req = b->xfer.requestor;
    Time t = b->xfer.time;

    /* Every reply echoes the request id; anything else is a stale reply from a
     * previous conversion (sockets are reused), so ignore it and keep waiting
     * for the one that matches. */
    char hdr[2400];
    size_t hlen = 0;
    for (size_t i = 2; i < nl_pos && i < b->xfer.len &&
                       hlen + 1 < sizeof hdr; i++)
        *MW_AT(char, hdr, hlen++) = *MW_AT(const char, buf, i);
    *MW_AT(char, hdr, hlen) = 0;
    {
        unsigned rid = 0;
        if (b->xfer.len < 2 || sscanf(hdr, "%u", &rid) != 1 ||
            rid != b->xfer.id) {
            TR("xfer ignoring reply id=%u (want %u)\n", rid, b->xfer.id);
            b->xfer.len = 0;
            return;
        }
    }

    bool ok = false;
    if (*MW_AT(const char, buf, 0) == 'R') {
        /* refused */
    } else if (*MW_AT(const char, buf, 0) == 'D') {
        char hs[512], ht[512], hp[512], hy[512];
        int  fmt = 8;
        unsigned long nit = 0;
        size_t nbytes = 0;
        unsigned rid = 0;
        /* D <id> <sel> <target> <prop> <type> <format> <nitems> <nbytes> <hex>\n */
        if (sscanf(hdr, "%u %511s %511s %511s %511s %d %lu %zu",
                   &rid, hs, ht, hp, hy, &fmt, &nit, &nbytes) == 8 &&
            nbytes <= (size_t)(128u << 20)) {
            const char *__null_terminated hex =
                MW_FORGE_PTR(const char *__null_terminated,
                             (uintptr_t)buf + nl_pos + 1);
            unsigned char *__single _Nullable data = NULL;
            if (fmt == 8 || fmt == 16 || fmt == 32)
                data = malloc(nbytes ? nbytes : 1);
            char tname[256] = "";
            mw_hex_decode(hy, (unsigned char *)tname, sizeof tname - 1);
            char tgname[256] = "";
            mw_hex_decode(ht, (unsigned char *)tgname, sizeof tgname - 1);
            TR("xfer D target=%s type=%s fmt=%d nitems=%lu nbytes=%zu hexlen=%zu\n",
               tgname, tname, fmt, nit, nbytes, strlen(hex));

            /* nitems and format come from the peer: they must describe no
             * more than the bytes that actually arrived. */
            size_t unit = fmt == 32 ? 4 : fmt == 16 ? 2 : 1;
            if (data) {
                size_t got = mw_hex_decode(hex, data, nbytes);
                if (nit > got / unit) nit = got / unit;
                TR("xfer data target=%s type=%s fmt=%d nitems=%lu nbytes=%zu got=%zu\n",
                   tgname, tname, fmt, nit, nbytes, got);
                Atom type = *MW_AT(const char, tname, 0) ?
                    XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated, tname), False) :
                    XInternAtom(d, "STRING", False);
                if (got > 0 && fmt == 32) {
                    /* Xlib's format-32 interface takes an array of longs. */
                    long *__single _Nullable l = NULL;
                    l = malloc(sizeof(long) * (nit ? nit : 1));
                    if (l) {
                        for (unsigned long i = 0; i < nit; i++) {
                            unsigned char tmp[4];
                            for (size_t j = 0; j < sizeof tmp; j++)
                                tmp[j] = *MW_AT(const unsigned char, data,
                                                i * 4 + j);
                            uint32_t v;
                            memcpy(&v, tmp, sizeof v);
                            *MW_AT(long, l, i) = (long)v;
                        }
                        XChangeProperty(d, req, prop, type, 32, PropModeReplace,
                                        (const unsigned char *)l, (int)nit);
                        free(l);
                        ok = true;
                    }
                } else {
                    XChangeProperty(d, req, prop, type, fmt, PropModeReplace,
                                    data, (int)nit);
                    ok = true;
                }
                free(data);
            }
        }
    }
    /* post the SelectionNotify */
    mw_send_selection_notify(d, req, sel, tgt, ok ? prop : None, t);
    TR("xfer posted notify req=%lu prop=%lu qcount=%d\n", req, prop, dp->qcount);

    TR("xfer reply %c ok=%d sel=%lu target=%lu\n",
       *MW_AT(const char, buf, 0), ok,
       (unsigned long)sel, (unsigned long)tgt);
    int dead_fd = b->xfer.fd;
    atomic_store_explicit(&b->xfer_fd, -1, memory_order_seq_cst);
    b->xfer.fd = -1;
    b->xfer.active = false;
    if (dead_fd >= 0) close(dead_fd);
    if (b->xfer.cap > 65536) {
        free(b->xfer.buf);
        b->xfer.buf = NULL;
        b->xfer.cap = 0;
    }
    b->xfer.len = 0;
    xfer_next(d);
}

/* The earliest broker deadline (a transfer or a serve in progress), 0 for
 * none: the wakeup thread fires it, so a stalled conversion is given up even
 * in an idle client that sits in select(). */
uint64_t mw_broker_deadline(Display *d)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b) return 0;
    uint64_t t = 0;
    if (b->xfer.active) t = b->xfer.deadline_ms;
    if (b->accept_fd >= 0 && (!t || b->accept_deadline_ms < t)) t = b->accept_deadline_ms;
    if (b->serve.active && (!t || b->serve.deadline_ms < t)) t = b->serve.deadline_ms;
    return t;
 }

int mw_broker_poll_fd(Display *d)
{ 
    MwBroker *__single b = ((MwBroker *__single)(MWD(d)->broker));
    if (!b) return -1;
    if (b->accept_fd >= 0) return b->accept_fd;
    if (b->xfer.active) return b->xfer.fd;
    return b->listen_fd;
 }

void mw_broker_handle_ready(Display *d)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwBroker *__single b = ((MwBroker *__single)(dp->broker));
    if (!b) return;
    if (b->xfer.active) xfer_read(d);
    if (b->accept_fd >= 0) serve_read(d);
    if (b->accept_fd >= 0 && now_ms() >= b->accept_deadline_ms) {
        int afd = b->accept_fd;
        b->accept_fd = -1;
        b->accept_len = 0;
        close(afd);
    }
    if (b->serve.sending) serve_send(d);
    /* Drop a stalled serve before accepting anything new: otherwise one
     * conversion whose owner never answers blocks every later request (the
     * accept is refused and the client waits forever).  A reply the peer
     * stopped reading is abandoned; one never produced is refused. */
    if (b->serve.active && now_ms() >= b->serve.deadline_ms) {
        if (b->serve.sending) serve_close(d);
        else serve_finish(d, true);
    }
    if (b->listen_fd >= 0) serve_accept(d);
    broker_rearm(b);
    mw_io_update_wake(d);
 }
