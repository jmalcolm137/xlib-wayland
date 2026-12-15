/* extension.c — unified X extension registry, query, and request/reply dispatch. */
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
{
    if (!name) return NULL;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (strcmp(mw_ext_table[i].name, name) == 0) {
            if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled())
                return NULL;
            return &mw_ext_table[i];
        }
    }
    return NULL;
}

static const MwExtOps *ext_by_opcode(int opcode)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].opcode == opcode) {
            if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled())
                return NULL;
            return &mw_ext_table[i];
        }
    }
    return NULL;
}

bool mw_ext_dispatch_request(Display *d, const unsigned char *req, size_t len,
                             unsigned long seq)
{
    if (!req || len < 4) return false;
    const MwExtOps *ext = ext_by_opcode(req[0]);
    if (ext) {
        if (ext->request) ext->request(d, req, len, seq);
        return true;
    }
    static _Atomic unsigned char warned[256];
    if (MW_TRACE() &&
        !atomic_exchange_explicit(&warned[req[0]], 1, memory_order_relaxed)) {
        fprintf(stderr, "MW: unknown request opcode %u (minor %u, len %zu)\n",
                req[0], req[1], len);
    }
    mw_deliver_error(d, BadRequest, req[0], req[1], 0, 0);
    return false;
}

int mw_ext_reply(Display *d, void *rep)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].dispatch_async)
            mw_ext_table[i].dispatch_async(d);
    }
    if (!rep) return 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].reply && mw_ext_table[i].reply(d, rep))
            return 1;
    }
    return 0;
}

int mw_ext_read(Display *d, char *data, size_t size)
{
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        if (mw_ext_table[i].read) {
            int r = mw_ext_table[i].read(d, data, size);
            if (r >= 0) return r;
        }
    }
    return -1;
}

Bool XQueryExtension(Display *d, _Xconst char *name, int *major_opcode,
                     int *first_event, int *first_error)
{
    (void)d;
    if (MW_TRACE())
        fprintf(stderr, "MW: XQueryExtension \"%s\"\n", name ? name : "(null)");
    const MwExtOps *ext = ext_by_name(name);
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
static XExtCodes *ext_record(Display *d, int extension)
{
    XDisplayImpl *dp = MWD(d);
    MwExtension *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->codes.extension = extension;
    e->next = dp->extensions;
    dp->extensions = e;
    return &e->codes;
}

XExtCodes *XInitExtension(Display *d, _Xconst char *name)
{
    int major, first_event, first_error;
    if (!XQueryExtension(d, name, &major, &first_event, &first_error))
        return NULL;
    static _Atomic int next_extension = 1;   /* XAddExtension uses 128 and up */
    XExtCodes *e = ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed));
    if (!e) return NULL;
    e->major_opcode = major;
    e->first_event = first_event;
    e->first_error = first_error;
    return e;
}

char **XListExtensions(Display *d, int *nextensions)
{
    (void)d;
    char **e = calloc(MW_EXT_COUNT + 1, sizeof(char *));
    if (!e) { if (nextensions) *nextensions = 0; return NULL; }
    int n = 0;
    for (size_t i = 0; i < MW_EXT_COUNT; i++) {
        if (mw_ext_table[i].enabled && !mw_ext_table[i].enabled()) continue;
        e[n] = strdup(mw_ext_table[i].name);
        if (e[n]) n++;
    }
    e[n] = NULL;
    if (nextensions) *nextensions = n;
    return e;
}

int XFreeExtensionList(char **list)
{
    if (list) { for (char **p = list; *p; p++) free(*p); free(list); }
    return 1;
}

XExtCodes *XAddExtension(Display *d)
{
    static _Atomic int next_extension = 128;
    return ext_record(d, (int)atomic_fetch_add_explicit(&next_extension, 1, memory_order_relaxed));
}

XExtData **XEHeadOfExtensionList(XEDataObject object)
{ (void)object; return NULL; }

XExtData *XFindOnExtensionList(XExtData **head, int number)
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

MW_EXPORT int (*XESetCloseDisplay(Display *d, int extension,
                        int (*proc)(Display *, XExtCodes *)))(Display *, XExtCodes *)
{
    for (MwExtension *e = MWD(d)->extensions; e; e = e->next)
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
    XDisplayImpl *dp = MWD(d);
    for (MwExtension *e = dp->extensions; e; e = e->next)
        if (e->close_display) e->close_display(d, &e->codes);
    while (dp->extensions) {
        MwExtension *n = dp->extensions->next;
        free(dp->extensions);
        dp->extensions = n;
    }
}
