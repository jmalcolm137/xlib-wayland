/* Safe C contracts for the X resource manager calls used by checked code. */
#include_next <X11/Xresource.h>
#ifdef __SAFE_C__
#pragma clang safe_c types
XrmQuark XrmStringToQuark(_Xconst char *__null_terminated string);
XrmString _Nullable XrmQuarkToString(XrmQuark quark);
XrmDatabase _Nullable XrmGetFileDatabase(_Xconst char *__null_terminated _Nullable filename);
Status XrmCombineFileDatabase(_Xconst char *__null_terminated _Nullable filename,
                              XrmDatabase *target, Bool override);
XrmDatabase _Nullable XrmGetStringDatabase(_Xconst char *__null_terminated data);
Bool XrmQGetResource(XrmDatabase database, XrmNameList quark_name,
                     XrmClassList quark_class,
                     XrmRepresentation *_Nullable quark_type_return,
                     XrmValue *_Nullable value_return);
Bool XrmQGetSearchList(XrmDatabase database, XrmNameList names,
                       XrmClassList classes,
                       XrmHashTable *list_return,
                       int list_length);
Bool XrmQGetSearchResource(XrmHashTable *list, XrmName name, XrmClass class,
                           XrmRepresentation *type_return,
                           XrmValue *value_return);
void XrmStringToQuarkList(_Xconst char *__null_terminated _Nullable name,
                          XrmQuarkList quarks_return);
void XrmStringToBindingQuarkList(_Xconst char *__null_terminated _Nullable name,
                                 XrmBindingList bindings_return,
                                 XrmQuarkList quarks_return);
void XrmQPutResource(XrmDatabase _Nullable *database, XrmBindingList bindings,
                     XrmQuarkList quarks, XrmRepresentation type,
                     XrmValue *value);
void XrmPutResource(XrmDatabase _Nullable *database,
                    _Xconst char *__null_terminated specifier,
                    _Xconst char *__null_terminated type, XrmValue *value);
void XrmQPutStringResource(XrmDatabase _Nullable *database,
                           XrmBindingList bindings, XrmQuarkList quarks,
                           _Xconst char *__null_terminated str);
void XrmPutStringResource(XrmDatabase _Nullable *database,
                          _Xconst char *__null_terminated specifier,
                          _Xconst char *__null_terminated str);
Bool XrmGetResource(XrmDatabase database,
                    _Xconst char *__null_terminated _Nullable name_str _Noescape,
                    _Xconst char *__null_terminated _Nullable class_str _Noescape,
                    char *_Nullable *pType_str, XrmValue *value_return);
void XrmPutFileDatabase(XrmDatabase db,
                        _Xconst char *__null_terminated fileName _Noescape);
void XrmParseCommand(XrmDatabase _Nullable *database, XrmOptionDescList options,
                     int table_count,
                     _Xconst char *__null_terminated _Nullable name,
                     int *argc_in_out,
                     char *__null_terminated _Nullable *argv_in_out);
void XrmInitialize(void);
XrmQuark XrmPermStringToQuark(_Xconst char *__null_terminated string);
XrmQuark XrmUniqueQuark(void);
void XrmPutLineResource(XrmDatabase *database,
                        _Xconst char *__null_terminated line);
void XrmMergeDatabases(XrmDatabase source_db, XrmDatabase *target_db);
void XrmDestroyDatabase(XrmDatabase database);
const char *_Nullable XrmLocaleOfDatabase(XrmDatabase database);
Bool XrmEnumerateDatabase(
    XrmDatabase db, XrmNameList name_prefix, XrmClassList class_prefix,
    int mode,
    Bool (*proc)(XrmDatabase *db, XrmBindingList bindings,
                 XrmQuarkList quarks, XrmRepresentation *type,
                 XrmValue *value, XPointer closure),
    XPointer closure);
#endif
