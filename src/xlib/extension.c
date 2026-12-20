/* extension.c — unified X extension registry, query, and request/reply dispatch. */
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>
#include "xlibint_decls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool render_enabled(void)
{
    return (mw_trace_flags() & MW_TF_NO_RENDER) == 0;
 }

static void xi2_request_wrap(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{
    (void)seq;
    mw_xi2_request(d, req, len);
 }

/* Single authoritative extension registry driving XQueryExtension,
 * XListExtensions, buffered request dispatch, _XReply and _XRead. */
static const MwExtOps mw_ext_table[] = {
    { "XInputExtension", 131, 70, 137, NULL,
      xi2_request_wrap, mw_xi2_reply, mw_xi2_read, NULL },
    { "RENDER",          138, 0, 142, render_enabled,
      mw_render_request, mw_render_reply, mw_render_read,
      mw_render_dispatch_async },
    { "SHAPE",           139, 64, 0, NULL, NULL, NULL, NULL, NULL },
    { "RANDR",           140, 90, 90, NULL, NULL, NULL, NULL, NULL },
    { "XFIXES",          141, MW_XFIXES_EVENT_BASE, MW_XFIXES_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "DAMAGE",          142, MW_XDAMAGE_EVENT_BASE, MW_XDAMAGE_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "MIT-SHM",         143, MW_XSHM_EVENT_BASE, 128,
      NULL, NULL, NULL, NULL, NULL },
    { "SYNC",            144, MW_XSYNC_EVENT_BASE, MW_XSYNC_ERROR_BASE,
      NULL, NULL, NULL, NULL, NULL },
    { "Composite",       145, 0, 0, NULL, NULL, NULL, NULL, NULL },
    { "XINERAMA",        146, 0, 0, NULL, NULL, NULL, NULL, NULL },
    { "Generic Event Extension", 128, 0, 0, NULL, NULL, NULL, NULL, NULL },
};

#define MW_EXT_COUNT (sizeof(mw_ext_table) / sizeof(mw_ext_table[0]))

static const MwExtOps *_Nullable ext_by_name(const char *__null_terminated name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (strcmp(mw_ext_table[i].name, name) == 0) {
            const MwExtOps *ops = &mw_ext_table[i];
            if (ops->enabled && !ops->enabled())
                return NULL;
            return ops;
        }
    }
    return NULL;
 }

static const MwExtOps *_Nullable ext_by_opcode(int opcode)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].opcode == opcode) {
            const MwExtOps *ops = &mw_ext_table[i];
            if (ops->enabled && !ops->enabled())
                return NULL;
            return ops;
        }
    }
    return NULL;
 }

bool mw_ext_dispatch_request(Display *d,
                             const unsigned char *__counted_by_or_null(len) req,
                             size_t len, unsigned long seq)
{
    if (!req || len < 4) return false;
    const MwExtOps *_Nullable ext = ext_by_opcode(req[0]);
    if (ext) {
        if (ext->request) ext->request(d, req, len, seq);
        return true;
    }
    static _Atomic unsigned char warned[256];
    if (MW_TRACE()) {
        _Atomic unsigned char *__single wp = &warned[req[0]];
        if (!atomic_exchange_explicit(wp, 1, memory_order_relaxed)) {
            fprintf(stderr, "MW: unknown request opcode %u (minor %u, len %zu)\n",
                    req[0], req[1], len);
        }
    }
    mw_deliver_error(d, BadRequest, req[0], req[1], 0, 0);
    return false;
 }

int mw_ext_reply(Display *d, void *__sized_by_or_null(32) rep)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        const MwExtOps *ops = &mw_ext_table[i];
        if (ops->enabled && !ops->enabled()) continue;
        if (ops->dispatch_async)
            ops->dispatch_async(d);
    }
    if (!rep) return 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        const MwExtOps *ops = &mw_ext_table[i];
        if (ops->enabled && !ops->enabled()) continue;
        if (ops->reply && ops->reply(d, rep))
            return 1;
    }
    return 0;
 }

int mw_ext_read(Display *d, char *__sized_by_or_null(size) data, size_t size)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        const MwExtOps *ops = &mw_ext_table[i];
        if (ops->enabled && !ops->enabled()) continue;
        if (ops->read) {
            int r = ops->read(d, data, size);
            if (r >= 0) return r;
        }
    }
    return -1;
 }

Bool XQueryExtension(Display *d, _Xconst char *__null_terminated name,
                     int *major_opcode, int *first_event, int *first_error)
{
    (void)d;
    if (MW_TRACE())
        fprintf(stderr, "MW: XQueryExtension \"%s\"\n", name ? name : "(null)");
    const MwExtOps *_Nullable ext = ext_by_name(name);
    if (ext) {
        if (major_opcode) *major_opcode = ext->opcode;
        if (first_event)  *first_event  = ext->event_base;
        if (first_error)  *first_error  = ext->error_base;
        return True;
    }
    if (major_opcode) *major_opcode = 0;
    if (first_event)  *first_event  = 0;
    if (first_error)  *first_error  = 0;
    return False;
 }

/* A display's record of an extension: the codes Xlib hands out (and keeps
 * ownership of) and its close hook. */
static XExtCodes *_Nullable ext_record(Display *d, int extension)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwExtension *__single e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->codes.extension = extension;
    e->next = dp->extensions;
    dp->extensions = e;
    return &e->codes;
 }

XExtCodes *_Nullable XInitExtension(Display *d, _Xconst char *__null_terminated name)
{
    int major, first_event, first_error;
    if (!XQueryExtension(d, name, &major, &first_event, &first_error))
        return NULL;
    static _Atomic int next_extension = 1;
    XExtCodes *e = ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed));
    if (!e) return NULL;
    e->major_opcode = major;
    e->first_event = first_event;
    e->first_error = first_error;
    return e;
 }

/* XListExtensions returns a NULL-terminated char** list whose entries are
 * owned by the caller and freed by XFreeExtensionList; building that raw
 * pointer list stays in an audited block. */
char **_Nullable XListExtensions(Display *d, int *nextensions)
{
    (void)d;
    char *_Nullable *__bidi_indexable e = calloc(MW_EXT_COUNT + 1, sizeof(char *));
    if (!e) { if (nextensions) *nextensions = 0; return NULL; }
    int n = 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        const MwExtOps *ops = &mw_ext_table[i];
        if (ops->enabled && !ops->enabled()) continue;
        e[n] = mw_abi_str(mw_strdup(ops->name));
        if (e[n]) n++;
    }
    e[n] = NULL;
    if (nextensions) *nextensions = n;
    return e;
 }

/* Frees the NULL-terminated char ** list built by XListExtensions. */
int XFreeExtensionList(char **__null_terminated _Nullable list)
{
    if (list) {
        for (char **__bidi_indexable p = __null_terminated_to_indexable(list); *p; p++)
            free(*p);
        free(list);
    }
    return 1;
 }

XExtCodes *_Nullable XAddExtension(Display *d)
{
    static _Atomic int next_extension = 128;
    return ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed));
 }

XExtData **_Nullable XEHeadOfExtensionList(XEDataObject object)
{
    (void)object;
    return NULL;
 }

XExtData *_Nullable XFindOnExtensionList(XExtData **head, int number)
{
    if (!head) return NULL;
    for (XExtData *e = *head; e; e = e->next)
        if (e->number == number) return e;
    return NULL;
 }

int XAddToExtensionList(XExtData **structure, XExtData *ext_data)
{
    if (!structure || !ext_data) return 0;
    ext_data->next = *structure;
    *structure = ext_data;
    return 1;
 }

/* The close hook is stored in a legacy untyped function-pointer slot; keep
 * the pointer assignment at this audited ABI boundary. */
MW_EXPORT int (*_Nullable XESetCloseDisplay(Display *d, int extension,
                        int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *)
{
    for (MwExtension *__single e = ((MwExtension *__single)(MWD(d)->extensions)); e; e = e->next)
        if (e->codes.extension == extension) {
            int (*old)(Display *, XExtCodes *) = e->close_display;
            e->close_display = proc;
            return old;
        }
    return NULL;
 }

/* XCloseDisplay: run the extensions' close hooks (newest first, as libX11),
 * then free the records. */
void mw_extensions_close(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwExtension *e = dp->extensions; e; e = e->next)
        if (e->close_display) e->close_display(d, &e->codes);
    while (dp->extensions) {
        MwExtension *n = dp->extensions->next;
        free(dp->extensions);
        dp->extensions = n;
    }
 }
