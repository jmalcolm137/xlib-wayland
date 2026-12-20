/* aliases.c — the trivial accessor functions that libX11 exports alongside
 * its macros.  Xlib.h defines the un-prefixed forms (DisplayWidth, ...) as
 * macros, but real libX11 also exports XDisplayWidth &c. as functions, and
 * some clients (e.g. XV) call the function forms.  These are one-liners over
 * the same fields the macros read.
 */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>
#include <string.h>

int XDefaultScreen(Display *d) { return MWD(d)->default_screen; }
int XScreenCount(Display *d) { return MWD(d)->nscreens; }
Window XDefaultRootWindow(Display *d) { return MWSCR(d)->root; }
Window XRootWindow(Display *d, int scr) { (void)scr; return MWSCR(d)->root; }
Visual *XDefaultVisual(Display *d, int scr) { (void)scr; return &MWD(d)->visual; }
GC XDefaultGC(Display *d, int scr) { (void)scr; return MWSCR(d)->default_gc; }
Colormap XDefaultColormap(Display *d, int scr) { (void)scr; return MWSCR(d)->cmap; }
int XDefaultDepth(Display *d, int scr) { (void)scr; return MWSCR(d)->root_depth; }
unsigned long XBlackPixel(Display *d, int scr) { (void)scr; return MWSCR(d)->black_pixel; }
unsigned long XWhitePixel(Display *d, int scr) { (void)scr; return MWSCR(d)->white_pixel; }
/* The fd a client waits on: the public `fd' field, which the wakeup helper
 * points at its pipe so a client blocked in select() wakes when the Wayland
 * socket has data or a key repeat is due.  (libXt bypasses this function and
 * reads the field through the ConnectionNumber() macro, so the field itself has
 * to carry the pipe.) */
int XConnectionNumber(Display *d)
{ return MWD(d)->fd; }
int XProtocolVersion(Display *d) { return MWD(d)->proto_major_version; }
int XProtocolRevision(Display *d) { return MWD(d)->proto_minor_version; }
int XVendorRelease(Display *d) { return MWD(d)->release; }
char *_Nullable XServerVendor(Display *d) { return mw_abi_str(MWD(d)->vendor); }
char *_Nullable XDisplayString(Display *d) { return mw_abi_str(MWD(d)->display_name); }
int XQLength(Display *d) { return MWD(d)->qlen; }
int XImageByteOrder(Display *d) { return MWD(d)->byte_order; }
int XBitmapPad(Display *d) { return MWD(d)->bitmap_pad; }
int XBitmapBitOrder(Display *d) { return MWD(d)->bitmap_bit_order; }
int XBitmapUnit(Display *d) { return MWD(d)->bitmap_unit; }
int XDisplayWidth(Display *d, int scr) { (void)scr; return MWSCR(d)->width; }
int XDisplayHeight(Display *d, int scr) { (void)scr; return MWSCR(d)->height; }
int XDisplayWidthMM(Display *d, int scr) { (void)scr; return MWSCR(d)->mwidth; }
int XDisplayHeightMM(Display *d, int scr) { (void)scr; return MWSCR(d)->mheight; }
int XDisplayPlanes(Display *d, int scr) { (void)scr; return MWSCR(d)->root_depth; }
int XDisplayCells(Display *d, int scr) { (void)scr; return MWD(d)->visual.map_entries; }
Screen *XDefaultScreenOfDisplay(Display *d) { return MWSCR(d); }
int XDefaultDepthOfScreen(Screen *s) { return s->root_depth; }

int XWidthOfScreen(Screen *s) { return s->width; }
int XHeightOfScreen(Screen *s) { return s->height; }
int XWidthMMOfScreen(Screen *s) { return s->mwidth; }
int XHeightMMOfScreen(Screen *s) { return s->mheight; }
int XPlanesOfScreen(Screen *s) { return s->root_depth; }
int XCellsOfScreen(Screen *s) { return s->root_visual->map_entries; }
unsigned long XBlackPixelOfScreen(Screen *s) { return s->black_pixel; }
unsigned long XWhitePixelOfScreen(Screen *s) { return s->white_pixel; }
Colormap XDefaultColormapOfScreen(Screen *s) { return s->cmap; }
GC XDefaultGCOfScreen(Screen *s) { return s->default_gc; }
Visual *XDefaultVisualOfScreen(Screen *s) { return s->root_visual; }
Window XRootWindowOfScreen(Screen *s) { return s->root; }
int XMinCmapsOfScreen(Screen *s) { return s->min_maps; }
int XMaxCmapsOfScreen(Screen *s) { return s->max_maps; }
int XDoesBackingStore(Screen *s) { return s->backing_store; }
int XDoesSaveUnders(Screen *s) { return s->save_unders; }
long XEventMaskOfScreen(Screen *s) { return s->root_input_mask; }

/* Miscellaneous small entry points libX11 exports. */
GContext XGContextFromGC(GC gc) { return gc ? gc->gid : 0; }
void XFlushGC(Display *d, GC gc) { (void)d; (void)gc; }

int XCirculateSubwindows(Display *d, Window w, int direction)
{
    if (direction == RaiseLowest) return XCirculateSubwindowsUp(d, w);
    if (direction == LowerHighest) return XCirculateSubwindowsDown(d, w);
    return 1;
}
static bool window_rects_overlap(const MwWindow *a, const MwWindow *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w &&
           a->y < b->y + b->h && b->y < a->y + a->h;
}

int XCirculateSubwindowsUp(Display *d, Window w)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 1;
    /* Raise the lowest mapped child that is occluded by a higher sibling. */
    for (MwWindow *__single c = ((MwWindow *__single)(win->children));
         c; c = c->next_sib) {
        if (!c->mapped) continue;
        for (MwWindow *__single o = ((MwWindow *__single)(c->next_sib));
             o; o = o->next_sib) {
            if (o->mapped && window_rects_overlap(c, o)) {
                XRaiseWindow(d, c->id);
                return 1;
            }
        }
    }
    return 1;
}
int XCirculateSubwindowsDown(Display *d, Window w)
{
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (!win) return 1;
    /* Lower the highest mapped child that obscures a lower sibling. */
    for (MwWindow *__single c = ((MwWindow *__single)(win->last_child));
         c; c = c->prev_sib) {
        if (!c->mapped) continue;
        for (MwWindow *__single o = ((MwWindow *__single)(c->prev_sib));
             o; o = o->prev_sib) {
            if (o->mapped && window_rects_overlap(c, o)) {
                XLowerWindow(d, c->id);
                return 1;
            }
        }
    }
    return 1;
}

int XRestackWindows(Display *d, Window *__counted_by(n) windows, int n)
{
    if (n < 2) return 1;
    for (int i = 1; i < n; i++) {
        XWindowChanges wc;
        wc.sibling = windows[i - 1];
        wc.stack_mode = Below;
        XConfigureWindow(d, windows[i], CWSibling | CWStackMode, &wc);
    }
    return 1;
}

int XChangeKeyboardMapping(Display *d, int first_keycode, int keysyms_per_keycode,
                           KeySym *keysyms, int nkeycodes)
{ (void)d; (void)first_keycode; (void)keysyms_per_keycode; (void)keysyms; (void)nkeycodes; return 1; }

int XSetFontPath(Display *d,
                 char *__null_terminated _Nullable *__counted_by(ndirs) directories,
                 int ndirs)
{
    /* Xwayland's FontPath is fixed at the single "built-ins" entry.  Any
     * other path list is rejected asynchronously with BadValue, while the
     * call still returns 1 and leaves the active path unchanged. */
    bool ok = false;
    if (ndirs == 1 && directories) {
        char *__null_terminated _Nullable dir = directories[0];
        if (dir) ok = strcmp(dir, "built-ins") == 0;
    }
    if (!ok)
        mw_deliver_error(d, BadValue, 51 /* X_SetFontPath */, 0, 0, 0);
    return 1;
 }
char **__null_terminated _Nullable XGetFontPath(Display *d, int *_Nullable npaths)
{
    (void)d;
    char **__bidi_indexable list = calloc(2, sizeof(char *));
    if (!list) { if (npaths) *npaths = 0; return NULL; }
    char *__single _Nullable first = mw_abi_str(mw_strdup("built-ins"));
    if (!first) { free(list); if (npaths) *npaths = 0; return NULL; }
    list[0] = first;
    if (npaths) *npaths = 1;
    return mw_xlib_strlist(&list[0]);
}
int XFreeFontPath(char **__null_terminated list)
{
    for (char **p = __null_terminated_to_indexable(list); *p; p++) free(*p);
    free(list);
    return 1;
}
int XFreeFontInfo(char **__null_terminated _Nullable names,
                  XFontStruct *__counted_by(actual_count) _Nullable free_info,
                  int actual_count)
{
    if (names) XFreeFontNames(names);
    /* XQueryFont returns a borrowed xf->fs (fid != None) and callers free it
     * with XFreeFontInfo(NULL, fs, 0) or (NULL, fs, 1).  Only free arrays
     * allocated by XListFontsWithInfo (actual_count > 0 && fid == None). */
    if (free_info && actual_count > 0 && free_info[0].fid == None) {
        for (int i = 0; i < actual_count; i++)
            free(free_info[i].properties);
        free(free_info);
    }
    return 1;
}

int XAddHosts(Display *d, XHostAddress *__counted_by(num_hosts) hosts,
              int num_hosts)
{ (void)d; (void)hosts; (void)num_hosts; return 1; }
int XRemoveHosts(Display *d, XHostAddress *__counted_by(num_hosts) hosts,
                 int num_hosts)
{ (void)d; (void)hosts; (void)num_hosts; return 1; }

int XRebindKeysym(Display *d, KeySym keysym, KeySym *list, int mod_count,
                  _Xconst unsigned char *string, int bytes_string)
{ (void)d; (void)keysym; (void)list; (void)mod_count; (void)string; (void)bytes_string; return 1; }

XStandardColormap *_Nullable XAllocStandardColormap(void)
{ return calloc(1, sizeof(XStandardColormap)); }

void XSetStandardColormap(Display *d, Window w, XStandardColormap *cmap, Atom property)
{
    /* XStandardColormap is all longs (libX11's xPropStandardColormap), so it
     * can be passed straight through as format-32 long-array data. */
    unsigned char bytes[sizeof(XStandardColormap)];
    memcpy(bytes, cmap, sizeof *cmap);
    XChangeProperty(d, w, property, XA_RGB_COLOR_MAP, 32, PropModeReplace,
                    bytes,
                    (int)(sizeof(XStandardColormap) / sizeof(long)));
}
Status XGetStandardColormap(Display *d, Window w, XStandardColormap *cmap, Atom property)
{

    Atom at; int af; unsigned long ni, ba; unsigned char *__single data = ((unsigned char *__single)(NULL));
    const unsigned long full = sizeof(XStandardColormap) / sizeof(long);
    if (XGetWindowProperty(d, w, property, 0, (long)full,
                           False, XA_RGB_COLOR_MAP, &at, &af, &ni, &ba, &data)
        != Success || !data)
        return 0;
    /* ICCCM allows the older 8- and 9-element forms (no visualid/killid):
     * copy what is there and zero the rest, rather than read past it. */
    if (af != 32 || ni < 8) { free(data); return 0; }
    memset(cmap, 0, sizeof *cmap);
    memcpy(cmap, data, (ni < full ? ni : full) * sizeof(long));
    free(data);
    return 1;
 }
Status XGetSizeHints(Display *d, Window w, XSizeHints *hints, Atom property)
{
    long s;
    return XGetWMSizeHints(d, w, hints, &s, property);
}

int XSetSizeHints(Display *d, Window w, XSizeHints *hints, Atom property)
{
    XSetWMSizeHints(d, w, hints, property);
    return 1;
}

Status XGetZoomHints(Display *d, Window w, XSizeHints *zhints)
{
    long s;
    return XGetWMSizeHints(d, w, zhints, &s, XA_WM_ZOOM_HINTS);
}

int XSetZoomHints(Display *d, Window w, XSizeHints *zhints)
{
    XSetWMSizeHints(d, w, zhints, XA_WM_ZOOM_HINTS);
    return 1;
}
