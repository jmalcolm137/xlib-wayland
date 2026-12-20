/* Safe C contracts for the XKB description structs.
 *
 * The installed Xorg XKBstr.h declares the public keyboard map arrays as
 * plain pointers with separate count fields.  Include it under private
 * renamed typedef/tag names so the same public layouts can be restated below
 * with their existing count fields attached as Safe C bounds; the public
 * typedefs, struct sizes, field offsets and all XKB entry points are left
 * unchanged. */
#ifndef MW_SAFEC_XKBSTR_H
#define MW_SAFEC_XKBSTR_H
#ifdef __SAFE_C__
#define _XkbKeyType __mw_safe_system__XkbKeyType
#define XkbKeyTypeRec __mw_safe_system_XkbKeyTypeRec
#define XkbKeyTypePtr __mw_safe_system_XkbKeyTypePtr
#define _XkbClientMapRec __mw_safe_system__XkbClientMapRec
#define XkbClientMapRec __mw_safe_system_XkbClientMapRec
#define XkbClientMapPtr __mw_safe_system_XkbClientMapPtr
#define _XkbDesc __mw_safe_system__XkbDesc
#define XkbDescRec __mw_safe_system_XkbDescRec
#define XkbDescPtr __mw_safe_system_XkbDescPtr
#include_next <X11/extensions/XKBstr.h>
#undef _XkbKeyType
#undef XkbKeyTypeRec
#undef XkbKeyTypePtr
#undef _XkbClientMapRec
#undef XkbClientMapRec
#undef XkbClientMapPtr
#undef _XkbDesc
#undef XkbDescRec
#undef XkbDescPtr

typedef struct _XkbKeyType {
    XkbModsRec      mods;
    unsigned char   num_levels;
    unsigned char   map_count;
    XkbKTMapEntryPtr map;
    XkbModsPtr      preserve;
    Atom            name;
    Atom *          level_names;
} XkbKeyTypeRec, *XkbKeyTypePtr;

typedef struct _XkbClientMapRec {
    unsigned char   size_types;
    unsigned char   num_types;
    XkbKeyTypeRec *__counted_by_or_null(size_types) _Nullable types;
    unsigned short  size_syms;
    unsigned short  num_syms;
    KeySym         *__counted_by_or_null(size_syms) _Nullable syms;
    /* The public header documents key_sym_map as (max_key_code + 1)
     * entries; this shim always allocates the full 256-entry core keycode
     * range and callers guard keycodes to that range. */
    XkbSymMapRec   *__counted_by_or_null(256) _Nullable key_sym_map;
    unsigned char  *modmap;
} XkbClientMapRec, *XkbClientMapPtr;

typedef struct _XkbDesc {
    struct _XDisplay *dpy;
    unsigned short  flags;
    unsigned short  device_spec;
    KeyCode         min_key_code;
    KeyCode         max_key_code;
    XkbControlsPtr  ctrls;
    XkbServerMapPtr server;
    XkbClientMapPtr map;
    XkbIndicatorPtr indicators;
    XkbNamesPtr     names;
    XkbCompatMapPtr compat;
    XkbGeometryPtr  geom;
} XkbDescRec, *XkbDescPtr;
#else
#include_next <X11/extensions/XKBstr.h>
#endif
#endif
