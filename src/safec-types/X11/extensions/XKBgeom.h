/* Safe C contracts for the XKB geometry structures and allocation calls. */
#ifndef MW_SAFEC_XKBGEOM_H
#define MW_SAFEC_XKBGEOM_H
#ifdef __SAFE_C__
#define _XkbGeometry __mw_safe_system__XkbGeometry
#define XkbGeometryRec __mw_safe_system_XkbGeometryRec
#include_next <X11/extensions/XKBgeom.h>
#undef _XkbGeometry
#undef XkbGeometryRec
typedef struct _XkbGeometry {
    Atom            name;
    unsigned short  width_mm;
    unsigned short  height_mm;
    char *__null_terminated _Nullable label_font;
    XkbColorPtr     label_color;
    XkbColorPtr     base_color;
    unsigned short  sz_properties;
    unsigned short  sz_colors;
    unsigned short  sz_shapes;
    unsigned short  sz_sections;
    unsigned short  sz_doodads;
    unsigned short  sz_key_aliases;
    unsigned short  num_properties;
    unsigned short  num_colors;
    unsigned short  num_shapes;
    unsigned short  num_sections;
    unsigned short  num_doodads;
    unsigned short  num_key_aliases;
    XkbPropertyPtr  __counted_by_or_null(sz_properties) _Nullable properties;
    XkbColorPtr     __counted_by_or_null(sz_colors) _Nullable colors;
    XkbShapePtr     __counted_by_or_null(sz_shapes) _Nullable shapes;
    XkbSectionPtr   __counted_by_or_null(sz_sections) _Nullable sections;
    XkbDoodadPtr    __counted_by_or_null(sz_doodads) _Nullable doodads;
    XkbKeyAliasPtr  __counted_by_or_null(sz_key_aliases) _Nullable key_aliases;
} XkbGeometryRec;
#pragma clang safe_c types
Status XkbAllocGeometry(XkbDescPtr xkb, XkbGeometrySizesPtr sizes);
Status XkbGetGeometry(Display *dpy, XkbDescPtr xkb);
#else
#include_next <X11/extensions/XKBgeom.h>
#endif
#endif
