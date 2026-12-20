/* Safe C contracts for the Xft entry points called from checked code. */
#include_next <X11/Xft/Xft.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
FT_Error FT_Load_Glyph(FT_Face face, FT_UInt glyph_index,
                       FT_Int32 load_flags);
FT_Error FT_Render_Glyph(FT_GlyphSlot slot, FT_Render_Mode render_mode);
Bool XftDrawSetClipRectangles(XftDraw *draw, int xOrigin, int yOrigin,
                              _Xconst XRectangle *__counted_by_or_null(n) rects,
                              int n);
FcBool XftNameUnparse(FcPattern *pat, char *__sized_by_or_null(len) dest,
                      int len);
void XftDrawCharSpec(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     _Xconst XftCharSpec *__counted_by_or_null(len) chars,
                     int len);
void XftDrawGlyphs(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                   int x, int y, _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                   int nglyphs);
void XftDrawGlyphSpec(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                      _Xconst XftGlyphSpec *__counted_by_or_null(len) glyphs,
                      int len);
void XftDrawGlyphFontSpec(XftDraw *draw, _Xconst XftColor *color,
                          _Xconst XftGlyphFontSpec *__counted_by_or_null(len) glyphs,
                          int len);
void XftDrawCharFontSpec(XftDraw *draw, _Xconst XftColor *color,
                         _Xconst XftCharFontSpec *__counted_by_or_null(len) chars,
                         int len);
void XftGlyphExtents(Display *dpy, XftFont *pub,
                     _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                     int nglyphs, XGlyphInfo *extents);
void XftUnlockFace(XftFont *pub);
Bool XftCharExists(Display *dpy, XftFont *pub, FcChar32 ucs4);
void XftTextExtents8(Display *dpy, XftFont *pub,
                     _Xconst FcChar8 *__counted_by_or_null(len) string,
                     int len, XGlyphInfo *extents);
void XftTextExtents16(Display *dpy, XftFont *pub,
                      _Xconst XftChar16 *__counted_by_or_null(len) string,
                      int len, XGlyphInfo *extents);
void XftTextExtents32(Display *dpy, XftFont *pub,
                      _Xconst XftChar32 *__counted_by_or_null(len) string,
                      int len, XGlyphInfo *extents);
void XftTextExtentsUtf8(Display *dpy, XftFont *pub,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        int len, XGlyphInfo *extents);
void XftTextExtentsUtf16(Display *dpy, XftFont *pub,
                         _Xconst FcChar8 *__counted_by_or_null(len) string,
                         FcEndian endian, int len, XGlyphInfo *extents);
Bool XftColorAllocValue(Display *dpy, Visual *visual, Colormap cmap,
                        _Xconst XRenderColor *color, XftColor *result);
Bool XftColorAllocName(Display *dpy, _Xconst Visual *visual, Colormap cmap,
                       _Xconst char *__null_terminated name, XftColor *result);
void XftColorFree(Display *dpy, Visual *visual, Colormap cmap, XftColor *color);
void XftFontClose(Display *dpy, XftFont *pub);
void XftDrawString8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                    int x, int y,
                    _Xconst XftChar8 *__counted_by_or_null(len) string,
                    int len);
void XftDrawString16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y,
                     _Xconst XftChar16 *__counted_by_or_null(len) string,
                     int len);
void XftDrawString32(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                     int x, int y,
                     _Xconst XftChar32 *__counted_by_or_null(len) string,
                     int len);
void XftDrawStringUtf8(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                       int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len) string,
                       int len);
void XftDrawStringUtf16(XftDraw *draw, _Xconst XftColor *color, XftFont *pub,
                        int x, int y,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        FcEndian endian, int len);
FT_UInt XftCharIndex(Display *dpy, XftFont *pub, FcChar32 ucs4);
void XftGlyphSpecRender(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy,
                        _Xconst XftGlyphSpec *__counted_by_or_null(nglyphs) glyphs,
                        int nglyphs);
void XftCharSpecRender(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy,
                       _Xconst XftCharSpec *__counted_by_or_null(len) chars,
                       int len);
void XftGlyphFontSpecRender(Display *dpy, int op, Picture src, Picture dst,
                            int srcx, int srcy,
                            _Xconst XftGlyphFontSpec *__counted_by_or_null(nglyphs) glyphs,
                            int nglyphs);
void XftCharFontSpecRender(Display *dpy, int op, Picture src, Picture dst,
                           int srcx, int srcy,
                           _Xconst XftCharFontSpec *__counted_by_or_null(len) chars,
                           int len);
void XftGlyphRender(Display *dpy, int op, Picture src, XftFont *pub,
                    Picture dst, int srcx, int srcy, int x, int y,
                    _Xconst FT_UInt *__counted_by_or_null(nglyphs) glyphs,
                    int nglyphs);
void XftTextRender8(Display *dpy, int op, Picture src, XftFont *pub,
                    Picture dst, int srcx, int srcy, int x, int y,
                    _Xconst FcChar8 *__counted_by_or_null(len) string, int len);
void XftTextRender16(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar16 *__counted_by_or_null(len) string, int len);
void XftTextRender16BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 2) string, int len);
void XftTextRender16LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 2) string, int len);
void XftTextRender32(Display *dpy, int op, Picture src, XftFont *pub,
                     Picture dst, int srcx, int srcy, int x, int y,
                     _Xconst FcChar32 *__counted_by_or_null(len) string, int len);
void XftTextRender32BE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 4) string, int len);
void XftTextRender32LE(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len * 4) string, int len);
void XftTextRenderUtf8(Display *dpy, int op, Picture src, XftFont *pub,
                       Picture dst, int srcx, int srcy, int x, int y,
                       _Xconst FcChar8 *__counted_by_or_null(len) string, int len);
void XftTextRenderUtf16(Display *dpy, int op, Picture src, XftFont *pub,
                        Picture dst, int srcx, int srcy, int x, int y,
                        _Xconst FcChar8 *__counted_by_or_null(len) string,
                        FcEndian endian, int len);
XftDraw *_Nullable XftDrawCreate(Display *dpy, Drawable drawable, Visual *visual,
                                  Colormap colormap);
XftDraw *_Nullable XftDrawCreateBitmap(Display *dpy, Pixmap bitmap);
XftDraw *_Nullable XftDrawCreateAlpha(Display *dpy, Pixmap pixmap, int depth);
Display *_Nullable XftDrawDisplay(XftDraw *draw);
Visual *_Nullable XftDrawVisual(XftDraw *draw);
FcPattern *_Nullable XftFontMatch(Display *dpy, int screen,
                                  _Xconst FcPattern *pattern,
                                  FcResult *result);
XftFont *_Nullable XftFontOpenPattern(Display *dpy, FcPattern *pattern);
XftFont *_Nullable XftFontCopy(Display *dpy, XftFont *pub);
XftFont *_Nullable XftFontOpenName(Display *dpy, int screen,
                                   _Xconst char *__null_terminated name);
XftFont *_Nullable XftFontOpen(Display *dpy, int screen, ...);
FcPattern *_Nullable XftNameParse(_Xconst char *__null_terminated name);
FcPattern *_Nullable XftXlfdParse(_Xconst char *__null_terminated xlfd_orig,
                                  Bool ignore_scalable, Bool complete);
XftFont *_Nullable XftFontOpenXlfd(Display *dpy, int screen,
                                   _Xconst char *__null_terminated xlfd);
FcFontSet *_Nullable XftListFonts(Display *dpy, int screen, ...);
FT_Face _Nullable XftLockFace(XftFont *pub);
XftFontInfo *_Nullable XftFontInfoCreate(Display *dpy,
                                         _Xconst FcPattern *pattern);
XftFont *_Nullable XftFontOpenInfo(Display *dpy,
                                   FcPattern *_Nullable pattern,
                                   XftFontInfo *fi);
#endif
