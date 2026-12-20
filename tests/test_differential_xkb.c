/* test_differential_xkb.c — XKB behavioural comparison against real Xorg
 * covering map/names/controls/state queries, client/server map allocators,
 * key types, geometry builders & bounds, and device info helpers.
 *
 * Compiled once against system Xorg libX11 and once against xlib-wayland;
 * both runs must emit byte-identical output. */
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XKBgeom.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_xkb_queries(Display *d)
{
    int maj = XkbMajorVersion, min = XkbMinorVersion;
    int op = 0, ev = 0, err = 0;
    Bool qok = XkbQueryExtension(d, &op, &ev, &err, &maj, &min);
    Bool uok = XkbUseExtension(d, &maj, &min);
    printf("xkb.ext=%d,%d,maj=%d\n", qok != 0, uok != 0, maj);

    /* Xlib & per-client controls */
    unsigned int impl = XkbXlibControlsImplemented();
    unsigned int xlc = XkbGetXlibControls(d);
    (void)XkbSetXlibControls(d, XkbLC_AllControls, xlc);
    Bool det_sup = False;
    Bool det = XkbSetDetectableAutoRepeat(d, True, &det_sup);
    Bool det_get = XkbGetDetectableAutoRepeat(d, &det_sup);
    printf("xkb.ctrls=impl:%d,det:%d,%d\n", impl != 0, det != 0, det_get != 0);

    /* GetMap, GetNames, GetControls, GetState, GetCompatMap, GetIndicatorMap */
    XkbDescPtr xkb = XkbGetMap(d, XkbAllMapComponentsMask, XkbUseCoreKbd);
    printf("xkb.map=%d", xkb != NULL);
    if (xkb) {
        printf(",min=%d,max=%d,types=%d,syms=%d",
               xkb->min_key_code >= 8, xkb->max_key_code >= xkb->min_key_code,
               xkb->map && xkb->map->num_types > 0,
               xkb->map && xkb->map->syms != NULL);
        Status st_names = XkbGetNames(d, XkbAllNamesMask, xkb);
        Status st_ctrls = XkbGetControls(d, XkbAllControlsMask, xkb);
        Status st_compat = XkbGetCompatMap(d, XkbAllCompatMask, xkb);
        Status st_ind = XkbGetIndicatorMap(d, XkbAllIndicatorsMask, xkb);
        printf(",names=%d,ctrls=%d,compat=%d,ind=%d",
               st_names == Success, st_ctrls == Success,
               st_compat == Success, st_ind == Success);

        XkbGetKeyTypes(d, 0, 1, xkb);
        XkbGetKeySyms(d, xkb->min_key_code, 1, xkb);
        XkbGetKeyActions(d, xkb->min_key_code, 1, xkb);
        XkbGetKeyBehaviors(d, xkb->min_key_code, 1, xkb);
        XkbGetKeyExplicitComponents(d, xkb->min_key_code, 1, xkb);
        XkbGetKeyModifierMap(d, xkb->min_key_code, 1, xkb);
        XkbGetKeyVirtualModMap(d, xkb->min_key_code, 1, xkb);
        XkbGetVirtualMods(d, XkbAllVirtualModsMask, xkb);

        XkbFreeKeyboard(xkb, XkbAllComponentsMask, True);
    }
    putchar('\n');

    XkbStateRec state;
    memset(&state, 0, sizeof state);
    Status ss = XkbGetState(d, XkbUseCoreKbd, &state);
    printf("xkb.state=%d\n", ss == Success);

    /* Keycode <-> Keysym & modifiers */
    KeyCode kc_a = XKeysymToKeycode(d, XK_a);
    KeySym ks0 = XkbKeycodeToKeysym(d, kc_a, 0, 0);
    KeySym ks1 = XkbKeycodeToKeysym(d, kc_a, 0, 1);
    KeySym lk = NoSymbol;
    unsigned int mods_rtrn = 0;
    Bool lkok = XkbLookupKeySym(d, kc_a, ShiftMask, &mods_rtrn, &lk);
    unsigned int smod = XkbKeysymToModifiers(d, XK_Shift_L);
    printf("xkb.ks=a:%d,A:%d,lk:%d,%d,smod:%d\n",
           ks0 == XK_a, ks1 == XK_A, lkok != 0, lk == XK_A, smod != 0);
}

static void check_xkb_alloc_and_geom(void)
{
    /* Client/Server/Names/Controls/Compat/Indicator allocation & canonical key types */
    XkbDescPtr k = XkbAllocKeyboard();
    printf("xkb.alloc=%d", k != NULL);
    if (k) {
        k->min_key_code = 8;
        k->max_key_code = 255;
        Status s1 = XkbAllocClientMap(k, XkbAllClientInfoMask, 4);
        Status s2 = XkbAllocServerMap(k, XkbAllServerInfoMask, 4);
        Status s3 = XkbAllocNames(k, XkbAllNamesMask, 0, 0);
        Status s4 = XkbAllocControls(k, XkbAllControlsMask);
        Status s5 = XkbAllocCompatMap(k, XkbAllCompatMask, 4);
        Status s6 = XkbAllocIndicatorMaps(k);
        Status s7 = XkbInitCanonicalKeyTypes(k, XkbAllRequiredTypes, XkbUseCoreKbd);
        printf(",cm=%d,sm=%d,nm=%d,ct=%d,cp=%d,im=%d,canon=%d",
               s1 == Success, s2 == Success, s3 == Success,
               s4 == Success, s5 == Success, s6 == Success, s7 == Success);

        XkbKeyTypePtr kt = XkbAddKeyType(k, None, 2, True, 2);
        Status rt = kt ? XkbResizeKeyType(k, k->map->num_types - 1, 2, True, 2) : BadAlloc;
        KeySym *sy = XkbResizeKeySyms(k, 8, 4);
        XkbAction *ac = XkbResizeKeyActions(k, 8, 4);
        printf(",addkt=%d,rt=%d,sy=%d,ac=%d",
               kt != NULL, rt == Success, sy != NULL, ac != NULL);

        XkbFreeKeyboard(k, XkbAllComponentsMask, True);
    }
    putchar('\n');

    /* Geometry builders & bounds */
    XkbDescPtr gk = XkbAllocKeyboard();
    if (gk) {
        XkbGeometrySizesRec sz = {0};
        sz.which = XkbGeomAllMask;
        sz.num_properties = 2;
        sz.num_colors = 2;
        sz.num_shapes = 2;
        sz.num_sections = 1;
        sz.num_doodads = 1;
        sz.num_key_aliases = 1;
        Status gs = XkbAllocGeometry(gk, &sz);
        XkbGeometryPtr g = gk->geom;
        int ok_prop = 0, ok_col = 0, ok_shape = 0, ok_sec = 0, ok_ov = 0;
        if (gs == Success && g) {
            XkbPropertyPtr pr = XkbAddGeomProperty(g, "desc", "test");
            ok_prop = (pr != NULL);
            XkbColorPtr col = XkbAddGeomColor(g, "white", 0);
            ok_col = (col != NULL);
            XkbShapePtr sh = XkbAddGeomShape(g, None, 1);
            if (sh) {
                XkbOutlinePtr ol = XkbAddGeomOutline(sh, 4);
                if (ol) {
                    ol->num_points = 2;
                    ol->points[0].x = 0; ol->points[0].y = 0;
                    ol->points[1].x = 18; ol->points[1].y = 18;
                }
                ok_shape = (XkbComputeShapeBounds(sh) != 0);
            }
            XkbSectionPtr sec = XkbAddGeomSection(g, None, 1, 0, 1);
            if (sec) {
                XkbRowPtr row = XkbAddGeomRow(sec, 2);
                if (row) {
                    XkbKeyPtr kp = XkbAddGeomKey(row);
                    if (kp) { memcpy(kp->name.name, "AD01", 4); kp->shape_ndx = 0; }
                    XkbComputeRowBounds(g, sec, row);
                }
                XkbComputeSectionBounds(g, sec);
                ok_sec = 1;
                XkbOverlayPtr ov = XkbAddGeomOverlay(sec, None, 1);
                if (ov) {
                    XkbOverlayRowPtr orow = XkbAddGeomOverlayRow(ov, 0, 1);
                    if (orow) {
                        XkbOverlayKeyPtr okp = XkbAddGeomOverlayKey(ov, orow, "KP01", "AD01");
                        ok_ov = (okp != NULL);
                    }
                }
            }
            XkbAddGeomKeyAlias(g, "AL01", "AD01");
        }
        printf("xkb.geom=%d,prop=%d,col=%d,shape=%d,sec=%d,ov=%d\n",
               gs == Success, ok_prop, ok_col, ok_shape, ok_sec, ok_ov);
        XkbFreeKeyboard(gk, XkbAllComponentsMask, True);
    }

    /* DeviceInfo */
    XkbDeviceInfoPtr di = XkbAllocDeviceInfo(XkbUseCoreKbd, 4, 1);
    int led_ok = 0, btn_ok = 0;
    if (di) {
        XkbDeviceLedInfoPtr li = XkbAddDeviceLedInfo(di, XkbDfltXIClass, XkbDfltXIId);
        led_ok = (li != NULL);
        btn_ok = (XkbResizeDeviceButtonActions(di, 8) == Success);
        XkbFreeDeviceInfo(di, XkbXI_AllDeviceFeaturesMask, True);
    }
    printf("xkb.devinfo=%d,%d,%d\n", di != NULL, led_ok, btn_ok);
}

int main(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d) return 77;
    check_xkb_queries(d);
    check_xkb_alloc_and_geom();
    XCloseDisplay(d);
    return 0;
}
