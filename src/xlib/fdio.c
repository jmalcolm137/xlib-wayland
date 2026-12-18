/* fdio.c — writing a whole buffer to a peer's descriptor (a Wayland
 * clipboard pipe, a broker socket) without the peer being able to kill or
 * hang the X client. */
#define _GNU_SOURCE
#include "mw_safe.h"
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/socket.h>

/* mkdir/getsockopt are plain syscall boundaries whose libc declarations are
 * not annotated for Safe C; keep the calls in these small wrappers. */
__unsafe static int fd_mkdir(char *__counted_by(n) path, size_t n, mode_t mode)
{
    (void)n;
    return mkdir(path, mode);
}

/* poll(2) is a POSIX syscall boundary whose libc declaration has no Safe C
 * access contract; keep the call in this small audited wrapper. */
__unsafe static int fd_poll_readable(int fd, int timeout_ms)
{
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    return poll(&pfd, 1, timeout_ms);
}

bool mw_wait_readable(int fd, int timeout_ms)
{
    return fd_poll_readable(fd, timeout_ms) == 1;
}

__unsafe static int fd_getsockopt(int fd, int level, int optname, void *optval,
                                  socklen_t *optlen)
{
    return getsockopt(fd, level, optname, optval, optlen);
}

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
 }

/* Write all `len` bytes to `fd`.
 *  - SIGPIPE is blocked for the write, and one it raised is consumed, so a
 *    peer that has closed its end (it gave up, or a clipboard manager closed
 *    early) yields an error here instead of terminating the application;
 *  - the fd is made non-blocking and writability is awaited with poll(), so a
 *    peer that stops reading costs at most `timeout_ms`, not a hung client;
 *  - EINTR and short writes are retried.
 * Returns 0 when everything was written, -1 otherwise. */
/* Nonblocking write loop with SIGPIPE masking and timeout polling; this raw
 * POSIX I/O boundary keeps the original checked-at-call / unchecked-inside
 * pointer walk. */
int mw_write_all(int fd, const void *buf, size_t len, int timeout_ms)
{__unsafe { 
    if (fd < 0) return -1;
    const char *__single p = mw_cstr(buf);
    int fl = fcntl(fd, F_GETFL);
    if (fl >= 0 && !(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl | O_NONBLOCK);

    sigset_t pipe_set, old;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old);

    uint64_t deadline = mono_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 0);
    int rc = 0;
    bool epipe = false;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n > 0) { (p = ((const char *)mw_forge((( (const char *__unsafe_indexable)(p)) + (n))))); len -= (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            uint64_t now = mono_ms();
            if (now >= deadline) { rc = -1; break; }
            struct pollfd pfd = { .fd = fd, .events = POLLOUT };
            int pr = poll(&pfd, 1, (int)(deadline - now));
            if (pr < 0 && errno == EINTR) continue;
            if (pr <= 0 || (pfd.revents & (POLLERR | POLLNVAL))) { rc = -1; break; }
            continue;
        }
        if (n < 0 && errno == EPIPE) epipe = true;
        rc = -1;
        break;
    }

    /* Swallow the SIGPIPE this write raised -- unless the caller's mask
     * already blocked SIGPIPE, in which case a plain write would have left it
     * pending as well, and the application expects to find it there. */
    if (epipe && !sigismember(&old, SIGPIPE)) {
        struct timespec zero = { 0, 0 };
        while (sigtimedwait(&pipe_set, NULL, &zero) < 0 && errno == EINTR) {}
    }
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (fl >= 0 && !(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl);
    return rc;
 }}

/* One non-blocking write attempt, with the same SIGPIPE handling: the number
 * of bytes written (0 when the peer is not ready), or -1 on an error such as
 * the peer having gone away. */
ssize_t mw_write_some(int fd, const void *buf, size_t len)
{
    if (fd < 0) return -1;
    if (len == 0) return 0;
    int fl = fcntl(fd, F_GETFL);
    if (fl >= 0 && !(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    sigset_t pipe_set, old;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old);
    ssize_t n;
    do n = write(fd, buf, len); while (n < 0 && errno == EINTR);
    int err = errno;
    if (n < 0 && err == EPIPE && !sigismember(&old, SIGPIPE)) {
        struct timespec zero = { 0, 0 };
        while (sigtimedwait(&pipe_set, NULL, &zero) < 0 && errno == EINTR) {}
    }
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (fl >= 0 && !(fl & O_NONBLOCK)) fcntl(fd, F_SETFL, fl);
    if (n < 0) return (err == EAGAIN || err == EWOULDBLOCK) ? 0 : -1;
    return n;
 }

/* The directory for the files and sockets shim processes share:
 * $XDG_RUNTIME_DIR/xlib-wayland, or /tmp/xlib-wayland-<uid> without one.
 * It is created mode 0700 and only used if it is a real directory owned by
 * this user and closed to others -- a shared /tmp/xlib-wayland could be
 * created first by another user, who would then own (or symlink) the files
 * in it.  False when there is no safe directory. */
bool mw_runtime_dir(char *__counted_by(n) buf, size_t n)
{
    const char *__null_terminated _Nullable rt =
        mw_secure_getenv("XDG_RUNTIME_DIR");
    int w;
    if (rt && *rt && rt[0] != '/') return false;
    if (rt && *rt) w = snprintf(buf, n, "%s/xlib-wayland", rt);
    else           w = snprintf(buf, n, "/tmp/xlib-wayland-%u", (unsigned)getuid());
    if (w < 0 || (size_t)w >= n) return false;
    (void)fd_mkdir(buf, n, 0700);
    struct stat st;
    if (lstat(buf, &st) != 0 || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 077) != 0)
        return false;
    return true;
 }

bool mw_fd_owned_regular(int fd)
{
    struct stat st;
    return fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
           st.st_uid == getuid();
 }

int mw_state_open(const char *__null_terminated path _Noescape, int flags,
                  int lock_op)
{
    if (!path || !*path) return -1;
    int fd = open(path, flags | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (!mw_fd_owned_regular(fd)) {
        close(fd);
        return -1;
    }
    if (lock_op != 0) {
        while (flock(fd, lock_op) < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
    }
    return fd;
 }

/* Reads an arbitrary-sized shared-state file into a growing NUL-terminated
 * heap buffer; the raw buffer offsets stay in this audited I/O helper. */
char *__null_terminated _Nullable mw_state_read(int fd, size_t max_bytes, size_t *_Nullable out_len)
{__unsafe { 
    if (out_len) *out_len = 0;
    if (fd < 0) return NULL;
    size_t cap = 4096;
    if (max_bytes && cap > max_bytes) cap = max_bytes;
    char *__single buf = mw_v(malloc(cap + 1));
    if (!buf) return NULL;
    size_t n = 0;
    for (;;) {
        if (max_bytes && n >= max_bytes) break;
        if (n == cap) {
            size_t ncap = cap * 2;
            if (max_bytes && ncap > max_bytes) ncap = max_bytes;
            char *__single nb = mw_v(realloc(buf, ncap + 1));
            if (!nb) { free(buf); return NULL; }
            buf = nb;
            cap = ncap;
        }
        size_t want = cap - n;
        ssize_t r = read(fd, ((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (n)))), want);
        if (r > 0) { n += (size_t)r; continue; }
        if (r == 0) break;
        if (errno == EINTR) continue;
        free(buf);
        return NULL;
    }
    ((char *__unsafe_indexable)(buf))[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
 }}

/* The runtime directory is 0700, but a socket path is still reachable by
 * anyone who can traverse to it (a misconfigured or shared XDG_RUNTIME_DIR,
 * a /tmp fallback).  Only talk to processes of the same user. */
bool mw_peer_is_self(int fd)
{
    struct ucred cred;
    socklen_t clen = sizeof cred;
    return fd >= 0 &&
           fd_getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &clen) == 0 &&
           clen == sizeof cred && cred.uid == getuid();
 }

/* libc's secure_getenv has no safe-C terminator annotation; this wrapper
 * restores the NUL-terminated result contract. */
const char *__null_terminated _Nullable mw_secure_getenv(const char *__null_terminated name)
{
    const char *__single _Nullable s = secure_getenv(name);
    return s ? MW_FORGE_PTR(const char *__null_terminated, s) : NULL;
}
