/* Safe C contracts for the Sync calls used by checked code. */
#include_next <X11/extensions/sync.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XSyncFreeSystemCounterList(XSyncSystemCounter *list);
#endif
