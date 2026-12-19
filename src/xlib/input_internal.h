/* input_internal.h — keyboard, pointer, grabs, keymap, and XIM internals. */
#ifndef MW_INPUT_INTERNAL_H
#define MW_INPUT_INTERNAL_H

/* Input / seat / pointer / keyboard (input.c, keyboard.c, pointer.c) */
void mw_input_init(Display *d, struct wl_seat *seat);
void mw_input_fini(Display *d);
void mw_input_observe_toplevel(Display *d, MwToplevel *tl);
void mw_input_unobserve_toplevel(Display *d, MwToplevel *tl);
void mw_input_ensure_observers(Display *d);
void mw_set_pointer_cursor(Display *d, Cursor c);
void mw_pointer_update_cursor(Display *d, MwWindow *_Nullable w);
void mw_input_settle(Display *d);
void mw_pointer_drop_grab(Display *d, MwWindow *win);
void mw_pointer_synthetic_release(Display *d, unsigned int xbutton);

/* Keyboard & auto-repeat (keyboard.c) */
extern const struct wl_keyboard_listener mw_keyboard_listener;
void mw_kbd_repeat_pump(Display *d);
int  mw_kbd_repeat_timeout(Display *d);
void mw_key_send(Display *d, KeyCode kc, bool press);
int  mw_keyboard_autorepeat_mode(Display *d);
void mw_keyboard_set_autorepeat(Display *d, int mode);
bool mw_autorepeat_enabled(Display *d);
void mw_keyboard_fini(Display *d);

/* Shared helpers between input.c and keyboard.c */
MwWindow    *_Nullable mw_input_window_for_surface(Display *d, struct wl_surface *s);
unsigned int mw_input_current_mods(Display *d);
void         mw_input_origin_rel(MwWindow *w, int *ox, int *oy);
bool         mw_input_is_ancestor(MwWindow *a, MwWindow *_Nullable w);
bool         mw_input_same_toplevel(MwWindow *_Nullable a, MwWindow *_Nullable b);
bool         mw_input_is_transient_popup(MwWindow *_Nullable w);
bool         mw_input_focus_moving_into_popup(Display *d, MwWindow *_Nullable w);

/* Pointer, grabs, touch (input.c) */
unsigned int mw_wl_button_to_x(uint32_t code);
bool      mw_grab_mods_match(unsigned int grab_mods, unsigned int state);
bool      mw_motion_selected(long mask, unsigned int state);
MwWindow *_Nullable mw_propagate(MwWindow *from, long mask, unsigned int state,
                                 Window *subwindow);
void      mw_pointer_move_to(Display *d, MwWindow *_Nullable w);
void      mw_global_xy(MwWindow *w, int x, int y, int *gx, int *gy);
unsigned int mw_all_mods(Display *d);

/* Keymap (keymap.c) */
void         mw_keymap_init(Display *d, const char *__null_terminated _Nullable keymap_str);
void         mw_keymap_init_fd(Display *d, int fd, uint32_t size, uint32_t format);
void         mw_keymap_fini(Display *d);
KeySym       mw_keycode_to_keysym(Display *d, KeyCode kc, int index);
KeySym       mw_keysym_for_state(Display *d, KeyCode kc, unsigned int state);
unsigned int mw_core_state(Display *d, struct xkb_state *st);
KeyCode      mw_keysym_to_keycode(Display *d, KeySym ks);
unsigned int mw_keysym_to_modmask(Display *d, KeySym ks);
void         mw_update_modmap(Display *d);

/* XIM (xim.c) */
void mw_xim_init(Display *d);
void mw_xim_fini(Display *d);
void mw_xim_overlay(Display *d, MwToplevel *tl);
const struct zwp_text_input_v3_listener *mw_xim_text_input_listener(void);

#endif /* MW_INPUT_INTERNAL_H */
