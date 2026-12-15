/* wayland-server's static-inline list helpers do single-pointer arithmetic
 * that Safe C rejects; treat the header as a trusted legacy boundary. */
#ifdef __SAFE_C__
#pragma clang safe_c legacy
#endif
#include <wayland-server.h>
