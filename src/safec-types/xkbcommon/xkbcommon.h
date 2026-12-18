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
char *_Nullable xkb_keymap_get_as_string(struct xkb_keymap *keymap,
                                         enum xkb_keymap_format format);
void xkb_keymap_unref(struct xkb_keymap *keymap);
#endif
