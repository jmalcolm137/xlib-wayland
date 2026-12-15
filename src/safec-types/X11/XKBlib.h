/* Safe C contracts for XKB entry points called from checked project code. */
#include_next <X11/XKBlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XkbFreeKeyboard(XkbDescPtr xkb, unsigned int which, Bool freeDesc);
int XkbTranslateKeySym(Display *dpy, KeySym *sym_return,
                       unsigned int modifiers,
                       char *__sized_by_or_null(nbytes) buffer,
                       int nbytes, int *extra_rtrn);
#endif
