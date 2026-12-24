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
#define _XkbServerMapRec __mw_safe_system__XkbServerMapRec
#define XkbServerMapRec __mw_safe_system_XkbServerMapRec
#define XkbServerMapPtr __mw_safe_system_XkbServerMapPtr
#define _XkbGeometry __mw_safe_system__XkbGeometry
#define XkbGeometryPtr __mw_safe_system_XkbGeometryPtr
#define _XkbDesc __mw_safe_system__XkbDesc
#define XkbDescRec __mw_safe_system_XkbDescRec
#define XkbDescPtr __mw_safe_system_XkbDescPtr
#define _XkbDeviceLedInfo __mw_safe_system__XkbDeviceLedInfo
#define XkbDeviceLedInfoRec __mw_safe_system_XkbDeviceLedInfoRec
#define XkbDeviceLedInfoPtr __mw_safe_system_XkbDeviceLedInfoPtr
#define _XkbDeviceInfo __mw_safe_system__XkbDeviceInfo
#define XkbDeviceInfoRec __mw_safe_system_XkbDeviceInfoRec
#define XkbDeviceInfoPtr __mw_safe_system_XkbDeviceInfoPtr
#include_next <X11/extensions/XKBstr.h>
#undef _XkbKeyType
#undef XkbKeyTypeRec
#undef XkbKeyTypePtr
#undef _XkbClientMapRec
#undef XkbClientMapRec
#undef XkbClientMapPtr
#undef _XkbServerMapRec
#undef XkbServerMapRec
#undef XkbServerMapPtr
#undef _XkbGeometry
#undef XkbGeometryPtr
#undef _XkbDesc
#undef XkbDescRec
#undef XkbDescPtr
#undef _XkbDeviceLedInfo
#undef XkbDeviceLedInfoRec
#undef XkbDeviceLedInfoPtr
#undef _XkbDeviceInfo
#undef XkbDeviceInfoRec
#undef XkbDeviceInfoPtr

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

typedef struct _XkbServerMapRec {
    unsigned short  num_acts;
    unsigned short  size_acts;
    XkbAction      *__counted_by_or_null(size_acts) _Nullable acts;
    XkbBehavior    *__counted_by_or_null(256) _Nullable behaviors;
    unsigned short *__counted_by_or_null(256) _Nullable key_acts;
    unsigned char  *__counted_by_or_null(256) _Nullable explicit;
    unsigned char   vmods[XkbNumVirtualMods];
    unsigned short *__counted_by_or_null(256) _Nullable vmodmap;
} XkbServerMapRec, *XkbServerMapPtr;

struct _XkbGeometry;
typedef struct _XkbGeometry *XkbGeometryPtr;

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

typedef struct _XkbDeviceLedInfo {
    unsigned short      led_class;
    unsigned short      led_id;
    unsigned int        phys_indicators;
    unsigned int        maps_present;
    unsigned int        names_present;
    unsigned int        state;
    Atom                names[XkbNumIndicators];
    XkbIndicatorMapRec  maps[XkbNumIndicators];
} XkbDeviceLedInfoRec, *XkbDeviceLedInfoPtr;

typedef struct _XkbDeviceInfo {
    char *__null_terminated _Nullable name;
    Atom type;
    unsigned short device_spec;
    Bool has_own_state;
    unsigned short supported;
    unsigned short unsupported;
    unsigned short num_btns;
    XkbAction *__counted_by_or_null(num_btns) _Nullable btn_acts;
    unsigned short sz_leds;
    unsigned short num_leds;
    unsigned short dflt_kbd_fb;
    unsigned short dflt_led_fb;
    XkbDeviceLedInfoPtr __counted_by_or_null(sz_leds) _Nullable leds;
} XkbDeviceInfoRec, *XkbDeviceInfoPtr;
#else
#include_next <X11/extensions/XKBstr.h>
#endif
#endif
