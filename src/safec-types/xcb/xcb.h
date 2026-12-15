/* Safe C contracts for the small XCB surface used by libX11-xcb. */
#include_next <xcb/xcb.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
xcb_connection_t *_Nullable xcb_connect_to_fd(int fd,
                                               xcb_auth_info_t *_Nullable auth_info);
#endif
