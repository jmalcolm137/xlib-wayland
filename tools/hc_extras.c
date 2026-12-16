/* hc_extras.c — viewporter, activation, input-observation, pointer-warp, text-input. */
#include "mw_safe.h"
#include "hc.h"

/* libwayland-server is a trusted legacy C boundary; these audited wrappers
 * keep its resource/event-loop calls isolated from checked compositor code. */
#define HC_WL_EXPR(type, expr) ({ type __r; __unsafe { __r = (expr); } __r; })
#define HC_WL_VOID(stmt) do { __unsafe { stmt; } } while (0)
#define HC_DATA(type, resource) \
    HC_WL_EXPR(type *_Nullable, (type *)wl_resource_get_user_data(resource))

/* Global bind() data is the compositor pointer stored type-erased by Wayland. */
__unsafe static struct mw_compositor *hc_comp_from_data(void *data)
{
    return (struct mw_compositor *)data;
}

/* Timer callback data is the text-input object stored as void *. */
__unsafe static struct hc_text_input *hc_text_input_from_data(void *data)
{
    return (struct hc_text_input *)data;
}

/* ------------------------------------------------------------------ */
/* wp_viewporter / wp_viewport                                         */
/*                                                                      */
/* A client may attach a buffer larger than the window and crop it with */
/* a viewport, so resizing does not have to recreate the buffer.        */
/* ------------------------------------------------------------------ */

static void viewport_destroy(struct wl_client *client, struct wl_resource *resource)
{  (void)client; HC_WL_VOID(wl_resource_destroy(resource));  }

static void viewport_set_source(struct wl_client *client, struct wl_resource *resource,
				wl_fixed_t x, wl_fixed_t y, wl_fixed_t w, wl_fixed_t h)
{ 
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
	(void)client;
	if (!surface)
		return;
	if (w < 0 || h < 0 || x < 0 || y < 0) {   /* NULL source: no crop */
		surface->has_vp_source = 0;
		return;
	}
	surface->vp_sx = wl_fixed_to_int(x);
	surface->vp_sy = wl_fixed_to_int(y);
	surface->vp_sw = wl_fixed_to_int(w);
	surface->vp_sh = wl_fixed_to_int(h);
	surface->has_vp_source = 1;
 }

static void viewport_set_destination(struct wl_client *client,
				     struct wl_resource *resource,
				     int32_t w, int32_t h)
{ 
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
	(void)client;
	if (!surface)
		return;
	surface->vp_dw = w;
	surface->vp_dh = h;
 }

static const struct wp_viewport_interface viewport_implementation = {
	.destroy = viewport_destroy,
	.set_source = viewport_set_source,
	.set_destination = viewport_set_destination,
};

static void viewport_destroyed(struct wl_resource *resource)
{ 
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, resource);
	if (surface && surface->viewport == resource) {
		surface->viewport = NULL;
		surface->has_vp_source = 0;
		surface->vp_dw = surface->vp_dh = 0;
	}
 }

static void viewporter_get_viewport(struct wl_client *client,
				    struct wl_resource *resource,
				    uint32_t id, struct wl_resource *surface_resource)
{ 
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, surface_resource);
	struct wl_resource *__single vp;

	if (!surface)
		return;
	vp = HC_WL_EXPR(struct wl_resource *, wl_resource_create(client, &wp_viewport_interface,
				HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
	surface->viewport = vp;
	surface->has_vp_source = 0;
	surface->vp_dw = surface->vp_dh = 0;
	HC_WL_VOID(wl_resource_set_implementation(vp, &viewport_implementation, surface,
				       viewport_destroyed));
 }

static void viewporter_destroy(struct wl_client *client, struct wl_resource *resource)
{  (void)client; HC_WL_VOID(wl_resource_destroy(resource));  }

static const struct wp_viewporter_interface viewporter_implementation = {
	.destroy = viewporter_destroy,
	.get_viewport = viewporter_get_viewport,
};

/* ------------------------------------------------------------------ */
/* xdg-activation-v1 — raise/focus a window with a token                */
/*                                                                      */
/* Tokens are logged and accepted (the test only needs to see the       */
/* request); a launcher may pass XDG_ACTIVATION_TOKEN, and the shim     */
/* uses it for the first window.                                      */
/* ------------------------------------------------------------------ */

static uint32_t s_activation_token_count;

static void activation_token_destroy(struct wl_client *client,
				     struct wl_resource *resource)
{ 
	(void)client;
	HC_WL_VOID(wl_resource_destroy(resource));
 }

static void activation_token_set_serial(struct wl_client *client,
					struct wl_resource *resource,
					uint32_t serial,
					struct wl_resource *seat_resource)
{ 
	(void)client; (void)resource; (void)serial; (void)seat_resource;
 }

static void activation_token_commit(struct wl_client *client,
				    struct wl_resource *resource)
{ 
	char token[64];
	(void)client;
	snprintf(token, sizeof token, "hc-token-%u", ++s_activation_token_count);
	xdg_activation_token_v1_send_done(resource, token);
 }

static const struct xdg_activation_token_v1_interface
activation_token_implementation = {
	.destroy = activation_token_destroy,
	.set_serial = activation_token_set_serial,
	.commit = activation_token_commit,
};

static void activation_get_token(struct wl_client *client,
				 struct wl_resource *resource, uint32_t id)
{ 
	struct wl_resource *__single token = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&xdg_activation_token_v1_interface, 1, id))));
	(void)resource;
	if (!token) {
		wl_client_post_no_memory(client);
		return;
	}
	HC_WL_VOID(wl_resource_set_implementation(token, &activation_token_implementation,
				       NULL, NULL));
 }

static void activation_activate(struct wl_client *client,
				struct wl_resource *resource,
				const char *token,
				struct wl_resource *surface_resource)
{ 
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, surface_resource);
	(void)client; (void)resource;
	if (hc_trace)
		fprintf(stderr, "HC: activation token '%s' surface %p\n",
			token ? token : "", (void*)surface);
 }

static const struct xdg_activation_v1_interface activation_implementation = {
	.destroy = activation_token_destroy,
	.get_activation_token = activation_get_token,
	.activate = activation_activate,
};

void bind_activation(struct wl_client *client, void *data,
			    uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&xdg_activation_v1_interface, MIN(version, 1), id))));
	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	HC_WL_VOID(wl_resource_set_implementation(resource, &activation_implementation,
				       NULL, NULL));
 }

/* ------------------------------------------------------------------ */
/* ext-input-observation-v1 — pointer position relative to a surface    */
/*                                                                      */
/* Clients use this for global pointer tracking (e.g. XQueryPointer in  */
/* xeyes): knowing where the pointer is even when it is outside the     */
/* window, which wl_pointer never reports. Positions are signed 16:16   */
/* fixpoint, as the draft specifies.                                    */
/* ------------------------------------------------------------------ */

static void send_input_position(struct hc_input_observer *observer)
{
	struct mw_surface *__single surface = observer->surface;
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(observer->comp));
	if (!surface || !surface->mapped || !comp)
		return;
	int scale = surface->buffer_scale > 0 ? surface->buffer_scale : 1;
	int width = surface->vp_dw > 0 ? surface->vp_dw : surface->buf_w / scale;
	int height = surface->vp_dh > 0 ? surface->vp_dh : surface->buf_h / scale;
	if (width <= 0 || height <= 0)
		return;
	/* Surfaces are placed at (0,0) in this compositor. */
	int rel_x = (int)((int64_t)comp->ptr_x * 65536 / width);
	int rel_y = (int)((int64_t)comp->ptr_y * 65536 / height);
	ext_input_position_observer_v1_send_position(observer->resource,
			surface->resource, 0, rel_x, rel_y);
 }

/* Report the current position after any cursor movement: once per observer,
 * whether or not the pointer is over the observed surface. */
/* The Wayland list iterator macro performs unchecked container-of arithmetic
 * over the compositor's intrusive observer list. */
void notify_input_observers(struct mw_compositor *comp)
{__unsafe {
	struct hc_input_observer *__single observer;
	MW_WL_LIST_FOR_EACH(observer, &comp->input_observers, link)
		send_input_position(observer);
 }}

static void input_observer_destroy(struct wl_client *client,
				   struct wl_resource *resource)
{ 
	(void)client;
	HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct ext_input_position_observer_v1_interface
input_position_observer_implementation = {
	.destroy = input_observer_destroy,
};

static void input_observer_destroyed(struct wl_resource *resource)
{ 
	struct hc_input_observer *__single observer = HC_DATA(struct hc_input_observer, resource);
	if (!observer)
		return;
	wl_list_remove(&observer->link);
	free(observer);
 }

static void input_observer_create(struct wl_client *client,
				  struct wl_resource *resource, uint32_t id,
				  struct wl_resource *pointer_resource,
				  struct wl_resource *surface_resource)
{ 
	struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, surface_resource);
	struct hc_input_observer *__single observer;
	struct wl_resource *__single observer_resource;

	if (!comp || !surface)
		return;
	if (HC_WL_EXPR(struct wl_client *, wl_resource_get_client(surface_resource)) != client ||
	    HC_WL_EXPR(struct wl_client *, wl_resource_get_client(pointer_resource)) != client) {
		HC_WL_VOID(wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_METHOD,
				       "cross-client input observation"));
		return;
	}

	observer_resource = HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&ext_input_position_observer_v1_interface,
			HC_WL_EXPR(uint32_t, wl_resource_get_version(resource)), id));
	if (!observer_resource) {
		wl_client_post_no_memory(client);
		return;
	}
	observer = calloc(1, sizeof *observer);
	if (!observer) {
		HC_WL_VOID(wl_resource_destroy(observer_resource));
		wl_client_post_no_memory(client);
		return;
	}
	observer->resource = observer_resource;
	observer->comp = comp;
	observer->surface = surface;
	wl_list_insert(&comp->input_observers, &observer->link);
	HC_WL_VOID(wl_resource_set_implementation(observer_resource,
			&input_position_observer_implementation,
			observer, input_observer_destroyed));

	/* Positions go out on the next cursor movement, as in a real compositor. */
	if (hc_trace)
		fprintf(stderr, "HC: input observer %p for surface %p\n",
			(void*)observer_resource, (void*)surface);
 }

static const struct ext_input_observation_manager_v1_interface
input_observation_manager_implementation = {
	.destroy = input_observer_destroy,
	.create_pointer_observer = input_observer_create,
};

void bind_input_observation(struct wl_client *client, void *data,
				   uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&ext_input_observation_manager_v1_interface,
			MIN(version, 1), id))));
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	HC_WL_VOID(wl_resource_set_implementation(resource,
			&input_observation_manager_implementation, data, NULL));
 }

void bind_viewporter(struct wl_client *client, void *data,
			    uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&wp_viewporter_interface, MIN(version, 1), id))));
	(void)data;
	HC_WL_VOID(wl_resource_set_implementation(resource, &viewporter_implementation, NULL,
				       NULL));
 }

/* ------------------------------------------------------------------ */
/* wp_pointer_warp_v1 — move the pointer on one of the client's surfaces */
/*                                                                      */
/* Clients use this to warp the pointer within one of their surfaces    */
/* (e.g. XWarpPointer). The request is only honoured within a surface   */
/* of the requesting client, and only with the serial of that pointer's */
/* latest enter there, which is what a compositor must validate.        */
/* ------------------------------------------------------------------ */

static void pointer_warp_destroy(struct wl_client *client,
				 struct wl_resource *resource)
{ 
	(void)client;
	HC_WL_VOID(wl_resource_destroy(resource));
 }

static void pointer_warp_warp(struct wl_client *client,
			      struct wl_resource *resource,
			      struct wl_resource *surface_resource,
			      struct wl_resource *pointer_resource,
			      wl_fixed_t x, wl_fixed_t y, uint32_t serial)
{ 
	struct mw_compositor *__single comp = HC_DATA(struct mw_compositor, resource);
	struct mw_surface *__single surface = HC_DATA(struct mw_surface, surface_resource);
	struct mw_device *__single dev = HC_DATA(struct mw_device, pointer_resource);
	int px, py;

	if (!comp || !surface || !dev || !surface->mapped)
		return;
	if (HC_WL_EXPR(struct wl_client *, wl_resource_get_client(surface_resource)) != client ||
	    HC_WL_EXPR(struct wl_client *, wl_resource_get_client(pointer_resource)) != client)
		return;
	if (!dev->entered || dev->entered_surface != surface ||
	    serial == 0 || serial != dev->enter_serial)
		return;

	px = wl_fixed_to_int(x);
	py = wl_fixed_to_int(y);
	if (px < 0 || py < 0 || px >= surface->buf_w || py >= surface->buf_h)
		return;

	comp->ptr_x = px;
	comp->ptr_y = py;
	wl_pointer_send_motion(dev->resource, now_ms(),
			       wl_fixed_from_int(px), wl_fixed_from_int(py));
	wl_pointer_send_frame(dev->resource);
	notify_input_observers(comp);
	if (hc_trace)
		fprintf(stderr, "HC: pointer warp to %d,%d\n", px, py);
 }

static const struct wp_pointer_warp_v1_interface pointer_warp_implementation = {
	.destroy = pointer_warp_destroy,
	.warp_pointer = pointer_warp_warp,
};

void bind_pointer_warp(struct wl_client *client, void *data,
			      uint32_t version, uint32_t id)
{
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(hc_comp_from_data(data)));
	struct wl_resource *__single resource = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&wp_pointer_warp_v1_interface, MIN(version, 1), id))));

	HC_WL_VOID(wl_resource_set_implementation(resource, &pointer_warp_implementation,
				       comp, NULL));
 }

/* ------------------------------------------------------------------ */
/* zwp_text_input_manager_v3 — a scripted input method                  */
/*                                                                      */
/* The shim binds this to implement XIM.  There is no real IME here:     */
/* once a text-input is enabled and committed, the compositor sends      */
/* enter, then a canned preedit, then (a moment later) a canned commit,  */
/* so the whole XIM path can be exercised without ibus.  The strings are */
/* overridable with --ime-preedit / --ime-commit.                        */
/* ------------------------------------------------------------------ */

struct hc_text_input {
	struct wl_resource     *_Unchecked _Nullable resource;
	struct mw_compositor   *_Unchecked _Nullable comp;
	int                     enabled;
	int                     entered;
	int                     sent;
	struct wl_event_source *_Unchecked _Nullable commit_timer;
};

/* A surface of the text-input's own client to deliver enter to. */
/* Wayland list iteration here uses unchecked container-of pointer arithmetic. */
static struct mw_surface *ti_target_surface(struct hc_text_input *ti)
{__unsafe {
	struct wl_client *__single client = ((struct wl_client *__single)(HC_WL_EXPR(struct wl_client *, wl_resource_get_client(ti->resource))));
	struct mw_surface *__single s;

	if (ti->comp->input_surface &&
	    HC_WL_EXPR(struct wl_client *, wl_resource_get_client(ti->comp->input_surface->resource)) == client)
		return ti->comp->input_surface;
	MW_WL_LIST_FOR_EACH(s, &ti->comp->surfaces, link) {
		if (s->is_toplevel &&
		    HC_WL_EXPR(struct wl_client *, wl_resource_get_client(s->resource)) == client)
			return s;
	}
	return NULL;
 }}

static int ti_commit_timer_cb(void *data)
{
	struct hc_text_input *__single ti =
		((struct hc_text_input *__single)(hc_text_input_from_data(data)));
	if (!ti) return 0;
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(ti->comp));
	const char *__single text =
		(comp && comp->ime_commit) ? mw_cstr(comp->ime_commit) : NULL;
	/* --ime-commit "" holds the preedit (no commit), so a Position-style
	 * overlay can be captured; otherwise send the commit. */
	if (ti->resource && comp && text && text[0]) {
		zwp_text_input_v3_send_commit_string(ti->resource, text);
		zwp_text_input_v3_send_done(ti->resource,
			wl_display_next_serial(comp->display));
	}
	if (ti->commit_timer) {
		wl_event_source_remove(ti->commit_timer);
		ti->commit_timer = NULL;
	}
	return 0;
 }

static void ti_send_preedit(struct hc_text_input *ti)
{
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(ti->comp));
	if (!comp || !ti->resource) return;
	const char *__single pre =
		comp->ime_preedit ? mw_cstr(comp->ime_preedit) : "";
	zwp_text_input_v3_send_preedit_string(ti->resource, pre, -1, -1);
	zwp_text_input_v3_send_done(ti->resource,
		wl_display_next_serial(comp->display));
	ti->commit_timer = HC_WL_EXPR(struct wl_event_source *_Nullable, wl_event_loop_add_timer(comp->loop,
			ti_commit_timer_cb, ti));
	if (ti->commit_timer)
		wl_event_source_timer_update(ti->commit_timer, 60);
 }

static void text_input_destroy(struct wl_client *client, struct wl_resource *r)
{ 
	(void)client;
	HC_WL_VOID(wl_resource_destroy(r));
 }

static void text_input_enable(struct wl_client *client, struct wl_resource *r)
{ 
	(void)client;
	struct hc_text_input *__single ti = HC_DATA(struct hc_text_input, r);
	if (!ti) return;
	ti->enabled = 1;
 }

static void text_input_disable(struct wl_client *client, struct wl_resource *r)
{ 
	(void)client;
	struct hc_text_input *__single ti = HC_DATA(struct hc_text_input, r);
	if (!ti) return;
	ti->enabled = 0;
	ti->entered = 0;
	ti->sent = 0;
 }

static void text_input_set_surrounding_text(struct wl_client *client,
		struct wl_resource *r, const char *text, int32_t cursor, int32_t anchor)
{  (void)client; (void)r; (void)text; (void)cursor; (void)anchor;  }

static void text_input_set_text_change_cause(struct wl_client *client,
		struct wl_resource *r, uint32_t cause)
{  (void)client; (void)r; (void)cause;  }

static void text_input_set_content_type(struct wl_client *client,
		struct wl_resource *r, uint32_t hint, uint32_t purpose)
{  (void)client; (void)r; (void)hint; (void)purpose;  }

static void text_input_set_cursor_rectangle(struct wl_client *client,
		struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{  (void)client; (void)r; (void)x; (void)y; (void)w; (void)h;  }

static void text_input_commit(struct wl_client *client, struct wl_resource *r)
{ 
	(void)client;
	struct hc_text_input *__single ti = HC_DATA(struct hc_text_input, r);
	if (!ti || !ti->enabled) return;
	if (!ti->entered) {
		struct mw_surface *__single s = ((struct mw_surface *__single)(ti_target_surface(ti)));
		if (!s) return;              /* retry on a later commit */
		zwp_text_input_v3_send_enter(r, s->resource);
		ti->entered = 1;
		return;                      /* the client re-commits in response */
	}
	if (ti->sent == 0) {
		ti->sent = 1;
		ti_send_preedit(ti);
	}
 }

static const struct zwp_text_input_v3_interface text_input_implementation = {
	.destroy = text_input_destroy,
	.enable = text_input_enable,
	.disable = text_input_disable,
	.set_surrounding_text = text_input_set_surrounding_text,
	.set_text_change_cause = text_input_set_text_change_cause,
	.set_content_type = text_input_set_content_type,
	.set_cursor_rectangle = text_input_set_cursor_rectangle,
	.commit = text_input_commit,
};

static void text_input_destroyed(struct wl_resource *r)
{ 
	struct hc_text_input *__single ti = HC_DATA(struct hc_text_input, r);
	if (!ti) return;
	if (ti->commit_timer) {
		wl_event_source_remove(ti->commit_timer);
		ti->commit_timer = NULL;
	}
	free(ti);
 }

static void text_input_manager_get_text_input(struct wl_client *client,
		struct wl_resource *manager, uint32_t id, struct wl_resource *seat)
{ 
	(void)seat;
	struct hc_text_input *__single ti = ((struct hc_text_input *__single)(calloc(1, sizeof *ti)));
	if (!ti) return;
	ti->comp = HC_DATA(struct mw_compositor, manager);
	ti->resource = HC_WL_EXPR(struct wl_resource *, wl_resource_create(client, &zwp_text_input_v3_interface, 1, id));
	if (!ti->resource) { free(ti); return; }
	HC_WL_VOID(wl_resource_set_implementation(ti->resource, &text_input_implementation,
				       ti, text_input_destroyed));
 }

static void text_input_manager_destroy(struct wl_client *client,
				       struct wl_resource *resource)
{ 
	(void)client;
	HC_WL_VOID(wl_resource_destroy(resource));
 }

static const struct zwp_text_input_manager_v3_interface
text_input_manager_implementation = {
	.destroy = text_input_manager_destroy,
	.get_text_input = text_input_manager_get_text_input,
};

void bind_text_input_manager(struct wl_client *client, void *data,
				    uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(HC_WL_EXPR(struct wl_resource *, wl_resource_create(client,
			&zwp_text_input_manager_v3_interface, MIN(version, 1), id))));
	HC_WL_VOID(wl_resource_set_implementation(resource, &text_input_manager_implementation,
				       data, NULL));
 }

