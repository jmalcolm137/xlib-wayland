/* context.c — Xlib context manager (XSaveContext / XFindContext / XDeleteContext). */
#include "internal.h"

#include <stdlib.h>

struct MwContext {
    XID              rid;
    XContext         ctx;
    XPointer         data;
    struct MwContext *next;
};

int XSaveContext(Display *d, XID rid, XContext context, _Xconst char *data)
{
    XDisplayImpl *dp = MWD(d);
    for (struct MwContext *c = dp->contexts; c; c = c->next)
        if (c->rid == rid && c->ctx == context) {
            c->data = (XPointer)data;
            return 0;
        }
    struct MwContext *c = calloc(1, sizeof *c);
    if (!c) return XCNOMEM;
    c->rid = rid;
    c->ctx = context;
    c->data = (XPointer)data;
    c->next = dp->contexts;
    dp->contexts = c;
    return 0;
}

int XFindContext(Display *d, XID rid, XContext context, XPointer *data)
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
    struct MwContext **pp = &dp->contexts;
    while (*pp) {
        if ((*pp)->rid == rid && (*pp)->ctx == context) {
            struct MwContext *dead = *pp;
            *pp = dead->next;
            free(dead);
            return 0;
        }
        pp = &(*pp)->next;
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
