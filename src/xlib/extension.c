/* extension.c — unified X extension registry, query, and request/reply dispatch. */
#include "mw_safe.h"
#include "internal.h"
#include <stdatomic.h>
#include "xlibint_decls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool render_enabled(void)
{__unsafe { 
    return (mw_trace_flags() & MW_TF_NO_RENDER) == 0;
 }}

static void xi2_request_wrap(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{__unsafe { 
    (void)seq;
    mw_xi2_request(d, req, len);
 }}

/* Single authoritative extension registry driving XQueryExtension,
 * XListExtensions, buffered request dispatch, _XReply and _XRead. */
static const MwExtOps mw_ext_table[] = {
    { "XInputExtension", 131, 70, 137, NULL,
      xi2_request_wrap, mw_xi2_reply, mw_xi2_read, NULL },
    { "RENDER",          138, 0, 142, render_enabled,
      mw_render_request, mw_render_reply, mw_render_read,
      mw_render_dispatch_async },
    { "SHAPE",           139, 64, 64, NULL, NULL, NULL, NULL, NULL },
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
};

#define MW_EXT_COUNT (sizeof(mw_ext_table) / sizeof(mw_ext_table[0]))

static const MwExtOps *ext_by_name(const char *name)
{__unsafe { 
    if (!name) return NULL;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (strcmp(((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].name, name) == 0) {
            if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled())
                return NULL;
            return ((const MwExtOps *)mw_forge(&((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i]));
        }
    }
    return NULL;
 }}

static const MwExtOps *ext_by_opcode(int opcode)
{__unsafe { 
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].opcode == opcode) {
            if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled())
                return NULL;
            return ((const MwExtOps *)mw_forge(&((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i]));
        }
    }
    return NULL;
 }}

bool mw_ext_dispatch_request(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{__unsafe { 
    if (!req || len < 4) return false;
    const MwExtOps *ext = ext_by_opcode(((const unsigned char *__unsafe_indexable)(req))[0]);
    if (ext) {
        if (ext->request) ext->request(d, req, len, seq);
        return true;
    }
    static _Atomic unsigned char warned[256];
    if (MW_TRACE() &&
        !atomic_exchange_explicit(((_Atomic(unsigned char) *)mw_forge(&warned[((const unsigned char *__unsafe_indexable)(req))[0]])), 1, memory_order_relaxed)) {
        fprintf(stderr, "MW: unknown request opcode %u (minor %u, len %zu)\n",
                ((const unsigned char *__unsafe_indexable)(req))[0], ((const unsigned char *__unsafe_indexable)(req))[1], len);
    }
    mw_deliver_error(d, BadRequest, ((const unsigned char *__unsafe_indexable)(req))[0], ((const unsigned char *__unsafe_indexable)(req))[1], 0, 0);
    return false;
 }}

int mw_ext_reply(Display *d, void *rep)
{__unsafe { 
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled()) continue;
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].dispatch_async)
            ((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].dispatch_async(d);
    }
    if (!rep) return 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled()) continue;
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].reply && ((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].reply(d, rep))
            return 1;
    }
    return 0;
 }}

int mw_ext_read(Display *d, char *data, size_t size)
{__unsafe { 
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled()) continue;
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].read) {
            int r = ((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].read(d, data, size);
            if (r >= 0) return r;
        }
    }
    return -1;
 }}

Bool XQueryExtension(Display *d, _Xconst char *name, int *major_opcode,
                     int *first_event, int *first_error)
{__unsafe { 
    (void)d;
    if (MW_TRACE())
        fprintf(stderr, "MW: XQueryExtension \"%s\"\n", name ? name : "(null)");
    const MwExtOps *__single ext = ((const MwExtOps *__single)(ext_by_name(name)));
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
 }}

/* A display's record of an extension: the codes Xlib hands out (and keeps
 * ownership of) and its close hook. */
static XExtCodes *ext_record(Display *d, int extension)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwExtension *__single e = ((MwExtension *__single)(calloc(1, sizeof *e)));
    if (!e) return NULL;
    e->codes.extension = extension;
    e->next = dp->extensions;
    dp->extensions = e;
    return &e->codes;
 }}

XExtCodes *XInitExtension(Display *d, _Xconst char *name)
{__unsafe { 
    int major, first_event, first_error;
    if (!XQueryExtension(d, (const char *)__null_terminated_to_indexable(name), &major, &first_event, &first_error))
        return NULL;
    static _Atomic int next_extension = 1;   /* XAddExtension uses 128 and up */
    XExtCodes *__single e = ((XExtCodes *__single)(ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed))));
    if (!e) return NULL;
    e->major_opcode = major;
    e->first_event = first_event;
    e->first_error = first_error;
    return e;
 }}

char **XListExtensions(Display *d, int *nextensions)
{__unsafe { 
    (void)d;
    char **__single e = ((char **__single)(calloc(MW_EXT_COUNT + 1, sizeof(char *))));
    if (!e) { if (nextensions) *nextensions = 0; return NULL; }
    int n = 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled && !((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].enabled()) continue;
        ((char * *__unsafe_indexable)(e))[n] = mw_strdup(((const MwExtOps *__unsafe_indexable)(mw_ext_table))[i].name);
        if (((char * *__unsafe_indexable)(e))[n]) n++;
    }
    ((char * *__unsafe_indexable)(e))[n] = NULL;
    if (nextensions) *nextensions = n;
    return e;
 }}

int XFreeExtensionList(char **list)
{__unsafe { 
    if (list) { for (char **__single p = ((char **__single)(list)); *p; ({ char ** __mw_old = (p); (p) = ((char **)mw_forge((( (char * *__unsafe_indexable)(p)) + (1)))); __mw_old; })) free(*p); free(list); }
    return 1;
 }}

XExtCodes *XAddExtension(Display *d)
{__unsafe { 
    static _Atomic int next_extension = 128;
    return ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed));
 }}

XExtData **XEHeadOfExtensionList(XEDataObject object)
{__unsafe {  (void)object; return NULL;  }}

XExtData *XFindOnExtensionList(XExtData **head, int number)
{__unsafe { 
    if (!head) return NULL;
    for (XExtData *__single e = ((XExtData *__single)(*head)); e; e = e->next)
        if (e->number == number) return e;
    return NULL;
 }}

int XAddToExtensionList(XExtData **structure, XExtData *ext_data)
{__unsafe { 
    if (!structure || !ext_data) return 0;
    ext_data->next = *structure;
    *structure = ext_data;
    return 1;
 }}

MW_EXPORT int (*XESetCloseDisplay(Display *d, int extension,
                        int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *)
{__unsafe { 
    for (MwExtension *__single e = ((MwExtension *__single)(MWD(d)->extensions)); e; e = e->next)
        if (e->codes.extension == extension) {
            int (*old)(Display *, XExtCodes *) = e->close_display;
            e->close_display = proc;
            return old;
        }
    return NULL;
 }}

/* XCloseDisplay: run the extensions' close hooks (newest first, as libX11),
 * then free the records. */
void mw_extensions_close(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwExtension *__single e = ((MwExtension *__single)(dp->extensions)); e; e = e->next)
        if (e->close_display) e->close_display(d, &e->codes);
    while (dp->extensions) {
        MwExtension *__single n = ((MwExtension *__single)(dp->extensions->next));
        free(dp->extensions);
        dp->extensions = n;
    }
 }}
