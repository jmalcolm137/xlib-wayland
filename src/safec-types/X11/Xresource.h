/* Safe C contracts for the X resource manager calls used by checked code. */
#include_next <X11/Xresource.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XrmQuark XrmStringToQuark(_Xconst char *__null_terminated string);
XrmDatabase _Nullable XrmGetStringDatabase(_Xconst char *__null_terminated data);
Bool XrmQGetResource(XrmDatabase database, XrmNameList quark_name,
                     XrmClassList quark_class,
                     XrmRepresentation *quark_type_return,
                     XrmValue *value_return);
#endif
