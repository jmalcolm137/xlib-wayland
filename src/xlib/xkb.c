/* xkb.c — the XKB API surface that clients and libxkbfile resolve against.
 *
 * Keycodes and keysyms come from the compositor's xkbcommon keymap (see
 * keymap.c); there is no server to carry keymap, indicator, controls or
 * geometry requests.  The extension is nevertheless reported present: the
 * keymap is real, and clients that ask for XKB -- setxkbmap to read the
 * layout, xterm for its keycode translation -- otherwise refuse to run at
 * all.  Requests that would change the keymap are simply not carried, and the
 * functions that would need a server report failure rather than pretending.
 *
 * The functions below still have to exist, because anything that links them
 * must resolve them at load time: xterm references the indicator and keysym
 * entry points directly, and xclock links libxkbfile, which references the
 * whole allocator family.  Where a function has a sensible local meaning it is
 * implemented (keysym lookup, the bell, virtual-modifier translation,
 * allocation); where it needs a server it reports failure rather than
 * pretending a request was answered.
 */
#include "mw_safe.h"
#include "internal.h"
#include "xlibint_decls.h"

#pragma GCC visibility push(default)
#include <X11/XKBlib.h>
#include <X11/extensions/XKBgeom.h>
#pragma GCC visibility pop
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------- negotiation */

Bool XkbLibraryVersion(int *libMajorRtrn, int *libMinorRtrn)
{__unsafe { 
    /* The caller passes the version it was compiled against and expects the
     * library to confirm compatibility; we are that library. */
    if (libMajorRtrn) *libMajorRtrn = XkbMajorVersion;
    if (libMinorRtrn) *libMinorRtrn = XkbMinorVersion;
    return True;
 }}

Bool XkbUseExtension(Display *dpy, int *major_rtrn, int *minor_rtrn)
{__unsafe { 
    /* The client is asking whether the XKB extension is usable.  It is, to the
     * extent the shim implements it; report our version. */
    (void)dpy;
    if (major_rtrn) *major_rtrn = XkbMajorVersion;
    if (minor_rtrn) *minor_rtrn = XkbMinorVersion;
    return True;
 }}

Bool XkbQueryExtension(Display *dpy, int *opcodeReturn, int *eventBaseReturn,
                       int *errorBaseReturn, int *majorRtrn, int *minorRtrn)
{__unsafe { 
    /* The extension is reported present: keycodes and keysyms do come from a
     * real xkbcommon keymap, and clients that ask for it -- setxkbmap to read
     * the layout, xterm for its indicators -- otherwise refuse to run at all.
     * The bases are in unused ranges so nothing is ever mistaken for an XKB
     * event, and requests that would change the keymap are not carried. */
    (void)dpy;
    if (opcodeReturn)    *opcodeReturn = 129;
    if (eventBaseReturn) *eventBaseReturn = 110;
    if (errorBaseReturn) *errorBaseReturn = 150;
    if (majorRtrn)       *majorRtrn = XkbMajorVersion;
    if (minorRtrn)       *minorRtrn = XkbMinorVersion;
    return True;
 }}

Display *XkbOpenDisplay(_Xconst char *display_name, int *event_rtrn,
                        int *error_rtrn, int *major_in_out, int *minor_in_out,
                        int *reason_rtrn)
{__unsafe { 
    int major = major_in_out ? *major_in_out : XkbMajorVersion;
    int minor = minor_in_out ? *minor_in_out : XkbMinorVersion;
    Display *__single dpy = ((Display *__single)(XOpenDisplay(display_name)));
    if (!dpy) {
        if (reason_rtrn) *reason_rtrn = XkbOD_ConnectionRefused;
        return NULL;
    }
    if (!XkbLibraryVersion(&major, &minor)) {
        if (reason_rtrn) *reason_rtrn = XkbOD_BadLibraryVersion;
        XCloseDisplay(dpy);
        return NULL;
    }
    if (!XkbQueryExtension(dpy, NULL, event_rtrn, error_rtrn, &major, &minor)) {
        if (reason_rtrn) *reason_rtrn = XkbOD_NonXkbServer;
        XCloseDisplay(dpy);
        return NULL;
    }
    if (major_in_out) *major_in_out = major;
    if (minor_in_out) *minor_in_out = minor;
    if (reason_rtrn) *reason_rtrn = XkbOD_Success;
    return dpy;
 }}

/* Loading a keyboard from the XKB configuration files and uploading it is not
 * something an in-process shim can do; report failure rather than pretend. */
XkbDescPtr XkbGetKeyboardByName(Display *dpy, unsigned int deviceSpec,
                                XkbComponentNamesPtr names, unsigned int want,
                                unsigned int need, Bool load)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)names; (void)want; (void)need; (void)load;
    return NULL;
 }}

/* ------------------------------------------------------------- keysyms */

KeySym XkbKeycodeToKeysym(Display *dpy, KeyCode kc, int group, int level)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(dpy)));
    if (!dp->xkb_keymap) return NoSymbol;
    const xkb_keysym_t *__single syms = ((const xkb_keysym_t *__single)(NULL));
    int n = xkb_keymap_key_get_syms_by_level(dp->xkb_keymap, (xkb_keycode_t)kc,
                                             (xkb_layout_index_t)group,
                                             (xkb_level_index_t)level, &syms);
    return n > 0 ? (KeySym)((const xkb_keysym_t *__unsafe_indexable)(syms))[0] : NoSymbol;
 }}

Bool XkbVirtualModsToReal(XkbDescPtr xkb, unsigned int virtual_mask,
                          unsigned int *mask_rtrn)
{__unsafe { 
    if (!xkb || !xkb->server || !mask_rtrn) return False;
    *mask_rtrn = 0;
    for (int i = 0; i < XkbNumVirtualMods; i++)
        if (virtual_mask & (1u << i))
            *mask_rtrn |= ((unsigned char *__unsafe_indexable)(xkb->server->vmods))[i];
    return True;
 }}

/* --------------------------------------------------------------- bell */

Bool XkbBell(Display *dpy, Window win, int percent, Atom name)
{__unsafe { 
    (void)win; (void)name;
    XBell(dpy, percent);
    return True;
 }}

Bool XkbBellEvent(Display *dpy, Window win, int percent, Atom name)
{__unsafe { 
    (void)win; (void)name;
    XBell(dpy, percent);
    /* The BellNotify event is part of the extension we do not carry. */
    return False;
 }}

Bool XkbForceDeviceBell(Display *dpy, int deviceSpec, int bellClass,
                        int bellID, int percent)
{__unsafe {  (void)deviceSpec; (void)bellClass; (void)bellID; XBell(dpy, percent); return True;  }}

Bool XkbForceBell(Display *dpy, int percent)
{__unsafe {  XBell(dpy, percent); return True;  }}

Bool XkbDeviceBell(Display *dpy, Window win, int deviceSpec, int bellClass,
                   int bellID, int percent, Atom name)
{__unsafe {  (void)win; (void)deviceSpec; (void)bellClass; (void)bellID; (void)name;
  XBell(dpy, percent); return True;  }}

Bool XkbDeviceBellEvent(Display *dpy, Window win, int deviceSpec, int bellClass,
                        int bellID, int percent, Atom name)
{__unsafe {  (void)dpy; (void)win; (void)deviceSpec; (void)bellClass; (void)bellID;
  (void)percent; (void)name; return False;  }}

/* --------------------------------------------------------- indicators */

Bool XkbGetNamedIndicator(Display *dpy, Atom name, int *pNdxRtrn,
                          Bool *pStateRtrn, XkbIndicatorMapPtr pMapRtrn,
                          Bool *pRealRtrn)
{__unsafe { 
    (void)dpy; (void)name;
    /* No indicator maps: tell the caller the indicator is unknown so it can
     * carry on (xterm simply will not reflect a LED). */
    if (pNdxRtrn)   *pNdxRtrn = -1;
    if (pStateRtrn) *pStateRtrn = False;
    if (pMapRtrn)   mw_memset(pMapRtrn, 0, sizeof *pMapRtrn);
    if (pRealRtrn)  *pRealRtrn = False;
    return False;
 }}

Bool XkbSetNamedIndicator(Display *dpy, Atom name, Bool changeState, Bool state,
                          Bool createNewMap, XkbIndicatorMapPtr pMap)
{__unsafe { 
    (void)dpy; (void)name; (void)changeState; (void)state; (void)createNewMap;
    (void)pMap;
    return False;
 }}

/* -------------------------------------------------------- allocation */

XkbDescPtr XkbAllocKeyboard(void)
{__unsafe { 
    return calloc(1, sizeof(XkbDescRec));
 }}

/* Per-key arrays always span the whole X keycode range (see xkb_build_map). */
#define MW_XKB_NKEYS 256

/* Grow *arr from *cap to at least `want` elements of `size`, zeroing the new
 * tail.  Callers write up to the size they asked for, so reporting Success
 * without the room is a heap overflow. */
static bool xkb_grow(void **arr, unsigned int *cap, unsigned int want,
                     size_t size, unsigned int max)
{__unsafe { 
    if (!*arr) *cap = 0;
    if (want <= *cap && (*arr || want == 0)) return true;
    if (want > max) return false;
    void *__single n = ((void *__single)(realloc(*arr, (size_t)want * size)));
    if (!n) return false;
    mw_memset(((char *)mw_forge((( (char *__unsafe_indexable)((char *)n)) + ((size_t)*cap * size)))), 0, (size_t)(want - *cap) * size);
    *arr = n;
    *cap = want;
    return true;
 }}

static void *xkb_keys_array(void **arr, size_t size)
{__unsafe { 
    if (!*arr) *arr = calloc(MW_XKB_NKEYS, size);
    return *arr;
 }}

Status XkbAllocClientMap(XkbDescPtr xkb, unsigned int which, unsigned int nTypes)
{__unsafe { 
    if (!xkb) return BadAlloc;
    if (!xkb->map) xkb->map = calloc(1, sizeof(XkbClientMapRec));
    XkbClientMapPtr map = xkb->map;
    if (!map) return BadAlloc;
    if ((which & XkbKeyTypesMask) && nTypes > 0) {
        unsigned int cap = map->size_types;
        if (!xkb_grow((void **)&map->types, &cap, nTypes,
                      sizeof(XkbKeyTypeRec), 0xff))
            return BadAlloc;
        map->size_types = (unsigned char)cap;
    }
    if (which & XkbKeySymsMask) {
        if (!xkb_keys_array((void **)&map->key_sym_map, sizeof(XkbSymMapRec)))
            return BadAlloc;
        if (!map->syms) {
            map->syms = calloc(MW_XKB_NKEYS, sizeof(KeySym));
            if (!map->syms) return BadAlloc;
            map->size_syms = MW_XKB_NKEYS;
            map->num_syms = 1;               /* syms[0] is NoSymbol */
        }
    }
    if ((which & XkbModifierMapMask) &&
        !xkb_keys_array((void **)&map->modmap, 1))
        return BadAlloc;
    return Success;
 }}

Status XkbAllocServerMap(XkbDescPtr xkb, unsigned int which, unsigned int nActions)
{__unsafe { 
    if (!xkb) return BadAlloc;
    if (!xkb->server) xkb->server = calloc(1, sizeof(XkbServerMapRec));
    XkbServerMapPtr s = xkb->server;
    if (!s) return BadAlloc;
    if (which & XkbKeyActionsMask) {
        unsigned int want = nActions ? nActions + 1 : 1;   /* acts[0] is NoAction */
        unsigned int cap = s->size_acts;
        if (!xkb_grow((void **)&s->acts, &cap, want, sizeof(XkbAction), 0xffff))
            return BadAlloc;
        s->size_acts = (unsigned short)cap;
        if (s->num_acts == 0) s->num_acts = 1;
        if (!xkb_keys_array((void **)&s->key_acts, sizeof(unsigned short)))
            return BadAlloc;
    }
    if ((which & XkbKeyBehaviorsMask) &&
        !xkb_keys_array((void **)&s->behaviors, sizeof(XkbBehavior)))
        return BadAlloc;
    if ((which & XkbExplicitComponentsMask) &&
        !xkb_keys_array((void **)&s->explicit, 1))
        return BadAlloc;
    if ((which & XkbVirtualModMapMask) &&
        !xkb_keys_array((void **)&s->vmodmap, sizeof(unsigned short)))
        return BadAlloc;
    return Success;
 }}

Status XkbAllocCompatMap(XkbDescPtr xkb, unsigned int which, unsigned int nInterpret)
{__unsafe { 
    if (!xkb) return BadAlloc;
    if (!xkb->compat) xkb->compat = calloc(1, sizeof(XkbCompatMapRec));
    XkbCompatMapPtr c = xkb->compat;
    if (!c) return BadAlloc;
    if ((which & XkbSymInterpMask) && nInterpret > 0) {
        unsigned int cap = c->size_si;
        if (!xkb_grow((void **)&c->sym_interpret, &cap, nInterpret,
                      sizeof(XkbSymInterpretRec), 0xffff))
            return BadAlloc;
        c->size_si = (unsigned short)cap;
    }
    return Success;
 }}

Status XkbAllocIndicatorMaps(XkbDescPtr xkb)
{__unsafe { 
    if (!xkb) return BadAlloc;
    if (!xkb->indicators) xkb->indicators = calloc(1, sizeof(XkbIndicatorRec));
    return xkb->indicators ? Success : BadAlloc;
 }}

Status XkbAllocControls(XkbDescPtr xkb, unsigned int which)
{__unsafe { 
    (void)which;
    if (!xkb) return BadAlloc;
    if (!xkb->ctrls) xkb->ctrls = calloc(1, sizeof(XkbControlsRec));
    return xkb->ctrls ? Success : BadAlloc;
 }}

Status XkbAllocNames(XkbDescPtr xkb, unsigned int which, int nTotalRG,
                     int nTotalAliases)
{__unsafe { 
    if (!xkb) return BadAlloc;
    if (!xkb->names) xkb->names = calloc(1, sizeof(XkbNamesRec));
    XkbNamesPtr n = xkb->names;
    if (!n) return BadAlloc;
    if ((which & XkbKeyNamesMask) &&
        !xkb_keys_array((void **)&n->keys, sizeof(XkbKeyNameRec)))
        return BadAlloc;
    if ((which & XkbKeyAliasesMask) && nTotalAliases > 0 &&
        nTotalAliases > n->num_key_aliases) {
        if (nTotalAliases > 255) return BadAlloc;
        XkbKeyAliasPtr a = realloc(n->key_aliases,
                                   (size_t)nTotalAliases * sizeof *a);
        if (!a) return BadAlloc;
        mw_memset(((struct _XkbKeyAliasRec *)mw_forge((( (struct _XkbKeyAliasRec *__unsafe_indexable)(a)) + (n->num_key_aliases)))), 0,
               (size_t)(nTotalAliases - n->num_key_aliases) * sizeof *a);
        n->key_aliases = a;
        n->num_key_aliases = (unsigned char)nTotalAliases;
    }
    if ((which & XkbRGNamesMask) && nTotalRG > 0 && nTotalRG > n->num_rg) {
        if (nTotalRG > 32) return BadAlloc;
        Atom *__single rg = ((Atom *__single)(realloc(n->radio_groups, (size_t)nTotalRG * sizeof *rg)));
        if (!rg) return BadAlloc;
        mw_memset(((Atom *)mw_forge((( (Atom *__unsafe_indexable)(rg)) + (n->num_rg)))), 0, (size_t)(nTotalRG - n->num_rg) * sizeof *rg);
        n->radio_groups = rg;
        n->num_rg = (unsigned char)nTotalRG;
    }
    return Success;
 }}

Status XkbAllocGeometry(XkbDescPtr xkb, XkbGeometrySizesPtr sizes)
{__unsafe { 
    (void)sizes;
    if (!xkb) return BadAlloc;
    if (!xkb->geom) xkb->geom = calloc(1, sizeof(XkbGeometryRec));
    return xkb->geom ? Success : BadAlloc;
 }}

/* Geometry is not modelled: the shim never loads a keyboard description, so
 * these are unreachable in practice and returning NULL is the documented
 * "could not allocate" result. */
XkbColorPtr     XkbAddGeomColor(XkbGeometryPtr geom, _Xconst char *spec, unsigned int pixel)
{__unsafe {  (void)geom; (void)spec; (void)pixel; return NULL;  }}
XkbDoodadPtr    XkbAddGeomDoodad(XkbGeometryPtr geom, XkbSectionPtr section, Atom name)
{__unsafe {  (void)geom; (void)section; (void)name; return NULL;  }}
XkbKeyPtr       XkbAddGeomKey(XkbRowPtr row)
{__unsafe {  (void)row; return NULL;  }}
XkbOutlinePtr   XkbAddGeomOutline(XkbShapePtr shape, int sz_points)
{__unsafe {  (void)shape; (void)sz_points; return NULL;  }}
XkbOverlayPtr   XkbAddGeomOverlay(XkbSectionPtr section, Atom name, int sz_rows)
{__unsafe {  (void)section; (void)name; (void)sz_rows; return NULL;  }}
XkbOverlayRowPtr XkbAddGeomOverlayRow(XkbOverlayPtr overlay, int row_under, int sz_keys)
{__unsafe {  (void)overlay; (void)row_under; (void)sz_keys; return NULL;  }}
XkbPropertyPtr  XkbAddGeomProperty(XkbGeometryPtr geom, _Xconst char *name, _Xconst char *value)
{__unsafe {  (void)geom; (void)name; (void)value; return NULL;  }}
XkbRowPtr       XkbAddGeomRow(XkbSectionPtr section, int sz_keys)
{__unsafe {  (void)section; (void)sz_keys; return NULL;  }}
XkbSectionPtr   XkbAddGeomSection(XkbGeometryPtr geom, Atom name, int sz_rows,
                                  int sz_doodads, int sz_overlays)
{__unsafe {  (void)geom; (void)name; (void)sz_rows; (void)sz_doodads; (void)sz_overlays; return NULL;  }}
XkbShapePtr     XkbAddGeomShape(XkbGeometryPtr geom, Atom name, int sz_outlines)
{__unsafe {  (void)geom; (void)name; (void)sz_outlines; return NULL;  }}

Status XkbGetNamedGeometry(Display *dpy, XkbDescPtr xkb, Atom name)
{__unsafe { 
    /* No geometry descriptions are served; the shim's keymap is xkbcommon's,
     * which has none. */
    (void)dpy; (void)xkb; (void)name;
    return BadName;
 }}

/* ----------------------------------------------------- map / names I/O */

/* Build a valid client/server/names description from the compositor's
 * xkbcommon keymap.  There is no XKB wire protocol, so a client that asks for
 * the map (GDK's keyboard handling is the demanding one) would otherwise get a
 * descriptor whose map/server/names are NULL and crash dereferencing them.
 * The keysyms are real: they come from the same keymap XkbKeycodeToKeysym()
 * reads.  Modifier maps (server->vmods, names->vmods) are left zeroed, which
 * the core modifier state does not depend on. */
static Status xkb_build_map(Display *dpy, XkbDescPtr xkb, unsigned int deviceSpec)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(dpy)));
    struct xkb_keymap *__single km = ((struct xkb_keymap *__single)(dp ? dp->xkb_keymap : NULL));

    /* int, not KeyCode: with max == 255 a KeyCode loop counter wraps and
     * never ends, and casting xkbcommon's keycodes (evdev goes up to 708)
     * before clamping truncated the range. */
    int min = 8, max = 255;
    if (km) {
        xkb_keycode_t kmin = xkb_keymap_min_keycode(km);
        xkb_keycode_t kmax = xkb_keymap_max_keycode(km);
        if (kmin >= 8 && kmin <= 255) min = (int)kmin;
        max = kmax > 255 ? 255 : (int)kmax;
        if (max < min) max = min;
    }

    xkb->dpy = dpy;
    xkb->device_spec = (unsigned short)deviceSpec;
    xkb->min_key_code = min;
    xkb->max_key_code = max;

    /* Size the per-key arrays to the full X keycode range (0..255), not just
     * up to the xkbcommon keymap's maximum: clients iterate to the range
     * XDisplayKeycodes() reports, which can exceed it, and would read past the
     * end of a shorter array.  Keycodes outside [min,max] simply have a zeroed
     * entry (no groups, no symbols) and are skipped. */
    int nkeys = 256;

    if (xkb->map) XkbFreeKeyboard(xkb, XkbClientMapMask, False);
    XkbClientMapRec *__single map = ((XkbClientMapRec *__single)(calloc(1, sizeof *map)));
    if (!map) return BadAlloc;
    xkb->map = map;
    map->key_sym_map = calloc((size_t)nkeys, sizeof(XkbSymMapRec));
    map->modmap      = calloc((size_t)nkeys, 1);
    map->size_types  = 2;
    map->num_types   = 2;
    map->types       = calloc(2, sizeof(XkbKeyTypeRec));
    if (!map->key_sym_map || !map->modmap || !map->types) return BadAlloc;
    /* Consumers (e.g. GDK) derive the shift level from the key type's
     * modifier->level map, not directly from the core ShiftMask.  With no map
     * Shift never reached level 1.  Type 0 is one-level; type 1 is two-level
     * with Shift selecting level 1. */
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].num_levels = 1;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map_count  = 1;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map        = calloc(1, sizeof(XkbKTMapEntryRec));
    if (!((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map) return BadAlloc;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map))[0].active = True;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map))[0].level  = 0;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[0].map))[0].mods.mask = 0;

    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].num_levels  = 2;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].mods.mask   = ShiftMask;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].mods.real_mods = ShiftMask;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map_count   = 2;
    ((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map         = calloc(2, sizeof(XkbKTMapEntryRec));
    if (!((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map) return BadAlloc;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[0].active = True;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[0].level  = 0;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[0].mods.mask = 0;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[1].active = True;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[1].level  = 1;
    ((struct _XkbKTMapEntry *__unsafe_indexable)(((struct _XkbKeyType *__unsafe_indexable)(map->types))[1].map))[1].mods.mask = ShiftMask;

    size_t nsyms = 0;
    for (int k = min; k <= max; k++) {
        int ng = 1, width = 1;
        if (km) {
            ng = xkb_keymap_num_layouts_for_key(km, k);
            if (ng < 1) ng = 1;
            if (ng > XkbNumKbdGroups) ng = XkbNumKbdGroups;
            for (int g = 0; g < ng; g++) {
                int nl = xkb_keymap_num_levels_for_key(km, k, g);
                if (nl > width) width = nl;
            }
        }
        if (width < 1) width = 1;
        if (width > 4) width = 4;
        nsyms += (size_t)ng * (size_t)width;
    }
    if (nsyms < 1) nsyms = 1;
    map->syms = calloc(nsyms, sizeof(KeySym));
    if (!map->syms) return BadAlloc;
    map->size_syms = map->num_syms = (unsigned short)nsyms;

    size_t off = 0;
    for (int k = min; k <= max; k++) {
        int ng = 1, width = 1;
        if (km) {
            ng = xkb_keymap_num_layouts_for_key(km, k);
            if (ng < 1) ng = 1;
            if (ng > XkbNumKbdGroups) ng = XkbNumKbdGroups;
            for (int g = 0; g < ng; g++) {
                int nl = xkb_keymap_num_levels_for_key(km, k, g);
                if (nl > width) width = nl;
            }
        }
        if (width < 1) width = 1;
        if (width > 4) width = 4;

        ((struct _XkbSymMapRec *__unsafe_indexable)(map->key_sym_map))[k].width = (unsigned char)width;
        /* Low 4 bits = number of groups; bits 4-5 = out-of-range group (0=wrap). */
        ((struct _XkbSymMapRec *__unsafe_indexable)(map->key_sym_map))[k].group_info = (unsigned char)(ng & 0x0f);
        ((struct _XkbSymMapRec *__unsafe_indexable)(map->key_sym_map))[k].offset = (unsigned short)off;
        for (int g = 0; g < XkbNumKbdGroups; g++)
            ((unsigned char *__unsafe_indexable)(((struct _XkbSymMapRec *__unsafe_indexable)(map->key_sym_map))[k].kt_index))[g] = (width >= 2) ? 1 : 0;

        if (km) {
            for (int g = 0; g < ng; g++) {
                for (int l = 0; l < width; l++) {
                    const xkb_keysym_t *__single syms = ((const xkb_keysym_t *__single)(NULL));
                    int n = xkb_keymap_key_get_syms_by_level(km, k, g, l, &syms);
                    ((KeySym *__unsafe_indexable)(map->syms))[off + (size_t)g * width + l] =
                        (n > 0 && syms) ? (KeySym)((const xkb_keysym_t *__unsafe_indexable)(syms))[0] : NoSymbol;
                }
            }
        }
        off += (size_t)ng * (size_t)width;
    }

    if (!xkb->server) xkb->server = calloc(1, sizeof(XkbServerMapRec));
    if (!xkb->server) return BadAlloc;
    xkb->server->vmodmap = calloc((size_t)nkeys, sizeof(unsigned short));
    if (!xkb->server->vmodmap) return BadAlloc;

    if (!xkb->names) xkb->names = calloc(1, sizeof(XkbNamesRec));
    if (!xkb->names) return BadAlloc;

    return Success;
 }}

XkbDescPtr XkbGetMap(Display *dpy, unsigned int which, unsigned int deviceSpec)
{__unsafe { 
    (void)which;
    XkbDescPtr xkb = XkbAllocKeyboard();
    if (!xkb) return NULL;
    if (xkb_build_map(dpy, xkb, deviceSpec) != Success) {
        XkbFreeKeyboard(xkb, XkbAllComponentsMask, True);
        return NULL;
    }
    return xkb;
 }}

Status XkbGetUpdatedMap(Display *dpy, unsigned int which, XkbDescPtr desc)
{__unsafe { 
    (void)which;
    if (!desc) return BadAlloc;
    if (desc->map && desc->server && desc->names) return Success;
    return xkb_build_map(dpy, desc, desc->device_spec);
 }}

Status XkbGetNames(Display *dpy, unsigned int which, XkbDescPtr desc)
{__unsafe { 
    (void)dpy;
    if (!desc) return BadAlloc;
    /* Callers index names->keys[kc] after a successful KeyNames fetch. */
    return XkbAllocNames(desc, which & XkbKeyNamesMask, 0, 0);
 }}

Status XkbGetCompatMap(Display *dpy, unsigned int which, XkbDescPtr xkb)
{__unsafe { 
    (void)dpy; (void)which;
    if (!xkb) return BadAlloc;
    return XkbAllocCompatMap(xkb, 0, 0);
 }}

Status XkbGetGeometry(Display *dpy, XkbDescPtr xkb)
{__unsafe { 
    (void)dpy;
    if (!xkb) return BadAlloc;
    return XkbAllocGeometry(xkb, NULL);
 }}

Status XkbGetIndicatorMap(Display *dpy, unsigned long which, XkbDescPtr desc)
{__unsafe { 
    (void)dpy; (void)which;
    if (!desc) return BadAlloc;
    return XkbAllocIndicatorMaps(desc);
 }}

Bool XkbSetMap(Display *dpy, unsigned int which, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)which; (void)desc; return False;  }}

Bool XkbSetNames(Display *dpy, unsigned int which, unsigned int firstType,
                 unsigned int nTypes, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)which; (void)firstType; (void)nTypes; (void)desc; return False;  }}

Bool XkbSetCompatMap(Display *dpy, unsigned int which, XkbDescPtr xkb,
                     Bool updateActions)
{__unsafe {  (void)dpy; (void)which; (void)xkb; (void)updateActions; return False;  }}

Status XkbSetGeometry(Display *dpy, unsigned deviceSpec, XkbGeometryPtr geom)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)geom; return BadAlloc;  }}

Bool XkbSetIndicatorMap(Display *dpy, unsigned long which, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)which; (void)desc; return False;  }}

KeySym *XkbResizeKeySyms(XkbDescPtr desc, int forKey, int symsNeeded)
{__unsafe {  (void)desc; (void)forKey; (void)symsNeeded; return NULL;  }}

XkbAction *XkbResizeKeyActions(XkbDescPtr desc, int forKey, int actsNeeded)
{__unsafe {  (void)desc; (void)forKey; (void)actsNeeded; return NULL;  }}

/* ----------------------------------------------------------- state / controls
 *
 * GDK's X11 backend drives its keyboard handling through XKB: it registers for
 * state/map notifications with XkbSelectEvents, reads the current modifier and
 * group state with XkbGetState, reads the autorepeat controls with
 * XkbGetControls, and toggles detectable autorepeat with
 * XkbSetDetectableAutoRepeat.  These four were missing from the shim's XKB
 * surface; anything linking libgdk-x11-2.0 therefore failed to resolve them
 * (the first was gtk-query-immodules-2.0).
 *
 * There is no XKB wire protocol here, but the keymap is real (xkbcommon; see
 * keymap.c), so the state and controls have honest local answers.  Event
 * registration is accepted and not carried: XKB state/map *events* are not
 * synthesised, but every key event still carries its core modifier state, so a
 * client that falls back to reading XKeyEvent.state behaves correctly.
 */

Status XkbGetState(Display *dpy, unsigned int deviceSpec, XkbStatePtr rtrn)
{__unsafe { 
    (void)deviceSpec;
    if (!rtrn) return BadValue;
    mw_memset(rtrn, 0, sizeof *rtrn);

    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(dpy)));
    if (dp && dp->xkb_state) {
        struct xkb_state *__single st = ((struct xkb_state *__single)(dp->xkb_state));

        xkb_mod_mask_t eff = xkb_state_serialize_mods(st, XKB_STATE_MODS_EFFECTIVE);
        xkb_mod_mask_t dep = xkb_state_serialize_mods(st, XKB_STATE_MODS_DEPRESSED);
        xkb_mod_mask_t lat = xkb_state_serialize_mods(st, XKB_STATE_MODS_LATCHED);
        xkb_mod_mask_t lck = xkb_state_serialize_mods(st, XKB_STATE_MODS_LOCKED);
        xkb_layout_index_t grp  =
            xkb_state_serialize_layout(st, XKB_STATE_LAYOUT_EFFECTIVE);
        xkb_layout_index_t lgrp =
            xkb_state_serialize_layout(st, XKB_STATE_LAYOUT_LOCKED);

        rtrn->group             = (unsigned char)grp;
        rtrn->base_group        = (unsigned short)grp;
        rtrn->locked_group      = (unsigned char)lgrp;
        rtrn->mods              = (unsigned char)eff;
        rtrn->base_mods         = (unsigned char)dep;
        rtrn->latched_mods      = (unsigned char)lat;
        rtrn->locked_mods       = (unsigned char)lck;
        rtrn->compat_state      = (unsigned char)eff;
        rtrn->grab_mods         = (unsigned char)eff;
        rtrn->compat_grab_mods  = (unsigned char)eff;
        rtrn->lookup_mods       = (unsigned char)eff;
        rtrn->compat_lookup_mods= (unsigned char)eff;
    }
    return Success;
 }}

Status XkbGetControls(Display *dpy, unsigned long which, XkbDescPtr desc)
{__unsafe { 
    (void)dpy; (void)which;
    if (!desc) return BadAlloc;
    if (!desc->ctrls) {
        desc->ctrls = calloc(1, sizeof(XkbControlsRec));
        if (!desc->ctrls) return BadAlloc;
    }
    /* Keyboard autorepeat is handled by the shim itself (it synthesises
     * KeyRelease events on the repeat deadline and already honours the CDE
     * Style Manager's toggle).  Report it enabled so GDK does not install a
     * competing repeat timer. */
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    bool rep_on = dp ? mw_autorepeat_enabled(dpy) : true;
    desc->ctrls->enabled_ctrls   = rep_on ? XkbRepeatKeysMask : 0;
    desc->ctrls->repeat_delay    = (dp && dp->repeat.delay > 0) ? (unsigned short)dp->repeat.delay : 660;
    desc->ctrls->repeat_interval = (dp && dp->repeat.rate > 0) ? (unsigned short)(1000 / dp->repeat.rate) : 25;
    unsigned ng = (dp && dp->xkb_keymap) ? xkb_keymap_num_layouts(dp->xkb_keymap) : 1;
    desc->ctrls->num_groups      = (unsigned char)(ng > 0 ? ng : 1);
    return Success;
 }}

Bool XkbSelectEvents(Display *dpy, unsigned int deviceSpec,
                     unsigned int affect, unsigned int values)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)affect; (void)values;
    /* Accepted.  XKB notifications are not synthesised; core key events carry
     * the modifier state. */
    return True;
 }}

Bool XkbSelectEventDetails(Display *dpy, unsigned int deviceSpec,
                           unsigned int eventType, unsigned long affect,
                           unsigned long details)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)eventType; (void)affect; (void)details;
    return True;
 }}

Bool XkbSetDetectableAutoRepeat(Display *dpy, Bool detectable,
                                Bool *supported_rtrn)
{__unsafe { 
    (void)dpy; (void)detectable;
    /* The shim already reports press/release pairs and do/do-not-repeat via
     * the core protocol, so detectable autorepeat is supported. */
    if (supported_rtrn) *supported_rtrn = True;
    return True;
 }}

void XkbFreeKeyboard(XkbDescPtr xkb, unsigned int which, Bool freeDesc)
{__unsafe { 
    if (!xkb) return;
    if (freeDesc) which = XkbAllComponentsMask;
    if ((which & XkbClientMapMask) && xkb->map) {
        if (xkb->map->types)
            for (int i = 0; i < xkb->map->num_types; i++) {
                free(((struct _XkbKeyType *__unsafe_indexable)(xkb->map->types))[i].map);
                free(((struct _XkbKeyType *__unsafe_indexable)(xkb->map->types))[i].preserve);
            }
        free(xkb->map->types);
        free(xkb->map->syms);
        free(xkb->map->key_sym_map);
        free(xkb->map->modmap);
        free(xkb->map);
        xkb->map = NULL;
    }
    if ((which & XkbServerMapMask) && xkb->server) {
        free(xkb->server->acts);
        free(xkb->server->behaviors);
        free(xkb->server->key_acts);
        free(xkb->server->explicit);
        free(xkb->server->vmodmap);
        free(xkb->server);
        xkb->server = NULL;
    }
    if ((which & XkbNamesMask) && xkb->names) {
        free(xkb->names->keys);
        free(xkb->names->key_aliases);
        free(xkb->names->radio_groups);
        free(xkb->names);
        xkb->names = NULL;
    }
    if ((which & XkbCompatMapMask) && xkb->compat) {
        free(xkb->compat->sym_interpret);
        free(xkb->compat);
        xkb->compat = NULL;
    }
    if (which & XkbIndicatorMapMask) { free(xkb->indicators); xkb->indicators = NULL; }
    if (which & XkbControlsMask) { free(xkb->ctrls); xkb->ctrls = NULL; }
    if (which & XkbGeometryMask) { free(xkb->geom); xkb->geom = NULL; }
    if (freeDesc) free(xkb);
 }}

/* ------------------------------------------------ keymap control / queries
 *
 * The broader slice of XKB that libmatekbd (through libxklavier) uses.  Getters
 * answer from the real keymap; requests that would change server state are
 * accepted and not carried, matching the rest of the XKB surface. */

XkbDescPtr XkbGetKeyboard(Display *dpy, unsigned int which, unsigned int deviceSpec)
{__unsafe { 
    return XkbGetMap(dpy, which, deviceSpec);
 }}

unsigned int XkbKeysymToModifiers(Display *dpy, KeySym ks)
{__unsafe { 
    /* No modifier-key mapping is modelled; callers fall back to the core
     * modifier map. */
    (void)dpy; (void)ks;
    return 0;
 }}

Bool XkbTranslateKeyCode(XkbDescPtr xkb, KeyCode keycode, unsigned int modifiers,
                         unsigned int *modifiers_return, KeySym *keysym_return)
{__unsafe { 
    if (modifiers_return) *modifiers_return = modifiers;
    /* A description of our own keyboard: answer from the keymap itself, so
     * every level (Caps Lock, Num Lock, AltGr, groups) is right -- the
     * client map built here only models Shift. */
    if (xkb && xkb->dpy && MWD(xkb->dpy)->xkb_keymap) {
        unsigned int consumed = 0;
        KeySym ks = NoSymbol;
        XkbLookupKeySym(xkb->dpy, keycode, modifiers, &consumed, &ks);
        if (modifiers_return) *modifiers_return = consumed;
        if (keysym_return) *keysym_return = ks;
        return ks != NoSymbol;
    }
    if (!xkb || !XkbKeycodeInRange(xkb, keycode)) {
        if (keysym_return) *keysym_return = NoSymbol;
        return False;
    }
    XkbSymMapPtr __unsafe_indexable ksm = (XkbSymMapPtr __unsafe_indexable)(xkb->map->key_sym_map);
    KeySym *__unsafe_indexable syms = (KeySym *__unsafe_indexable)(xkb->map->syms);
    int ng = XkbNumGroups(ksm[keycode].group_info);
    if (ng < 1) { if (keysym_return) *keysym_return = NoSymbol; return False; }
    int width = ksm[keycode].width;
    if (width < 1) width = 1;
    int group = XkbGroupForCoreState(modifiers);
    if (group >= ng) group %= ng;
    int level = (modifiers & ShiftMask) ? 1 : 0;   /* core shift -> level 1 */
    if (level >= width) level = 0;
    KeySym ks = syms[ksm[keycode].offset + (width * group) + level];
    if (keysym_return) *keysym_return = ks;
    return ks != NoSymbol;
 }}

Status XkbGetIndicatorState(Display *dpy, unsigned int deviceSpec,
                            unsigned int *pStateRtrn)
{__unsafe { 
    (void)dpy; (void)deviceSpec;
    if (pStateRtrn) *pStateRtrn = 0;
    return Success;
 }}

Bool XkbLockGroup(Display *dpy, unsigned int deviceSpec, unsigned int group)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)group; return True;  }}

Bool XkbLatchGroup(Display *dpy, unsigned int deviceSpec, unsigned int group)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)group; return True;  }}

Bool XkbLockModifiers(Display *dpy, unsigned int deviceSpec,
                      unsigned int affect, unsigned int values)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }}

Bool XkbLatchModifiers(Display *dpy, unsigned int deviceSpec,
                       unsigned int affect, unsigned int values)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }}

Bool XkbSetControls(Display *dpy, unsigned long which, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)which; (void)desc; return True;  }}

Bool XkbChangeEnabledControls(Display *dpy, unsigned int deviceSpec,
                              unsigned int affect, unsigned int values)
{__unsafe {  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }}

/* ------------------------------------------- remaining XKB ABI entry points */

char XkbToControl(char c)
{__unsafe { 
    if ((c >= '@' && c <= '_') || (c >= 'a' && c <= 'z'))
        return (char)(c & 0x1f);
    if (c == '?') return 0x7f;
    return c;
 }}

MW_EXPORT Bool XkbTranslateKey(Display *dpy, KeyCode key, unsigned int mods,
                               unsigned int *mods_rtrn, KeySym *keysym_rtrn)
{__unsafe { 
    return XkbLookupKeySym(dpy, key, mods, mods_rtrn, keysym_rtrn) != 0;
 }}

int XkbTranslateKeySym(Display *dpy, KeySym *sym_return, unsigned int modifiers,
                       char *buffer, int nbytes, int *extra_rtrn)
{__unsafe { 
    (void)dpy;
    if (extra_rtrn) *extra_rtrn = 0;
    if (!sym_return) return 0;
    KeySym ks = *sym_return;
    int ch = -1;
    if ((ks >= XK_BackSpace && ks <= XK_Clear) ||
        ks == XK_Return || ks == XK_Escape || ks == XK_Delete) {
        ch = (int)(ks & 0x7f);
    } else if (ks >= 0x20 && ks < 0x100) {
        ch = (int)ks;
    }
    if (ch < 0) return 0;
    if (modifiers & ControlMask) ch = (unsigned char)XkbToControl((char)ch);
    if (buffer && nbytes > 0) {
        ((char *__unsafe_indexable)(buffer))[0] = (char)ch;
        if (nbytes > 1) ((char *__unsafe_indexable)(buffer))[1] = '\0';
        return 1;
    }
    if (extra_rtrn) *extra_rtrn = 1;
    return 0;
 }}

Bool XkbIgnoreExtension(Bool ignore) {__unsafe {  (void)ignore; return True;  }}

Bool XkbGetDetectableAutoRepeat(Display *dpy, Bool *supported)
{__unsafe { 
    (void)dpy;
    if (supported) *supported = True;
    return True;
 }}

Bool XkbGetAutoRepeatRate(Display *dpy, unsigned int deviceSpec,
                          unsigned int *delayRtrn, unsigned int *intervalRtrn)
{__unsafe { 
    (void)deviceSpec;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (!dp) return False;
    /* wl_keyboard.repeat_info, as XkbGetControls reports it. */
    if (delayRtrn) *delayRtrn = dp->repeat.delay > 0 ? (unsigned)dp->repeat.delay : 660;
    if (intervalRtrn) *intervalRtrn = dp->repeat.rate > 0 ? 1000u / (unsigned)dp->repeat.rate : 25;
    return True;
 }}

/* Key repeat is generated in this process (keyboard.c), so the new values
 * take effect for this client only, until the compositor sends new ones. */
Bool XkbSetAutoRepeatRate(Display *dpy, unsigned int deviceSpec,
                          unsigned int delay, unsigned int interval)
{__unsafe { 
    (void)deviceSpec;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (!dp || interval == 0) return False;
    dp->repeat.delay = (int)delay;
    dp->repeat.rate = (int)(1000u / interval);
    if (dp->repeat.rate < 1) dp->repeat.rate = 1;
    return True;
 }}

Status XkbRefreshKeyboardMapping(XkbMapNotifyEvent *event)
{__unsafe {  (void)event; return Success;  }}

unsigned int XkbXlibControlsImplemented(void) {__unsafe {  return 0;  }}
unsigned int XkbGetXlibControls(Display *dpy) {__unsafe {  (void)dpy; return 0;  }}
unsigned int XkbSetXlibControls(Display *dpy, unsigned int affect,
                                unsigned int values)
{__unsafe {  (void)dpy; (void)affect; (void)values; return 0;  }}

Bool XkbGetAutoResetControls(Display *dpy, unsigned int *auto_ctrls,
                             unsigned int *auto_ctrl_values)
{__unsafe { 
    (void)dpy;
    if (auto_ctrls) *auto_ctrls = 0;
    if (auto_ctrl_values) *auto_ctrl_values = 0;
    return False;
 }}

Bool XkbSetAutoResetControls(Display *dpy, unsigned int changes,
                             unsigned int *auto_ctrls,
                             unsigned int *auto_values)
{__unsafe { 
    (void)dpy; (void)changes;
    if (auto_ctrls) *auto_ctrls = 0;
    if (auto_values) *auto_values = 0;
    return False;
 }}

Bool XkbGetPerClientControls(Display *dpy, unsigned int *ctrls)
{__unsafe {  (void)dpy; if (ctrls) *ctrls = 0; return False;  }}

Bool XkbSetPerClientControls(Display *dpy, unsigned int change,
                             unsigned int *values)
{__unsafe {  (void)dpy; (void)change; if (values) *values = 0; return False;  }}

Bool XkbSetIgnoreLockMods(Display *dpy, unsigned int deviceSpec,
                          unsigned int affectReal, unsigned int realValues,
                          unsigned int affectVirtual, unsigned int virtualValues)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)affectReal; (void)realValues;
    (void)affectVirtual; (void)virtualValues;
    return False;
 }}

Bool XkbSetServerInternalMods(Display *dpy, unsigned int deviceSpec,
                              unsigned int affectReal, unsigned int realValues,
                              unsigned int affectVirtual,
                              unsigned int virtualValues)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)affectReal; (void)realValues;
    (void)affectVirtual; (void)virtualValues;
    return False;
 }}

Bool XkbSetDebuggingFlags(Display *dpy, unsigned int mask, unsigned int flags,
                          char *msg, unsigned int ctrls_mask,
                          unsigned int ctrls, unsigned int *rtrn_flags,
                          unsigned int *rtrn_ctrls)
{__unsafe { 
    (void)dpy; (void)mask; (void)flags; (void)msg; (void)ctrls_mask; (void)ctrls;
    if (rtrn_flags) *rtrn_flags = 0;
    if (rtrn_ctrls) *rtrn_ctrls = 0;
    return False;
 }}

void XkbSetAtomFuncs(XkbInternAtomFunc getAtom, XkbGetAtomNameFunc getName)
{__unsafe {  (void)getAtom; (void)getName;  }}

/* Map / names / compat / controls / device query & mutation stubs */

Status XkbGetKeyTypes(Display *dpy, unsigned int first, unsigned int num,
                      XkbDescPtr xkb)
{__unsafe {  (void)dpy; (void)first; (void)num; (void)xkb; return BadImplementation;  }}

Status XkbGetKeySyms(Display *dpy, unsigned int first, unsigned int num,
                     XkbDescPtr xkb)
{__unsafe {  (void)dpy; (void)first; (void)num; (void)xkb; return BadImplementation;  }}

Status XkbGetKeyActions(Display *dpy, unsigned int first, unsigned int num,
                        XkbDescPtr xkb)
{__unsafe {  (void)dpy; (void)first; (void)num; (void)xkb; return BadImplementation;  }}

Status XkbGetKeyBehaviors(Display *dpy, unsigned int firstKey,
                          unsigned int nKeys, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadImplementation;  }}

Status XkbGetVirtualMods(Display *dpy, unsigned int which, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)which; (void)desc; return BadImplementation;  }}

Status XkbGetKeyExplicitComponents(Display *dpy, unsigned int firstKey,
                                   unsigned int nKeys, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadImplementation;  }}

Status XkbGetKeyModifierMap(Display *dpy, unsigned int firstKey,
                            unsigned int nKeys, XkbDescPtr desc)
{__unsafe {  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadImplementation;  }}

Status XkbGetKeyVirtualModMap(Display *dpy, unsigned int first,
                              unsigned int num, XkbDescPtr xkb)
{__unsafe {  (void)dpy; (void)first; (void)num; (void)xkb; return BadImplementation;  }}

Status XkbGetMapChanges(Display *dpy, XkbDescPtr xkb, XkbMapChangesPtr changes)
{__unsafe {  (void)dpy; (void)xkb; (void)changes; return BadImplementation;  }}

Bool XkbChangeMap(Display *dpy, XkbDescPtr desc, XkbMapChangesPtr changes)
{__unsafe {  (void)dpy; (void)desc; (void)changes; return False;  }}

Bool XkbChangeNames(Display *dpy, XkbDescPtr xkb, XkbNameChangesPtr changes)
{__unsafe {  (void)dpy; (void)xkb; (void)changes; return False;  }}

Status XkbChangeKeycodeRange(XkbDescPtr xkb, int minKC, int maxKC,
                             XkbChangesPtr changes)
{__unsafe {  (void)xkb; (void)minKC; (void)maxKC; (void)changes; return BadImplementation;  }}

Status XkbChangeTypesOfKey(XkbDescPtr xkb, int key, int num_groups,
                           unsigned int groups, int *newTypes,
                           XkbMapChangesPtr pChanges)
{__unsafe { 
    (void)xkb; (void)key; (void)num_groups; (void)groups;
    (void)newTypes; (void)pChanges;
    return BadImplementation;
 }}

XkbKeyTypePtr XkbAddKeyType(XkbDescPtr xkb, Atom name, int map_count,
                            Bool want_preserve, int num_lvls)
{__unsafe { 
    (void)xkb; (void)name; (void)map_count;
    (void)want_preserve; (void)num_lvls;
    return NULL;
 }}

Status XkbInitCanonicalKeyTypes(XkbDescPtr xkb, unsigned int which,
                                int keypadVMod)
{__unsafe {  (void)xkb; (void)which; (void)keypadVMod; return BadImplementation;  }}

Status XkbResizeKeyType(XkbDescPtr xkb, int type_ndx, int map_count,
                        Bool want_preserve, int new_num_lvls)
{__unsafe { 
    (void)xkb; (void)type_ndx; (void)map_count;
    (void)want_preserve; (void)new_num_lvls;
    return BadImplementation;
 }}

Status XkbCopyKeyType(XkbKeyTypePtr from, XkbKeyTypePtr into)
{__unsafe {  (void)from; (void)into; return BadImplementation;  }}

Status XkbCopyKeyTypes(XkbKeyTypePtr from, XkbKeyTypePtr into, int num_types)
{__unsafe {  (void)from; (void)into; (void)num_types; return BadImplementation;  }}

Bool XkbComputeEffectiveMap(XkbDescPtr xkb, XkbKeyTypePtr type,
                            unsigned char *map_rtrn)
{__unsafe {  (void)xkb; (void)type; (void)map_rtrn; return False;  }}

int XkbKeyTypesForCoreSymbols(XkbDescPtr xkb, int map_width, KeySym *core_syms,
                              unsigned int protected, int *types_inout,
                              KeySym *xkb_syms_rtrn)
{__unsafe { 
    (void)xkb; (void)map_width; (void)core_syms;
    (void)protected; (void)types_inout; (void)xkb_syms_rtrn;
    return 0;
 }}

Bool XkbApplyCompatMapToKey(XkbDescPtr xkb, KeyCode key, XkbChangesPtr changes)
{__unsafe {  (void)xkb; (void)key; (void)changes; return False;  }}

Bool XkbApplyVirtualModChanges(XkbDescPtr xkb, unsigned int changed,
                               XkbChangesPtr changes)
{__unsafe {  (void)xkb; (void)changed; (void)changes; return False;  }}

Bool XkbUpdateActionVirtualMods(XkbDescPtr xkb, XkbAction *act,
                                unsigned int changed)
{__unsafe {  (void)xkb; (void)act; (void)changed; return False;  }}

void XkbUpdateKeyTypeVirtualMods(XkbDescPtr xkb, XkbKeyTypePtr type,
                                 unsigned int changed, XkbChangesPtr changes)
{__unsafe {  (void)xkb; (void)type; (void)changed; (void)changes;  }}

Bool XkbUpdateMapFromCore(XkbDescPtr xkb, KeyCode first_key, int num_keys,
                          int map_width, KeySym *core_keysyms,
                          XkbChangesPtr changes)
{__unsafe { 
    (void)xkb; (void)first_key; (void)num_keys;
    (void)map_width; (void)core_keysyms; (void)changes;
    return False;
 }}

void XkbNoteControlsChanges(XkbControlsChangesPtr old,
                            XkbControlsNotifyEvent *new, unsigned int wanted)
{__unsafe {  (void)old; (void)new; (void)wanted;  }}

void XkbNoteDeviceChanges(XkbDeviceChangesPtr old,
                          XkbExtensionDeviceNotifyEvent *new,
                          unsigned int wanted)
{__unsafe {  (void)old; (void)new; (void)wanted;  }}

void XkbNoteMapChanges(XkbMapChangesPtr old, XkbMapNotifyEvent *new,
                       unsigned int wanted)
{__unsafe {  (void)old; (void)new; (void)wanted;  }}

void XkbNoteNameChanges(XkbNameChangesPtr old, XkbNamesNotifyEvent *new,
                        unsigned int wanted)
{__unsafe {  (void)old; (void)new; (void)wanted;  }}

XkbComponentListPtr XkbListComponents(Display *dpy, unsigned int deviceSpec,
                                      XkbComponentNamesPtr ptrns,
                                      int *max_inout)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)ptrns;
    if (max_inout) *max_inout = 0;
    return NULL;
 }}

void XkbFreeComponentList(XkbComponentListPtr list) {__unsafe {  free(list);  }}

/* Device info / LED / button action stubs */

XkbDeviceInfoPtr XkbAllocDeviceInfo(unsigned int deviceSpec,
                                    unsigned int nButtons, unsigned int szLeds)
{__unsafe {  (void)deviceSpec; (void)nButtons; (void)szLeds; return NULL;  }}

XkbDeviceLedInfoPtr XkbAddDeviceLedInfo(XkbDeviceInfoPtr devi,
                                        unsigned int ledClass,
                                        unsigned int ledId)
{__unsafe {  (void)devi; (void)ledClass; (void)ledId; return NULL;  }}

XkbDeviceInfoPtr XkbGetDeviceInfo(Display *dpy, unsigned int which,
                                  unsigned int deviceSpec,
                                  unsigned int ledClass, unsigned int ledID)
{__unsafe { 
    (void)dpy; (void)which; (void)deviceSpec; (void)ledClass; (void)ledID;
    return NULL;
 }}

Status XkbGetDeviceInfoChanges(Display *dpy, XkbDeviceInfoPtr devi,
                               XkbDeviceChangesPtr changes)
{__unsafe {  (void)dpy; (void)devi; (void)changes; return BadImplementation;  }}

Status XkbGetDeviceButtonActions(Display *dpy, XkbDeviceInfoPtr devi, Bool all,
                                 unsigned int first, unsigned int nBtns)
{__unsafe { 
    (void)dpy; (void)devi; (void)all; (void)first; (void)nBtns;
    return BadImplementation;
 }}

Status XkbGetDeviceLedInfo(Display *dpy, XkbDeviceInfoPtr devi,
                           unsigned int ledClass, unsigned int ledId,
                           unsigned int which)
{__unsafe { 
    (void)dpy; (void)devi; (void)ledClass; (void)ledId; (void)which;
    return BadImplementation;
 }}

Bool XkbGetNamedDeviceIndicator(Display *dpy, unsigned int deviceSpec,
                                unsigned int ledClass, unsigned int ledID,
                                Atom name, int *pNdxRtrn, Bool *pStateRtrn,
                                XkbIndicatorMapPtr pMapRtrn, Bool *pRealRtrn)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)ledClass; (void)ledID; (void)name;
    (void)pNdxRtrn; (void)pStateRtrn; (void)pMapRtrn; (void)pRealRtrn;
    return False;
 }}

Bool XkbSetNamedDeviceIndicator(Display *dpy, unsigned int deviceSpec,
                                unsigned int ledClass, unsigned int ledID,
                                Atom name, Bool changeState, Bool state,
                                Bool createNewMap, XkbIndicatorMapPtr pMap)
{__unsafe { 
    (void)dpy; (void)deviceSpec; (void)ledClass; (void)ledID; (void)name;
    (void)changeState; (void)state; (void)createNewMap; (void)pMap;
    return False;
 }}

Bool XkbChangeDeviceInfo(Display *dpy, XkbDeviceInfoPtr desc,
                         XkbDeviceChangesPtr changes)
{__unsafe {  (void)dpy; (void)desc; (void)changes; return False;  }}

Bool XkbSetDeviceInfo(Display *dpy, unsigned int which, XkbDeviceInfoPtr devi)
{__unsafe {  (void)dpy; (void)which; (void)devi; return False;  }}

Bool XkbSetDeviceButtonActions(Display *dpy, XkbDeviceInfoPtr devi,
                               unsigned int first, unsigned int nBtns)
{__unsafe {  (void)dpy; (void)devi; (void)first; (void)nBtns; return False;  }}

Bool XkbSetDeviceLedInfo(Display *dpy, XkbDeviceInfoPtr devi,
                         unsigned int ledClass, unsigned int ledID,
                         unsigned int which)
{__unsafe { 
    (void)dpy; (void)devi; (void)ledClass; (void)ledID; (void)which;
    return False;
 }}

Status XkbResizeDeviceButtonActions(XkbDeviceInfoPtr devi,
                                    unsigned int newTotal)
{__unsafe {  (void)devi; (void)newTotal; return BadImplementation;  }}

/* Free helpers */

void XkbFreeClientMap(XkbDescPtr xkb, unsigned int what, Bool freeMap)
{__unsafe {  (void)xkb; (void)what; (void)freeMap;  }}

void XkbFreeServerMap(XkbDescPtr xkb, unsigned int what, Bool freeMap)
{__unsafe {  (void)xkb; (void)what; (void)freeMap;  }}

void XkbFreeCompatMap(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{__unsafe {  (void)xkb; (void)which; (void)freeMap;  }}

void XkbFreeControls(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{__unsafe {  (void)xkb; (void)which; (void)freeMap;  }}

void XkbFreeNames(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{__unsafe {  (void)xkb; (void)which; (void)freeMap;  }}

void XkbFreeIndicatorMaps(XkbDescPtr xkb) {__unsafe {  (void)xkb;  }}

void XkbFreeDeviceInfo(XkbDeviceInfoPtr devi, unsigned int which, Bool freeDevI)
{__unsafe {  (void)which; if (freeDevI) free(devi);  }}

/* Geometry stubs */

XkbKeyAliasPtr XkbAddGeomKeyAlias(XkbGeometryPtr geom, _Xconst char *alias,
                                  _Xconst char *real)
{__unsafe {  (void)geom; (void)alias; (void)real; return NULL;  }}

XkbOverlayKeyPtr XkbAddGeomOverlayKey(XkbOverlayPtr overlay,
                                      XkbOverlayRowPtr row,
                                      _Xconst char *over, _Xconst char *under)
{__unsafe {  (void)overlay; (void)row; (void)over; (void)under; return NULL;  }}

Status XkbAllocGeomColors(XkbGeometryPtr geom, int nColors)
{__unsafe {  (void)geom; (void)nColors; return BadImplementation;  }}

Status XkbAllocGeomDoodads(XkbGeometryPtr geom, int nDoodads)
{__unsafe {  (void)geom; (void)nDoodads; return BadImplementation;  }}

Status XkbAllocGeomKeyAliases(XkbGeometryPtr geom, int nAliases)
{__unsafe {  (void)geom; (void)nAliases; return BadImplementation;  }}

Status XkbAllocGeomKeys(XkbRowPtr row, int nKeys)
{__unsafe {  (void)row; (void)nKeys; return BadImplementation;  }}

Status XkbAllocGeomOutlines(XkbShapePtr shape, int nOL)
{__unsafe {  (void)shape; (void)nOL; return BadImplementation;  }}

Status XkbAllocGeomOverlayKeys(XkbOverlayRowPtr row, int num_needed)
{__unsafe {  (void)row; (void)num_needed; return BadImplementation;  }}

Status XkbAllocGeomOverlayRows(XkbOverlayPtr overlay, int num_needed)
{__unsafe {  (void)overlay; (void)num_needed; return BadImplementation;  }}

Status XkbAllocGeomOverlays(XkbSectionPtr section, int num_needed)
{__unsafe {  (void)section; (void)num_needed; return BadImplementation;  }}

Status XkbAllocGeomPoints(XkbOutlinePtr ol, int nPts)
{__unsafe {  (void)ol; (void)nPts; return BadImplementation;  }}

Status XkbAllocGeomProps(XkbGeometryPtr geom, int nProps)
{__unsafe {  (void)geom; (void)nProps; return BadImplementation;  }}

Status XkbAllocGeomRows(XkbSectionPtr section, int nRows)
{__unsafe {  (void)section; (void)nRows; return BadImplementation;  }}

Status XkbAllocGeomSectionDoodads(XkbSectionPtr section, int nDoodads)
{__unsafe {  (void)section; (void)nDoodads; return BadImplementation;  }}

Status XkbAllocGeomSections(XkbGeometryPtr geom, int nSections)
{__unsafe {  (void)geom; (void)nSections; return BadImplementation;  }}

Status XkbAllocGeomShapes(XkbGeometryPtr geom, int nShapes)
{__unsafe {  (void)geom; (void)nShapes; return BadImplementation;  }}

Bool XkbComputeRowBounds(XkbGeometryPtr geom, XkbSectionPtr section,
                         XkbRowPtr row)
{__unsafe {  (void)geom; (void)section; (void)row; return False;  }}

Bool XkbComputeSectionBounds(XkbGeometryPtr geom, XkbSectionPtr section)
{__unsafe {  (void)geom; (void)section; return False;  }}

Bool XkbComputeShapeBounds(XkbShapePtr shape) {__unsafe {  (void)shape; return False;  }}

Bool XkbComputeShapeTop(XkbShapePtr shape, XkbBoundsPtr bounds)
{__unsafe {  (void)shape; (void)bounds; return False;  }}

char *XkbFindOverlayForKey(XkbGeometryPtr geom, XkbSectionPtr wanted,
                           _Xconst char *under)
{__unsafe {  (void)geom; (void)wanted; (void)under; return NULL;  }}

void XkbFreeGeomColors(XkbGeometryPtr geom, int first, int count, Bool freeAll)
{__unsafe {  (void)geom; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomDoodads(XkbDoodadPtr doodads, int nDoodads, Bool freeAll)
{__unsafe {  (void)doodads; (void)nDoodads; (void)freeAll;  }}

void XkbFreeGeomKeyAliases(XkbGeometryPtr geom, int first, int count,
                           Bool freeAll)
{__unsafe {  (void)geom; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomKeys(XkbRowPtr row, int first, int count, Bool freeAll)
{__unsafe {  (void)row; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomOutlines(XkbShapePtr shape, int first, int count, Bool freeAll)
{__unsafe {  (void)shape; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomOverlayKeys(XkbOverlayRowPtr row, int first, int count,
                            Bool freeAll)
{__unsafe {  (void)row; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomOverlayRows(XkbOverlayPtr overlay, int first, int count,
                            Bool freeAll)
{__unsafe {  (void)overlay; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomOverlays(XkbSectionPtr section, int first, int count,
                         Bool freeAll)
{__unsafe {  (void)section; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomPoints(XkbOutlinePtr outline, int first, int count,
                       Bool freeAll)
{__unsafe {  (void)outline; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomProperties(XkbGeometryPtr geom, int first, int count,
                           Bool freeAll)
{__unsafe {  (void)geom; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomRows(XkbSectionPtr section, int first, int count, Bool freeAll)
{__unsafe {  (void)section; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomSections(XkbGeometryPtr geom, int first, int count,
                         Bool freeAll)
{__unsafe {  (void)geom; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeomShapes(XkbGeometryPtr geom, int first, int count, Bool freeAll)
{__unsafe {  (void)geom; (void)first; (void)count; (void)freeAll;  }}

void XkbFreeGeometry(XkbGeometryPtr geom, unsigned int which, Bool freeMap)
{__unsafe {  (void)which; if (freeMap) free(geom);  }}
