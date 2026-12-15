/* context.c — Xlib context manager (XSaveContext / XFindContext / XDeleteContext). */
#include "mw_safe.h"
#include "internal.h"

#include <stdlib.h>

struct MwContext {
    XID              rid;
    XContext         ctx;
    XPointer         _Unchecked _Nullable data;
    struct MwContext *_Unchecked _Nullable next;
};

int XSaveContext(Display *d, XID rid, XContext context, _Xconst char *data)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (struct MwContext *__single c = ((struct MwContext *__single)(dp->contexts)); c; c = c->next)
        if (c->rid == rid && c->ctx == context) {
            c->data = (XPointer)mw_cstr(data);
            return 0;
        }
    struct MwContext *__single c = ((struct MwContext *__single)(calloc(1, sizeof *c)));
    if (!c) return XCNOMEM;
    c->rid = rid;
    c->ctx = context;
    c->data = (XPointer)mw_cstr(data);
    c->next = dp->contexts;
    dp->contexts = c;
    return 0;
 }}

int XFindContext(Display *d, XID rid, XContext context, XPointer *data)
{__unsafe { 
    for (struct MwContext *__single c = ((struct MwContext *__single)(MWD(d)->contexts)); c; c = c->next)
        if (c->rid == rid && c->ctx == context) {
            if (data) *data = c->data;
            return 0;
        }
    return XCNOENT;
 }}

int XDeleteContext(Display *d, XID rid, XContext context)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    struct MwContext **__single pp = ((struct MwContext **__single)(&dp->contexts));
    while (*pp) {
        if ((*pp)->rid == rid && (*pp)->ctx == context) {
            struct MwContext *__single dead = ((struct MwContext *__single)(*pp));
            *pp = dead->next;
            free(dead);
            return 0;
        }
        pp = &(*pp)->next;
    }
    return XCNOENT;
 }}

void mw_contexts_fini(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    while (dp->contexts) {
        struct MwContext *__single n = ((struct MwContext *__single)(dp->contexts->next));
        free(dp->contexts);
        dp->contexts = n;
    }
 }}
