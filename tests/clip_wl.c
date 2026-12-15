/* clip_wl.c — a Wayland clipboard peer used to test the X<->Wayland bridge.
 *
 *   clip_wl receive        read the compositor clipboard and print GOT:<data>
 *   clip_wl offer <text>   offer <text> on the compositor clipboard, serving
 *                          receive() requests for a short while
 *
 * Links only wayland-client: it is the "other app" (mousepad/Konsole/...).
 */
#include "mw_safe.h"
#include <wayland-client.h>
#include "primary-selection-unstable-v1-client-protocol.h"
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct wl_seat *_Nullable seat;
static struct wl_data_device_manager *_Nullable mgr;
static struct wl_compositor *_Nullable compositor;
static struct zwp_primary_selection_device_manager_v1 *_Nullable pmgr;
static struct zwp_primary_selection_device_v1 *_Nullable pdev;

static struct wl_data_offer *_Nullable cur_offer;
static char *_Nullable offer_mime;
static const char *_Nullable want_mime;   /* receive-mime: which MIME to look for */
static int selected;

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version)
{__unsafe { 
    (void)data;
    if (strcmp(iface, wl_seat_interface.name) == 0 && !seat)
        seat = wl_registry_bind(reg, name, &wl_seat_interface,
                                version < 7 ? version : 7);
    else if (strcmp(iface, wl_data_device_manager_interface.name) == 0 && !mgr)
        mgr = wl_registry_bind(reg, name, &wl_data_device_manager_interface,
                               version < 3 ? version : 3);
    else if (strcmp(iface, zwp_primary_selection_device_manager_v1_interface.name) == 0 && !pmgr)
        pmgr = wl_registry_bind(reg, name,
                                &zwp_primary_selection_device_manager_v1_interface, 1);
    else if (strcmp(iface, wl_compositor_interface.name) == 0 && !compositor)
        compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                      version < 4 ? version : 4);
 }}

static void reg_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{__unsafe {  (void)data; (void)reg; (void)name;  }}

static const struct wl_registry_listener reg_listener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static int is_text_mime(const char *m)
{__unsafe { 
    return !strncasecmp(m, "text/", 5) || !strcasecmp(m, "UTF8_STRING") ||
           !strcasecmp(m, "STRING") || !strcasecmp(m, "TEXT");
 }}

static void offer_mime_ev(void *data, struct wl_data_offer *offer, const char *mime)
{__unsafe { 
    (void)data; (void)offer;
    if (want_mime) {
        if (!offer_mime && strcasecmp(mime, want_mime) == 0)
            offer_mime = mw_strdup(mime);
    } else if (!offer_mime && is_text_mime(mime)) {
        offer_mime = mw_strdup(mime);
    }
 }}

static const struct wl_data_offer_listener offer_listener = {
    .offer = offer_mime_ev,
};

static void dd_data_offer(void *data, struct wl_data_device *dd, struct wl_data_offer *id)
{__unsafe { 
    (void)data; (void)dd;
    wl_data_offer_add_listener(id, &offer_listener, NULL);
    cur_offer = id;
 }}

static void dd_selection(void *data, struct wl_data_device *dd, struct wl_data_offer *id)
{__unsafe { 
    (void)data; (void)dd;
    selected = 1;
    if (id != cur_offer) { cur_offer = id; offer_mime = NULL; }
 }}

static void dd_enter(void *d, struct wl_data_device *dd, uint32_t s, struct wl_surface *su,
                     wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{__unsafe {  (void)d;(void)dd;(void)s;(void)su;(void)x;(void)y;(void)o;  }}
static void dd_leave(void *d, struct wl_data_device *dd) {__unsafe {  (void)d;(void)dd;  }}
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{__unsafe {  (void)d;(void)dd;(void)t;(void)x;(void)y;  }}
static void dd_drop(void *d, struct wl_data_device *dd) {__unsafe {  (void)d;(void)dd;  }}

static const struct wl_data_device_listener dd_listener = {
    .data_offer = dd_data_offer,
    .enter = dd_enter,
    .leave = dd_leave,
    .motion = dd_motion,
    .drop = dd_drop,
    .selection = dd_selection,
};

/* ----------------------------------------------------- primary selection */

static struct zwp_primary_selection_offer_v1 *_Nullable prim_cur;
static int prim_selected;

static void po_offer(void *data, struct zwp_primary_selection_offer_v1 *offer,
                     const char *mime)
{__unsafe { 
    (void)data; (void)offer;
    if (want_mime) {
        if (!offer_mime && strcasecmp(mime, want_mime) == 0)
            offer_mime = mw_strdup(mime);
    } else if (!offer_mime && is_text_mime(mime)) {
        offer_mime = mw_strdup(mime);
    }
 }}

static const struct zwp_primary_selection_offer_v1_listener po_listener = {
    .offer = po_offer,
};

static void pdev_data_offer(void *data, struct zwp_primary_selection_device_v1 *dev,
                            struct zwp_primary_selection_offer_v1 *id)
{__unsafe { 
    (void)data; (void)dev;
    zwp_primary_selection_offer_v1_add_listener(id, &po_listener, NULL);
    prim_cur = id;
 }}

static void pdev_selection(void *data, struct zwp_primary_selection_device_v1 *dev,
                           struct zwp_primary_selection_offer_v1 *id)
{__unsafe { 
    (void)data; (void)dev;
    prim_selected = 1;
    if (id != prim_cur) { prim_cur = id; free(offer_mime); offer_mime = NULL; }
 }}

static const struct zwp_primary_selection_device_v1_listener pdev_listener = {
    .data_offer = pdev_data_offer,
    .selection = pdev_selection,
};

/* ------------------------------------------------------------- offer mode */

static const char *_Nullable offer_text;

static void src_target(void *d, struct wl_data_source *s, const char *m)
{__unsafe {  (void)d;(void)s;(void)m;  }}

static void serve_offer(int32_t fd)
{__unsafe { 
    size_t len = strlen(offer_text);
    ssize_t off = 0;
    while (off < (ssize_t)len) {
        ssize_t w = write(fd, ((const char *)mw_forge((( (const char *__unsafe_indexable)(offer_text)) + (off)))), (size_t)(len - off));
        if (w <= 0) break;
        off += w;
    }
    close(fd);
 }}

static void src_send(void *d, struct wl_data_source *s, const char *mime, int32_t fd)
{__unsafe { 
    (void)d; (void)s; (void)mime;
    serve_offer(fd);
 }}

static void psrc_send(void *d, struct zwp_primary_selection_source_v1 *s,
                      const char *mime, int32_t fd)
{__unsafe { 
    (void)d; (void)s; (void)mime;
    serve_offer(fd);
 }}

static void psrc_cancelled(void *d, struct zwp_primary_selection_source_v1 *s)
{__unsafe {  (void)d; (void)s;  }}

static const struct zwp_primary_selection_source_v1_listener psrc_listener = {
    .send = psrc_send,
    .cancelled = psrc_cancelled,
};

static void src_cancelled(void *d, struct wl_data_source *s) {__unsafe {  (void)d;(void)s;  }}
static void src_drop(void *d, struct wl_data_source *s) {__unsafe {  (void)d;(void)s;  }}
static void src_finished(void *d, struct wl_data_source *s) {__unsafe {  (void)d;(void)s;  }}
static void src_action(void *d, struct wl_data_source *s, uint32_t a) {__unsafe {  (void)d;(void)s;(void)a;  }}

static const struct wl_data_source_listener src_listener = {
    .target = src_target,
    .send = src_send,
    .cancelled = src_cancelled,
    .dnd_drop_performed = src_drop,
    .dnd_finished = src_finished,
    .action = src_action,
};

/* ------------------------------------------------------------------ */

static int dispatch_timeout(struct wl_display *disp, int ms)
{__unsafe { 
    while (wl_display_prepare_read(disp) != 0) {
        if (wl_display_dispatch_pending(disp) < 0) return -1;
    }
    wl_display_flush(disp);
    struct pollfd pfd = { wl_display_get_fd(disp), POLLIN, 0 };
    int r = poll(&pfd, 1, ms);
    if (r > 0) {
        if (wl_display_read_events(disp) < 0) return -1;
    } else {
        wl_display_cancel_read(disp);
    }
    if (wl_display_dispatch_pending(disp) < 0) return -1;
    return r;
 }}

int main(int argc, char **argv)
{__unsafe { 
    setbuf(stdout, NULL);
    if (argc < 2) { fprintf(stderr, "usage: clip_wl receive|offer <text>\n"); return 2; }

    struct wl_display *__single disp = ((struct wl_display *__single)(wl_display_connect(NULL)));
    if (!disp) { fprintf(stderr, "clip_wl: cannot connect\n"); return 77;  /* skipped: no display */ }
    struct wl_registry *__single reg = ((struct wl_registry *__single)(wl_display_get_registry(disp)));
    wl_registry_add_listener(reg, &reg_listener, NULL);
    wl_display_roundtrip(disp);
    wl_display_roundtrip(disp);
    if (!seat || !mgr) { fprintf(stderr, "clip_wl: no seat/manager\n"); return 2; }

    struct wl_data_device *__single dev =
        ((struct wl_data_device *__single)(wl_data_device_manager_get_data_device(mgr, seat)));
    wl_data_device_add_listener(dev, &dd_listener, NULL);
    if (pmgr) {
        pdev = zwp_primary_selection_device_manager_v1_get_device(pmgr, seat);
        zwp_primary_selection_device_v1_add_listener(pdev, &pdev_listener, NULL);
    }
    wl_display_roundtrip(disp);

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "receive-check") == 0) {
        /* Read everything, however large, and check it is 'a'..'z' over and
         * over: prints GOT-BYTES:<n> OK|BAD. */
        for (int i = 0; i < 200 && !selected; i++)
            dispatch_timeout(disp, 50);
        if (!cur_offer || !offer_mime) { printf("GOT-BYTES:<none>\n"); return 1; }
        int fds[2];
        if (pipe(fds) != 0) return 1;
        wl_data_offer_receive(cur_offer, offer_mime, ((int *__unsafe_indexable)(fds))[1]);
        close(((int *__unsafe_indexable)(fds))[1]);
        wl_display_flush(disp);
        long len = 0;
        int ok = 1;
        char buf[65536];
        for (int i = 0; i < 400; i++) {
            struct pollfd pfd = { ((int *__unsafe_indexable)(fds))[0], POLLIN, 0 };
            if (poll(&pfd, 1, 50) > 0) {
                ssize_t n = read(((int *__unsafe_indexable)(fds))[0], buf, sizeof buf);
                if (n <= 0) break;
                for (ssize_t k = 0; k < n; k++)
                    if (((char *__unsafe_indexable)(buf))[k] != (char)('a' + (len + k) % 26)) ok = 0;
                len += n;
            }
        }
        close(((int *__unsafe_indexable)(fds))[0]);
        printf("GOT-BYTES:%ld %s\n", len, ok ? "OK" : "BAD");
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "receive") == 0 || strcmp(((char * *__unsafe_indexable)(argv))[1], "receive-mime") == 0) {
        if (strcmp(((char * *__unsafe_indexable)(argv))[1], "receive-mime") == 0 && argc >= 3) want_mime = ((char * *__unsafe_indexable)(argv))[2];
        /* Wait for the compositor to hand us the clipboard offer. */
        for (int i = 0; i < 200 && !selected; i++)
            dispatch_timeout(disp, 50);
        if (!cur_offer || !offer_mime) { printf("GOT:<none>\n"); return 1; }

        int fds[2];
        if (pipe(fds) != 0) return 1;
        wl_data_offer_receive(cur_offer, offer_mime, ((int *__unsafe_indexable)(fds))[1]);
        close(((int *__unsafe_indexable)(fds))[1]);
        wl_display_flush(disp);

        char buf[4096];
        size_t len = 0;
        for (int i = 0; i < 200; i++) {
            struct pollfd pfd = { ((int *__unsafe_indexable)(fds))[0], POLLIN, 0 };
            if (poll(&pfd, 1, 50) > 0) {
                ssize_t n = read(((int *__unsafe_indexable)(fds))[0], ((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (len)))), sizeof buf - 1 - len);
                if (n <= 0) break;
                len += (size_t)n;
                if (len >= sizeof buf - 1) break;
            }
        }
        close(((int *__unsafe_indexable)(fds))[0]);
        ((char *__unsafe_indexable)(buf))[len] = 0;
        printf("GOT:%s\n", buf);
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "offer") == 0) {
        if (argc < 3) return 2;
        offer_text = ((char * *__unsafe_indexable)(argv))[2];
        struct wl_data_source *__single src = ((struct wl_data_source *__single)(wl_data_device_manager_create_data_source(mgr)));
        wl_data_source_add_listener(src, &src_listener, NULL);
        wl_data_source_offer(src, "text/plain;charset=utf-8");
        wl_data_source_offer(src, "UTF8_STRING");
        wl_data_source_offer(src, "text/plain");
        wl_data_source_offer(src, "STRING");
        wl_data_device_set_selection(dev, src, 0);
        wl_display_flush(disp);
        printf("OFFERED\n");

        /* Stay alive long enough for the X side to paste (and to answer any
         * repeated requests the toolkit makes). */
        for (int i = 0; i < 200; i++)
            dispatch_timeout(disp, 50);
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "offer-mime") == 0) {
        if (argc < 4) return 2;
        offer_text = ((char * *__unsafe_indexable)(argv))[3];
        struct wl_data_source *__single src = ((struct wl_data_source *__single)(wl_data_device_manager_create_data_source(mgr)));
        wl_data_source_add_listener(src, &src_listener, NULL);
        wl_data_source_offer(src, ((char * *__unsafe_indexable)(argv))[2]);
        wl_data_device_set_selection(dev, src, 0);
        wl_display_flush(disp);
        printf("OFFERED\n");
        for (int i = 0; i < 200; i++)
            dispatch_timeout(disp, 50);
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "primary-receive") == 0 ||
        strcmp(((char * *__unsafe_indexable)(argv))[1], "primary-receive-mime") == 0) {
        if (strcmp(((char * *__unsafe_indexable)(argv))[1], "primary-receive-mime") == 0 && argc >= 3) want_mime = ((char * *__unsafe_indexable)(argv))[2];
        if (!pmgr) { printf("GOT:<no-primary>\n"); return 1; }
        for (int i = 0; i < 200 && !prim_selected; i++)
            dispatch_timeout(disp, 50);
        if (!prim_cur || !offer_mime) { printf("GOT:<none>\n"); return 1; }
        int fds[2];
        if (pipe(fds) != 0) return 1;
        zwp_primary_selection_offer_v1_receive(prim_cur, offer_mime, ((int *__unsafe_indexable)(fds))[1]);
        close(((int *__unsafe_indexable)(fds))[1]);
        wl_display_flush(disp);
        char buf[4096];
        size_t len = 0;
        for (int i = 0; i < 200; i++) {
            struct pollfd pfd = { ((int *__unsafe_indexable)(fds))[0], POLLIN, 0 };
            if (poll(&pfd, 1, 50) > 0) {
                ssize_t n = read(((int *__unsafe_indexable)(fds))[0], ((char *)mw_forge((( (char *__unsafe_indexable)(buf)) + (len)))), sizeof buf - 1 - len);
                if (n <= 0) break;
                len += (size_t)n;
                if (len >= sizeof buf - 1) break;
            }
        }
        close(((int *__unsafe_indexable)(fds))[0]);
        ((char *__unsafe_indexable)(buf))[len] = 0;
        printf("GOT:%s\n", buf);
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "primary-offer-mime") == 0) {
        if (argc < 4) return 2;
        if (!pmgr) { fprintf(stderr, "clip_wl: no primary manager\n"); return 2; }
        offer_text = ((char * *__unsafe_indexable)(argv))[3];
        struct zwp_primary_selection_source_v1 *__single src =
            ((struct zwp_primary_selection_source_v1 *__single)(zwp_primary_selection_device_manager_v1_create_source(pmgr)));
        zwp_primary_selection_source_v1_add_listener(src, &psrc_listener, NULL);
        zwp_primary_selection_source_v1_offer(src, ((char * *__unsafe_indexable)(argv))[2]);
        zwp_primary_selection_device_v1_set_selection(pdev, src, 0);
        wl_display_flush(disp);
        printf("OFFERED\n");
        for (int i = 0; i < 200; i++)
            dispatch_timeout(disp, 50);
        return 0;
    }

    if (strcmp(((char * *__unsafe_indexable)(argv))[1], "drag") == 0) {
        if (argc < 4) return 2;
        if (!compositor) { fprintf(stderr, "clip_wl: no compositor\n"); return 2; }
        offer_text = ((char * *__unsafe_indexable)(argv))[3];
        struct wl_surface *__single os = ((struct wl_surface *__single)(wl_compositor_create_surface(compositor)));
        struct wl_data_source *__single src = ((struct wl_data_source *__single)(wl_data_device_manager_create_data_source(mgr)));
        wl_data_source_add_listener(src, &src_listener, NULL);
        wl_data_source_offer(src, ((char * *__unsafe_indexable)(argv))[2]);
        wl_data_source_set_actions(src, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
        wl_data_device_start_drag(dev, src, os, NULL, 0);
        wl_display_flush(disp);
        printf("DRAGGING\n");
        for (int i = 0; i < 200; i++)
            dispatch_timeout(disp, 50);
        return 0;
    }

    fprintf(stderr, "clip_wl: unknown mode %s\n", ((char * *__unsafe_indexable)(argv))[1]);
    return 2;
 }}