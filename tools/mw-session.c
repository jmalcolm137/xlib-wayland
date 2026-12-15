/* mw-session — relay an X session command to every shim process.
 *
 * Stands in for a session manager (or a window manager on its behalf): connects
 * to each shim process's session socket under
 * $XDG_RUNTIME_DIR/xlib-wayland/session and sends "save" or "close", which the
 * process delivers as WM_SAVE_YOURSELF / WM_DELETE_WINDOW to its opted-in
 * top-level windows.  It speaks only Unix sockets; no X or Wayland needed.
 */
#define _GNU_SOURCE
#include "mw_safe.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char **argv)
{__unsafe { 
    if (argc < 2 || (strcmp(((char * *__unsafe_indexable)(argv))[1], "save") && strcmp(((char * *__unsafe_indexable)(argv))[1], "close"))) {
        fprintf(stderr, "usage: mw-session save|close\n");
        return 2;
    }
    const char *__single cmd = (const char *)mw_forge((void *__unsafe_indexable)((char * *__unsafe_indexable)(argv))[1]);
    /* The same directory the shim uses (see mw_runtime_dir). */
    const char *rt = mw_getenv("XDG_RUNTIME_DIR");
    char base[220], dir[256];
    if (rt && *rt) snprintf(base, sizeof base, "%s/xlib-wayland", rt);
    else snprintf(base, sizeof base, "/tmp/xlib-wayland-%u", (unsigned)getuid());

    struct stat st;
    if (lstat(base, &st) != 0 || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 077) != 0) {
        printf("MW-SESSION:%s sent=0 (unsafe runtime dir)\n", cmd);
        return 1;
    }
    snprintf(dir, sizeof dir, "%s/session", base);
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) ||
        st.st_uid != getuid() || (st.st_mode & 077) != 0) {
        printf("MW-SESSION:%s sent=0 (no session dir)\n", cmd);
        return 1;
    }

    DIR *dd = opendir(dir);
    if (!dd) {
        printf("MW-SESSION:%s sent=0 (no session dir)\n", cmd);
        return 1;
    }
    int sent = 0;
    struct dirent *e;
    while ((e = readdir(dd))) {
        if (((char *__unsafe_indexable)(e->d_name))[0] == '.') continue;
        struct sockaddr_un sa;
        mw_memset(&sa, 0, sizeof sa);
        sa.sun_family = AF_UNIX;
        int w = snprintf(sa.sun_path, sizeof sa.sun_path, "%s/%s", dir, e->d_name);
        if (w < 0 || (size_t)w >= sizeof sa.sun_path) continue;
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) continue;
        if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
            /* MSG_NOSIGNAL: a shim that went away must not kill us before
             * the rest have been told. */
            size_t cl = strlen(cmd);
            if (send(fd, cmd, cl, MSG_NOSIGNAL) == (ssize_t)cl &&
                send(fd, "\n", 1, MSG_NOSIGNAL) == 1)
                sent++;
        }
        close(fd);
    }
    closedir(dd);
    printf("MW-SESSION:%s sent=%d\n", cmd, sent);
    return sent > 0 ? 0 : 1;
 }}
