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

int XDefaultScreen(Display *d) {__unsafe {  return MWD(d)->default_screen;  }}
int XScreenCount(Display *d) {__unsafe {  return MWD(d)->nscreens;  }}
Window XDefaultRootWindow(Display *d) {__unsafe {  return MWSCR(d)->root;  }}
Window XRootWindow(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->root;  }}
Visual *XDefaultVisual(Display *d, int scr) {__unsafe {  (void)scr; return &MWD(d)->visual;  }}
GC XDefaultGC(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->default_gc;  }}
Colormap XDefaultColormap(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->cmap;  }}
int XDefaultDepth(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->root_depth;  }}
unsigned long XBlackPixel(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->black_pixel;  }}
unsigned long XWhitePixel(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->white_pixel;  }}
/* The fd a client waits on: the public `fd' field, which the wakeup helper
 * points at its pipe so a client blocked in select() wakes when the Wayland
 * socket has data or a key repeat is due.  (libXt bypasses this function and
 * reads the field through the ConnectionNumber() macro, so the field itself has
 * to carry the pipe.) */
int XConnectionNumber(Display *d)
{__unsafe { 
    return MWD(d)->fd;
 }}
int XProtocolVersion(Display *d) {__unsafe {  return MWD(d)->proto_major_version;  }}
int XProtocolRevision(Display *d) {__unsafe {  return MWD(d)->proto_minor_version;  }}
int XVendorRelease(Display *d) {__unsafe {  return MWD(d)->release;  }}
char *XServerVendor(Display *d) {__unsafe {  return MWD(d)->vendor;  }}
char *XDisplayString(Display *d) {__unsafe {  return MWD(d)->display_name;  }}
int XQLength(Display *d) {__unsafe {  return MWD(d)->qlen;  }}
int XImageByteOrder(Display *d) {__unsafe {  return MWD(d)->byte_order;  }}
int XBitmapPad(Display *d) {__unsafe {  return MWD(d)->bitmap_pad;  }}
int XBitmapBitOrder(Display *d) {__unsafe {  return MWD(d)->bitmap_bit_order;  }}
int XBitmapUnit(Display *d) {__unsafe {  return MWD(d)->bitmap_unit;  }}
int XDisplayWidth(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->width;  }}
int XDisplayHeight(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->height;  }}
int XDisplayWidthMM(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->mwidth;  }}
int XDisplayHeightMM(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->mheight;  }}
int XDisplayPlanes(Display *d, int scr) {__unsafe {  (void)scr; return MWSCR(d)->root_depth;  }}
int XDisplayCells(Display *d, int scr) {__unsafe {  (void)scr; return MWD(d)->visual.map_entries;  }}
Screen *XDefaultScreenOfDisplay(Display *d) {__unsafe {  return MWSCR(d);  }}
int XDefaultDepthOfScreen(Screen *s) {__unsafe {  return s->root_depth;  }}

int XWidthOfScreen(Screen *s) {__unsafe {  return s->width;  }}
int XHeightOfScreen(Screen *s) {__unsafe {  return s->height;  }}
int XWidthMMOfScreen(Screen *s) {__unsafe {  return s->mwidth;  }}
int XHeightMMOfScreen(Screen *s) {__unsafe {  return s->mheight;  }}
int XPlanesOfScreen(Screen *s) {__unsafe {  return s->root_depth;  }}
int XCellsOfScreen(Screen *s) {__unsafe {  return s->root_visual->map_entries;  }}
unsigned long XBlackPixelOfScreen(Screen *s) {__unsafe {  return s->black_pixel;  }}
unsigned long XWhitePixelOfScreen(Screen *s) {__unsafe {  return s->white_pixel;  }}
Colormap XDefaultColormapOfScreen(Screen *s) {__unsafe {  return s->cmap;  }}
GC XDefaultGCOfScreen(Screen *s) {__unsafe {  return s->default_gc;  }}
Visual *XDefaultVisualOfScreen(Screen *s) {__unsafe {  return s->root_visual;  }}
Window XRootWindowOfScreen(Screen *s) {__unsafe {  return s->root;  }}
int XMinCmapsOfScreen(Screen *s) {__unsafe {  return s->min_maps;  }}
int XMaxCmapsOfScreen(Screen *s) {__unsafe {  return s->max_maps;  }}
int XDoesBackingStore(Screen *s) {__unsafe {  return s->backing_store;  }}
int XDoesSaveUnders(Screen *s) {__unsafe {  return s->save_unders;  }}
long XEventMaskOfScreen(Screen *s) {__unsafe {  return s->root_input_mask;  }}

/* Miscellaneous small entry points libX11 exports. */
GContext XGContextFromGC(GC gc) {__unsafe {  return gc ? gc->gid : 0;  }}
void XFlushGC(Display *d, GC gc) {__unsafe {  (void)d; (void)gc;  }}

int XCirculateSubwindows(Display *d, Window w, int direction)
{__unsafe { 
    if (direction == RaiseLowest) return XCirculateSubwindowsUp(d, w);
    if (direction == LowerHighest) return XCirculateSubwindowsDown(d, w);
    return 1;
 }}
int XCirculateSubwindowsUp(Display *d, Window w)
{__unsafe { 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win) { /* raise the bottom-most child */ 
        MwWindow *__single c = ((MwWindow *__single)(win->children));
        if (c) XRaiseWindow(d, c->id);
    }
    return 1;
 }}
int XCirculateSubwindowsDown(Display *d, Window w)
{__unsafe { 
    MwWindow *__single win = ((MwWindow *__single)(mw_window(d, w)));
    if (win && win->last_child) XLowerWindow(d, win->last_child->id);
    return 1;
 }}

int XRestackWindows(Display *d, Window *windows, int n)
{__unsafe { 
    if (!d || !windows || n < 2) return 1;
    for (int i = 1; i < n; i++) {
        XWindowChanges wc;
        wc.sibling = ((Window *__unsafe_indexable)(windows))[i - 1];
        wc.stack_mode = Below;
        XConfigureWindow(d, ((Window *__unsafe_indexable)(windows))[i], CWSibling | CWStackMode, &wc);
    }
    return 1;
 }}

int XChangeKeyboardMapping(Display *d, int first_keycode, int keysyms_per_keycode,
                           KeySym *keysyms, int nkeycodes)
{__unsafe {  (void)d; (void)first_keycode; (void)keysyms_per_keycode; (void)keysyms; (void)nkeycodes; return 1;  }}

int XSetFontPath(Display *d, char **directories, int ndirs)
{__unsafe {  (void)d; (void)directories; (void)ndirs; return 1;  }}
char **XGetFontPath(Display *d, int *npaths)
{__unsafe {  (void)d; if (npaths) *npaths = 0; return NULL;  }}
int XFreeFontPath(char **list)
{__unsafe { 
    if (list) { for (char **__single p = ((char **__single)(list)); *p; ({ char ** __mw_old = (p); (p) = ((char **)mw_forge((( (char * *__unsafe_indexable)(p)) + (1)))); __mw_old; })) free(*p); free(list); }
    return 1;
 }}
int XFreeFontInfo(char **names, XFontStruct *free_info, int actual_count)
{__unsafe { 
    if (names) XFreeFontNames(names);
    /* XQueryFont returns a borrowed xf->fs (fid != None) and callers free it
     * with XFreeFontInfo(NULL, fs, 0) or (NULL, fs, 1).  Only free arrays
     * allocated by XListFontsWithInfo (actual_count > 0 && fid == None). */
    if (free_info && actual_count > 0 && ((XFontStruct *__unsafe_indexable)(free_info))[0].fid == None) {
        for (int i = 0; i < actual_count; i++)
            free(((XFontStruct *__unsafe_indexable)(free_info))[i].properties);
        free(free_info);
    }
    return 1;
 }}

int XAddHosts(Display *d, XHostAddress *hosts, int num_hosts)
{__unsafe {  (void)d; (void)hosts; (void)num_hosts; return 1;  }}
int XRemoveHosts(Display *d, XHostAddress *hosts, int num_hosts)
{__unsafe {  (void)d; (void)hosts; (void)num_hosts; return 1;  }}

int XRebindKeysym(Display *d, KeySym keysym, KeySym *list, int mod_count,
                  _Xconst unsigned char *string, int bytes_string)
{__unsafe {  (void)d; (void)keysym; (void)list; (void)mod_count; (void)string; (void)bytes_string; return 1;  }}

XStandardColormap *XAllocStandardColormap(void)
{__unsafe {  return calloc(1, sizeof(XStandardColormap));  }}

void XSetStandardColormap(Display *d, Window w, XStandardColormap *cmap, Atom property)
{__unsafe { 
    /* XStandardColormap is all longs (libX11's xPropStandardColormap), so it
     * can be passed straight through as format-32 long-array data. */
    XChangeProperty(d, w, property, XA_RGB_COLOR_MAP, 32, PropModeReplace,
                    (unsigned char *)cmap,
                    (int)(sizeof(XStandardColormap) / sizeof(long)));
 }}
Status XGetStandardColormap(Display *d, Window w, XStandardColormap *cmap, Atom property)
{__unsafe { 
    Atom at; int af; unsigned long ni, ba; unsigned char *__single data = ((unsigned char *__single)(NULL));
    const unsigned long full = sizeof(XStandardColormap) / sizeof(long);
    if (XGetWindowProperty(d, w, property, 0, (long)full,
                           False, XA_RGB_COLOR_MAP, &at, &af, &ni, &ba, &data)
        != Success || !data)
        return 0;
    /* ICCCM allows the older 8- and 9-element forms (no visualid/killid):
     * copy what is there and zero the rest, rather than read past it. */
    if (af != 32 || ni < 8) { free(data); return 0; }
    mw_memset(cmap, 0, sizeof *cmap);
    mw_memcpy(cmap, data, (ni < full ? ni : full) * sizeof(long));
    free(data);
    return 1;
 }}

Status XGetSizeHints(Display *d, Window w, XSizeHints *hints, Atom property)
{__unsafe { 
    long s;
    return XGetWMSizeHints(d, w, hints, &s, property);
 }}

int XSetSizeHints(Display *d, Window w, XSizeHints *hints, Atom property)
{__unsafe { 
    XSetWMSizeHints(d, w, hints, property);
    return 1;
 }}

Status XGetZoomHints(Display *d, Window w, XSizeHints *zhints)
{__unsafe { 
    long s;
    return XGetWMSizeHints(d, w, zhints, &s, XA_WM_ZOOM_HINTS);
 }}

int XSetZoomHints(Display *d, Window w, XSizeHints *zhints)
{__unsafe { 
    XSetWMSizeHints(d, w, zhints, XA_WM_ZOOM_HINTS);
    return 1;
 }}
