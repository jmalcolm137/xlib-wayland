/* hc_refs.c — typed address registry for the headless compositor's
 * libwayland-server void* user-data and callback-data ABI.
 *
 * libwayland-server's C API stores and returns callback context as void*.
 * Instead of forging void* back to concrete struct pointers, record each
 * raw pointer value with its actual project type and recover it by address
 * comparison.  Link entries map &object->link to the embedding object so
 * intrusive list traversal needs no container-of arithmetic. */
#include "mw_safe.h"
#include "hc.h"
#include <stdlib.h>

enum hc_ref_kind {
    HC_REF_SURFACE,
    HC_REF_SURFACE_LINK,
    HC_REF_COMPOSITOR,
    HC_REF_BUFFER,
    HC_REF_POOL,
    HC_REF_FRAME_CB,
    HC_REF_FRAME_CB_LINK,
    HC_REF_MW_DEVICE,
    HC_REF_MW_DEVICE_LINK,
    HC_REF_POSITIONER,
    HC_REF_XDG_SURFACE,
    HC_REF_XDG_TOPLEVEL,
    HC_REF_POPUP,
    HC_REF_INPUT_OBSERVER,
    HC_REF_INPUT_OBSERVER_LINK,
    HC_REF_DATA_SOURCE,
    HC_REF_DATA_OFFER,
    HC_REF_DATA_OFFER_LINK,
    HC_REF_DATA_DEVICE,
    HC_REF_DATA_DEVICE_LINK,
    HC_REF_TEXT_INPUT
};

struct hc_ref {
    const void *key;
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

static struct hc_ref *_Nullable
ref_slot(const void *key, enum hc_ref_kind kind)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->key == key && r->kind == kind)
            return r;
    struct hc_ref *r = calloc(1, sizeof *r);
    if (!r)
        return NULL;
    r->key = key;
    r->kind = kind;
    r->next = refs;
    refs = r;
    return r;
}

void hc_bind_surface(struct mw_surface *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_SURFACE);
    if (r) r->surface = p;
    r = ref_slot(&p->link, HC_REF_SURFACE_LINK);
    if (r) r->surface = p;
}
void hc_bind_compositor(struct mw_compositor *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_COMPOSITOR);
    if (r) r->compositor = p;
}
void hc_bind_buffer(struct mw_buffer *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_BUFFER);
    if (r) r->buffer = p;
}
void hc_bind_pool(struct mw_pool *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_POOL);
    if (r) r->pool = p;
}
void hc_bind_frame_cb(struct mw_frame_cb *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_FRAME_CB);
    if (r) r->frame_cb = p;
    r = ref_slot(&p->link, HC_REF_FRAME_CB_LINK);
    if (r) r->frame_cb = p;
}
void hc_bind_mw_device(struct mw_device *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_MW_DEVICE);
    if (r) r->device = p;
    r = ref_slot(&p->link, HC_REF_MW_DEVICE_LINK);
    if (r) r->device = p;
}
void hc_bind_positioner(struct mw_positioner *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_POSITIONER);
    if (r) r->positioner = p;
}
void hc_bind_xdg_surface(struct mw_xdg_surface *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_XDG_SURFACE);
    if (r) r->xdg_surface = p;
}
void hc_bind_xdg_toplevel(struct mw_xdg_toplevel *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_XDG_TOPLEVEL);
    if (r) r->xdg_toplevel = p;
}
void hc_bind_popup(struct mw_popup *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_POPUP);
    if (r) r->popup = p;
}
void hc_bind_input_observer(struct hc_input_observer *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_INPUT_OBSERVER);
    if (r) r->input_observer = p;
    r = ref_slot(&p->link, HC_REF_INPUT_OBSERVER_LINK);
    if (r) r->input_observer = p;
}
void hc_bind_data_source(struct hc_data_source *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_DATA_SOURCE);
    if (r) r->data_source = p;
}
void hc_bind_data_offer(struct hc_data_offer *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_DATA_OFFER);
    if (r) r->data_offer = p;
    r = ref_slot(&p->link, HC_REF_DATA_OFFER_LINK);
    if (r) r->data_offer = p;
}
void hc_bind_data_device(struct hc_data_device *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_DATA_DEVICE);
    if (r) r->data_device = p;
    r = ref_slot(&p->link, HC_REF_DATA_DEVICE_LINK);
    if (r) r->data_device = p;
}
void hc_bind_text_input(struct hc_text_input *p)
{
    struct hc_ref *r = ref_slot(p, HC_REF_TEXT_INPUT);
    if (r) r->text_input = p;
}

static struct hc_ref *_Nullable
ref_find(const void *key, enum hc_ref_kind kind)
{
    for (struct hc_ref *r = refs; r; r = r->next)
        if (r->key == key && r->kind == kind)
            return r;
    return NULL;
}

struct mw_surface *_Nullable hc_lookup_surface(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_SURFACE);
    return r ? r->surface : NULL;
}
struct mw_compositor *_Nullable hc_lookup_compositor(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_COMPOSITOR);
    return r ? r->compositor : NULL;
}
struct mw_buffer *_Nullable hc_lookup_buffer(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_BUFFER);
    return r ? r->buffer : NULL;
}
struct mw_pool *_Nullable hc_lookup_pool(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_POOL);
    return r ? r->pool : NULL;
}
struct mw_frame_cb *_Nullable hc_lookup_frame_cb(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_FRAME_CB);
    return r ? r->frame_cb : NULL;
}
struct mw_device *_Nullable hc_lookup_mw_device(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_MW_DEVICE);
    return r ? r->device : NULL;
}
struct mw_positioner *_Nullable hc_lookup_positioner(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_POSITIONER);
    return r ? r->positioner : NULL;
}
struct mw_xdg_surface *_Nullable hc_lookup_xdg_surface(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_XDG_SURFACE);
    return r ? r->xdg_surface : NULL;
}
struct mw_xdg_toplevel *_Nullable hc_lookup_xdg_toplevel(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_XDG_TOPLEVEL);
    return r ? r->xdg_toplevel : NULL;
}
struct mw_popup *_Nullable hc_lookup_popup(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_POPUP);
    return r ? r->popup : NULL;
}
struct hc_input_observer *_Nullable hc_lookup_input_observer(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_INPUT_OBSERVER);
    return r ? r->input_observer : NULL;
}
struct hc_data_source *_Nullable hc_lookup_data_source(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_DATA_SOURCE);
    return r ? r->data_source : NULL;
}
struct hc_data_offer *_Nullable hc_lookup_data_offer(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_DATA_OFFER);
    return r ? r->data_offer : NULL;
}
struct hc_data_device *_Nullable hc_lookup_data_device(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_DATA_DEVICE);
    return r ? r->data_device : NULL;
}
struct hc_text_input *_Nullable hc_lookup_text_input(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_TEXT_INPUT);
    return r ? r->text_input : NULL;
}
struct mw_surface *_Nullable hc_lookup_surface_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_SURFACE_LINK);
    return r ? r->surface : NULL;
}
struct mw_device *_Nullable hc_lookup_mw_device_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_MW_DEVICE_LINK);
    return r ? r->device : NULL;
}
struct mw_frame_cb *_Nullable hc_lookup_frame_cb_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_FRAME_CB_LINK);
    return r ? r->frame_cb : NULL;
}
struct hc_input_observer *_Nullable hc_lookup_input_observer_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_INPUT_OBSERVER_LINK);
    return r ? r->input_observer : NULL;
}
struct hc_data_offer *_Nullable hc_lookup_data_offer_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_DATA_OFFER_LINK);
    return r ? r->data_offer : NULL;
}
struct hc_data_device *_Nullable hc_lookup_data_device_link(const void *key)
{
    struct hc_ref *r = ref_find(key, HC_REF_DATA_DEVICE_LINK);
    return r ? r->data_device : NULL;
}
