/* session.c — the X11 session protocol, relayed across shim processes.
 *
 * X sessions use two ClientMessages to a top-level window: WM_SAVE_YOURSELF
 * (save state, then republish WM_COMMAND) and WM_DELETE_WINDOW (close).  A
 * client opts in by listing the atom in WM_PROTOCOLS.  The sender is normally
 * the session manager or window manager -- one process, while every X client
 * here is its own X server, so it cannot reach them directly.
 *
 * When XLIB_WAYLAND_SESSION is set, each process listens on a Unix socket under
 * XDG_RUNTIME_DIR and a session manager relays the request by connecting and
 * writing "save" or "close"; the process then delivers the ClientMessage to its
 * own opted-in top-level windows.  (XSMP/ICE is a separate protocol and is not
 * libX11's concern.)
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"
#include <poll.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static bool session_enabled(Display *d)
{__unsafe { 
    (void)d;
    const char *__single env = mw_cstr(mw_secure_getenv("XLIB_WAYLAND_SESSION"));
    return env && *env && ((const char *__unsafe_indexable)(env))[0] != '0' && ((const char *__unsafe_indexable)(env))[0] != 'n' && ((const char *__unsafe_indexable)(env))[0] != 'N';
 }}

void mw_session_init(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    __atomic_store_n(&dp->session_fd, -1, __ATOMIC_SEQ_CST);
    ((char *__unsafe_indexable)(dp->session_path))[0] = 0;
    if (!session_enabled(d)) return;

    char base[200], dir[230];
    if (!mw_runtime_dir(base, sizeof base)) return;       /* no safe dir */
    snprintf(dir, sizeof dir, "%s/session", base);
    mkdir(dir, 0700);
    struct stat st;
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 077) != 0)
        return;
    /* The socket path has to fit both sockaddr_un and session_path. */
    struct sockaddr_un probe;
    int w = snprintf(dp->session_path, sizeof dp->session_path, "%s/%ld", dir,
                     (long)getpid());
    if (w < 0 || (size_t)w >= sizeof probe.sun_path ||
        (size_t)w >= sizeof dp->session_path) {
        ((char *__unsafe_indexable)(dp->session_path))[0] = 0;
        return;
    }
    unlink(dp->session_path);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return;
    struct sockaddr_un sa;
    mw_memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    mw_memcpy(sa.sun_path, dp->session_path, (size_t)w + 1);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 ||
        chmod(dp->session_path, 0600) != 0 ||
        listen(fd, 8) != 0) {
        close(fd);
        unlink(dp->session_path);
        ((char *__unsafe_indexable)(dp->session_path))[0] = 0;
        return;
    }
    __atomic_store_n(&dp->session_fd, fd, __ATOMIC_SEQ_CST);
 }}

void mw_session_fini(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int fd = __atomic_exchange_n(&dp->session_fd, -1, __ATOMIC_SEQ_CST);
    if (fd >= 0) {
        close(fd);
    }
    if (((char *__unsafe_indexable)(dp->session_path))[0]) {
        unlink(dp->session_path);
        ((char *__unsafe_indexable)(dp->session_path))[0] = 0;
    }
 }}

int mw_session_poll_fd(Display *d)
{__unsafe { 
    return __atomic_load_n(&MWD(d)->session_fd, __ATOMIC_SEQ_CST);
 }}

/* Deliver `msg` (a WM_PROTOCOLS atom) to every mapped toplevel that listed it
 * in WM_PROTOCOLS. */
static void session_deliver(Display *d, Atom msg)
{__unsafe { 
    Atom wmproto = mw_intern_atom(d, "WM_PROTOCOLS", False);
    MwWindow *__single root = mw_window(d, MWSCR(d)->root);
    if (!root) return;
    for (MwWindow *__single w = ((MwWindow *__single)(root->children)); w; w = w->next_sib) {
        if (w->input_only || !w->mapped) continue;

        unsigned long n = 0;
        unsigned char *__single data = ((unsigned char *__single)(mw_prop_get(d, w->id, wmproto, XA_ATOM, 32, &n)));
        if (!data) continue;
        int has = 0;
        for (unsigned long i = 0; i < n; i++) {
            long v = 0;
            mw_memcpy(&v, ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(data)) + (i * sizeof(long))))), sizeof(long));
            if ((Atom)v == msg) { has = 1; break; }
        }
        XFree(data);
        if (!has) continue;

        XClientMessageEvent ev;
        mw_memset(&ev, 0, sizeof ev);
        ev.type = ClientMessage;
        ev.display = d;
        ev.window = w->id;
        ev.message_type = wmproto;
        ev.format = 32;
        ((long *__unsafe_indexable)(ev.data.l))[0] = (long)msg;
        ((long *__unsafe_indexable)(ev.data.l))[1] = (long)mw_now();
        mw_put_event(d, (XEvent *)&ev);
        if (MW_TRACE())
            fprintf(stderr, "MW: session %s -> win 0x%lx\n",
                    msg == XInternAtom(d, "WM_DELETE_WINDOW", False)
                        ? "WM_DELETE_WINDOW" : "WM_SAVE_YOURSELF",
                    (unsigned long)w->id);
    }
 }}

void mw_session_handle_ready(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int sfd = __atomic_load_n(&dp->session_fd, __ATOMIC_SEQ_CST);
    if (sfd < 0) return;
    int fd = accept4(sfd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return;
    if (!mw_peer_is_self(fd)) { close(fd); return; }
    /* The connection is accepted as soon as it is made, possibly before
     * mw-session has written its command: wait briefly for it rather than
     * drop it. */
    char buf[64];
    ssize_t n = -1;
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    if (poll(&pfd, 1, 200) == 1)
        do n = read(fd, buf, sizeof buf - 1); while (n < 0 && errno == EINTR);
    close(fd);
    if (n <= 0) return;
    ((char *__unsafe_indexable)(buf))[n] = 0;
    if (strncmp(buf, "save", 4) == 0)
        session_deliver(d, mw_intern_atom(d, "WM_SAVE_YOURSELF", False));
    else if (strncmp(buf, "close", 5) == 0)
        session_deliver(d, mw_intern_atom(d, "WM_DELETE_WINDOW", False));
 }}
