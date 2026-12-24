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
{ 
    /* The caller passes the version it was compiled against; libX11 returns
     * True only when its major matches and always reports the library's
     * version back in both outputs. */
    Bool compatible = libMajorRtrn && *libMajorRtrn == XkbMajorVersion;
    if (libMajorRtrn) *libMajorRtrn = XkbMajorVersion;
    if (libMinorRtrn) *libMinorRtrn = XkbMinorVersion;
    return compatible ? True : False;
 }

Bool XkbUseExtension(Display *dpy, int *major_rtrn, int *minor_rtrn)
{ 
    /* The client is asking whether the XKB extension is usable.  It is, to the
     * extent the shim implements it; report our version. */
    (void)dpy;
    if (major_rtrn) *major_rtrn = XkbMajorVersion;
    if (minor_rtrn) *minor_rtrn = XkbMinorVersion;
    return True;
 }

Bool XkbQueryExtension(Display *dpy, int *opcodeReturn, int *eventBaseReturn,
                       int *errorBaseReturn, int *majorRtrn, int *minorRtrn)
{ 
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
 }

Display *_Nullable XkbOpenDisplay(_Xconst char *display_name, int *event_rtrn,
                        int *error_rtrn, int *major_in_out, int *minor_in_out,
                        int *reason_rtrn)
{ 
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
 }

/* Loading a keyboard from the XKB configuration files and uploading it is not
 * something an in-process shim can do; report failure rather than pretend. */
XkbDescPtr _Nullable XkbGetKeyboardByName(Display *dpy, unsigned int deviceSpec,
                                XkbComponentNamesPtr names, unsigned int want,
                                unsigned int need, Bool load)
{ 
    (void)dpy; (void)deviceSpec; (void)names; (void)want; (void)need; (void)load;
    return NULL;
 }

/* ------------------------------------------------------------- keysyms */

/* Public XKB map arrays carry their counts in the Safe C
 * src/safec-types/X11/extensions/XKBstr.h overlay (same public layouts with
 * types/size_types, syms/size_syms and key_sym_map's fixed core range), so
 * callers index them directly with checked bounds. */
/* xkbcommon returns a pointer into the keymap plus a count; the pointed-to
 * symbol list has no standalone Safe C bound, so this one-call ABI helper
 * extracts the first symbol for checked callers. */
static KeySym xkb_first_keysym(struct xkb_keymap *km, xkb_keycode_t kc,
                               xkb_layout_index_t group,
                               xkb_level_index_t level)
{
    const xkb_keysym_t *__single _Nullable syms = NULL;
    int n = xkb_keymap_key_get_syms_by_level(km, kc, group, level, &syms);
    if (n <= 0 || !syms) return NoSymbol;
    const uint32_t *__bidi_indexable keys =
        mw_xlib_u32_view(syms, (size_t)n);
    return (KeySym)keys[0];
}

KeySym XkbKeycodeToKeysym(Display *dpy, KeyCode kc, int group, int level)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(dpy)));
    if (!dp->xkb_keymap || group < 0 || level < 0) return NoSymbol;
    if ((xkb_layout_index_t)group >= xkb_keymap_num_layouts(dp->xkb_keymap))
        return NoSymbol;
    return xkb_first_keysym(dp->xkb_keymap, (xkb_keycode_t)kc,
                            (xkb_layout_index_t)group,
                            (xkb_level_index_t)level);
}

Bool XkbVirtualModsToReal(XkbDescPtr xkb, unsigned int virtual_mask,
                          unsigned int *mask_rtrn)
{ 
    if (!xkb || !xkb->server || !mask_rtrn) return False;
    *mask_rtrn = 0;
    for (int i = 0; i < XkbNumVirtualMods; i++)
        if (virtual_mask & (1u << i))
            *mask_rtrn |= xkb->server->vmods[i];
    return True;
 }

/* --------------------------------------------------------------- bell */

Bool XkbBell(Display *dpy, Window win, int percent, Atom name)
{ 
    (void)win; (void)name;
    XBell(dpy, percent);
    return True;
 }

Bool XkbBellEvent(Display *dpy, Window win, int percent, Atom name)
{ 
    (void)win; (void)name;
    XBell(dpy, percent);
    /* The BellNotify event is part of the extension we do not carry. */
    return False;
 }

Bool XkbForceDeviceBell(Display *dpy, int deviceSpec, int bellClass,
                        int bellID, int percent)
{  (void)deviceSpec; (void)bellClass; (void)bellID; XBell(dpy, percent); return True;  }

Bool XkbForceBell(Display *dpy, int percent)
{  XBell(dpy, percent); return True;  }

Bool XkbDeviceBell(Display *dpy, Window win, int deviceSpec, int bellClass,
                   int bellID, int percent, Atom name)
{  (void)win; (void)deviceSpec; (void)bellClass; (void)bellID; (void)name;
  XBell(dpy, percent); return True;  }

Bool XkbDeviceBellEvent(Display *dpy, Window win, int deviceSpec, int bellClass,
                        int bellID, int percent, Atom name)
{  (void)dpy; (void)win; (void)deviceSpec; (void)bellClass; (void)bellID;
  (void)percent; (void)name; return False;  }

/* --------------------------------------------------------- indicators */

static int xkb_indicator_index(Display *dpy, Atom name)
{
    char *__null_terminated _Nullable n = mw_atom_name(dpy, name);
    if (!n) return -1;
    if (strcmp(n, "Caps Lock") == 0) return 0;
    if (strcmp(n, "Num Lock") == 0) return 1;
    if (strcmp(n, "Scroll Lock") == 0) return 2;
    if (strcmp(n, "Shift Lock") == 0) return 11;
    if (strcmp(n, "Group 2") == 0) return 12;
    return -1;
}

Bool XkbGetNamedIndicator(Display *dpy, Atom name, int *pNdxRtrn,
                          Bool *pStateRtrn, XkbIndicatorMapPtr pMapRtrn,
                          Bool *pRealRtrn)
{ 
    int idx = dpy ? xkb_indicator_index(dpy, name) : -1;
    if (idx < 0) return False;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(dpy)));
    if (pNdxRtrn)   *pNdxRtrn = idx;
    if (pStateRtrn) *pStateRtrn = dp && dp->xkb_indicator_state & (1u << idx)
                                    ? True : False;
    if (pMapRtrn)   memset(pMapRtrn, 0, sizeof *pMapRtrn);
    if (pRealRtrn)  *pRealRtrn = idx < 3 ? True : False;
    return True;
 }

Bool XkbSetNamedIndicator(Display *dpy, Atom name, Bool changeState, Bool state,
                          Bool createNewMap, XkbIndicatorMapPtr pMap)
{ 
    (void)createNewMap; (void)pMap;
    int idx = dpy ? xkb_indicator_index(dpy, name) : -1;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (idx >= 0 && changeState && dp) {
        if (state) dp->xkb_indicator_state |= (1u << idx);
        else       dp->xkb_indicator_state &= ~(1u << idx);
    }
    return True;
 }

/* -------------------------------------------------------- allocation */

XkbDescPtr _Nullable XkbAllocKeyboard(void)
{ 
    return calloc(1, sizeof(XkbDescRec));
 }

/* Per-key arrays always span the whole X keycode range (see xkb_build_map). */
#define MW_XKB_NKEYS 256

/* Grow *arr from *cap to at least `want` elements of `size`, zeroing the new
 * tail.  Callers write up to the size they asked for, so reporting Success
 * without the room is a heap overflow. */
/* Generic type-erased pointer-array grow helper: each expansion is one audited
 * helper for a concrete element type, while the checked caller keeps the
 * matching element type and capacity field. */
#define XKB_GROW_FN(fn, elem, limit) \
static bool fn(elem **arr, unsigned int *cap, unsigned int want) \
{ \
    if (!*arr) *cap = 0; \
    if (want <= *cap && (*arr || want == 0)) return true; \
    if (want > (limit)) return false; \
    elem *p = calloc(want ? want : 1, sizeof **arr); \
    if (!p) return false; \
    if (*cap) memcpy(p, *arr, (size_t)*cap * sizeof *p); \
    free(*arr); \
    *arr = p; \
    *cap = want; \
    return true; \
}
XKB_GROW_FN(xkb_grow_sym_interp, XkbSymInterpretRec, 0xffff)

#define XKB_KEYS_ARRAY(field, size) \
    ((field) || (((field) = calloc(MW_XKB_NKEYS, (size))) != NULL))

Status XkbAllocClientMap(XkbDescPtr xkb, unsigned int which, unsigned int nTypes)
{ 
    if (!xkb) return BadAlloc;
    if (!xkb->map) xkb->map = calloc(1, sizeof(XkbClientMapRec));
    XkbClientMapPtr map = xkb->map;
    if (!map) return BadAlloc;
    if ((which & XkbKeyTypesMask) && nTypes > 0) {
        unsigned int cap = map->size_types;
        if (nTypes > cap) {
            if (nTypes > 0xff) return BadAlloc;
            XkbKeyTypeRec *np = calloc(nTypes, sizeof *np);
            if (!np) return BadAlloc;
            if (map->types)
                for (unsigned int i = 0; i < cap; i++)
                    np[i] = map->types[i];
            XkbKeyTypeRec *old = map->types;
            _Set(map->types, map->size_types, np, (unsigned char)nTypes);
            free(old);
        }
    }
    if (which & XkbKeySymsMask) {
        if (!map->key_sym_map) {
            XkbSymMapRec *ks = calloc(MW_XKB_NKEYS, sizeof *ks);
            if (!ks) return BadAlloc;
            map->key_sym_map = ks;
        }
        if (!map->syms) {
            KeySym *sy = calloc(MW_XKB_NKEYS, sizeof *sy);
            if (!sy) return BadAlloc;
            _Set(map->syms, map->size_syms, sy, (unsigned short)MW_XKB_NKEYS);
            map->num_syms = 1;               /* syms[0] is NoSymbol */
        }
    }
    if ((which & XkbModifierMapMask) &&
        !XKB_KEYS_ARRAY(map->modmap, 1))
        return BadAlloc;
    return Success;
 }

Status XkbAllocServerMap(XkbDescPtr xkb, unsigned int which, unsigned int nActions)
{ 
    if (!xkb) return BadAlloc;
    if (!xkb->server) xkb->server = calloc(1, sizeof(XkbServerMapRec));
    XkbServerMapPtr s = xkb->server;
    if (!s) return BadAlloc;
    if (which & XkbKeyActionsMask) {
        unsigned int want = nActions ? nActions + 1 : 1;   /* acts[0] is NoAction */
        if (want > s->size_acts) {
            unsigned int nsz = s->size_acts ? s->size_acts * 2 : 64;
            while (nsz < want) nsz *= 2;
            if (nsz > 0xffffu) return BadAlloc;
            XkbAction *na = calloc(nsz, sizeof *na);
            if (!na) return BadAlloc;
            if (s->acts && s->num_acts > 0)
                for (int i = 0; i < s->num_acts; i++)
                    na[i] = s->acts[i];
            free(s->acts);
            _Set(s->acts, s->size_acts, na, (unsigned short)nsz);
        }
        if (s->num_acts == 0) s->num_acts = 1;
        if (!s->key_acts) {
            unsigned short *__counted_by(MW_XKB_NKEYS) ka =
                calloc(MW_XKB_NKEYS, sizeof *ka);
            if (!ka) return BadAlloc;
            s->key_acts = ka;
        }
    }
    if (which & XkbKeyBehaviorsMask) {
        if (!s->behaviors) {
            XkbBehavior *__counted_by(MW_XKB_NKEYS) ba =
                calloc(MW_XKB_NKEYS, sizeof *ba);
            if (!ba) return BadAlloc;
            s->behaviors = ba;
        }
    }
    if (which & XkbExplicitComponentsMask) {
        if (!s->explicit) {
            unsigned char *__counted_by(MW_XKB_NKEYS) ex =
                calloc(MW_XKB_NKEYS, sizeof *ex);
            if (!ex) return BadAlloc;
            s->explicit = ex;
        }
    }
    if (which & XkbVirtualModMapMask) {
        if (!s->vmodmap) {
            unsigned short *__counted_by(MW_XKB_NKEYS) vm =
                calloc(MW_XKB_NKEYS, sizeof *vm);
            if (!vm) return BadAlloc;
            s->vmodmap = vm;
        }
    }
    return Success;
 }

Status XkbAllocCompatMap(XkbDescPtr xkb, unsigned int which, unsigned int nInterpret)
{ 
    if (!xkb) return BadAlloc;
    if (!xkb->compat) xkb->compat = calloc(1, sizeof(XkbCompatMapRec));
    XkbCompatMapPtr c = xkb->compat;
    if (!c) return BadAlloc;
    if ((which & XkbSymInterpMask) && nInterpret > 0) {
        unsigned int cap = c->size_si;
        if (!xkb_grow_sym_interp(&c->sym_interpret, &cap, nInterpret))
            return BadAlloc;
        c->size_si = (unsigned short)cap;
    }
    return Success;
 }

Status XkbAllocIndicatorMaps(XkbDescPtr xkb)
{ 
    if (!xkb) return BadAlloc;
    if (!xkb->indicators) xkb->indicators = calloc(1, sizeof(XkbIndicatorRec));
    return xkb->indicators ? Success : BadAlloc;
 }

Status XkbAllocControls(XkbDescPtr xkb, unsigned int which)
{ 
    (void)which;
    if (!xkb) return BadAlloc;
    if (!xkb->ctrls) xkb->ctrls = calloc(1, sizeof(XkbControlsRec));
    return xkb->ctrls ? Success : BadAlloc;
 }

Status XkbAllocNames(XkbDescPtr xkb, unsigned int which, int nTotalRG,
                     int nTotalAliases)
{ 
    if (!xkb) return BadAlloc;
    if (!xkb->names) xkb->names = calloc(1, sizeof(XkbNamesRec));
    XkbNamesPtr n = xkb->names;
    if (!n) return BadAlloc;
    if ((which & XkbKeyNamesMask) &&
        !XKB_KEYS_ARRAY(n->keys, sizeof(XkbKeyNameRec)))
        return BadAlloc;
    if ((which & XkbKeyAliasesMask) && nTotalAliases > 0 &&
        nTotalAliases > n->num_key_aliases) {
        if (nTotalAliases > 255) return BadAlloc;
        XkbKeyAliasPtr a = realloc(n->key_aliases,
                                   (size_t)nTotalAliases * sizeof *a);
        if (!a) return BadAlloc;
        memset((unsigned char *)a + (size_t)n->num_key_aliases * sizeof *a, 0,
               (size_t)(nTotalAliases - n->num_key_aliases) * sizeof *a);
        n->key_aliases = a;
        n->num_key_aliases = (unsigned char)nTotalAliases;
    }
    if ((which & XkbRGNamesMask) && nTotalRG > 0 && nTotalRG > n->num_rg) {
        if (nTotalRG > 32) return BadAlloc;
        Atom *rg = realloc(n->radio_groups, (size_t)nTotalRG * sizeof *rg);
        if (!rg) return BadAlloc;
        memset((unsigned char *)rg + (size_t)n->num_rg * sizeof *rg, 0,
               (size_t)(nTotalRG - n->num_rg) * sizeof *rg);
        n->radio_groups = rg;
        n->num_rg = (unsigned char)nTotalRG;
    }
    return Success;
 }

Status XkbAllocGeometry(XkbDescPtr xkb, XkbGeometrySizesPtr sizes)
{ 
    (void)sizes;
    if (!xkb) return BadAlloc;
    if (!xkb->geom) xkb->geom = calloc(1, sizeof(XkbGeometryRec));
    return xkb->geom ? Success : BadAlloc;
 }

XkbColorPtr _Nullable     XkbAddGeomColor(XkbGeometryPtr geom, _Xconst char *spec, unsigned int pixel)
{
    if (!geom || !spec) return NULL;
    const char *__null_terminated spec_t = mw_xlib_cstr_const(spec);
    for (int i = 0; i < geom->num_colors; i++) {
        if (geom->colors && geom->colors[i].spec &&
            strcmp(mw_xlib_cstr(geom->colors[i].spec), spec_t) == 0)
            return &geom->colors[i];
    }
    if (geom->num_colors >= geom->sz_colors) {
        unsigned short nsz = (unsigned short)(geom->sz_colors ? geom->sz_colors * 2 : 8);
        XkbColorPtr nc = calloc(nsz, sizeof *nc);
        if (!nc) return NULL;
        if (geom->colors && geom->num_colors > 0)
            for (int i = 0; i < geom->num_colors; i++)
                nc[i] = geom->colors[i];
        free(geom->colors);
        _Set(geom->colors, geom->sz_colors, nc, nsz);
    }
    if (!geom->colors) return NULL;
    XkbColorPtr c = &geom->colors[geom->num_colors];
    c->pixel = pixel;
    char *__null_terminated _Nullable dup = mw_strdup(spec_t);
    if (!dup) return NULL;
    c->spec = mw_abi_str(dup);
    geom->num_colors++;
    return c;
 }
XkbDoodadPtr _Nullable    XkbAddGeomDoodad(XkbGeometryPtr geom, XkbSectionPtr section, Atom name)
{  (void)geom; (void)section; (void)name; return NULL;  }
XkbKeyPtr _Nullable       XkbAddGeomKey(XkbRowPtr row)
{  (void)row; return NULL;  }
XkbOutlinePtr _Nullable   XkbAddGeomOutline(XkbShapePtr shape, int sz_points)
{  (void)shape; (void)sz_points; return NULL;  }
XkbOverlayPtr _Nullable   XkbAddGeomOverlay(XkbSectionPtr section, Atom name, int sz_rows)
{  (void)section; (void)name; (void)sz_rows; return NULL;  }
XkbOverlayRowPtr _Nullable XkbAddGeomOverlayRow(XkbOverlayPtr overlay, int row_under, int sz_keys)
{  (void)overlay; (void)row_under; (void)sz_keys; return NULL;  }
XkbPropertyPtr _Nullable  XkbAddGeomProperty(XkbGeometryPtr geom, _Xconst char *name, _Xconst char *value)
{
    if (!geom || !name || !value) return NULL;
    const char *__null_terminated name_t = mw_xlib_cstr_const(name);
    const char *__null_terminated value_t = mw_xlib_cstr_const(value);
    for (int i = 0; i < geom->num_properties; i++) {
        if (geom->properties && geom->properties[i].name &&
            strcmp(mw_xlib_cstr(geom->properties[i].name), name_t) == 0) {
            char *__null_terminated _Nullable nv = mw_strdup(value_t);
            if (!nv) return NULL;
            free(geom->properties[i].value);
            geom->properties[i].value = mw_abi_str(nv);
            return &geom->properties[i];
        }
    }
    if (geom->num_properties >= geom->sz_properties) {
        unsigned short nsz = (unsigned short)(geom->sz_properties ? geom->sz_properties * 2 : 8);
        XkbPropertyPtr np = calloc(nsz, sizeof *np);
        if (!np) return NULL;
        if (geom->properties && geom->num_properties > 0)
            for (int i = 0; i < geom->num_properties; i++)
                np[i] = geom->properties[i];
        free(geom->properties);
        _Set(geom->properties, geom->sz_properties, np, nsz);
    }
    if (!geom->properties) return NULL;
    XkbPropertyPtr pr = &geom->properties[geom->num_properties];
    char *__null_terminated _Nullable dn = mw_strdup(name_t);
    char *__null_terminated _Nullable dv = mw_strdup(value_t);
    if (!dn || !dv) {
        free(dn); free(dv);
        pr->name = NULL; pr->value = NULL;
        return NULL;
    }
    pr->name = mw_abi_str(dn);
    pr->value = mw_abi_str(dv);
    geom->num_properties++;
    return pr;
 }
XkbRowPtr _Nullable       XkbAddGeomRow(XkbSectionPtr section, int sz_keys)
{  (void)section; (void)sz_keys; return NULL;  }
XkbSectionPtr _Nullable   XkbAddGeomSection(XkbGeometryPtr geom, Atom name, int sz_rows,
                                  int sz_doodads, int sz_overlays)
{  (void)geom; (void)name; (void)sz_rows; (void)sz_doodads; (void)sz_overlays; return NULL;  }
XkbShapePtr _Nullable     XkbAddGeomShape(XkbGeometryPtr geom, Atom name, int sz_outlines)
{  (void)geom; (void)name; (void)sz_outlines; return NULL;  }

Status XkbGetNamedGeometry(Display *dpy, XkbDescPtr xkb, Atom name)
{ 
    /* No geometry descriptions are served; the shim's keymap is xkbcommon's,
     * which has none. */
    (void)dpy; (void)xkb; (void)name;
    return BadName;
 }

/* ----------------------------------------------------- map / names I/O */

/* Build a valid client/server/names description from the compositor's
 * xkbcommon keymap.  There is no XKB wire protocol, so a client that asks for
 * the map (GDK's keyboard handling is the demanding one) would otherwise get a
 * descriptor whose map/server/names are NULL and crash dereferencing them.
 * The keysyms are real: they come from the same keymap XkbKeycodeToKeysym()
 * reads.  Modifier maps (server->vmods, names->vmods) are left zeroed, which
 * the core modifier state does not depend on. */
static Status xkb_build_map(Display *dpy, XkbDescPtr xkb, unsigned int deviceSpec)
{ 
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
    if (xkb->map) XkbFreeKeyboard(xkb, XkbClientMapMask, False);
    XkbClientMapRec *__single map = calloc(1, sizeof *map);
    if (!map) return BadAlloc;
    xkb->map = map;
    int nkeys = 256;
    XkbSymMapRec *__bidi_indexable ksm = calloc((size_t)nkeys, sizeof *ksm);
    unsigned char *__bidi_indexable modmap = calloc((size_t)nkeys, 1);
    XkbKeyTypeRec *__bidi_indexable types = calloc(2, sizeof *types);
    if (!ksm || !modmap || !types) { free(ksm); free(modmap); free(types); return BadAlloc; }
    map->key_sym_map = ksm;
    map->modmap = modmap;
    _Set(map->types, map->size_types, types, 2);
    map->num_types = 2;
    /* Consumers (e.g. GDK) derive the shift level from the key type's
     * modifier->level map, not directly from the core ShiftMask.  With no map
     * Shift never reached level 1.  Type 0 is one-level; type 1 is two-level
     * with Shift selecting level 1. */
    types[0].num_levels = 1;
    types[0].map_count = 1;
    XkbKTMapEntryRec *__bidi_indexable map0 = calloc(1, sizeof *map0);
    if (!map0) return BadAlloc;
    types[0].map = map0;
    map0[0].active = True;
    map0[0].level = 0;
    map0[0].mods.mask = 0;

    types[1].num_levels = 2;
    types[1].mods.mask = ShiftMask;
    types[1].mods.real_mods = ShiftMask;
    types[1].map_count = 2;
    XkbKTMapEntryRec *__bidi_indexable map1 = calloc(2, sizeof *map1);
    if (!map1) return BadAlloc;
    types[1].map = map1;
    map1[0].active = True;
    map1[0].level = 0;
    map1[0].mods.mask = 0;
    map1[1].active = True;
    map1[1].level = 1;
    map1[1].mods.mask = ShiftMask;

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
    KeySym *__bidi_indexable syms = calloc(nsyms, sizeof *syms);
    if (!syms) return BadAlloc;
    _Set(map->syms, map->size_syms, syms, (unsigned short)nsyms);
    map->num_syms = (unsigned short)nsyms;

    size_t off = 0;
    for (int k = min; k <= max; k++) {
        if (k < 0 || k >= nkeys) continue;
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

        ksm[k].width = (unsigned char)width;
        /* Low 4 bits = number of groups; bits 4-5 = out-of-range group (0=wrap). */
        ksm[k].group_info = (unsigned char)(ng & 0x0f);
        ksm[k].offset = (unsigned short)off;
        for (int g = 0; g < XkbNumKbdGroups; g++)
            ksm[k].kt_index[g] = (width >= 2) ? 1 : 0;

        if (km) {
            for (int g = 0; g < ng; g++) {
                for (int l = 0; l < width; l++) {
                    size_t idx = off + (size_t)g * width + l;
                    if (idx >= nsyms) break;
                    syms[idx] = xkb_first_keysym(km, (xkb_keycode_t)k,
                                                 (xkb_layout_index_t)g,
                                                 (xkb_level_index_t)l);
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
 }

XkbDescPtr _Nullable XkbGetMap(Display *dpy, unsigned int which, unsigned int deviceSpec)
{ 
    (void)which;
    XkbDescPtr xkb = XkbAllocKeyboard();
    if (!xkb) return NULL;
    if (xkb_build_map(dpy, xkb, deviceSpec) != Success) {
        XkbFreeKeyboard(xkb, XkbAllComponentsMask, True);
        return NULL;
    }
    return xkb;
 }

Status XkbGetUpdatedMap(Display *dpy, unsigned int which, XkbDescPtr desc)
{ 
    (void)which;
    if (!desc) return BadAlloc;
    if (desc->map && desc->server && desc->names) return Success;
    return xkb_build_map(dpy, desc, desc->device_spec);
 }

Status XkbGetNames(Display *dpy, unsigned int which, XkbDescPtr desc)
{ 
    (void)dpy;
    if (!desc) return BadAlloc;
    /* Callers index names->keys[kc] after a successful KeyNames fetch. */
    return XkbAllocNames(desc, which & XkbKeyNamesMask, 0, 0);
 }

Status XkbGetCompatMap(Display *dpy, unsigned int which, XkbDescPtr xkb)
{ 
    (void)dpy; (void)which;
    if (!xkb) return BadAlloc;
    return XkbAllocCompatMap(xkb, 0, 0);
 }

Status XkbGetGeometry(Display *dpy, XkbDescPtr xkb)
{ 
    (void)dpy;
    if (!xkb) return BadAlloc;
    return XkbAllocGeometry(xkb, NULL);
 }

Status XkbGetIndicatorMap(Display *dpy, unsigned long which, XkbDescPtr desc)
{ 
    (void)dpy; (void)which;
    if (!desc) return BadAlloc;
    return XkbAllocIndicatorMaps(desc);
 }

Bool XkbSetMap(Display *dpy, unsigned int which, XkbDescPtr desc)
{  (void)dpy; (void)which; (void)desc; return False;  }

Bool XkbSetNames(Display *dpy, unsigned int which, unsigned int firstType,
                 unsigned int nTypes, XkbDescPtr desc)
{  (void)dpy; (void)which; (void)firstType; (void)nTypes; (void)desc; return False;  }

Bool XkbSetCompatMap(Display *dpy, unsigned int which, XkbDescPtr xkb,
                     Bool updateActions)
{  (void)dpy; (void)which; (void)xkb; (void)updateActions; return False;  }

Status XkbSetGeometry(Display *dpy, unsigned deviceSpec, XkbGeometryPtr geom)
{  (void)dpy; (void)deviceSpec; (void)geom; return BadAlloc;  }

Bool XkbSetIndicatorMap(Display *dpy, unsigned long which, XkbDescPtr desc)
{  (void)dpy; (void)which; (void)desc; return False;  }

KeySym *_Nullable XkbResizeKeySyms(XkbDescPtr desc, int forKey, int symsNeeded)
{
    if (!desc || !desc->map || forKey < desc->min_key_code ||
        forKey > desc->max_key_code || forKey < 0 || forKey >= MW_XKB_NKEYS ||
        symsNeeded < 0)
        return NULL;
    if (!desc->map->key_sym_map) return NULL;
    int need = desc->map->num_syms + symsNeeded;
    if (need > desc->map->size_syms) {
        int nsz = desc->map->size_syms ? desc->map->size_syms * 2 : 64;
        while (nsz < need) nsz *= 2;
        KeySym *ns = calloc((size_t)nsz, sizeof *ns);
        if (!ns) return NULL;
        if (desc->map->syms && desc->map->num_syms > 0)
            for (int i = 0; i < desc->map->num_syms; i++)
                ns[i] = desc->map->syms[i];
        free(desc->map->syms);
        _Set(desc->map->syms, desc->map->size_syms, ns, (unsigned short)nsz);
    }
    if (!desc->map->syms) return NULL;
    int off = desc->map->num_syms;
    desc->map->key_sym_map[forKey].offset = (unsigned short)off;
    desc->map->num_syms += symsNeeded;
    return &desc->map->syms[off];
 }

XkbAction *_Nullable XkbResizeKeyActions(XkbDescPtr desc, int forKey, int actsNeeded)
{
    if (!desc || !desc->server || forKey < desc->min_key_code ||
        forKey > desc->max_key_code || forKey < 0 || forKey >= MW_XKB_NKEYS ||
        actsNeeded < 0)
        return NULL;
    if (!desc->server->key_acts) return NULL;
    int need = desc->server->num_acts + actsNeeded;
    if (need > desc->server->size_acts) {
        int nsz = desc->server->size_acts ? desc->server->size_acts * 2 : 64;
        while (nsz < need) nsz *= 2;
        XkbAction *na = calloc((size_t)nsz, sizeof *na);
        if (!na) return NULL;
        if (desc->server->acts && desc->server->num_acts > 0)
            for (int i = 0; i < desc->server->num_acts; i++)
                na[i] = desc->server->acts[i];
        free(desc->server->acts);
        _Set(desc->server->acts, desc->server->size_acts, na, (unsigned short)nsz);
    }
    if (!desc->server->acts) return NULL;
    int off = desc->server->num_acts;
    desc->server->key_acts[forKey] = (unsigned short)off;
    desc->server->num_acts += actsNeeded;
    return &desc->server->acts[off];
 }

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
{ 
    (void)deviceSpec;
    if (!rtrn) return BadValue;
    memset(rtrn, 0, sizeof *rtrn);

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
 }

Status XkbGetControls(Display *dpy, unsigned long which, XkbDescPtr desc)
{ 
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
    desc->ctrls->repeat_delay    = (dp && dp->repeat.report_delay > 0) ? (unsigned short)dp->repeat.report_delay : 600;
    desc->ctrls->repeat_interval = (dp && dp->repeat.report_rate > 0) ? (unsigned short)(1000 / dp->repeat.report_rate) : 40;
    unsigned ng = (dp && dp->xkb_keymap) ? xkb_keymap_num_layouts(dp->xkb_keymap) : 1;
    desc->ctrls->num_groups      = (unsigned char)(ng > 0 ? ng : 1);
    return Success;
 }

Bool XkbSelectEvents(Display *dpy, unsigned int deviceSpec,
                     unsigned int affect, unsigned int values)
{ 
    (void)dpy; (void)deviceSpec; (void)affect; (void)values;
    /* Accepted.  XKB notifications are not synthesised; core key events carry
     * the modifier state. */
    return True;
 }

Bool XkbSelectEventDetails(Display *dpy, unsigned int deviceSpec,
                           unsigned int eventType, unsigned long affect,
                           unsigned long details)
{ 
    (void)dpy; (void)deviceSpec; (void)eventType; (void)affect; (void)details;
    return True;
 }

Bool XkbSetDetectableAutoRepeat(Display *dpy, Bool detectable,
                                Bool *supported_rtrn)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (supported_rtrn) *supported_rtrn = True;
    if (dp) dp->detectable_autorepeat = detectable != 0;
    /* Real libX11 returns the new detectable-autorepeat state. */
    return detectable ? True : False;
 }

void XkbFreeKeyboard(XkbDescPtr xkb, unsigned int which, Bool freeDesc)
{ 
    if (!xkb) return;
    if (freeDesc) which = XkbAllComponentsMask;
    if ((which & XkbClientMapMask) && xkb->map) {
        if (xkb->map->types && xkb->map->num_types > 0) {
            int ntypes = xkb->map->num_types;
            if (ntypes > (int)xkb->map->size_types)
                ntypes = (int)xkb->map->size_types;
            for (int i = 0; i < ntypes; i++) {
                XkbKeyTypeRec *kt = &xkb->map->types[i];
                free(kt->map);
                free(kt->preserve);
            }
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
 }

/* ------------------------------------------------ keymap control / queries
 *
 * The broader slice of XKB that libmatekbd (through libxklavier) uses.  Getters
 * answer from the real keymap; requests that would change server state are
 * accepted and not carried, matching the rest of the XKB surface. */

XkbDescPtr _Nullable XkbGetKeyboard(Display *dpy, unsigned int which, unsigned int deviceSpec)
{ 
    if (!dpy) return NULL;
    /* Real Xwayland rejects components outside the client map/controls
     * subset on XkbGetKeyboard (XPython/controls-only paths use GetMap). */
    if (which & (XkbControlsMask | XkbNamesMask | XkbGeometryMask))
        return NULL;
    return XkbGetMap(dpy, which, deviceSpec);
 }

unsigned int XkbKeysymToModifiers(Display *dpy, KeySym ks)
{ 
    if (!dpy || ks == NoSymbol) return 0;
    XModifierKeymap *mm = XGetModifierMapping(dpy);
    if (!mm) return 0;
    if (!mm->modifiermap || mm->max_keypermod <= 0) {
        XFreeModifiermap(mm);
        return 0;
    }
    unsigned int mask = 0;
    KeyCode want_kc = XKeysymToKeycode(dpy, ks);
    unsigned char *__bidi_indexable mods =
        mw_xlib_bytes_mut(mm->modifiermap,
                          (size_t)8 * (size_t)mm->max_keypermod);
    for (int m = 0; m < 8; m++) {
        for (int j = 0; j < mm->max_keypermod; j++) {
            KeyCode kc = (KeyCode)mods[(size_t)m * (size_t)mm->max_keypermod + (size_t)j];
            if (!kc) continue;
            if ((want_kc && kc == want_kc) ||
                XkbKeycodeToKeysym(dpy, kc, 0, 0) == ks) {
                mask |= (1u << m);
                break;
            }
        }
    }
    XFreeModifiermap(mm);
    return mask;
 }

Bool XkbTranslateKeyCode(XkbDescPtr xkb, KeyCode keycode, unsigned int modifiers,
                         unsigned int *modifiers_return, KeySym *keysym_return)
{ 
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
    /* The Safe C XKBstr overlay bounds key_sym_map to the 256-entry core
     * range and syms by size_syms; XkbKeycodeInRange keeps keycode <= 255. */
    KeySym ks = NoSymbol;
    if (xkb->map && xkb->map->key_sym_map && xkb->map->syms &&
        xkb->map->size_syms > 0) {
        const XkbSymMapRec *ksm = &xkb->map->key_sym_map[keycode];
        int ng = XkbNumGroups(ksm->group_info);
        if (ng >= 1) {
            int width = ksm->width;
            if (width < 1) width = 1;
            int group = XkbGroupForCoreState(modifiers);
            if (group >= ng) group %= ng;
            int level = (modifiers & ShiftMask) ? 1 : 0;   /* core shift -> level 1 */
            if (level >= width) level = 0;
            size_t idx = (size_t)ksm->offset +
                         (size_t)(width * group) + (size_t)level;
            ks = (KeySym)xkb->map->syms[idx];
        }
    }
    if (keysym_return) *keysym_return = ks;
    return ks != NoSymbol;
 }

Status XkbGetIndicatorState(Display *dpy, unsigned int deviceSpec,
                            unsigned int *pStateRtrn)
{ 
    (void)deviceSpec;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (pStateRtrn) *pStateRtrn = dp ? dp->xkb_indicator_state : 0;
    return Success;
 }

Bool XkbLockGroup(Display *dpy, unsigned int deviceSpec, unsigned int group)
{  (void)dpy; (void)deviceSpec; (void)group; return True;  }

Bool XkbLatchGroup(Display *dpy, unsigned int deviceSpec, unsigned int group)
{  (void)dpy; (void)deviceSpec; (void)group; return True;  }

Bool XkbLockModifiers(Display *dpy, unsigned int deviceSpec,
                      unsigned int affect, unsigned int values)
{  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }

Bool XkbLatchModifiers(Display *dpy, unsigned int deviceSpec,
                       unsigned int affect, unsigned int values)
{  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }

Bool XkbSetControls(Display *dpy, unsigned long which, XkbDescPtr desc)
{  (void)dpy; (void)which; (void)desc; return True;  }

Bool XkbChangeEnabledControls(Display *dpy, unsigned int deviceSpec,
                              unsigned int affect, unsigned int values)
{  (void)dpy; (void)deviceSpec; (void)affect; (void)values; return True;  }

/* ------------------------------------------- remaining XKB ABI entry points */

char XkbToControl(char c)
{ 
    if ((c >= '@' && c <= '_') || (c >= 'a' && c <= 'z'))
        return (char)(c & 0x1f);
    if (c == '?') return 0x7f;
    return c;
 }

MW_EXPORT Bool XkbTranslateKey(Display *dpy, KeyCode key, unsigned int mods,
                               unsigned int *mods_rtrn, KeySym *keysym_rtrn)
{ 
    return XkbLookupKeySym(dpy, key, mods, mods_rtrn, keysym_rtrn) != 0;
 }

int XkbTranslateKeySym(Display *dpy, KeySym *sym_return, unsigned int modifiers,
                       char *__sized_by_or_null(nbytes) buffer, int nbytes,
                       int *extra_rtrn)
{ 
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
        buffer[0] = (char)ch;
        if (nbytes > 1) buffer[1] = '\0';
        return 1;
    }
    if (extra_rtrn) *extra_rtrn = 1;
    return 0;
 }

Bool XkbIgnoreExtension(Bool ignore) {  (void)ignore; return True;  }

Bool XkbGetDetectableAutoRepeat(Display *dpy, Bool *supported)
{ 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (supported) *supported = True;
    return dp && dp->detectable_autorepeat ? True : False;
 }

Bool XkbGetAutoRepeatRate(Display *dpy, unsigned int deviceSpec,
                          unsigned int *delayRtrn, unsigned int *intervalRtrn)
{ 
    (void)deviceSpec;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (!dp) return False;
    /* wl_keyboard.repeat_info, as XkbGetControls reports it. */
    if (delayRtrn) *delayRtrn = dp->repeat.report_delay > 0 ? (unsigned)dp->repeat.report_delay : 600;
    if (intervalRtrn) *intervalRtrn = dp->repeat.report_rate > 0 ? 1000u / (unsigned)dp->repeat.report_rate : 40;
    return True;
 }

/* Key repeat is generated in this process (keyboard.c), so the new values
 * take effect for this client only, until the compositor sends new ones. */
Bool XkbSetAutoRepeatRate(Display *dpy, unsigned int deviceSpec,
                          unsigned int delay, unsigned int interval)
{ 
    (void)deviceSpec;
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(dpy ? MWD(dpy) : NULL));
    if (!dp || interval == 0) return False;
    int rate = (int)(1000u / interval);
    if (rate < 1) rate = 1;
    dp->repeat.delay = (int)delay;
    dp->repeat.rate = rate;
    dp->repeat.report_delay = (int)delay;
    dp->repeat.report_rate = rate;
    return True;
 }

Status XkbRefreshKeyboardMapping(XkbMapNotifyEvent *event)
{  (void)event; return Success;  }

unsigned int XkbXlibControlsImplemented(void) {  return 31;  }
unsigned int XkbGetXlibControls(Display *dpy) {  (void)dpy; return 18;  }
unsigned int XkbSetXlibControls(Display *dpy, unsigned int affect,
                                unsigned int values)
{  (void)dpy; (void)affect; (void)values; return 18;  }

Bool XkbGetAutoResetControls(Display *dpy, unsigned int *auto_ctrls,
                             unsigned int *auto_ctrl_values)
{ 
    (void)dpy;
    if (auto_ctrls) *auto_ctrls = 0;
    if (auto_ctrl_values) *auto_ctrl_values = 0;
    return False;
 }

Bool XkbSetAutoResetControls(Display *dpy, unsigned int changes,
                             unsigned int *auto_ctrls,
                             unsigned int *auto_values)
{ 
    (void)dpy; (void)changes;
    if (auto_ctrls) *auto_ctrls = 0;
    if (auto_values) *auto_values = 0;
    return True;
 }

Bool XkbGetPerClientControls(Display *dpy, unsigned int *ctrls)
{  (void)dpy; if (ctrls) *ctrls = 0; return True;  }

Bool XkbSetPerClientControls(Display *dpy, unsigned int change,
                             unsigned int *values)
{
    (void)dpy; (void)change;
    if (values) *values = 4;
    return False;
 }

Bool XkbSetIgnoreLockMods(Display *dpy, unsigned int deviceSpec,
                          unsigned int affectReal, unsigned int realValues,
                          unsigned int affectVirtual, unsigned int virtualValues)
{ 
    (void)dpy; (void)deviceSpec; (void)affectReal; (void)realValues;
    (void)affectVirtual; (void)virtualValues;
    return False;
 }

Bool XkbSetServerInternalMods(Display *dpy, unsigned int deviceSpec,
                              unsigned int affectReal, unsigned int realValues,
                              unsigned int affectVirtual,
                              unsigned int virtualValues)
{ 
    (void)dpy; (void)deviceSpec; (void)affectReal; (void)realValues;
    (void)affectVirtual; (void)virtualValues;
    return False;
 }

Bool XkbSetDebuggingFlags(Display *dpy, unsigned int mask, unsigned int flags,
                          char *msg, unsigned int ctrls_mask,
                          unsigned int ctrls, unsigned int *rtrn_flags,
                          unsigned int *rtrn_ctrls)
{ 
    (void)dpy; (void)mask; (void)flags; (void)msg; (void)ctrls_mask; (void)ctrls;
    if (rtrn_flags) *rtrn_flags = 0;
    if (rtrn_ctrls) *rtrn_ctrls = 0;
    return True;
 }

void XkbSetAtomFuncs(XkbInternAtomFunc getAtom, XkbGetAtomNameFunc getName)
{  (void)getAtom; (void)getName;  }

/* Map / names / compat / controls / device query & mutation stubs */

Status XkbGetKeyTypes(Display *dpy, unsigned int first, unsigned int num,
                      XkbDescPtr xkb)
{  (void)dpy; (void)first; (void)num; (void)xkb; return BadAlloc;  }

Status XkbGetKeySyms(Display *dpy, unsigned int first, unsigned int num,
                     XkbDescPtr xkb)
{  (void)dpy; (void)first; (void)num; (void)xkb; return BadAlloc;  }

Status XkbGetKeyActions(Display *dpy, unsigned int first, unsigned int num,
                        XkbDescPtr xkb)
{  (void)dpy; (void)first; (void)num; (void)xkb; return BadAlloc;  }

Status XkbGetKeyBehaviors(Display *dpy, unsigned int firstKey,
                          unsigned int nKeys, XkbDescPtr desc)
{  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadAlloc;  }

Status XkbGetVirtualMods(Display *dpy, unsigned int which, XkbDescPtr desc)
{  (void)dpy; (void)which; (void)desc; return BadAlloc;  }

Status XkbGetKeyExplicitComponents(Display *dpy, unsigned int firstKey,
                                   unsigned int nKeys, XkbDescPtr desc)
{  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadAlloc;  }

Status XkbGetKeyModifierMap(Display *dpy, unsigned int firstKey,
                            unsigned int nKeys, XkbDescPtr desc)
{  (void)dpy; (void)firstKey; (void)nKeys; (void)desc; return BadAlloc;  }

Status XkbGetKeyVirtualModMap(Display *dpy, unsigned int first,
                              unsigned int num, XkbDescPtr xkb)
{  (void)dpy; (void)first; (void)num; (void)xkb; return BadAlloc;  }

Status XkbGetMapChanges(Display *dpy, XkbDescPtr xkb, XkbMapChangesPtr changes)
{  (void)dpy; (void)xkb; (void)changes; return BadAlloc;  }

Bool XkbChangeMap(Display *dpy, XkbDescPtr desc, XkbMapChangesPtr changes)
{  (void)dpy; (void)desc; (void)changes; return False;  }

Bool XkbChangeNames(Display *dpy, XkbDescPtr xkb, XkbNameChangesPtr changes)
{  (void)dpy; (void)xkb; (void)changes; return False;  }

Status XkbChangeKeycodeRange(XkbDescPtr xkb, int minKC, int maxKC,
                             XkbChangesPtr changes)
{  (void)xkb; (void)minKC; (void)maxKC; (void)changes; return BadImplementation;  }

Status XkbChangeTypesOfKey(XkbDescPtr xkb, int key, int num_groups,
                           unsigned int groups, int *newTypes,
                           XkbMapChangesPtr pChanges)
{ 
    (void)xkb; (void)key; (void)num_groups; (void)groups;
    (void)newTypes; (void)pChanges;
    return BadImplementation;
 }

XkbKeyTypePtr _Nullable XkbAddKeyType(XkbDescPtr xkb, Atom name, int map_count,
                            Bool want_preserve, int num_lvls)
{ 
    (void)xkb; (void)name; (void)map_count;
    (void)want_preserve; (void)num_lvls;
    return NULL;
 }

Status XkbInitCanonicalKeyTypes(XkbDescPtr xkb, unsigned int which,
                                int keypadVMod)
{
    (void)keypadVMod;
    if (!xkb) return BadMatch;
    if (!xkb->map || !xkb->map->types || xkb->map->size_types < XkbNumRequiredTypes) {
        Status st = XkbAllocClientMap(xkb, XkbKeyTypesMask, XkbNumRequiredTypes);
        if (st != Success) return st;
    }
    if (!xkb->map || !xkb->map->types) return BadAlloc;
    if (which & XkbOneLevelMask) {
        xkb->map->types[XkbOneLevelIndex].num_levels = 1;
        xkb->map->types[XkbOneLevelIndex].mods.mask = 0;
    }
    if (which & XkbTwoLevelMask) {
        xkb->map->types[XkbTwoLevelIndex].num_levels = 2;
        xkb->map->types[XkbTwoLevelIndex].mods.mask = ShiftMask;
    }
    if (which & XkbAlphabeticMask) {
        xkb->map->types[XkbAlphabeticIndex].num_levels = 2;
        xkb->map->types[XkbAlphabeticIndex].mods.mask = ShiftMask | LockMask;
    }
    if (which & XkbKeypadMask) {
        xkb->map->types[XkbKeypadIndex].num_levels = 2;
        xkb->map->types[XkbKeypadIndex].mods.mask = ShiftMask;
    }
    if (xkb->map->num_types < XkbNumRequiredTypes)
        xkb->map->num_types = XkbNumRequiredTypes;
    return Success;
 }

Status XkbResizeKeyType(XkbDescPtr xkb, int type_ndx, int map_count,
                        Bool want_preserve, int new_num_lvls)
{ 
    (void)xkb; (void)type_ndx; (void)map_count;
    (void)want_preserve; (void)new_num_lvls;
    return BadImplementation;
 }

Status XkbCopyKeyType(XkbKeyTypePtr from, XkbKeyTypePtr into)
{  (void)from; (void)into; return BadImplementation;  }

Status XkbCopyKeyTypes(XkbKeyTypePtr from, XkbKeyTypePtr into, int num_types)
{  (void)from; (void)into; (void)num_types; return BadImplementation;  }

Bool XkbComputeEffectiveMap(XkbDescPtr xkb, XkbKeyTypePtr type,
                            unsigned char *map_rtrn)
{  (void)xkb; (void)type; (void)map_rtrn; return False;  }

int XkbKeyTypesForCoreSymbols(XkbDescPtr xkb, int map_width, KeySym *core_syms,
                              unsigned int protected, int *types_inout,
                              KeySym *xkb_syms_rtrn)
{ 
    (void)xkb; (void)map_width; (void)core_syms;
    (void)protected; (void)types_inout; (void)xkb_syms_rtrn;
    return 0;
 }

Bool XkbApplyCompatMapToKey(XkbDescPtr xkb, KeyCode key, XkbChangesPtr changes)
{  (void)xkb; (void)key; (void)changes; return False;  }

Bool XkbApplyVirtualModChanges(XkbDescPtr xkb, unsigned int changed,
                               XkbChangesPtr changes)
{  (void)xkb; (void)changed; (void)changes; return False;  }

Bool XkbUpdateActionVirtualMods(XkbDescPtr xkb, XkbAction *act,
                                unsigned int changed)
{  (void)xkb; (void)act; (void)changed; return False;  }

void XkbUpdateKeyTypeVirtualMods(XkbDescPtr xkb, XkbKeyTypePtr type,
                                 unsigned int changed, XkbChangesPtr changes)
{  (void)xkb; (void)type; (void)changed; (void)changes;  }

Bool XkbUpdateMapFromCore(XkbDescPtr xkb, KeyCode first_key, int num_keys,
                          int map_width, KeySym *core_keysyms,
                          XkbChangesPtr changes)
{ 
    (void)xkb; (void)first_key; (void)num_keys;
    (void)map_width; (void)core_keysyms; (void)changes;
    return False;
 }

void XkbNoteControlsChanges(XkbControlsChangesPtr old,
                            XkbControlsNotifyEvent *new, unsigned int wanted)
{  (void)old; (void)new; (void)wanted;  }

void XkbNoteDeviceChanges(XkbDeviceChangesPtr old,
                          XkbExtensionDeviceNotifyEvent *new,
                          unsigned int wanted)
{  (void)old; (void)new; (void)wanted;  }

void XkbNoteMapChanges(XkbMapChangesPtr old, XkbMapNotifyEvent *new,
                       unsigned int wanted)
{  (void)old; (void)new; (void)wanted;  }

void XkbNoteNameChanges(XkbNameChangesPtr old, XkbNamesNotifyEvent *new,
                        unsigned int wanted)
{  (void)old; (void)new; (void)wanted;  }

XkbComponentListPtr _Nullable XkbListComponents(Display *dpy, unsigned int deviceSpec,
                                      XkbComponentNamesPtr ptrns,
                                      int *max_inout)
{
    (void)dpy; (void)deviceSpec; (void)ptrns;
    if (max_inout) *max_inout = 0;
    return calloc(1, sizeof(XkbComponentListRec));
 }

void XkbFreeComponentList(XkbComponentListPtr list) {  free(list);  }

/* Device info / LED / button action stubs */

XkbDeviceInfoPtr _Nullable XkbAllocDeviceInfo(unsigned int deviceSpec,
                                    unsigned int nButtons, unsigned int szLeds)
{
    if (nButtons > 0xffffu || szLeds > 0xffffu) return NULL;
    XkbDeviceInfoPtr devi = calloc(1, sizeof *devi);
    if (!devi) return NULL;
    devi->device_spec = (unsigned short)deviceSpec;
    if (nButtons) {
        XkbAction *__bidi_indexable acts =
            calloc(nButtons, sizeof(XkbAction));
        if (!acts) { free(devi); return NULL; }
        _Set(devi->btn_acts, devi->num_btns, acts, (unsigned short)nButtons);
    }
    if (szLeds) {
        XkbDeviceLedInfoPtr leds =
            calloc(szLeds, sizeof(XkbDeviceLedInfoRec));
        if (!leds) {
            free(devi->btn_acts);
            free(devi);
            return NULL;
        }
        _Set(devi->leds, devi->sz_leds, leds, (unsigned short)szLeds);
    }
    return devi;
 }

XkbDeviceLedInfoPtr _Nullable XkbAddDeviceLedInfo(XkbDeviceInfoPtr devi,
                                        unsigned int ledClass,
                                        unsigned int ledId)
{
    if (!devi) return NULL;
    for (unsigned short i = 0; i < devi->num_leds; i++) {
        if (devi->leds && devi->leds[i].led_class == ledClass &&
            devi->leds[i].led_id == ledId)
            return &devi->leds[i];
    }
    if (devi->num_leds >= devi->sz_leds) {
        unsigned short nsz = (unsigned short)(devi->sz_leds ? devi->sz_leds * 2 : 4);
        XkbDeviceLedInfoPtr nl = calloc(nsz, sizeof *nl);
        if (!nl) return NULL;
        if (devi->leds && devi->num_leds > 0)
            for (unsigned int i = 0; i < devi->num_leds; i++)
                nl[i] = devi->leds[i];
        free(devi->leds);
        _Set(devi->leds, devi->sz_leds, nl, nsz);
    }
    if (!devi->leds) return NULL;
    XkbDeviceLedInfoPtr li = &devi->leds[devi->num_leds++];
    memset(li, 0, sizeof *li);
    li->led_class = (unsigned short)ledClass;
    li->led_id = (unsigned short)ledId;
    return li;
 }

XkbDeviceInfoPtr _Nullable XkbGetDeviceInfo(Display *dpy, unsigned int which,
                                  unsigned int deviceSpec,
                                  unsigned int ledClass, unsigned int ledID)
{
    (void)dpy; (void)which; (void)ledClass; (void)ledID;
    unsigned short spec = 0;
    const char *__null_terminated name = NULL;
    if (deviceSpec == XkbUseCoreKbd || deviceSpec == 3) {
        spec = 3; name = "Virtual core keyboard";
    } else if (deviceSpec == XkbUseCorePtr || deviceSpec == 2) {
        spec = 2; name = "Virtual core pointer";
    } else {
        return NULL;
    }
    XkbDeviceInfoPtr devi = XkbAllocDeviceInfo(spec, 0, 0);
    if (!devi) return NULL;
    devi->supported = 30;
    char *__null_terminated nm = mw_strdup(name);
    if (nm) devi->name = nm;
    return devi;
 }

Status XkbGetDeviceInfoChanges(Display *dpy, XkbDeviceInfoPtr devi,
                               XkbDeviceChangesPtr changes)
{  (void)dpy; (void)devi; (void)changes; return BadImplementation;  }

Status XkbGetDeviceButtonActions(Display *dpy, XkbDeviceInfoPtr devi, Bool all,
                                 unsigned int first, unsigned int nBtns)
{ 
    (void)dpy; (void)devi; (void)all; (void)first; (void)nBtns;
    return BadImplementation;
 }

Status XkbGetDeviceLedInfo(Display *dpy, XkbDeviceInfoPtr devi,
                           unsigned int ledClass, unsigned int ledId,
                           unsigned int which)
{ 
    (void)dpy; (void)devi; (void)ledClass; (void)ledId; (void)which;
    return BadImplementation;
 }

Bool XkbGetNamedDeviceIndicator(Display *dpy, unsigned int deviceSpec,
                                unsigned int ledClass, unsigned int ledID,
                                Atom name, int *pNdxRtrn, Bool *pStateRtrn,
                                XkbIndicatorMapPtr pMapRtrn, Bool *pRealRtrn)
{ 
    (void)dpy; (void)deviceSpec; (void)ledClass; (void)ledID; (void)name;
    (void)pNdxRtrn; (void)pStateRtrn; (void)pMapRtrn; (void)pRealRtrn;
    return False;
 }

Bool XkbSetNamedDeviceIndicator(Display *dpy, unsigned int deviceSpec,
                                unsigned int ledClass, unsigned int ledID,
                                Atom name, Bool changeState, Bool state,
                                Bool createNewMap, XkbIndicatorMapPtr pMap)
{ 
    (void)dpy; (void)deviceSpec; (void)ledClass; (void)ledID; (void)name;
    (void)changeState; (void)state; (void)createNewMap; (void)pMap;
    return False;
 }

Bool XkbChangeDeviceInfo(Display *dpy, XkbDeviceInfoPtr desc,
                         XkbDeviceChangesPtr changes)
{  (void)dpy; (void)desc; (void)changes; return False;  }

Bool XkbSetDeviceInfo(Display *dpy, unsigned int which, XkbDeviceInfoPtr devi)
{  (void)dpy; (void)which; (void)devi; return False;  }

Bool XkbSetDeviceButtonActions(Display *dpy, XkbDeviceInfoPtr devi,
                               unsigned int first, unsigned int nBtns)
{  (void)dpy; (void)devi; (void)first; (void)nBtns; return False;  }

Bool XkbSetDeviceLedInfo(Display *dpy, XkbDeviceInfoPtr devi,
                         unsigned int ledClass, unsigned int ledID,
                         unsigned int which)
{ 
    (void)dpy; (void)devi; (void)ledClass; (void)ledID; (void)which;
    return False;
 }

Status XkbResizeDeviceButtonActions(XkbDeviceInfoPtr devi,
                                    unsigned int newTotal)
{
    if (!devi) return BadMatch;
    if (newTotal > 0xffffu) return BadAlloc;
    if (newTotal == 0) {
        free(devi->btn_acts);
        devi->btn_acts = NULL;
        devi->num_btns = 0;
        return Success;
    }
    XkbAction *na = calloc(newTotal, sizeof *na);
    if (!na) return BadAlloc;
    unsigned int copy = devi->num_btns < newTotal ? devi->num_btns : newTotal;
    if (devi->btn_acts && copy > 0)
        for (unsigned int i = 0; i < copy; i++)
            na[i] = devi->btn_acts[i];
    free(devi->btn_acts);
    _Set(devi->btn_acts, devi->num_btns, na, (unsigned short)newTotal);
    return Success;
 }

/* Free helpers */

void XkbFreeClientMap(XkbDescPtr xkb, unsigned int what, Bool freeMap)
{  (void)xkb; (void)what; (void)freeMap;  }

void XkbFreeServerMap(XkbDescPtr xkb, unsigned int what, Bool freeMap)
{  (void)xkb; (void)what; (void)freeMap;  }

void XkbFreeCompatMap(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{  (void)xkb; (void)which; (void)freeMap;  }

void XkbFreeControls(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{  (void)xkb; (void)which; (void)freeMap;  }

void XkbFreeNames(XkbDescPtr xkb, unsigned int which, Bool freeMap)
{  (void)xkb; (void)which; (void)freeMap;  }

void XkbFreeIndicatorMaps(XkbDescPtr xkb) {  (void)xkb;  }

void XkbFreeDeviceInfo(XkbDeviceInfoPtr devi, unsigned int which, Bool freeDevI)
{
    if (!devi) return;
    if (which & XkbXI_ButtonActionsMask) {
        free(devi->btn_acts);
        _Set(devi->btn_acts, devi->num_btns, NULL, 0);
    }
    if (which & XkbXI_IndicatorsMask) {
        free(devi->leds);
        _Set(devi->leds, devi->sz_leds, NULL, 0);
        devi->num_leds = 0;
    }
    if (freeDevI) {
        free(devi->name);
        free(devi);
    }
 }

/* Geometry stubs */

XkbKeyAliasPtr _Nullable XkbAddGeomKeyAlias(XkbGeometryPtr geom, _Xconst char *alias,
                                  _Xconst char *real)
{  (void)geom; (void)alias; (void)real; return NULL;  }

XkbOverlayKeyPtr _Nullable XkbAddGeomOverlayKey(XkbOverlayPtr overlay,
                                      XkbOverlayRowPtr row,
                                      _Xconst char *over, _Xconst char *under)
{  (void)overlay; (void)row; (void)over; (void)under; return NULL;  }

Status XkbAllocGeomColors(XkbGeometryPtr geom, int nColors)
{  (void)geom; (void)nColors; return BadImplementation;  }

Status XkbAllocGeomDoodads(XkbGeometryPtr geom, int nDoodads)
{  (void)geom; (void)nDoodads; return BadImplementation;  }

Status XkbAllocGeomKeyAliases(XkbGeometryPtr geom, int nAliases)
{  (void)geom; (void)nAliases; return BadImplementation;  }

Status XkbAllocGeomKeys(XkbRowPtr row, int nKeys)
{  (void)row; (void)nKeys; return BadImplementation;  }

Status XkbAllocGeomOutlines(XkbShapePtr shape, int nOL)
{  (void)shape; (void)nOL; return BadImplementation;  }

Status XkbAllocGeomOverlayKeys(XkbOverlayRowPtr row, int num_needed)
{  (void)row; (void)num_needed; return BadImplementation;  }

Status XkbAllocGeomOverlayRows(XkbOverlayPtr overlay, int num_needed)
{  (void)overlay; (void)num_needed; return BadImplementation;  }

Status XkbAllocGeomOverlays(XkbSectionPtr section, int num_needed)
{  (void)section; (void)num_needed; return BadImplementation;  }

Status XkbAllocGeomPoints(XkbOutlinePtr ol, int nPts)
{  (void)ol; (void)nPts; return BadImplementation;  }

Status XkbAllocGeomProps(XkbGeometryPtr geom, int nProps)
{  (void)geom; (void)nProps; return BadImplementation;  }

Status XkbAllocGeomRows(XkbSectionPtr section, int nRows)
{  (void)section; (void)nRows; return BadImplementation;  }

Status XkbAllocGeomSectionDoodads(XkbSectionPtr section, int nDoodads)
{  (void)section; (void)nDoodads; return BadImplementation;  }

Status XkbAllocGeomSections(XkbGeometryPtr geom, int nSections)
{  (void)geom; (void)nSections; return BadImplementation;  }

Status XkbAllocGeomShapes(XkbGeometryPtr geom, int nShapes)
{  (void)geom; (void)nShapes; return BadImplementation;  }

Bool XkbComputeRowBounds(XkbGeometryPtr geom, XkbSectionPtr section,
                         XkbRowPtr row)
{  (void)geom; (void)section; (void)row; return False;  }

Bool XkbComputeSectionBounds(XkbGeometryPtr geom, XkbSectionPtr section)
{  (void)geom; (void)section; return False;  }

Bool XkbComputeShapeBounds(XkbShapePtr shape) {  (void)shape; return False;  }

Bool XkbComputeShapeTop(XkbShapePtr shape, XkbBoundsPtr bounds)
{  (void)shape; (void)bounds; return False;  }

char *_Nullable XkbFindOverlayForKey(XkbGeometryPtr geom, XkbSectionPtr wanted,
                           _Xconst char *under)
{  (void)geom; (void)wanted; (void)under; return NULL;  }

void XkbFreeGeomColors(XkbGeometryPtr geom, int first, int count, Bool freeAll)
{  (void)geom; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomDoodads(XkbDoodadPtr doodads, int nDoodads, Bool freeAll)
{  (void)doodads; (void)nDoodads; (void)freeAll;  }

void XkbFreeGeomKeyAliases(XkbGeometryPtr geom, int first, int count,
                           Bool freeAll)
{  (void)geom; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomKeys(XkbRowPtr row, int first, int count, Bool freeAll)
{  (void)row; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomOutlines(XkbShapePtr shape, int first, int count, Bool freeAll)
{  (void)shape; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomOverlayKeys(XkbOverlayRowPtr row, int first, int count,
                            Bool freeAll)
{  (void)row; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomOverlayRows(XkbOverlayPtr overlay, int first, int count,
                            Bool freeAll)
{  (void)overlay; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomOverlays(XkbSectionPtr section, int first, int count,
                         Bool freeAll)
{  (void)section; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomPoints(XkbOutlinePtr outline, int first, int count,
                       Bool freeAll)
{  (void)outline; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomProperties(XkbGeometryPtr geom, int first, int count,
                           Bool freeAll)
{  (void)geom; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomRows(XkbSectionPtr section, int first, int count, Bool freeAll)
{  (void)section; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomSections(XkbGeometryPtr geom, int first, int count,
                         Bool freeAll)
{  (void)geom; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeomShapes(XkbGeometryPtr geom, int first, int count, Bool freeAll)
{  (void)geom; (void)first; (void)count; (void)freeAll;  }

void XkbFreeGeometry(XkbGeometryPtr geom, unsigned int which, Bool freeMap)
{
    if (!geom) return;
    if (which & XkbGeomPropertiesMask) {
        if (geom->properties)
            for (int i = 0; i < geom->num_properties; i++) {
                free(geom->properties[i].name);
                free(geom->properties[i].value);
            }
        free(geom->properties);
        _Set(geom->properties, geom->sz_properties, NULL, 0);
        geom->num_properties = 0;
    }
    if (which & XkbGeomColorsMask) {
        if (geom->colors)
            for (int i = 0; i < geom->num_colors; i++)
                free(geom->colors[i].spec);
        free(geom->colors);
        _Set(geom->colors, geom->sz_colors, NULL, 0);
        geom->num_colors = 0;
    }
    if (freeMap) free(geom);
 }
