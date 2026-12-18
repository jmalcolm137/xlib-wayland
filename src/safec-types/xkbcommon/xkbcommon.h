/* Safe C contracts for xkbcommon entry points called from checked code. */
#include_next <xkbcommon/xkbcommon.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
struct xkb_context *_Nullable xkb_context_new(enum xkb_context_flags flags);
void xkb_context_unref(struct xkb_context *context);
struct xkb_keymap *_Nullable xkb_keymap_new_from_names(
    struct xkb_context *context,
    const struct xkb_rule_names *names _Noescape,
    enum xkb_keymap_compile_flags flags);
struct xkb_keymap *_Nullable xkb_keymap_new_from_string(
    struct xkb_context *context, const char *__null_terminated string,
    enum xkb_keymap_format format, enum xkb_keymap_compile_flags flags);
struct xkb_keymap *_Nullable xkb_keymap_new_from_buffer(
    struct xkb_context *context, const char *__sized_by(length) buffer,
    size_t length, enum xkb_keymap_format format,
    enum xkb_keymap_compile_flags flags);
struct xkb_state *_Nullable xkb_state_new(struct xkb_keymap *keymap);
void xkb_state_unref(struct xkb_state *state);
char *_Nullable xkb_keymap_get_as_string(struct xkb_keymap *keymap,
                                         enum xkb_keymap_format format);
void xkb_keymap_unref(struct xkb_keymap *keymap);
int xkb_keymap_key_get_syms_by_level(
    struct xkb_keymap *keymap, xkb_keycode_t key,
    xkb_layout_index_t layout, xkb_level_index_t level,
    const xkb_keysym_t *_Nullable *syms_out);
xkb_keysym_t xkb_state_key_get_one_sym(struct xkb_state *state,
                                       xkb_keycode_t key);
int xkb_state_key_get_utf8(struct xkb_state *state, xkb_keycode_t key,
                           char *__sized_by(size) buffer, size_t size);
#endif
