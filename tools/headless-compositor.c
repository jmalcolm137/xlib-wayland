/* headless-compositor.c — core Wayland server for the headless test compositor. */
#include "mw_safe.h"
#include "hc.h"
#include "mw_parse.h"

int hc_trace;

/* libwayland-server is a trusted legacy C boundary; these audited wrappers
 * keep its resource/event-loop calls isolated from checked compositor code. */
#define HC_WL_EXPR(type, expr) ({ type __r; __unsafe { __r = (expr); } __r; })
#define HC_WL_VOID(stmt) do { __unsafe { stmt; } } while (0)
#define HC_DATA(type, resource) \
    HC_WL_EXPR(type *_Nullable, (type *)wl_resource_get_user_data(resource))

/* Global bind()/callback data stores the compositor pointer type-erased. */
__unsafe static struct mw_compositor *hc_comp_from_data(void *data)
{
    return (struct mw_compositor *)data;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

/* Reads the monotonic clock into a timespec through the libc time ABI. */
uint32_t now_ms(void)
{__unsafe { 
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
 }}

/*
 * Anonymous, sealable-enough file for the keyboard keymap.  memfd_create is
 * the clean path; shm_open is the fallback when memfd is unavailable.
 */
/* Creates/seals the anonymous keymap file with memfd/shm syscalls. */
static int create_anon_file(size_t size)
{__unsafe { 
	static unsigned counter;
	int fd = memfd_create("mw-keymap", MFD_CLOEXEC);

	if (fd < 0) {
		char name[64];
		snprintf(name, sizeof name, "/mw-keymap-%d-%u", (int)getpid(), counter++);
		fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
		if (fd >= 0)
			shm_unlink(name);
	}
	if (fd < 0)
		return -1;
	if (ftruncate(fd, (off_t)size) < 0) {
		close(fd);
		return -1;
	}
	return fd;
 }}

/* Walks the Wayland intrusive device list with the audited list macro. */
struct mw_device *device_for_client(struct wl_list *list,
					   struct wl_client *client)
{__unsafe { 
	struct mw_device *__single dev;

	MW_WL_LIST_FOR_EACH(dev, list, link) {
		if (wl_resource_get_client(dev->resource) == client)
			return dev;
	}
	return NULL;
 }}

/* Walks the Wayland intrusive device list with the audited list macro. */
struct mw_device *first_device(struct wl_list *list)
{__unsafe { 
	struct mw_device *__single dev;

	MW_WL_LIST_FOR_EACH(dev, list, link)
		return dev;
	return NULL;
 }}

/* Scans the intrusive output list with the audited list macro. */
static struct wl_resource *output_for_client(struct mw_compositor *comp,
					     struct wl_client *client)
{__unsafe { 
	struct mw_device *__single dev = ((struct mw_device *__single)(device_for_client(&comp->outputs, client)));
	return dev ? dev->resource : NULL;
 }}


/* ------------------------------------------------------------------ */
/* Frame callbacks (throttled ~60 Hz)                                  */
/* ------------------------------------------------------------------ */

/* Defined with the script machinery further down; called when a surface first
 * becomes visible so a queued input script starts as soon as there is a target. */

static void arm_frame_timer(struct mw_compositor *comp)
{
    if (comp->frame_timer)
        HC_WL_VOID(wl_event_source_timer_update(comp->frame_timer, FRAME_INTERVAL_MS));
 }

static void frame_cb_destroyed(struct wl_resource *resource)
{
    struct mw_frame_cb *__single cb = HC_DATA(struct mw_frame_cb, resource);
    if (!cb)
        return;
    wl_list_remove(&cb->link);
    free(cb);
 }

/* Iterates pending frame callbacks through the audited intrusive-list macro
 * and destroys legacy Wayland resources. */
static int frame_timer_func(void *data)
{__unsafe { 
	struct mw_compositor *__single comp = ((struct mw_compositor *__single)(data));
	struct mw_frame_cb *__single cb = ((struct mw_frame_cb *__single)(NULL)), *tmp = NULL;
	uint32_t t = now_ms();

	MW_WL_LIST_FOR_EACH_SAFE(cb, tmp, &comp->pending_frame_cbs, link) {
		wl_callback_send_done(cb->resource, t);
		wl_resource_destroy(cb->resource);
	}
	return 0;
 }}

/* Moves frame callbacks across intrusive Wayland lists using the audited
 * list macros. */
static void fire_frame_callbacks(struct mw_surface *surface)
{__unsafe { 
	struct mw_compositor *__single comp = surface->comp;
	struct mw_frame_cb *__single cb = ((struct mw_frame_cb *__single)(NULL)), *tmp = NULL;

	if (wl_list_empty(&surface->frame_callbacks))
		return;

	MW_WL_LIST_FOR_EACH_SAFE(cb, tmp, &surface->frame_callbacks, link) {
		wl_list_remove(&cb->link);
		wl_list_insert(comp->pending_frame_cbs.prev, &cb->link);
	}
	arm_frame_timer(comp);
 }}

/* ------------------------------------------------------------------ */
/* wl_compositor / wl_surface / wl_region                              */
/* ------------------------------------------------------------------ */

void pointer_leave(struct mw_device *dev, struct mw_surface *surface);

/* The ordinary toplevel to fall back to when the focused surface goes away:
 * the most recently mapped one that is still mapped.  Keeping a pointer to a
 * surface that has since been unmapped (a closed dialog, say) would route
 * every later event into a dead window. */
/* Scans the intrusive surface list with the audited list macro. */
struct mw_surface *fallback_toplevel(struct mw_compositor *comp,
					    struct mw_surface *avoid)
{__unsafe { 
	struct mw_surface *__single s, *best = NULL;
	uint64_t best_seq = 0;

	MW_WL_LIST_FOR_EACH(s, &comp->surfaces, link) {
		if (!s->is_toplevel || !s->mapped || s == avoid)
			continue;
		if (!best || s->map_seq >= best_seq) {
			best = s;
			best_seq = s->map_seq;
		}
	}
	return best;
 }}

/* A surface that stops being mapped must not keep the input focus: a real
 * compositor sends wl_pointer.leave and routes subsequent input elsewhere.
 * Without this, a dismissed menu would go on receiving presses, so a client
 * that unmaps and re-maps a popup -- which is exactly what Motif does when a
 * menu is dismissed and then re-posted -- could never be clicked again. */
/* Walks intrusive pointer/keyboard device lists with the audited list
 * macros while dropping focus. */
static void drop_input_focus(struct mw_surface *surface)
{__unsafe { 
	struct mw_compositor *__single comp = surface->comp;
	struct mw_device *__single dev;

	if (comp->input_surface == surface)
		comp->input_surface = fallback_toplevel(comp, surface);
	if (comp->last_toplevel == surface)
		comp->last_toplevel = fallback_toplevel(comp, surface);
	MW_WL_LIST_FOR_EACH(dev, &comp->pointers, link) {
		if (dev->entered_surface == surface)
			pointer_leave(dev, surface);
	}
	MW_WL_LIST_FOR_EACH(dev, &comp->keyboards, link) {
		if (dev->entered_surface == surface) {
			dev->entered_surface = NULL;
			dev->entered = 0;
		}
	}
 }}

/* Walks the surface callback list with the audited list macro while
 * tearing down legacy Wayland resources. */
static void surface_destroyed(struct wl_resource *resource)
{__unsafe { 
	struct mw_surface *__single surface = ((struct mw_surface *__single)(wl_resource_get_user_data(resource)));
	struct mw_frame_cb *__single cb = ((struct mw_frame_cb *__single)(NULL)), *tmp = NULL;

	if (!surface)
		return;
	if (surface->mapped && surface->comp)
		surface->comp->n_unmapped++;   /* for "wait unmapped" */

	if (surface->xdg_surface) {
		surface->xdg_surface->surface = NULL;
		surface->xdg_surface = NULL;
	}
	/* The viewport can outlive its surface (client teardown destroys
	 * resources in any order); its destructor must not reach a freed one. */
	if (surface->viewport) {
		wl_resource_set_user_data(surface->viewport, NULL);
		surface->viewport = NULL;
	}
	MW_WL_LIST_FOR_EACH_SAFE(cb, tmp, &surface->frame_callbacks, link)
		wl_resource_destroy(cb->resource);

	if (surface->comp->last_toplevel == surface)
		surface->comp->last_toplevel = NULL;
	/* A dismissed popup (or the surface under a drag) also has to be forgotten:
	 * execute_action prefers comp->popup_surface, so a destroyed one left it
	 * calling wl_resource_get_client() on a freed resource -- a segfault in
	 * script_timer_func once the client had taken its popup down. */
	if (surface->comp->popup_surface == surface)
		surface->comp->popup_surface = NULL;
	if (surface->comp->drag_surface == surface)
		surface->comp->drag_surface = NULL;
	drop_input_focus(surface);
	wl_list_remove(&surface->link);
	free(surface);
 }}

static void surface_destroy(struct wl_client *client,
                            struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void surface_attach(struct wl_client *client,
                           struct wl_resource *resource,
                           struct wl_resource *buffer, int32_t x, int32_t y)
{
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
    (void)client;
    (void)x;
    (void)y;
    if (!surface)
        return;
    surface->pending_buffer = buffer;
    surface->pending_attach = 1;
 }

static void surface_damage(struct wl_client *client,
                           struct wl_resource *resource,
                           int32_t x, int32_t y, int32_t width, int32_t height)
{
    (void)client; (void)resource; (void)x; (void)y; (void)width; (void)height;
 }

static void surface_frame(struct wl_client *client,
                          struct wl_resource *resource, uint32_t callback)
{
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
    struct mw_frame_cb *__single cb;

    if (!surface)
        return;
    cb = calloc(1, sizeof *cb);
    if (!cb)
        return;
    cb->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_callback_interface, 1, callback));
    HC_WL_VOID(wl_resource_set_implementation(cb->resource, NULL, cb, frame_cb_destroyed));
    wl_list_insert(&surface->frame_callbacks, &cb->link);
 }

static void surface_set_opaque_region(struct wl_client *client,
                                      struct wl_resource *resource,
                                      struct wl_resource *region)
{
    (void)client; (void)resource; (void)region;
 }

static void surface_set_input_region(struct wl_client *client,
                                     struct wl_resource *resource,
                                     struct wl_resource *region)
{
    (void)client; (void)resource; (void)region;
 }

static void send_enter_if_needed(struct mw_surface *surface)
{
    struct wl_resource *__single output;

    if (surface->enter_sent)
        return;
    struct mw_compositor *__single comp = ((struct mw_compositor *__single)(surface->comp));
    if (!comp)
        return;
    output = output_for_client(comp,
                               HC_WL_EXPR(struct wl_client *,
                                   wl_resource_get_client(surface->resource)));
    if (!output)
        return;
    HC_WL_VOID(wl_surface_send_enter(surface->resource, output));
    HC_WL_VOID(wl_output_send_done(output));
    surface->enter_sent = 1;
 }

static void send_xdg_configure(struct mw_surface *surface)
{
    struct mw_xdg_surface *__single xdg = ((struct mw_xdg_surface *__single)(surface->xdg_surface));
    struct mw_compositor *__single comp = ((struct mw_compositor *__single)(surface->comp));
    struct wl_array states;
    uint32_t serial;

    if (!xdg || xdg->configured || !comp)
        return;

    if (xdg->toplevel) {
        wl_array_init(&states);
        HC_WL_VOID(xdg_toplevel_send_configure(xdg->toplevel->resource, 0, 0, &states));
        wl_array_release(&states);
    } else if (xdg->popup) {
        HC_WL_VOID(xdg_popup_send_configure(xdg->popup->resource,
                                            xdg->popup->x, xdg->popup->y,
                                            xdg->popup->w, xdg->popup->h));
    }

    serial = HC_WL_EXPR(uint32_t, wl_display_next_serial(comp->display));
    HC_WL_VOID(xdg_surface_send_configure(xdg->resource, serial));

    send_enter_if_needed(surface);
    if (xdg->toplevel)
        xdg->toplevel->configured = 1;
    xdg->configured = 1;
 }

static void surface_commit(struct wl_client *client,
                           struct wl_resource *resource)
{
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
    struct mw_compositor *__single comp;
    struct mw_xdg_surface *__single xdg;

    (void)client;
    if (!surface)
        return;
    comp = ((struct mw_compositor *__single)(surface->comp));
    xdg = ((struct mw_xdg_surface *__single)(surface->xdg_surface));
    if (!comp)
        return;
    comp->n_commits++;

    if (surface->pending_attach) {
        struct mw_buffer *__single buf;
        int is_null = (surface->pending_buffer == NULL);

        surface->pending_attach = 0;

        if (!is_null && xdg && !xdg->acked) {
            HC_WL_VOID(wl_resource_post_error(xdg->resource,
                       XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,
                       "attached a buffer before configure event"));
            return;
        }

        if (!comp->opt_hold_buffers &&
            surface->buffer && surface->buffer != surface->pending_buffer)
            HC_WL_VOID(wl_buffer_send_release(surface->buffer));

        surface->buffer = surface->pending_buffer;
        surface->pending_buffer = NULL;

        buf = surface->buffer ? HC_DATA(struct mw_buffer, surface->buffer) : NULL;
        if (surface->buffer && buf) {
            surface->buf_w = buf->width;
            surface->buf_h = buf->height;
            int was_mapped = surface->mapped;
            if (!was_mapped)
                surface->map_seq = ++comp->map_seq;
            surface->mapped = 1;
            if (surface->is_popup) {
                comp->popup_surface = surface;
            } else if (surface->is_toplevel) {
                if (!was_mapped) comp->popup_surface = NULL;
                comp->last_toplevel = surface;
            }
            if (!was_mapped)
                comp->n_mapped++;
            if (!was_mapped && comp->action_count > 0)
                script_gate_kick(comp);
        } else {
            if (surface->mapped)
                comp->n_unmapped++;
            surface->mapped = 0;
            surface->buf_w = surface->buf_h = 0;
            if (comp->popup_surface == surface)
                comp->popup_surface = NULL;
            drop_input_focus(surface);
            if (xdg && !(comp->opt_kwin_remap && surface->is_popup)) {
                xdg->acked = 0;
                xdg->configured = 0;
            }
        }
    }

    if (xdg)
        send_xdg_configure(surface);

    send_enter_if_needed(surface);
    fire_frame_callbacks(surface);
 }

static void surface_set_buffer_transform(struct wl_client *client,
                                         struct wl_resource *resource,
                                         int32_t transform)
{
    (void)client; (void)resource; (void)transform;
 }

static void surface_set_buffer_scale(struct wl_client *client,
                                     struct wl_resource *resource,
                                     int32_t scale)
{
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
    (void)client;
    if (scale > 0 && surface)
        surface->buffer_scale = scale;
 }

static void surface_damage_buffer(struct wl_client *client,
                                  struct wl_resource *resource,
                                  int32_t x, int32_t y, int32_t width,
                                  int32_t height)
{
    (void)client; (void)resource; (void)x; (void)y; (void)width; (void)height;
 }

static void surface_offset(struct wl_client *client,
                           struct wl_resource *resource, int32_t x, int32_t y)
{
    (void)client; (void)resource; (void)x; (void)y;
 }

static void surface_get_release(struct wl_client *client,
                                struct wl_resource *resource,
                                uint32_t callback)
{
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
    struct mw_frame_cb *__single cb;

    if (!surface)
        return;
    cb = calloc(1, sizeof *cb);
    if (!cb)
        return;
    cb->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_callback_interface, 1, callback));
    HC_WL_VOID(wl_resource_set_implementation(cb->resource, NULL, cb, frame_cb_destroyed));
    struct mw_compositor *__single comp = ((struct mw_compositor *__single)(surface->comp));
    if (!comp)
        return;
    wl_list_insert(comp->pending_frame_cbs.prev, &cb->link);
    arm_frame_timer(comp);
 }

static const struct wl_surface_interface surface_implementation = {
	.destroy = surface_destroy,
	.attach = surface_attach,
	.damage = surface_damage,
	.frame = surface_frame,
	.set_opaque_region = surface_set_opaque_region,
	.set_input_region = surface_set_input_region,
	.commit = surface_commit,
	.set_buffer_transform = surface_set_buffer_transform,
	.set_buffer_scale = surface_set_buffer_scale,
	.damage_buffer = surface_damage_buffer,
	.offset = surface_offset,
	.get_release = surface_get_release,
};

static void region_destroy(struct wl_client *client,
                           struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void region_add(struct wl_client *client, struct wl_resource *resource,
                       int32_t x, int32_t y, int32_t width, int32_t height)
{
    (void)client; (void)resource; (void)x; (void)y; (void)width; (void)height;
 }

static void region_subtract(struct wl_client *client,
                            struct wl_resource *resource,
                            int32_t x, int32_t y, int32_t width, int32_t height)
{
    (void)client; (void)resource; (void)x; (void)y; (void)width; (void)height;
 }

static const struct wl_region_interface region_implementation = {
	.destroy = region_destroy,
	.add = region_add,
	.subtract = region_subtract,
};

static void compositor_create_surface(struct wl_client *client,
                                      struct wl_resource *resource,
                                      uint32_t id)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_surface *__single surface = ((struct mw_surface *__single)(calloc(1, sizeof *surface)));

    if (!surface || !comp)
        return;
    surface->comp = comp;
    surface->buffer_scale = 1;
    wl_list_init(&surface->frame_callbacks);
    wl_list_insert(&comp->surfaces, &surface->link);

    surface->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_surface_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(surface->resource, &surface_implementation,
                                               surface, surface_destroyed));
 }

static void compositor_create_region(struct wl_client *client,
                                     struct wl_resource *resource, uint32_t id)
{
    struct wl_resource *__single region = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_region_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(region, &region_implementation, NULL, NULL));
 }

static void compositor_release(struct wl_client *client,
                               struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_compositor_interface compositor_implementation = {
	.create_surface = compositor_create_surface,
	.create_region = compositor_create_region,
	.release = compositor_release,
};

static void bind_compositor(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id)
{
    struct wl_resource *__single resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_compositor_interface, MIN(version, 5), id));
    HC_WL_VOID(wl_resource_set_implementation(resource, &compositor_implementation, data, NULL));
 }

/* ------------------------------------------------------------------ */
/* wl_shm                                                              */
/* ------------------------------------------------------------------ */

/* Scans the intrusive surface list with the audited list macro to clear
 * dangling buffer references. */
static void buffer_destroyed(struct wl_resource *resource)
{__unsafe { 
	struct mw_buffer *__single buf = ((struct mw_buffer *__single)(wl_resource_get_user_data(resource)));
	struct mw_surface *__single surface;

	if (!buf)
		return;
	/* Drop any surface references so we never touch a dead buffer. */
	if (buf->comp) {
		MW_WL_LIST_FOR_EACH(surface, &buf->comp->surfaces, link) {
			if (surface->pending_buffer == resource) {
				surface->pending_buffer = NULL;
				surface->pending_attach = 0;
			}
			if (surface->buffer == resource) {
				surface->buffer = NULL;
				surface->mapped = 0;
				surface->buf_w = surface->buf_h = 0;
			}
		}
	}
	if (buf->fd >= 0)
		close(buf->fd);
	free(buf);
 }}

static void buffer_destroy(struct wl_client *client,
                           struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_buffer_interface buffer_implementation = {
	.destroy = buffer_destroy,
};

static void shm_pool_create_buffer(struct wl_client *client,
                                   struct wl_resource *resource, uint32_t id,
                                   int32_t offset, int32_t width, int32_t height,
                                   int32_t stride, uint32_t format)
{
    struct mw_pool *__single pool = HC_DATA(struct mw_pool, resource);
    struct mw_buffer *__single buf;

    if (!pool)
        return;
    buf = calloc(1, sizeof *buf);
    if (!buf)
        return;
    buf->fd = dup(pool->fd);
    buf->comp = pool->comp;
    buf->offset = offset;
    buf->width = width;
    buf->height = height;
    buf->stride = stride;
    buf->format = format;

    buf->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_buffer_interface, 1, id));
    HC_WL_VOID(wl_resource_set_implementation(buf->resource, &buffer_implementation,
                                               buf, buffer_destroyed));
 }

static void shm_pool_resize(struct wl_client *client,
                            struct wl_resource *resource, int32_t size)
{
    struct mw_pool *__single pool = HC_DATA(struct mw_pool, resource);
    (void)client;
    if (pool)
        pool->size = size;
 }

static void shm_pool_destroyed(struct wl_resource *resource)
{
    struct mw_pool *__single pool = HC_DATA(struct mw_pool, resource);

    if (!pool)
        return;
    if (pool->fd >= 0)
        close(pool->fd);
    free(pool);
 }

static void shm_pool_destroy(struct wl_client *client,
                             struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_shm_pool_interface shm_pool_implementation = {
	.create_buffer = shm_pool_create_buffer,
	.destroy = shm_pool_destroy,
	.resize = shm_pool_resize,
};

static void shm_create_pool(struct wl_client *client,
                            struct wl_resource *resource, uint32_t id,
                            int32_t fd, int32_t size)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_pool *__single pool = ((struct mw_pool *__single)(calloc(1, sizeof *pool)));

    if (!pool) {
        close(fd);
        return;
    }
    pool->fd = fd;
    pool->comp = comp;
    pool->size = size;
    pool->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_shm_pool_interface, 1, id));
    HC_WL_VOID(wl_resource_set_implementation(pool->resource, &shm_pool_implementation,
                                               pool, shm_pool_destroyed));
 }

static void shm_release(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_shm_interface shm_implementation = {
	.create_pool = shm_create_pool,
	.release = shm_release,
};

static void bind_shm(struct wl_client *client, void *data,
                     uint32_t version, uint32_t id)
{
    struct wl_resource *__single resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_shm_interface, MIN(version, 2), id));
    HC_WL_VOID(wl_resource_set_implementation(resource, &shm_implementation, data, NULL));
    HC_WL_VOID(wl_shm_send_format(resource, WL_SHM_FORMAT_ARGB8888));
    HC_WL_VOID(wl_shm_send_format(resource, WL_SHM_FORMAT_XRGB8888));
 }

/* ------------------------------------------------------------------ */
/* wl_seat / wl_pointer / wl_keyboard                                  */
/* ------------------------------------------------------------------ */

static void device_destroyed(struct wl_resource *resource)
{
    struct mw_device *__single dev = HC_DATA(struct mw_device, resource);

    if (!dev)
        return;
    wl_list_remove(&dev->link);
    free(dev);
 }

static void send_keymap(struct mw_compositor *comp, struct wl_resource *keyboard)
{
    int fd;
    ssize_t written;

    if (!comp->xkb_keymap_string)
        return;
    fd = create_anon_file(comp->xkb_keymap_size);
    if (fd < 0)
        return;
    written = HC_WL_EXPR(ssize_t,
        write(fd, comp->xkb_keymap_string, comp->xkb_keymap_size));
    if (written == (ssize_t)comp->xkb_keymap_size)
        HC_WL_VOID(wl_keyboard_send_keymap(keyboard,
                    WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                    fd, (uint32_t)comp->xkb_keymap_size));
    close(fd);
 }

static const struct wl_pointer_interface pointer_implementation;
static const struct wl_keyboard_interface keyboard_implementation;
static const struct wl_touch_interface touch_implementation;

static void seat_get_pointer(struct wl_client *client,
                             struct wl_resource *resource, uint32_t id)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_device *__single dev = ((struct mw_device *__single)(calloc(1, sizeof *dev)));

    if (!dev || !comp)
        return;
    dev->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_pointer_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(dev->resource, &pointer_implementation,
                                               dev, device_destroyed));
    wl_list_insert(&comp->pointers, &dev->link);
 }

static void seat_get_keyboard(struct wl_client *client,
                              struct wl_resource *resource, uint32_t id)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_device *__single dev = ((struct mw_device *__single)(calloc(1, sizeof *dev)));

    if (!dev || !comp)
        return;
    dev->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_keyboard_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(dev->resource, &keyboard_implementation,
                                               dev, device_destroyed));
    wl_list_insert(&comp->keyboards, &dev->link);

    if (dev->resource)
        send_keymap(comp, dev->resource);
    HC_WL_VOID(wl_keyboard_send_repeat_info(dev->resource, 25, 400));
 }

static void seat_get_touch(struct wl_client *client,
                           struct wl_resource *resource, uint32_t id)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_device *__single dev = ((struct mw_device *__single)(calloc(1, sizeof *dev)));

    if (!dev || !comp)
        return;
    dev->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_touch_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(dev->resource, &touch_implementation,
                                               dev, device_destroyed));
    wl_list_insert(&comp->touches, &dev->link);
 }

static void seat_release(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_seat_interface seat_implementation = {
	.get_pointer = seat_get_pointer,
	.get_keyboard = seat_get_keyboard,
	.get_touch = seat_get_touch,
	.release = seat_release,
};

static void bind_seat(struct wl_client *client, void *data,
                      uint32_t version, uint32_t id)
{
    struct wl_resource *__single resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_seat_interface, MIN(version, 7), id));
    HC_WL_VOID(wl_resource_set_implementation(resource, &seat_implementation, data, NULL));
    HC_WL_VOID(wl_seat_send_capabilities(resource,
            WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD |
            WL_SEAT_CAPABILITY_TOUCH));
    if (HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)) >= 2)
        HC_WL_VOID(wl_seat_send_name(resource, "seat0"));
 }

static void pointer_set_cursor(struct wl_client *client,
                               struct wl_resource *resource, uint32_t serial,
                               struct wl_resource *surface,
                               int32_t hotspot_x, int32_t hotspot_y)
{
    (void)client; (void)resource; (void)serial; (void)surface;
    (void)hotspot_x; (void)hotspot_y;
 }

static void pointer_release(struct wl_client *client,
                            struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_pointer_interface pointer_implementation = {
	.set_cursor = pointer_set_cursor,
	.release = pointer_release,
};

static void keyboard_release(struct wl_client *client,
                             struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_keyboard_interface keyboard_implementation = {
	.release = keyboard_release,
};

static void touch_release(struct wl_client *client,
                          struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_touch_interface touch_implementation = {
	.release = touch_release,
};


/* ------------------------------------------------------------------ */
/* wl_output                                                           */
/* ------------------------------------------------------------------ */

static void output_release(struct wl_client *client,
                           struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct wl_output_interface output_implementation = {
	.release = output_release,
};

static void bind_output(struct wl_client *client, void *data,
                        uint32_t version, uint32_t id)
{
    struct mw_compositor *__single comp = hc_comp_from_data(data);
    uint32_t v = MIN(version, 3);
    struct mw_device *__single dev = ((struct mw_device *__single)(calloc(1, sizeof *dev)));

    if (!dev)
        return;
    dev->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &wl_output_interface, v, id));
    HC_WL_VOID(wl_resource_set_implementation(dev->resource, &output_implementation,
                                               dev, device_destroyed));
    wl_list_insert(&comp->outputs, &dev->link);

    HC_WL_VOID(wl_output_send_geometry(dev->resource, 0, 0, 0, 0,
                WL_OUTPUT_SUBPIXEL_UNKNOWN, "MW", "Headless",
                WL_OUTPUT_TRANSFORM_NORMAL));
    if (v >= 2)
        HC_WL_VOID(wl_output_send_name(dev->resource, "MW-1"));
    HC_WL_VOID(wl_output_send_mode(dev->resource,
                WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED,
                comp->width, comp->height, 60000));
    HC_WL_VOID(wl_output_send_scale(dev->resource, comp->scale > 0 ? comp->scale : 1));
    HC_WL_VOID(wl_output_send_done(dev->resource));
 }

/* ------------------------------------------------------------------ */
/* xdg_wm_base / xdg_positioner / xdg_surface / xdg_toplevel / popup   */
/* ------------------------------------------------------------------ */

static void positioner_destroyed(struct wl_resource *resource)
{
    free(HC_DATA(struct mw_positioner, resource));
 }

static void positioner_destroy(struct wl_client *client,
                               struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void positioner_set_size(struct wl_client *client,
                                struct wl_resource *resource,
                                int32_t width, int32_t height)
{
    struct mw_positioner *__single pos = HC_DATA(struct mw_positioner, resource);
    (void)client;
    if (pos) {
        pos->width = width;
        pos->height = height;
    }
 }

static void positioner_set_anchor_rect(struct wl_client *client,
                                       struct wl_resource *resource,
                                       int32_t x, int32_t y, int32_t width,
                                       int32_t height)
{
    struct mw_positioner *__single pos = HC_DATA(struct mw_positioner, resource);
    (void)client;
    if (pos) {
        pos->ax = x; pos->ay = y; pos->aw = width; pos->ah = height;
    }
 }

static void positioner_set_anchor(struct wl_client *client,
                                  struct wl_resource *resource, uint32_t anchor)
{
    struct mw_positioner *__single pos = HC_DATA(struct mw_positioner, resource);
    (void)client;
    if (pos) pos->anchor = anchor;
 }

static void positioner_set_gravity(struct wl_client *client,
                                   struct wl_resource *resource, uint32_t gravity)
{
    struct mw_positioner *__single pos = HC_DATA(struct mw_positioner, resource);
    (void)client;
    if (pos) pos->gravity = gravity;
 }

static void positioner_set_constraint_adjustment(struct wl_client *client,
                                                 struct wl_resource *resource,
                                                 uint32_t adjustment)
{
    (void)client; (void)resource; (void)adjustment;
 }

static void positioner_set_offset(struct wl_client *client,
                                  struct wl_resource *resource,
                                  int32_t x, int32_t y)
{
    struct mw_positioner *__single pos = HC_DATA(struct mw_positioner, resource);
    (void)client;
    if (pos) { pos->off_x = x; pos->off_y = y; }
 }

static void positioner_set_reactive(struct wl_client *client,
                                    struct wl_resource *resource)
{
    (void)client; (void)resource;
 }

static void positioner_set_parent_size(struct wl_client *client,
                                       struct wl_resource *resource,
                                       int32_t parent_width,
                                       int32_t parent_height)
{
    (void)client; (void)resource; (void)parent_width; (void)parent_height;
 }

static void positioner_set_parent_configure(struct wl_client *client,
                                            struct wl_resource *resource,
                                            uint32_t serial)
{
    (void)client; (void)resource; (void)serial;
 }

static const struct xdg_positioner_interface positioner_implementation = {
	.destroy = positioner_destroy,
	.set_size = positioner_set_size,
	.set_anchor_rect = positioner_set_anchor_rect,
	.set_anchor = positioner_set_anchor,
	.set_gravity = positioner_set_gravity,
	.set_constraint_adjustment = positioner_set_constraint_adjustment,
	.set_offset = positioner_set_offset,
	.set_reactive = positioner_set_reactive,
	.set_parent_size = positioner_set_parent_size,
	.set_parent_configure = positioner_set_parent_configure,
};

static void wm_base_destroy(struct wl_client *client,
                            struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void wm_base_create_positioner(struct wl_client *client,
                                      struct wl_resource *resource, uint32_t id)
{
    struct mw_positioner *__single pos = ((struct mw_positioner *__single)(calloc(1, sizeof *pos)));
    struct wl_resource *__single res;

    if (!pos)
        return;
    res = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &xdg_positioner_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(res, &positioner_implementation, pos,
                                               positioner_destroyed));
 }

/*
 * The xdg_surface / xdg_toplevel / xdg_popup implementation tables are
 * defined further down, after their handler functions.  Tentative
 * declarations here let the wm_base request handlers install them.
 */
static const struct xdg_surface_interface xdg_surface_implementation;
static const struct xdg_toplevel_interface toplevel_implementation;
static const struct xdg_popup_interface popup_implementation;
static void xdg_surface_destroyed(struct wl_resource *resource);
static void toplevel_destroyed(struct wl_resource *resource);
static void popup_destroyed(struct wl_resource *resource);

static void wm_base_get_xdg_surface(struct wl_client *client,
                                    struct wl_resource *resource, uint32_t id,
                                    struct wl_resource *surface_resource)
{
    struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
    struct mw_surface *__single surface = HC_DATA(struct mw_surface, surface_resource);
    struct mw_xdg_surface *__single xdg = ((struct mw_xdg_surface *__single)(calloc(1, sizeof *xdg)));

    if (!xdg)
        return;
    xdg->comp = comp;
    xdg->surface = surface;
    xdg->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &xdg_surface_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(xdg->resource, &xdg_surface_implementation,
                                               xdg, xdg_surface_destroyed));
    if (surface)
        surface->xdg_surface = xdg;
 }

/* The xdg_surface handlers referenced by that table are defined below. */
static void xdg_surface_destroy(struct wl_client *client,
                                struct wl_resource *resource);
static void xdg_surface_get_toplevel(struct wl_client *client,
                                     struct wl_resource *resource, uint32_t id);
static void xdg_surface_get_popup(struct wl_client *client,
                                  struct wl_resource *resource, uint32_t id,
                                  struct wl_resource *parent,
                                  struct wl_resource *positioner);
static void xdg_surface_set_window_geometry(struct wl_client *client,
                                            struct wl_resource *resource,
                                            int32_t x, int32_t y,
                                            int32_t width, int32_t height);
static void xdg_surface_ack_configure(struct wl_client *client,
                                      struct wl_resource *resource,
                                      uint32_t serial);

static const struct xdg_surface_interface xdg_surface_implementation = {
	.destroy = xdg_surface_destroy,
	.get_toplevel = xdg_surface_get_toplevel,
	.get_popup = xdg_surface_get_popup,
	.set_window_geometry = xdg_surface_set_window_geometry,
	.ack_configure = xdg_surface_ack_configure,
};

static void wm_base_pong(struct wl_client *client, struct wl_resource *resource,
                         uint32_t serial)
{
    (void)client; (void)resource; (void)serial;
 }

static const struct xdg_wm_base_interface wm_base_implementation = {
	.destroy = wm_base_destroy,
	.create_positioner = wm_base_create_positioner,
	.get_xdg_surface = wm_base_get_xdg_surface,
	.pong = wm_base_pong,
};

/* ------------------------------------------------------------------ */
/* zxdg_decoration_manager_v1                                          */
/*                                                                     */
/* A modern compositor -- KWin included -- draws the frame, the        */
/* titlebar and owns interactive resizing, and tells the client so     */
/* through this protocol.  The shim asks for server-side decorations   */
/* and then leaves the whole frame to us.                              */
/* ------------------------------------------------------------------ */

static void deco_destroy(struct wl_client *client, struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void deco_set_mode(struct wl_client *client, struct wl_resource *resource,
                          uint32_t mode)
{
    struct mw_xdg_toplevel *__single toplevel = HC_DATA(struct mw_xdg_toplevel, resource);
    uint32_t answer;
    (void)client;

    answer = ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
    (void)mode;
    if (toplevel)
        toplevel->deco = resource;
    HC_WL_VOID(zxdg_toplevel_decoration_v1_send_configure(resource, answer));
 }

static const struct zxdg_toplevel_decoration_v1_interface deco_implementation = {
	.destroy = deco_destroy,
	.set_mode = deco_set_mode,
};

static void deco_manager_destroy(struct wl_client *client,
                                 struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void deco_manager_get(struct wl_client *client,
                             struct wl_resource *resource, uint32_t id,
                             struct wl_resource *toplevel_resource)
{
    struct mw_xdg_toplevel *__single toplevel = HC_DATA(struct mw_xdg_toplevel, toplevel_resource);
    struct wl_resource *__single deco = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &zxdg_toplevel_decoration_v1_interface, 1, id));

    (void)resource;

    if (!deco)
        return;
    HC_WL_VOID(wl_resource_set_implementation(deco, &deco_implementation, toplevel,
                                               NULL));
    if (toplevel)
        toplevel->deco = deco;
 }

static const struct zxdg_decoration_manager_v1_interface deco_manager_implementation = {
	.destroy = deco_manager_destroy,
	.get_toplevel_decoration = deco_manager_get,
};

static void bind_deco_manager(struct wl_client *client, void *data,
                              uint32_t version, uint32_t id)
{
    struct wl_resource *__single resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &zxdg_decoration_manager_v1_interface, MIN(version, 1), id));
    HC_WL_VOID(wl_resource_set_implementation(resource, &deco_manager_implementation,
                                               data, NULL));
    (void)version;
 }

static void bind_wm_base(struct wl_client *client, void *data,
                         uint32_t version, uint32_t id)
{
    struct wl_resource *__single resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &xdg_wm_base_interface, MIN(version, 6), id));
    HC_WL_VOID(wl_resource_set_implementation(resource, &wm_base_implementation, data, NULL));
 }

static void xdg_surface_destroyed(struct wl_resource *resource)
{
    struct mw_xdg_surface *__single xdg = HC_DATA(struct mw_xdg_surface, resource);

    if (!xdg)
        return;
    if (xdg->surface)
        xdg->surface->xdg_surface = NULL;
    if (xdg->toplevel)
        xdg->toplevel->xdg_surface = NULL;
    if (xdg->popup)
        xdg->popup->xdg_surface = NULL;
    free(xdg);
 }

static void xdg_surface_destroy(struct wl_client *client,
                                struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void xdg_surface_get_toplevel(struct wl_client *client,
                                     struct wl_resource *resource, uint32_t id)
{
    struct mw_xdg_surface *__single xdg = HC_DATA(struct mw_xdg_surface, resource);
    struct mw_xdg_toplevel *__single toplevel = ((struct mw_xdg_toplevel *__single)(calloc(1, sizeof *toplevel)));

    if (!xdg || !toplevel)
        return;
    toplevel->comp = xdg->comp;
    toplevel->xdg_surface = xdg;
    toplevel->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &xdg_toplevel_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(toplevel->resource, &toplevel_implementation,
                                               toplevel, toplevel_destroyed));
    xdg->toplevel = toplevel;
    if (xdg->surface)
        xdg->surface->is_toplevel = 1;
 }

/* Place a popup as xdg_positioner describes, without constraint
 * adjustment: the anchor point on the anchor rectangle, the popup on the
 * gravity side of it, then the offset.  Relative to the parent's window
 * geometry. */
static void positioner_place(const struct mw_positioner *pos, int32_t w,
                             int32_t h, int32_t *x, int32_t *y)
{
    int32_t px = pos->ax + pos->aw / 2, py = pos->ay + pos->ah / 2;

    switch (pos->anchor) {
    case XDG_POSITIONER_ANCHOR_LEFT: case XDG_POSITIONER_ANCHOR_TOP_LEFT:
    case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
        px = pos->ax; break;
    case XDG_POSITIONER_ANCHOR_RIGHT: case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
        px = pos->ax + pos->aw; break;
    }
    switch (pos->anchor) {
    case XDG_POSITIONER_ANCHOR_TOP: case XDG_POSITIONER_ANCHOR_TOP_LEFT:
    case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
        py = pos->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM: case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
        py = pos->ay + pos->ah; break;
    }
    switch (pos->gravity) {
    case XDG_POSITIONER_GRAVITY_LEFT: case XDG_POSITIONER_GRAVITY_TOP_LEFT:
    case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
        *x = px - w; break;
    case XDG_POSITIONER_GRAVITY_RIGHT: case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
    case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
        *x = px; break;
    default:
        *x = px - w / 2; break;
    }
    switch (pos->gravity) {
    case XDG_POSITIONER_GRAVITY_TOP: case XDG_POSITIONER_GRAVITY_TOP_LEFT:
    case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
        *y = py - h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM: case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
    case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
        *y = py; break;
    default:
        *y = py - h / 2; break;
    }
    *x += pos->off_x;
    *y += pos->off_y;
 }

static void xdg_surface_get_popup(struct wl_client *client,
                                  struct wl_resource *resource, uint32_t id,
                                  struct wl_resource *parent,
                                  struct wl_resource *positioner)
{
    struct mw_xdg_surface *__single xdg = HC_DATA(struct mw_xdg_surface, resource);
    struct mw_positioner *__single pos = positioner ? HC_DATA(struct mw_positioner, positioner) : NULL;
    struct mw_popup *__single popup = ((struct mw_popup *__single)(calloc(1, sizeof *popup)));
    int32_t w, h;

    if (!xdg || !popup)
        return;
    popup->comp = xdg->comp;
    popup->xdg_surface = xdg;
    if (xdg->surface) xdg->surface->is_popup = 1;
    popup->resource = HC_WL_EXPR(struct wl_resource *,
        wl_resource_create(client, &xdg_popup_interface,
                           HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
    HC_WL_VOID(wl_resource_set_implementation(popup->resource, &popup_implementation,
                                               popup, popup_destroyed));
    xdg->popup = popup;

    w = pos && pos->width > 0 ? pos->width : 1;
    h = pos && pos->height > 0 ? pos->height : 1;
    popup->w = w;
    popup->h = h;
    if (pos)
        positioner_place(pos, w, h, &popup->x, &popup->y);
    popup->parent = parent ? HC_DATA(const struct mw_xdg_surface, parent) : NULL;

    if (xdg->surface)
        send_enter_if_needed(xdg->surface);
 }

static void xdg_surface_set_window_geometry(struct wl_client *client,
                                            struct wl_resource *resource,
                                            int32_t x, int32_t y,
                                            int32_t width, int32_t height)
{
    struct mw_xdg_surface *__single xdg = HC_DATA(struct mw_xdg_surface, resource);
    (void)client;
    if (!xdg || !xdg->surface)
        return;
    xdg->surface->geom_x = x;
    xdg->surface->geom_y = y;
    xdg->surface->geom_w = width;
    xdg->surface->geom_h = height;
 }

static void xdg_surface_ack_configure(struct wl_client *client,
                                      struct wl_resource *resource,
                                      uint32_t serial)
{
    struct mw_xdg_surface *__single xdg = HC_DATA(struct mw_xdg_surface, resource);
    (void)client; (void)serial;
    if (xdg) {
        xdg->acked = 1;
        struct mw_compositor *__single comp = ((struct mw_compositor *__single)(xdg->comp));
        if (comp)
            comp->n_configured++;
    }
 }

static void toplevel_destroyed(struct wl_resource *resource)
{
    struct mw_xdg_toplevel *__single toplevel = HC_DATA(struct mw_xdg_toplevel, resource);

    if (!toplevel)
        return;
    if (toplevel->xdg_surface)
        toplevel->xdg_surface->toplevel = NULL;
    free(toplevel->title);
    free(toplevel->app_id);
    free(toplevel);
 }

static void toplevel_destroy(struct wl_client *client,
                             struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void toplevel_set_parent(struct wl_client *client,
                                struct wl_resource *resource,
                                struct wl_resource *parent)
{
    (void)client; (void)resource; (void)parent;
 }

static void toplevel_set_title(struct wl_client *client,
                               struct wl_resource *resource,
                               const char *title)
{
    struct mw_xdg_toplevel *__single toplevel = HC_DATA(struct mw_xdg_toplevel, resource);
    (void)client;
    if (!toplevel)
        return;
    free(toplevel->title);
    toplevel->title = title ? mw_strdup(title) : NULL;
 }

static void toplevel_set_app_id(struct wl_client *client,
                                struct wl_resource *resource,
                                const char *app_id)
{
    struct mw_xdg_toplevel *__single toplevel = HC_DATA(struct mw_xdg_toplevel, resource);
    (void)client;
    if (!toplevel)
        return;
    free(toplevel->app_id);
    toplevel->app_id = app_id ? mw_strdup(app_id) : NULL;
 }

static void toplevel_show_window_menu(struct wl_client *client,
                                      struct wl_resource *resource,
                                      struct wl_resource *seat, uint32_t serial,
                                      int32_t x, int32_t y)
{
    (void)client; (void)resource; (void)seat; (void)serial; (void)x; (void)y;
 }

static void toplevel_move(struct wl_client *client,
                          struct wl_resource *resource,
                          struct wl_resource *seat, uint32_t serial)
{
    (void)client; (void)resource; (void)seat; (void)serial;
 }

static void toplevel_resize(struct wl_client *client,
                            struct wl_resource *resource,
                            struct wl_resource *seat, uint32_t serial,
                            uint32_t edges)
{
    (void)client; (void)resource; (void)seat; (void)serial; (void)edges;
 }

static void toplevel_set_max_size(struct wl_client *client,
                                  struct wl_resource *resource,
                                  int32_t width, int32_t height)
{
    (void)client; (void)resource; (void)width; (void)height;
 }

static void toplevel_set_min_size(struct wl_client *client,
                                  struct wl_resource *resource,
                                  int32_t width, int32_t height)
{
    (void)client; (void)resource; (void)width; (void)height;
 }

static void toplevel_set_maximized(struct wl_client *client,
                                   struct wl_resource *resource)
{
    (void)client; (void)resource;
 }

static void toplevel_unset_maximized(struct wl_client *client,
                                     struct wl_resource *resource)
{
    (void)client; (void)resource;
 }

static void toplevel_set_fullscreen(struct wl_client *client,
                                    struct wl_resource *resource,
                                    struct wl_resource *output)
{
    (void)client; (void)resource; (void)output;
 }

static void toplevel_unset_fullscreen(struct wl_client *client,
                                      struct wl_resource *resource)
{
    (void)client; (void)resource;
 }

static void toplevel_set_minimized(struct wl_client *client,
                                   struct wl_resource *resource)
{
    (void)client; (void)resource;
 }

static const struct xdg_toplevel_interface toplevel_implementation = {
	.destroy = toplevel_destroy,
	.set_parent = toplevel_set_parent,
	.set_title = toplevel_set_title,
	.set_app_id = toplevel_set_app_id,
	.show_window_menu = toplevel_show_window_menu,
	.move = toplevel_move,
	.resize = toplevel_resize,
	.set_max_size = toplevel_set_max_size,
	.set_min_size = toplevel_set_min_size,
	.set_maximized = toplevel_set_maximized,
	.unset_maximized = toplevel_unset_maximized,
	.set_fullscreen = toplevel_set_fullscreen,
	.unset_fullscreen = toplevel_unset_fullscreen,
	.set_minimized = toplevel_set_minimized,
};

static void popup_destroyed(struct wl_resource *resource)
{
    struct mw_popup *__single popup = HC_DATA(struct mw_popup, resource);

    if (!popup)
        return;
    if (popup->xdg_surface)
        popup->xdg_surface->popup = NULL;
    free(popup);
 }

static void popup_destroy(struct wl_client *client,
                          struct wl_resource *resource)
{
    (void)client;
    HC_WL_VOID(wl_resource_destroy(resource));
 }

static void popup_grab(struct wl_client *client, struct wl_resource *resource,
                       struct wl_resource *seat, uint32_t serial)
{
    (void)client; (void)resource; (void)seat; (void)serial;
 }

static void popup_reposition(struct wl_client *client,
                             struct wl_resource *resource,
                             struct wl_resource *positioner, uint32_t token)
{
    (void)client; (void)resource; (void)positioner;
    HC_WL_VOID(xdg_popup_send_repositioned(resource, token));
 }

static const struct xdg_popup_interface popup_implementation = {
	.destroy = popup_destroy,
	.grab = popup_grab,
	.reposition = popup_reposition,
};


/* ------------------------------------------------------------------ */
/* Timers                                                              */
/* ------------------------------------------------------------------ */

static int timeout_func(void *data)
{
    capture_and_exit(hc_comp_from_data(data));
    return 0;
 }

/* Write P0001.png, P0002.png, ... at a fixed interval without ending the run,
 * so a long-lived client can be recorded as a frame sequence. */
/* Formats the capture path into a stack buffer and hands it to the capture
 * helper; the legacy string-retention boundary stays audited here. */
static int capture_timer_func(void *data)
{__unsafe {
	struct mw_compositor *__single comp = ((struct mw_compositor *__single)(data));
	char path[1024];

	if (comp->captured || !comp->capture_prefix)
		return 0;
	snprintf(path, sizeof path, "%s%04d.png", comp->capture_prefix,
		 ++comp->capture_count);
	save_screenshot_path(comp, path);
	wl_event_source_timer_update(comp->capture_timer, comp->capture_every_ms);
	return 0;
 }}

/* Reads stdin notification bytes through the legacy raw fd/buffer ABI. */
static int stdin_func(int fd, uint32_t mask, void *data)
{__unsafe { 
	struct mw_compositor *__single comp = ((struct mw_compositor *__single)(data));
	char buf[512];
	ssize_t n;

	(void)mask;
	n = read(fd, buf, sizeof buf);
	if (n > 0) {
		capture_and_exit(comp);
	} else if (n == 0) {
		if (comp->stdin_source) {
			wl_event_source_remove(comp->stdin_source);
			comp->stdin_source = NULL;
		}
	}
	return 0;
 }}

static int signal_func(int signal_number, void *data)
{
    struct mw_compositor *__single comp = hc_comp_from_data(data);
    (void)signal_number;
    HC_WL_VOID(wl_display_terminate(comp->display));
    return 0;
 }

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/* Legacy printf-format usage text with raw C-string arguments. */
static void usage(const char *argv0)
{__unsafe { 
	fprintf(stderr,
		"usage: %s [--socket NAME] [--size WxH] [--scale N] [--timeout SECONDS]\n"
		"          [--output FILE] [--input FILE]\n"
		"\n"
		"  --socket NAME   Wayland socket in $XDG_RUNTIME_DIR\n"
		"                  (default: $WAYLAND_DISPLAY or \"%s\")\n"
		"  --size WxH      toplevel configure size (default %dx%d)\n"
		"  --scale N       advertise wl_output scale N (HiDPI); default 1\n"
		"  --timeout SEC   seconds before the screenshot (default %d)\n"
		"  --output FILE   PNG path (default %s)\n"
		"  --capture-prefix P   also write P0001.png every --capture-every ms\n"
		"  --capture-every MS   periodic capture interval (default 0 = off)\n"
		"  --capture-smallest   screenshot the smallest toplevel (a dialog)\n"
		"                       instead of the largest\n"
		"  --trace         protocol trace on stderr\n"
		"\n"
		"  Behaving like other compositors, to exercise client fallbacks:\n"
		"  --no-decoration        no xdg-decoration (GNOME/Mutter)\n"
		"  --no-primary-selection no primary-selection protocol\n"
		"  --no-text-input        no text-input-v3 (no input method)\n"
		"  --hold-buffers         never release a replaced buffer (slow KWin)\n"
		"  --kwin-remap           no fresh configure for a re-mapped popup (KWin)\n"
		"  --ime-preedit TEXT     canned input-method preedit (default \"ni\")\n"
		"  --ime-commit TEXT      canned commit (default 你好)\n"
		"  --ime-no-commit        hold the preedit, never commit\n"
		"  --input FILE    replay a script before the screenshot:\n"
		"                    motion X Y\n"
		"                    button PRESS|RELEASE BUTTON\n"
		"                    key PRESS|RELEASE KEYCODE\n"
		"                    axis vertical|horizontal NOTCHES\n"
		"                    frame\n"
		"                    touch X Y\n"
		"                    resize W H | resize_begin W H\n"
		"                    popupdone\n"
		"                    sleep MS          (delay before the next step)\n"
		"                    wait mapped|unmapped|configure|commit [MS]\n"
		"                                      (until the client does that,\n"
		"                                       default %d ms, else fail)\n"
		"                    wait popup|nopopup [MS]\n"
		"                                      (until a popup is / is not up)\n"
		"                    mark TEXT         (print \"HC: mark TEXT\" on stderr)\n"
		"                    screenshot\n"
		"\n"
		"Exit status: 0; %d bad script; %d a wait timed out;\n"
		"%d scripted input but no window was ever mapped.\n",
		argv0, DEFAULT_SOCKET, DEFAULT_WIDTH, DEFAULT_HEIGHT,
		DEFAULT_TIMEOUT, DEFAULT_OUTPUT, WAIT_DEFAULT_MS,
		HC_EXIT_SCRIPT, HC_EXIT_WAIT, HC_EXIT_NOWINDOW);
 }}

/* Process entry point: builds the compositor, binds Wayland globals/event
 * sources from raw argv and runs the event loop; audited setup boundary. */
int main(int argc, char **argv)
{__unsafe { 
	struct mw_compositor comp;
	const char *__single socket_name = mw_cstr(NULL);
	const char *__single input_path = mw_cstr(NULL);
	int no_primary = 0, no_text_input = 0, no_decoration = 0;
	int i;

	mw_memset(&comp, 0, sizeof comp);
	comp.width = DEFAULT_WIDTH;
	comp.height = DEFAULT_HEIGHT;
	comp.scale = 1;
	comp.timeout = DEFAULT_TIMEOUT;
	comp.output_path = DEFAULT_OUTPUT;
	comp.ime_preedit = "ni";
	comp.ime_commit = "\xe4\xbd\xa0\xe5\xa5\xbd";   /* 你好 */

	for (i = 1; i < argc; i++) {
		if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--socket") && i + 1 < argc) {
			socket_name = mw_cstr(((char * *__unsafe_indexable)(argv))[++i]);
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--size") && i + 1 < argc) {
			int w, h;
			if (sscanf(((char * *__unsafe_indexable)(argv))[++i], "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0) {
				fprintf(stderr, "headless-compositor: bad --size\n");
				return 2;
			}
			comp.width = w;
			comp.height = h;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--timeout") && i + 1 < argc) {
			comp.timeout = mw_parse_int(((char * *__unsafe_indexable)(argv))[++i]);
			if (comp.timeout < 0)
				comp.timeout = 0;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--scale") && i + 1 < argc) {
			comp.scale = mw_parse_int(((char * *__unsafe_indexable)(argv))[++i]);
			if (comp.scale < 1)
				comp.scale = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--output") && i + 1 < argc) {
			comp.output_path = ((char * *__unsafe_indexable)(argv))[++i];
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--input") && i + 1 < argc) {
			input_path = mw_cstr(((char * *__unsafe_indexable)(argv))[++i]);
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--capture-prefix") && i + 1 < argc) {
			comp.capture_prefix = ((char * *__unsafe_indexable)(argv))[++i];
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--capture-every") && i + 1 < argc) {
			comp.capture_every_ms = mw_parse_int(((char * *__unsafe_indexable)(argv))[++i]);
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--trace")) {
			hc_trace = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--capture-smallest")) {
			comp.opt_capture_smallest = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--hold-buffers")) {
			comp.opt_hold_buffers = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--kwin-remap")) {
			comp.opt_kwin_remap = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--no-decoration")) {
			no_decoration = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--no-primary-selection")) {
			no_primary = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--no-text-input")) {
			no_text_input = 1;
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--ime-preedit") && i + 1 < argc) {
			comp.ime_preedit = ((char * *__unsafe_indexable)(argv))[++i];
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--ime-commit") && i + 1 < argc) {
			comp.ime_commit = ((char * *__unsafe_indexable)(argv))[++i];
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--ime-no-commit")) {
			comp.ime_commit = "";
		} else if (!strcmp(((char * *__unsafe_indexable)(argv))[i], "--help") || !strcmp(((char * *__unsafe_indexable)(argv))[i], "-h")) {
			usage(((char * *__unsafe_indexable)(argv))[0]);
			return 0;
		} else {
			fprintf(stderr, "headless-compositor: unknown argument '%s'\n",
				((char * *__unsafe_indexable)(argv))[i]);
			usage(((char * *__unsafe_indexable)(argv))[0]);
			return 2;
		}
	}
	comp.input_path = input_path;

	if (!socket_name || !*socket_name)
		socket_name = mw_getenv("WAYLAND_DISPLAY");
	if (!socket_name || !*socket_name)
		socket_name = DEFAULT_SOCKET;
	comp.socket_name = mw_strdup(socket_name);
	if (!comp.socket_name)
		return 1;

	signal(SIGPIPE, SIG_IGN);

	wl_list_init(&comp.surfaces);
	wl_list_init(&comp.pointers);
	wl_list_init(&comp.input_observers);
	wl_list_init(&comp.keyboards);
	wl_list_init(&comp.touches);
	wl_list_init(&comp.outputs);
	wl_list_init(&comp.data_devices);
	wl_list_init(&comp.primary_devices);
	wl_list_init(&comp.pending_frame_cbs);

	comp.display = wl_display_create();
	if (!comp.display) {
		fprintf(stderr, "headless-compositor: wl_display_create failed\n");
		return 1;
	}
	comp.loop = wl_display_get_event_loop(comp.display);

	/* A real, compiled xkb keymap for wl_keyboard.keymap. */
	comp.xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (comp.xkb_context) {
		struct xkb_rule_names names;
		mw_memset(&names, 0, sizeof names);
		comp.xkb_keymap = xkb_keymap_new_from_names(comp.xkb_context,
				&names, XKB_KEYMAP_COMPILE_NO_FLAGS);
	}
	if (comp.xkb_keymap) {
		comp.xkb_keymap_string = xkb_keymap_get_as_string(comp.xkb_keymap,
						XKB_KEYMAP_FORMAT_TEXT_V1);
		if (comp.xkb_keymap_string)
			comp.xkb_keymap_size =
				strlen(comp.xkb_keymap_string) + 1;
	}
	if (!comp.xkb_keymap_string)
		fprintf(stderr,
			"headless-compositor: warning: no xkb keymap available\n");

	wl_global_create(comp.display, &wl_compositor_interface, 5, &comp,
			 bind_compositor);
	wl_global_create(comp.display, &wl_shm_interface, 2, &comp, bind_shm);
	wl_global_create(comp.display, &wl_seat_interface, 7, &comp, bind_seat);
	wl_global_create(comp.display, &wl_data_device_manager_interface, 3,
			 &comp, bind_data_device_manager);
	if (!no_primary)
		wl_global_create(comp.display,
				 &zwp_primary_selection_device_manager_v1_interface,
				 1, &comp, bind_primary_manager);
	wl_global_create(comp.display, &wp_viewporter_interface, 1, &comp,
			 bind_viewporter);
	wl_global_create(comp.display, &wp_pointer_warp_v1_interface, 1, &comp,
			 bind_pointer_warp);
	wl_global_create(comp.display, &xdg_activation_v1_interface, 1, &comp,
			 bind_activation);
	wl_global_create(comp.display, &ext_input_observation_manager_v1_interface,
			 1, &comp, bind_input_observation);
	/* Text-input v3 (the shim's XIM bridge).  --no-text-input mimics a
	 * compositor without it, so the local XIM fallback stays testable. */
	if (!no_text_input)
		wl_global_create(comp.display, &zwp_text_input_manager_v3_interface,
				 1, &comp, bind_text_input_manager);
	wl_global_create(comp.display, &wl_output_interface, 3, &comp, bind_output);
	/* --no-decoration mimics a compositor without xdg-decoration (GNOME/Mutter,
	 * for instance), so the client-side fallback path stays testable. */
	if (!no_decoration)
		wl_global_create(comp.display, &zxdg_decoration_manager_v1_interface,
				 1, &comp, bind_deco_manager);
	wl_global_create(comp.display, &xdg_wm_base_interface, 6, &comp,
			 bind_wm_base);

	if (wl_display_add_socket(comp.display, comp.socket_name) < 0) {
		fprintf(stderr,
			"headless-compositor: cannot create socket '%s': %s "
			"(is XDG_RUNTIME_DIR set?)\n",
			comp.socket_name, strerror(errno));
		return 1;
	}

	if (comp.input_path && parse_script(&comp, comp.input_path) != 0) {
		free(comp.actions);
		wl_display_destroy(comp.display);   /* also unlinks the socket */
		return HC_EXIT_SCRIPT;
	}

	comp.timeout_timer = wl_event_loop_add_timer(comp.loop, timeout_func, &comp);
	if (comp.timeout_timer)
		wl_event_source_timer_update(comp.timeout_timer, comp.timeout * 1000);
	comp.frame_timer = wl_event_loop_add_timer(comp.loop, frame_timer_func, &comp);
	comp.script_timer = wl_event_loop_add_timer(comp.loop, script_timer_func, &comp);
	if (comp.capture_every_ms > 0 && comp.capture_prefix) {
		comp.capture_timer = wl_event_loop_add_timer(comp.loop,
				capture_timer_func, &comp);
		if (comp.capture_timer)
			wl_event_source_timer_update(comp.capture_timer,
					comp.capture_every_ms);
	}
	if (comp.action_count > 0) {
		comp.script_gate_start_ms = now_ms();
		comp.script_gate = wl_event_loop_add_timer(comp.loop,
							   script_gate_func, &comp);
		if (comp.script_gate)
			wl_event_source_timer_update(comp.script_gate,
						     SCRIPT_START_MS);
	}

	/* A line on stdin triggers an early screenshot. */
	comp.stdin_source = wl_event_loop_add_fd(comp.loop, STDIN_FILENO,
			WL_EVENT_READABLE, stdin_func, &comp);

	/* Exit cleanly (and unlink the socket) on the usual CI signals. */
	wl_event_loop_add_signal(comp.loop, SIGINT, signal_func, &comp);
	wl_event_loop_add_signal(comp.loop, SIGTERM, signal_func, &comp);

	printf("READY %s\n", comp.socket_name);
	fflush(stdout);

	wl_display_run(comp.display);

	free(comp.actions);
	free(comp.xkb_keymap_string);
	if (comp.xkb_keymap)
		xkb_keymap_unref(comp.xkb_keymap);
	if (comp.xkb_context)
		xkb_context_unref(comp.xkb_context);
	wl_display_destroy_clients(comp.display);
	wl_display_destroy(comp.display);
	free(comp.socket_name);
	return comp.exit_status;
 }}
