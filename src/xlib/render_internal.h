/* render_internal.h — unified extension dispatch table and Render internals. */
#ifndef MW_RENDER_INTERNAL_H
#define MW_RENDER_INTERNAL_H

/* Unified extension table (extension.c): drives XQueryExtension,
 * XListExtensions, buffered request dispatch, _XReply and _XRead. */
typedef struct {
    const char *__null_terminated name;
    int         opcode;
    int         event_base;
    int         error_base;
    bool      (*enabled)(void);
    void      (*request)(Display *d, const unsigned char *req, size_t len,
                         unsigned long seq);
    int       (*reply)(Display *d, void *__sized_by(32) rep);
    int       (*read)(Display *d, char *__sized_by_or_null(size) data, size_t size);
    void      (*dispatch_async)(Display *d);
} MwExtOps;

bool mw_ext_dispatch_request(Display *d,
                             const unsigned char *__counted_by_or_null(len) req,
                             size_t len, unsigned long seq);
int  mw_ext_reply(Display *d, void *__sized_by_or_null(32) rep);
int  mw_ext_read(Display *d, char *__sized_by_or_null(size) data, size_t size);

/* Render extension (render.c) */
int  mw_render_opcode(void);
void mw_render_request(Display *d, const unsigned char *req, size_t len,
                       unsigned long seq);
MW_EXPORT void mw_render_finish(Display *d);
void mw_render_fini(Display *d);
int  mw_render_reply(Display *d, void *__sized_by(32) rep);
int  mw_render_read(Display *d, char *__sized_by_or_null(size) data, size_t size);
void mw_render_drain(Display *d);
void mw_render_dispatch_async(Display *d);
MW_EXPORT int  mw_render_picture_drawable(Display *d, XID picture,
                                          unsigned long *drawable);
MW_EXPORT int  mw_render_picture_solid(Display *d, XID picture,
                                       unsigned short rgba[4]);

#endif /* MW_RENDER_INTERNAL_H */
