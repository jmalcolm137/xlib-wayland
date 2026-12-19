/* hc_refs.c — typed token registry for the headless compositor's
 * libwayland-server void* user-data and callback ABI.
 *
 * libwayland-server's C API stores and returns callback context as void*.
 * Each concrete object gets an allocated pointerless token whose raw address
 * is passed through libwayland; lookups compare token addresses and return
 * the stored typed pointer, so no pointer cast is needed at the ABI boundary.
 * Intrusive link helpers scan by the address of the embedded wl_list member
 * instead of container-of pointer arithmetic. */
#include "mw_safe.h"
#include "hc.h"
#include <stdlib.h>

struct hc_token { int unused; };

enum hc_ref_kind {
    HC_REF_SURFACE,
    HC_REF_COMPOSITOR,
    HC_REF_BUFFER,
    HC_REF_POOL,
    HC_REF_FRAME_CB,
    HC_REF_MW_DEVICE,
    HC_REF_POSITIONER,
    HC_REF_XDG_SURFACE,
    HC_REF_XDG_TOPLEVEL,
    HC_REF_POPUP,
    HC_REF_INPUT_OBSERVER,
    HC_REF_DATA_SOURCE,
    HC_REF_DATA_OFFER,
    HC_REF_DATA_DEVICE,
    HC_REF_TEXT_INPUT,
};

struct hc_ref {
    void *__single token;
    enum hc_ref_kind kind;
    struct mw_surface *_Nullable surface;
    struct mw_compositor *_Nullable compositor;
    struct mw_buffer *_Nullable buffer;
    struct mw_pool *_Nullable pool;
    struct mw_frame_cb *_Nullable frame_cb;
    struct mw_device *_Nullable device;
    struct mw_positioner *_Nullable positioner;
    struct mw_xdg_surface *_Nullable xdg_surface;
    struct mw_xdg_toplevel *_Nullable xdg_toplevel;
    struct mw_popup *_Nullable popup;
    struct hc_input_observer *_Nullable input_observer;
    struct hc_data_source *_Nullable data_source;
    struct hc_data_offer *_Nullable data_offer;
    struct hc_data_device *_Nullable data_device;
    struct hc_text_input *_Nullable text_input;
    struct hc_ref *_Nullable next;
};

static struct hc_ref *_Nullable refs;

static struct hc_ref *__single hc_ref_make(enum hc_ref_kind kind)
{
    struct hc_ref *r = calloc(1, sizeof *r);
    struct hc_token *tok = calloc(1, sizeof *tok);
    if (!r || !tok) { free(r); free(tok); abort(); }
    r->token = (void *)tok;
    r->kind = kind;
    r->next = refs;
    refs = r;
    return r;
}

void *__single hc_bind_surface(struct mw_surface *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_SURFACE && r->surface == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_SURFACE);
    r->surface = p;
    return r->token;
}
struct mw_surface *_Nullable hc_lookup_surface(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_SURFACE && r->token == key)
            return r->surface;
    return NULL;
}
void *__single hc_bind_compositor(struct mw_compositor *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_COMPOSITOR && r->compositor == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_COMPOSITOR);
    r->compositor = p;
    return r->token;
}
struct mw_compositor *_Nullable hc_lookup_compositor(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_COMPOSITOR && r->token == key)
            return r->compositor;
    return NULL;
}
void *__single hc_bind_buffer(struct mw_buffer *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_BUFFER && r->buffer == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_BUFFER);
    r->buffer = p;
    return r->token;
}
struct mw_buffer *_Nullable hc_lookup_buffer(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_BUFFER && r->token == key)
            return r->buffer;
    return NULL;
}
void *__single hc_bind_pool(struct mw_pool *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POOL && r->pool == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_POOL);
    r->pool = p;
    return r->token;
}
struct mw_pool *_Nullable hc_lookup_pool(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POOL && r->token == key)
            return r->pool;
    return NULL;
}
void *__single hc_bind_frame_cb(struct mw_frame_cb *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_FRAME_CB && r->frame_cb == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_FRAME_CB);
    r->frame_cb = p;
    return r->token;
}
struct mw_frame_cb *_Nullable hc_lookup_frame_cb(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_FRAME_CB && r->token == key)
            return r->frame_cb;
    return NULL;
}
void *__single hc_bind_mw_device(struct mw_device *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_MW_DEVICE && r->device == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_MW_DEVICE);
    r->device = p;
    return r->token;
}
struct mw_device *_Nullable hc_lookup_mw_device(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_MW_DEVICE && r->token == key)
            return r->device;
    return NULL;
}
void *__single hc_bind_positioner(struct mw_positioner *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POSITIONER && r->positioner == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_POSITIONER);
    r->positioner = p;
    return r->token;
}
struct mw_positioner *_Nullable hc_lookup_positioner(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POSITIONER && r->token == key)
            return r->positioner;
    return NULL;
}
void *__single hc_bind_xdg_surface(struct mw_xdg_surface *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_XDG_SURFACE && r->xdg_surface == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_XDG_SURFACE);
    r->xdg_surface = p;
    return r->token;
}
struct mw_xdg_surface *_Nullable hc_lookup_xdg_surface(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_XDG_SURFACE && r->token == key)
            return r->xdg_surface;
    return NULL;
}
void *__single hc_bind_xdg_toplevel(struct mw_xdg_toplevel *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_XDG_TOPLEVEL && r->xdg_toplevel == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_XDG_TOPLEVEL);
    r->xdg_toplevel = p;
    return r->token;
}
struct mw_xdg_toplevel *_Nullable hc_lookup_xdg_toplevel(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_XDG_TOPLEVEL && r->token == key)
            return r->xdg_toplevel;
    return NULL;
}
void *__single hc_bind_popup(struct mw_popup *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POPUP && r->popup == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_POPUP);
    r->popup = p;
    return r->token;
}
struct mw_popup *_Nullable hc_lookup_popup(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_POPUP && r->token == key)
            return r->popup;
    return NULL;
}
void *__single hc_bind_input_observer(struct hc_input_observer *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_INPUT_OBSERVER && r->input_observer == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_INPUT_OBSERVER);
    r->input_observer = p;
    return r->token;
}
struct hc_input_observer *_Nullable hc_lookup_input_observer(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_INPUT_OBSERVER && r->token == key)
            return r->input_observer;
    return NULL;
}
void *__single hc_bind_data_source(struct hc_data_source *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_SOURCE && r->data_source == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_DATA_SOURCE);
    r->data_source = p;
    return r->token;
}
struct hc_data_source *_Nullable hc_lookup_data_source(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_SOURCE && r->token == key)
            return r->data_source;
    return NULL;
}
void *__single hc_bind_data_offer(struct hc_data_offer *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_OFFER && r->data_offer == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_DATA_OFFER);
    r->data_offer = p;
    return r->token;
}
struct hc_data_offer *_Nullable hc_lookup_data_offer(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_OFFER && r->token == key)
            return r->data_offer;
    return NULL;
}
void *__single hc_bind_data_device(struct hc_data_device *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_DEVICE && r->data_device == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_DATA_DEVICE);
    r->data_device = p;
    return r->token;
}
struct hc_data_device *_Nullable hc_lookup_data_device(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_DEVICE && r->token == key)
            return r->data_device;
    return NULL;
}
void *__single hc_bind_text_input(struct hc_text_input *p)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_TEXT_INPUT && r->text_input == p)
            return r->token;
    struct hc_ref *r = hc_ref_make(HC_REF_TEXT_INPUT);
    r->text_input = p;
    return r->token;
}
struct hc_text_input *_Nullable hc_lookup_text_input(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_TEXT_INPUT && r->token == key)
            return r->text_input;
    return NULL;
}
struct mw_surface *_Nullable hc_lookup_surface_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_SURFACE && r->surface && (const void *)&r->surface->link == key)
            return r->surface;
    return NULL;
}
struct mw_frame_cb *_Nullable hc_lookup_frame_cb_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_FRAME_CB && r->frame_cb && (const void *)&r->frame_cb->link == key)
            return r->frame_cb;
    return NULL;
}
struct mw_device *_Nullable hc_lookup_mw_device_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_MW_DEVICE && r->device && (const void *)&r->device->link == key)
            return r->device;
    return NULL;
}
struct hc_input_observer *_Nullable hc_lookup_input_observer_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_INPUT_OBSERVER && r->input_observer && (const void *)&r->input_observer->link == key)
            return r->input_observer;
    return NULL;
}
struct hc_data_offer *_Nullable hc_lookup_data_offer_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_OFFER && r->data_offer && (const void *)&r->data_offer->link == key)
            return r->data_offer;
    return NULL;
}
struct hc_data_device *_Nullable hc_lookup_data_device_link(const void *key)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->kind == HC_REF_DATA_DEVICE && r->data_device && (const void *)&r->data_device->link == key)
            return r->data_device;
    return NULL;
}
