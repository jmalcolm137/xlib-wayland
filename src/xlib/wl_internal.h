/* wl_internal.h — Wayland backend boundary (wl.c, surface.c, decor.c,
 * clipboard.c, wakeup.c). */
#ifndef MW_WL_INTERNAL_H
#define MW_WL_INTERNAL_H

/* Wakeup thread (wayland/wakeup.c) */
int  mw_wakeup_start(XDisplayImpl *dp);
void mw_wakeup_stop(XDisplayImpl *dp);
void mw_wakeup_set(XDisplayImpl *dp, int active, uint64_t deadline_ms);
void mw_wakeup_drain(XDisplayImpl *dp);
void mw_wakeup_watch(XDisplayImpl *dp, int fd, int out_fd, uint64_t timer_ms);
void mw_wakeup_watch_broker(XDisplayImpl *dp, int listen_fd, int xfer_fd,
                            int accept_fd, int send_fd);

/* Wayland clipboard bridge (wayland/clipboard.c) */
void      mw_clipboard_init(Display *d);
void      mw_clipboard_fini(Display *d);
Window    mw_clip_window(Display *d);
int       mw_clipboard_poll_fd(Display *d);
void      mw_clipboard_handle_ready(Display *d);
bool      mw_clipboard_xconvert(Display *d, Atom selection, Atom target,
                                Atom property, Window requestor, Time time);
bool      mw_clipboard_serve_notify(Display *d, XSelectionEvent *se);
void      mw_clipboard_owner_changed(Display *d, Atom selection, Window owner);
char     *__null_terminated _Nullable mw_clipboard_to_utf8(
             const unsigned char *__counted_by_or_null(inlen) in, size_t inlen,
             size_t *_Nullable outlen);
char     *__null_terminated _Nullable mw_clipboard_from_utf8(
             const unsigned char *__counted_by_or_null(inlen) in, size_t inlen,
             size_t *_Nullable outlen);
struct wl_data_source *_Nullable mw_clipboard_make_source(Display *d,
                                                          Atom selection);
void      mw_clipboard_free_source(Display *d,
                                   struct wl_data_source *_Nullable src);
void      mw_clipboard_incr_notify(Display *d, Atom property);

/* Client-side decorations & Motif WM policy (wayland/decor.c) */
#define MW_TITLEBAR_H 24
#define MW_CLOSE_W    22
extern const struct zxdg_toplevel_decoration_v1_listener mw_deco_listener;
bool      mw_motif_undecorated(Display *d, Window w);
bool      mw_motif_no_resize(Display *d, Window w);
bool      mw_motif_no_close(Display *d, Window w);
void      mw_decor_draw_titlebar(MwToplevel *tl);

#endif /* MW_WL_INTERNAL_H */
