/* context.c — Xlib context manager (XSaveContext / XFindContext / XDeleteContext). */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>

struct MwContext {
    XID              rid;
    XContext         ctx;
    XPointer         _Nullable data;
    struct MwContext *_Nullable next;
};

int XSaveContext(Display *d, XID rid, XContext context,
                 _Xconst char *_Nullable data)
{
    XDisplayImpl *dp = MWD(d);
    XPointer ptr = NULL;
    /* Real Xlib.h declares XSaveContext's data as _Xconst char* while the
     * XPointer returned by XFindContext is char*; this const-erasing cast is
     * the documented Xlib public API contract and is zero-cost.  Changing the
     * signature would break client source/ABI compatibility. */
    if (data)
        __unsafe { ptr = __unsafe_forge_single(XPointer, (void *)data); }
    for (struct MwContext *c = dp->contexts; c; c = c->next)
        if (c->rid == rid && c->ctx == context) {
            c->data = ptr;
            return 0;
        }
    struct MwContext *c = calloc(1, sizeof *c);
    if (!c) return XCNOMEM;
    c->rid = rid;
    c->ctx = context;
    c->data = ptr;
    c->next = dp->contexts, dp->contexts = c;
    return 0;
}

int XFindContext(Display *d, XID rid, XContext context,
                 XPointer _Nullable *data)
{
    for (struct MwContext *c = MWD(d)->contexts; c; c = c->next)
        if (c->rid == rid && c->ctx == context) {
            if (data) *data = c->data;
            return 0;
        }
    return XCNOENT;
}

int XDeleteContext(Display *d, XID rid, XContext context)
{
    XDisplayImpl *dp = MWD(d);
    struct MwContext *prev = NULL;
    struct MwContext *cur = dp->contexts;
    while (cur) {
        if (cur->rid == rid && cur->ctx == context) {
            if (prev) prev->next = cur->next;
            else dp->contexts = cur->next;
            free(cur);
            return 0;
        }
        prev = cur;
        cur = cur->next;
    }
    return XCNOENT;
}

void mw_contexts_fini(Display *d)
{
    XDisplayImpl *dp = MWD(d);
    while (dp->contexts) {
        struct MwContext *n = dp->contexts->next;
        free(dp->contexts);
        dp->contexts = n;
    }
}
