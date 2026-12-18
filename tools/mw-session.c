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

int main(int argc, const char *__null_terminated _Static const *__counted_by(argc) argv)
{

    if (argc < 2) {
        fprintf(stderr, "usage: mw-session save|close\n");
        return 2;
    }
    const char *__null_terminated arg = *MW_AT(const char *__null_terminated, argv, 1);
    if (strcmp(arg, "save") && strcmp(arg, "close")) {
        fprintf(stderr, "usage: mw-session save|close\n");
        return 2;
    }
    const char *__null_terminated cmd = arg;
    /* The same directory the shim uses (see mw_runtime_dir). */
    const char *__single _Nullable rt_raw = mw_getenv("XDG_RUNTIME_DIR");
    const char *__null_terminated _Nullable rt =
        rt_raw ? MW_FORGE_PTR(const char *__null_terminated, rt_raw) : NULL;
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
    char cmd_buf[16];
    snprintf(cmd_buf, sizeof cmd_buf, "%s", cmd);
    int sent = 0;
    struct dirent *e;
    while ((e = readdir(dd))) {
        if (*MW_AT(char, e->d_name, 0) == '.') continue;
        struct sockaddr_un sa;
        memset(&sa, 0, sizeof sa);
        sa.sun_family = AF_UNIX;
        char entry[256];
        size_t el = 0;
        for (; el + 1 < sizeof entry; el++) {
            char ch = *MW_AT(const char, e->d_name, el);
            entry[el] = ch;
            if (ch == 0) break;
        }
        entry[el] = 0;
        size_t dl = 0;
        while (dl < sizeof dir && *MW_AT(const char, dir, dl) != 0) dl++;
        if (dl + 1 + el + 1 > sizeof sa.sun_path) continue;
        for (size_t i = 0; i < dl; i++)
            *MW_AT(char, sa.sun_path, i) = *MW_AT(const char, dir, i);
        *MW_AT(char, sa.sun_path, dl) = '/';
        for (size_t i = 0; i <= el; i++)
            *MW_AT(char, sa.sun_path, dl + 1 + i) = entry[i];
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) continue;
        if (connect(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
            /* MSG_NOSIGNAL: a shim that went away must not kill us before
             * the rest have been told. */
            size_t cl = strlen(cmd_buf);
            if (send(fd, cmd_buf, cl, MSG_NOSIGNAL) == (ssize_t)cl &&
                send(fd, "\n", 1, MSG_NOSIGNAL) == 1)
                sent++;
        }
        close(fd);
    }
    closedir(dd);
    printf("MW-SESSION:%s sent=%d\n", cmd, sent);
    return sent > 0 ? 0 : 1;
}
