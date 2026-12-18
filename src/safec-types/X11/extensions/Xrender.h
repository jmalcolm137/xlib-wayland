/* Safe C contracts for the Render APIs called from checked code. */
#include_next <X11/extensions/Xrender.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XRenderPictFormat *_Nullable XRenderFindStandardFormat(Display *dpy,
                                                       int format);
void XRenderFillRectangle(Display *dpy, int op, Picture dst,
                          _Xconst XRenderColor *color, int x, int y,
                          unsigned int width, unsigned int height);
XRenderPictFormat *_Nullable XRenderFindVisualFormat(Display *dpy,
                                                     _Xconst Visual *visual);
Picture XRenderCreatePicture(Display *dpy, Drawable drawable,
                             _Xconst XRenderPictFormat *format,
                             unsigned long valuemask,
                             _Xconst XRenderPictureAttributes *attributes);
void XRenderFreePicture(Display *dpy, Picture picture);
void XRenderChangePicture(Display *dpy, Picture picture,
                          unsigned long valuemask,
                          _Xconst XRenderPictureAttributes *attributes);
Picture XRenderCreateSolidFill(Display *dpy,
                               const XRenderColor *color);
GlyphSet XRenderCreateGlyphSet(Display *dpy,
                               _Xconst XRenderPictFormat *format);
GlyphSet XRenderReferenceGlyphSet(Display *dpy, GlyphSet existing);
void XRenderFreeGlyphSet(Display *dpy, GlyphSet glyphset);
void XRenderAddGlyphs(Display *dpy, GlyphSet glyphset,
                      _Xconst Glyph *__counted_by_or_null(nglyphs) gids,
                      _Xconst XGlyphInfo *__counted_by_or_null(nglyphs) glyphs,
                      int nglyphs,
                      _Xconst char *__counted_by_or_null(nbyte_images) images,
                      int nbyte_images);
void XRenderCompositeString8(Display *dpy, int op, Picture src, Picture dst,
                             _Xconst XRenderPictFormat *_Nullable maskFormat,
                             GlyphSet glyphset, int xSrc, int ySrc, int xDst,
                             int yDst,
                             _Xconst char *__counted_by_or_null(nchar) string,
                             int nchar);
void XRenderCompositeTrapezoids(Display *dpy, int op, Picture src, Picture dst,
                                _Xconst XRenderPictFormat *_Nullable maskFormat,
                                int xSrc, int ySrc,
                                _Xconst XTrapezoid *__counted_by_or_null(ntrap) traps,
                                int ntrap);
Picture XRenderCreateLinearGradient(Display *dpy,
                                    const XLinearGradient *gradient,
                                    const XFixed *__counted_by_or_null(nstops) stops,
                                    const XRenderColor *__counted_by_or_null(nstops) colors,
                                    int nstops);
Status XRenderParseColor(Display *dpy, char *__null_terminated spec,
                         XRenderColor *def);
void XRenderFillRectangles(Display *dpy, int op, Picture dst,
                           _Xconst XRenderColor *color,
                           _Xconst XRectangle *__counted_by_or_null(n) rectangles,
                           int n);
Picture XRenderCreateRadialGradient(Display *dpy,
                                    _Xconst XRadialGradient *gradient,
                                    _Xconst XFixed *__counted_by(nstops) stops,
                                    _Xconst XRenderColor *__counted_by(nstops) colors,
                                    int nstops);
Picture XRenderCreateConicalGradient(Display *dpy,
                                     _Xconst XConicalGradient *gradient,
                                     _Xconst XFixed *__counted_by(nstops) stops,
                                     _Xconst XRenderColor *__counted_by(nstops) colors,
                                     int nstops);
void XRenderCompositeTriangles(Display *dpy, int op, Picture src, Picture dst,
                               _Xconst XRenderPictFormat *_Nullable maskFormat,
                               int xSrc, int ySrc,
                               _Xconst XTriangle *__counted_by(ntriangles) triangles,
                               int ntriangles);
void XRenderSetPictureClipRectangles(Display *dpy, Picture picture, int xOrigin,
                                     int yOrigin,
                                     _Xconst XRectangle *__counted_by_or_null(n) rects,
                                     int n);
void XRenderSetPictureTransform(Display *dpy, Picture picture,
                                XTransform *transform);
void XRenderComposite(Display *dpy, int op, Picture src, Picture mask,
                      Picture dst, int src_x, int src_y, int mask_x, int mask_y,
                      int dst_x, int dst_y, unsigned int width,
                      unsigned int height);
void XRenderCompositeTriStrip(Display *dpy, int op, Picture src, Picture dst,
                              _Xconst XRenderPictFormat *_Nullable maskFormat,
                              int xSrc, int ySrc,
                              _Xconst XPointFixed *__counted_by(npoint) points,
                              int npoint);
void XRenderCompositeTriFan(Display *dpy, int op, Picture src, Picture dst,
                            _Xconst XRenderPictFormat *_Nullable maskFormat,
                            int xSrc, int ySrc,
                            _Xconst XPointFixed *__counted_by(npoint) points,
                            int npoint);
#endif
