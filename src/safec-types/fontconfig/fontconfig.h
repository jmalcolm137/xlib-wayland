#ifndef MW_SAFEC_FONTCONFIG_FONTCONFIG_H
#define MW_SAFEC_FONTCONFIG_FONTCONFIG_H
/* Safe C contracts for the Fontconfig APIs called from checked code. */
#include_next <fontconfig/fontconfig.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
FcBool FcCharSetHasChar(const FcCharSet *fcs, FcChar32 ucs4);
FcBool FcConfigSubstitute(FcConfig *_Nullable config, FcPattern *p,
                          FcMatchKind kind);
void FcDefaultSubstitute(FcPattern *pattern);
FcFontSet *_Nullable FcFontList(FcConfig *_Nullable config, FcPattern *p,
                                FcObjectSet *os);
FcPattern *_Nullable FcFontMatch(FcConfig *_Nullable config, FcPattern *p,
                                 FcResult *_Nullable result);
FcPattern *_Nullable FcNameParse(const FcChar8 *__null_terminated name);
FcChar8 *_Nullable FcNameUnparse(FcPattern *pat);
void FcObjectSetDestroy(FcObjectSet *os);
FcBool FcPatternAddBool(FcPattern *p, const char *__null_terminated object,
                        FcBool b);
FcBool FcPatternAddDouble(FcPattern *p, const char *__null_terminated object,
                          double d);
FcBool FcPatternAddInteger(FcPattern *p, const char *__null_terminated object,
                           int i);
FcBool FcPatternAddString(FcPattern *p, const char *__null_terminated object,
                          const FcChar8 *__null_terminated s);
void FcFontSetDestroy(FcFontSet *s);
FcPattern *FcPatternCreate(void);
void FcPatternDestroy(FcPattern *p);
FcPattern *_Nullable FcPatternDuplicate(const FcPattern *p);
FcBool FcPatternEqual(const FcPattern *pa, const FcPattern *pb);
FcResult FcPatternGetCharSet(const FcPattern *p,
                             const char *__null_terminated object, int n,
                             FcCharSet *_Nullable *c);
FcResult FcPatternGetDouble(const FcPattern *p,
                            const char *__null_terminated object, int n,
                            double *d);
FcResult FcPatternGetInteger(const FcPattern *p,
                             const char *__null_terminated object, int n,
                             int *i);
FcResult FcPatternGetString(const FcPattern *p,
                            const char *__null_terminated object, int n,
                            FcChar8 *__null_terminated _Nullable *s);
FcChar32 FcPatternHash(const FcPattern *p);
FcPattern *_Nullable FcPatternVaBuild(FcPattern *_Nullable orig, va_list va);
int FcUtf8ToUcs4(const FcChar8 *__sized_by(len) src, FcChar32 *dst, int len);
int FcUtf16ToUcs4(const FcChar8 *__sized_by(len) src, FcEndian endian,
                  FcChar32 *dst, int len);
#endif
#endif
