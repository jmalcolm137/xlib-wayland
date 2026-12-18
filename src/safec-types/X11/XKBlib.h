/* Safe C contracts for XKB entry points called from checked project code. */
#include_next <X11/XKBlib.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
void XkbFreeKeyboard(XkbDescPtr xkb, unsigned int which, Bool freeDesc);
Status XkbGetControls(Display *dpy, unsigned long which, XkbDescPtr desc);
Status XkbGetIndicatorMap(Display *dpy, unsigned long which, XkbDescPtr desc);
Bool XkbVirtualModsToReal(XkbDescPtr xkb, unsigned int virtual_mask,
                          unsigned int *mask_rtrn);
Status XkbGetUpdatedMap(Display *dpy, unsigned int which, XkbDescPtr desc);
KeySym XKeycodeToKeysym(Display *dpy, KeyCode keycode, int index);
Bool XkbLookupKeySym(Display *dpy, KeyCode keycode, unsigned int modifiers,
                     unsigned int *mods_rtrn, KeySym *keysym_rtrn);
XkbDescPtr _Nullable XkbGetMap(Display *dpy, unsigned int which, unsigned int device_spec);
Bool XkbTranslateKeyCode(XkbDescPtr xkb, KeyCode keycode, unsigned int mods,
                         unsigned int *mods_rtrn, KeySym *keysym_rtrn);

Status XkbAllocClientMap(XkbDescPtr xkb, unsigned int which,
                         unsigned int nTypes);
Status XkbAllocServerMap(XkbDescPtr xkb, unsigned int which,
                         unsigned int nActions);
Status XkbGetNames(Display *dpy, unsigned int which, XkbDescPtr desc);
Status XkbAllocCompatMap(XkbDescPtr xkb, unsigned int which,
                         unsigned int nInterpret);
Status XkbAllocControls(XkbDescPtr xkb, unsigned int which);
Status XkbAllocNames(XkbDescPtr xkb, unsigned int which, int nTotalRG,
                     int nTotalAliases);
Status XkbGetCompatMap(Display *dpy, unsigned int which, XkbDescPtr xkb);
XkbComponentListPtr _Nullable XkbListComponents(Display *dpy,
    unsigned int deviceSpec, XkbComponentNamesPtr ptrns,
    int *_Nullable max_inout);
void XkbFreeComponentList(XkbComponentListPtr list);
int XkbTranslateKeySym(Display *dpy, KeySym *sym_return,
                       unsigned int modifiers,
                       char *__sized_by_or_null(nbytes) buffer,
                       int nbytes, int *extra_rtrn);
#endif
