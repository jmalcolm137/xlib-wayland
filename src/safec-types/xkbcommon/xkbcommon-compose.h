/* Safe C contracts for xkbcommon compose entry points used by checked code. */
#include_next <xkbcommon/xkbcommon-compose.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
struct xkb_compose_table *_Nullable xkb_compose_table_new_from_locale(
    struct xkb_context *context, const char *__null_terminated locale,
    enum xkb_compose_compile_flags flags);
void xkb_compose_table_unref(struct xkb_compose_table *table);
struct xkb_compose_state *_Nullable xkb_compose_state_new(
    struct xkb_compose_table *table, enum xkb_compose_state_flags flags);
void xkb_compose_state_unref(struct xkb_compose_state *state);
enum xkb_compose_feed_result xkb_compose_state_feed(
    struct xkb_compose_state *state, xkb_keysym_t keysym);
enum xkb_compose_status xkb_compose_state_get_status(
    struct xkb_compose_state *state);
int xkb_compose_state_get_utf8(struct xkb_compose_state *state,
                               char *__sized_by(size) buffer, size_t size);
xkb_keysym_t xkb_compose_state_get_one_sym(struct xkb_compose_state *state);
void xkb_compose_state_reset(struct xkb_compose_state *state);
#endif
