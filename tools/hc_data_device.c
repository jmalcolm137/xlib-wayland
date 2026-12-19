/* hc_data_device.c — wl_data_device, primary-selection and DnD for headless-compositor. */
#include "mw_safe.h"
#include "hc.h"

/* ------------------------------------------------------------------ */
/* wl_data_device_manager / wl_data_source / wl_data_offer              */
/*                                                                      */
/* One compositor-wide clipboard.  A client sets it with a data source; */
/* every data device gets a data offer describing the current source,   */
/* and a receive() on that offer is forwarded to the source's send().   */
/* ------------------------------------------------------------------ */

/* Walks the compositor's intrusive data/primary device lists with Wayland's
 * unchecked list iteration macro. */
static void broadcast_selection(struct mw_compositor *comp);

static void
data_source_add_mime(struct hc_data_source *src, const char *mime)
{
	char *__null_terminated copy = mw_strdup(mime);
	if (!copy)
		return;
	struct hc_mime *m = malloc(sizeof *m);
	if (!m) {
		free(copy);
		return;
	}
	m->mime = copy;
	m->next = src->mimes;
	src->mimes = m;
}

/* Iterates the intrusive offers list and MIME array with Wayland's unchecked
 * container-of macros while detaching offers during source destruction. */
static void data_source_destroyed(struct wl_resource *resource)
{

	struct hc_data_source *__single src = hc_get_data_source( resource);
	if (!src)
		return;
	/* Existing offers must stop pointing at us, and leave our list, or a
	 * later receive() or offer destroy would touch freed memory. */
	for (struct wl_list *it = src->offers.next; it != &src->offers; ) {
		struct wl_list *next = it->next;
		struct hc_data_offer *offer = hc_data_offer_from_link(it);
		wl_list_remove(&offer->link);
		wl_list_init(&offer->link);
		offer->source = NULL;
		it = next;
	}
	if (src->comp && src->comp->drag_source == src) {
		src->comp->drag_source = NULL;
		src->comp->drag_active = 0;
	}
	if (src->comp && src->primary && src->comp->primary_selection == src) {
		src->comp->primary_selection = NULL;
		broadcast_selection(src->comp);
	} else if (src->comp && src->comp->data_selection == src) {
		src->comp->data_selection = NULL;
		broadcast_selection(src->comp);
	}
	for (struct hc_mime *m = src->mimes; m; ) {
		struct hc_mime *next = m->next;
		free(m->mime);
		free(m);
		m = next;
	}
	free(src);
 }

static void data_source_offer(struct wl_client *client,
			      struct wl_resource *resource, const char *mime)
{ 
	struct hc_data_source *__single src = hc_get_data_source( resource);
	(void)client;
	if (!src)
		return;
	data_source_add_mime(src, mime);
 }

static void data_source_destroy(struct wl_client *client,
				struct wl_resource *resource)
{ 
	(void)client;
	wl_resource_destroy(resource);
 }

static void data_source_set_actions(struct wl_client *client,
				    struct wl_resource *resource,
				    uint32_t actions)
{ 
	struct hc_data_source *__single src = hc_get_data_source( resource);
	struct mw_compositor *__single comp = src ? src->comp : NULL;
	(void)client;
	if (!src)
		return;
	src->dnd_actions = actions;
	/* A source may change its mask mid-drag; tell the current target so it
	 * can re-negotiate (wl_data_offer.source_actions is also an event). */
	if (comp && comp->drag_offer && comp->drag_source == src &&
	    ( wl_resource_get_version(comp->drag_offer)) >= 3)
		wl_data_offer_send_source_actions(comp->drag_offer, actions);
 }

static const struct wl_data_source_interface data_source_implementation = {
	.offer = data_source_offer,
	.destroy = data_source_destroy,
	.set_actions = data_source_set_actions,
};

static void data_offer_accept(struct wl_client *client,
			      struct wl_resource *resource,
			      uint32_t serial, const char *mime_type)
{ 
	struct hc_data_offer *__single offer = hc_get_data_offer( resource);
	(void)client; (void)serial;
	if (offer)
		offer->accepted = mime_type != NULL;
 }

/* The receiver hands us the write end of a pipe; forward it to the source,
 * which writes the data and closes it. */
static void data_offer_receive(struct wl_client *client,
			       struct wl_resource *resource,
			       const char *mime_type, int32_t fd)
{ 
	struct hc_data_offer *__single offer = hc_get_data_offer( resource);
	(void)client;

	if (offer && offer->source && offer->source->resource) {
		if (hc_trace)
			fprintf(stderr, "HC: offer_receive mime=%s src=%p ver=%u\n",
				mime_type, (void*)offer->source->resource,
				( wl_resource_get_version(offer->source->resource)));
		if (offer->primary)
			zwp_primary_selection_source_v1_send_send(offer->source->resource,
								  mime_type, fd);
		else
			wl_data_source_send_send(offer->source->resource, mime_type, fd);
	}
	close(fd);
 }

static void data_offer_destroy(struct wl_client *client,
			       struct wl_resource *resource)
{ 
	(void)client;
	wl_resource_destroy(resource);
 }

static void drag_source_finished(struct hc_data_offer *offer);

static void data_offer_finish(struct wl_client *client,
			      struct wl_resource *resource)
{ 
	struct hc_data_offer *__single offer = hc_get_data_offer( resource);
	(void)client;
	/* The target must have accepted a type. An action is only negotiable
	 * when the source offered actions (wl_data_source.set_actions, v3); a
	 * legacy source cannot be finished with an action. */
	if (offer && (!offer->accepted ||
	    (offer->source && offer->source->dnd_actions && !offer->action))) {
		wl_resource_post_error(resource, WL_DATA_OFFER_ERROR_INVALID_FINISH,
				       "finish without an accepted type and action");
		return;
	}
	/* The source hears dnd_finished only now, once the target has its
	 * data -- a source may free itself on it. */
	if (offer && offer->dropped)
		drag_source_finished(offer);
 }

/* Choose the action: the target's preferred one if the source allows it,
 * else the first both allow. */
static void data_offer_set_actions(struct wl_client *client,
				   struct wl_resource *resource,
				   uint32_t actions, uint32_t preferred)
{ 
	struct hc_data_offer *__single offer = hc_get_data_offer( resource);
	(void)client;
	if (!offer || !offer->source)
		return;
	uint32_t src = offer->source->dnd_actions
		       ? offer->source->dnd_actions
		       : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
	uint32_t both = src & actions, act = 0;
	if (both & preferred)
		act = preferred;
	else if (both)
		act = both & -both;
	offer->action = act;
	wl_data_offer_send_action(resource, act);
	if (offer->source->resource &&
	    ( wl_resource_get_version(offer->source->resource)) >= 3)
		wl_data_source_send_action(offer->source->resource, act);
 }

static const struct wl_data_offer_interface data_offer_implementation = {
	.accept = data_offer_accept,
	.receive = data_offer_receive,
	.destroy = data_offer_destroy,
	.finish = data_offer_finish,
	.set_actions = data_offer_set_actions,
};

static void drag_source_finished(struct hc_data_offer *offer)
{ 
	offer->dropped = 0;
	if (offer->source && offer->source->resource &&
	    ( wl_resource_get_version(offer->source->resource)) >= 3)
		wl_data_source_send_dnd_finished(offer->source->resource);
 }

static void data_offer_destroyed(struct wl_resource *resource)
{ 
	struct hc_data_offer *__single offer = hc_get_data_offer( resource);
	if (!offer)
		return;
	/* A target that took the drop but never called finish (a v1/v2 client)
	 * is done with it once it destroys the offer. */
	if (offer->dropped)
		drag_source_finished(offer);
	if (offer->comp && offer->comp->drag_offer == resource)
		offer->comp->drag_offer = NULL;
	wl_list_remove(&offer->link);
	free(offer);
 }

/* --- primary selection (no drag-and-drop) --- */

static void primary_device_set_selection(struct wl_client *client,
					 struct wl_resource *resource,
					 struct wl_resource *source, uint32_t serial)
{ 
	struct hc_data_device *__single dev = hc_get_data_device( resource);
	struct mw_compositor *__single comp = dev ? dev->comp : NULL;
	struct hc_data_source *_Nullable sel =
		source ? hc_get_data_source( source) : NULL;
	(void)client; (void)serial;
	if (!comp) return;

	if (comp->primary_selection && comp->primary_selection != sel &&
	    comp->primary_selection->resource)
		zwp_primary_selection_source_v1_send_cancelled(
			comp->primary_selection->resource);

	comp->primary_selection = sel;
	broadcast_selection(comp);
 }

static void primary_device_destroy(struct wl_client *client,
				   struct wl_resource *resource)
{ 
	(void)client;
	wl_resource_destroy(resource);
 }

static const struct zwp_primary_selection_device_v1_interface
primary_device_implementation = {
	.set_selection = primary_device_set_selection,
	.destroy = primary_device_destroy,
};

static const struct zwp_primary_selection_source_v1_interface
primary_source_implementation = {
	.offer = data_source_offer,
	.destroy = data_source_destroy,
};

static const struct zwp_primary_selection_offer_v1_interface
primary_offer_implementation = {
	.receive = data_offer_receive,
	.destroy = data_offer_destroy,
};

/* Sends the MIME pointer array through Wayland's unchecked array macro. */
static void send_offer_to(struct wl_resource *device, int primary,
			  struct hc_data_source *_Nullable src)
{

	struct wl_client *__single client = ((struct wl_client *__single)(( wl_resource_get_client(device))));
	uint32_t version = ( wl_resource_get_version(device));
	struct wl_resource *__single offer_res;
	struct hc_data_offer *__single offer;

	if (!src) {
		if (primary) zwp_primary_selection_device_v1_send_selection(device, NULL);
		else         wl_data_device_send_selection(device, NULL);
		return;
	}

	offer = calloc(1, sizeof *offer);
	if (!offer) {
		if (primary) zwp_primary_selection_device_v1_send_selection(device, NULL);
		else         wl_data_device_send_selection(device, NULL);
		return;
	}
	offer->source = src;
	offer->primary = primary;
	wl_list_insert(&src->offers, &offer->link);

	/* id 0 lets libwayland allocate a server-side id; the client learns it
	 * from the selection event. */
	offer_res = ( wl_resource_create(client,
			primary ? (const struct wl_interface *)&zwp_primary_selection_offer_v1_interface
				: &wl_data_offer_interface, version, 0));
	wl_resource_set_implementation(offer_res,
			primary ? (const void *)&primary_offer_implementation
				: (const void *)&data_offer_implementation,
			hc_wl_void_data_offer(offer), data_offer_destroyed);

	/* The data_offer event introduces the object; only then may the offer's
	 * MIME types and the selection event reference it. */
	if (primary) {
		zwp_primary_selection_device_v1_send_data_offer(device, offer_res);
		for (struct hc_mime *m = src->mimes; m; m = m->next)
			zwp_primary_selection_offer_v1_send_offer(offer_res, m->mime);
		zwp_primary_selection_device_v1_send_selection(device, offer_res);
	} else {
		wl_data_device_send_data_offer(device, offer_res);
		for (struct hc_mime *m = src->mimes; m; m = m->next)
			wl_data_offer_send_offer(offer_res, m->mime);
		wl_data_device_send_selection(device, offer_res);
	}
 }

/* Walks the compositor's intrusive data/primary device lists with Wayland's
 * unchecked list iteration macro. */
static void broadcast_selection(struct mw_compositor *comp)
{

	for (struct wl_list *it = comp->data_devices.next;
	     it != &comp->data_devices; it = it->next) {
		struct hc_data_device *dev = hc_data_device_from_link(it);
		if (dev->resource)
			send_offer_to(dev->resource, 0, comp->data_selection);
	}
	for (struct wl_list *it = comp->primary_devices.next;
	     it != &comp->primary_devices; it = it->next) {
		struct hc_data_device *dev = hc_data_device_from_link(it);
		if (dev->resource)
			send_offer_to(dev->resource, 1, comp->primary_selection);
	}
 }

/* --- minimal drag-and-drop --- */

/* List lookup over Wayland's intrusive device list uses the unchecked
 * container-of iterator. */
static struct wl_resource *_Nullable data_device_for_client(struct mw_compositor *comp,
							     struct wl_client *client)
{

	for (struct wl_list *it = comp->data_devices.next;
	     it != &comp->data_devices; it = it->next) {
		struct hc_data_device *dev = hc_data_device_from_link(it);
		if (( wl_resource_get_client(dev->resource)) == client)
			return dev->resource;
	}
	return NULL;
 }

void drag_leave(struct mw_compositor *comp)
{ 
	if (comp->drag_device)
		wl_data_device_send_leave(comp->drag_device);
	if (comp->drag_offer)
		wl_resource_destroy(comp->drag_offer);
	comp->drag_device = NULL;
	comp->drag_offer = NULL;
	comp->drag_surface = NULL;
 }

/* Drag entry walks the source MIME array through Wayland's unchecked array
 * iterator while distributing offers to devices. */
void drag_enter(struct mw_compositor *comp, struct mw_surface *surface,
		       int x, int y)
{

	if (!comp->drag_source || !surface)
		return;
	if (hc_trace)
		fprintf(stderr, "HC: drag_enter surface=%p\n", (void*)surface);
	struct wl_resource *__single dev = ((struct wl_resource *__single)(data_device_for_client(comp,
			( wl_resource_get_client(surface->resource)))));
	if (!dev)
		return;

	struct hc_data_offer *__single offer = ((struct hc_data_offer *__single)(calloc(1, sizeof *offer)));
	if (!offer)
		return;
	offer->source = comp->drag_source;
	offer->primary = 0;
	offer->comp = comp;
	wl_list_insert(&comp->drag_source->offers, &offer->link);

	struct wl_resource *__single offer_res = ((struct wl_resource *__single)(( wl_resource_create(
			( wl_resource_get_client(surface->resource)),
			&wl_data_offer_interface, ( wl_resource_get_version(dev)), 0))));
	wl_resource_set_implementation(offer_res, &data_offer_implementation,
				       hc_wl_void_data_offer(offer), data_offer_destroyed);

	wl_data_device_send_data_offer(dev, offer_res);
	for (struct hc_mime *m = comp->drag_source->mimes; m; m = m->next)
		wl_data_offer_send_offer(offer_res, m->mime);
	/* The target needs the source's mask before it can negotiate an action
	 * (and before it may finish a drop). 0 means the source is pre-v3. */
	if (( wl_resource_get_version(offer_res)) >= 3)
		wl_data_offer_send_source_actions(offer_res,
				comp->drag_source->dnd_actions);
	wl_data_device_send_enter(dev, wl_display_next_serial(comp->display),
				  surface->resource, wl_fixed_from_int(x),
				  wl_fixed_from_int(y), offer_res);

	comp->drag_device = dev;
	comp->drag_offer = offer_res;
	comp->drag_surface = surface;
 }

void drag_motion(struct mw_compositor *comp, int x, int y)
{ 
	if (!comp->drag_device)
		return;
	wl_data_device_send_motion(comp->drag_device, now_ms(),
				   wl_fixed_from_int(x), wl_fixed_from_int(y));
 }

void drag_drop(struct mw_compositor *comp)
{ 
	if (hc_trace)
		fprintf(stderr, "HC: drag_drop device=%p source=%p\n",
			(void*)comp->drag_device, (void*)comp->drag_source);
	struct hc_data_offer *_Nullable offer = comp->drag_offer
		? hc_get_data_offer( comp->drag_offer) : NULL;
	/* The drop is delivered whether or not the target has accepted a type
	 * yet: acceptance is what the target says back with accept/action, and
	 * the target may still be deciding (or reading the data) when the user
	 * releases. wlroots sends it unconditionally to the focused client. */
	if (comp->drag_device)
		wl_data_device_send_drop(comp->drag_device);
	if (comp->drag_source && comp->drag_source->resource &&
	    ( wl_resource_get_version(comp->drag_source->resource)) >= 3)
		wl_data_source_send_dnd_drop_performed(comp->drag_source->resource);
	if (offer)
		offer->dropped = 1;     /* dnd_finished follows the target's finish */
	comp->drag_active = 0;
	comp->drag_source = NULL;
	comp->drag_device = NULL;
	comp->drag_surface = NULL;
	/* Keep comp->drag_offer and its source alive: the target fetches the data
	 * with wl_data_offer.receive after the drop, so the offer must outlive the
	 * drop (as it does on a real compositor).  It is freed when the client
	 * destroys it, or leaks until the next drag replaces it. */
 }

static void data_device_start_drag(struct wl_client *client,
				   struct wl_resource *resource,
				   struct wl_resource *source,
				   struct wl_resource *origin,
				   struct wl_resource *icon, uint32_t serial)
{ 
	(void)client; (void)resource; (void)origin; (void)icon; (void)serial;
	struct hc_data_device *__single dev = hc_get_data_device( resource);
	struct mw_compositor *__single comp = dev ? dev->comp : NULL;
	if (!comp) return;
	comp->drag_source = source ? hc_get_data_source( source) : NULL;
	comp->drag_active = comp->drag_source != NULL;
	comp->drag_surface = NULL;
	comp->drag_device = NULL;
	comp->drag_offer = NULL;
	if (hc_trace)
		fprintf(stderr, "HC: start_drag source=%p active=%d serial=%u\n",
			(void*)source, comp->drag_active, serial);
 }

static void data_device_set_selection(struct wl_client *client,
				      struct wl_resource *resource,
				      struct wl_resource *source,
				      uint32_t serial)
{ 
	struct hc_data_device *__single dev = hc_get_data_device( resource);
	struct mw_compositor *__single comp = dev ? dev->comp : NULL;
	struct hc_data_source *_Nullable sel =
		source ? hc_get_data_source( source) : NULL;
	(void)client; (void)serial;
	if (!comp) return;

	/* Replacing the selection must cancel the previous owner, just as a real
	 * compositor does; the client relies on it to learn it lost the clipboard. */
	if (comp->data_selection && comp->data_selection != sel &&
	    comp->data_selection->resource)
		wl_data_source_send_cancelled(comp->data_selection->resource);

	comp->data_selection = sel;
	broadcast_selection(comp);
 }

static void data_device_release(struct wl_client *client,
				struct wl_resource *resource)
{ 
	(void)client;
	wl_resource_destroy(resource);
 }

static const struct wl_data_device_interface data_device_implementation = {
	.start_drag = data_device_start_drag,
	.set_selection = data_device_set_selection,
	.release = data_device_release,
};

static void data_device_destroyed(struct wl_resource *resource)
{ 
	struct hc_data_device *__single dev = hc_get_data_device( resource);
	if (!dev)
		return;
	if (dev->comp && dev->comp->drag_device == resource)
		dev->comp->drag_device = NULL;
	wl_list_remove(&dev->link);
	free(dev);
 }

static void manager_get_data_device(struct wl_client *client,
				    struct wl_resource *resource,
				    uint32_t id, struct wl_resource *seat)
{ 
	struct mw_compositor *__single comp = hc_get_compositor( resource);
	struct hc_data_device *__single dev = ((struct hc_data_device *__single)(calloc(1, sizeof *dev)));
	(void)seat;

	if (!dev || !comp)
		return;
	dev->comp = comp;
	dev->resource = ( wl_resource_create(client, &wl_data_device_interface,
					   ( wl_resource_get_version(resource)), id));
	/* user_data is the device record, whose destructor frees it; `comp`
	 * lives on the stack and must never be handed to free(). */
	wl_resource_set_implementation(dev->resource, &data_device_implementation,
				       hc_wl_void_data_device(dev), data_device_destroyed);
	wl_list_insert(&comp->data_devices, &dev->link);

	/* A device joining after the clipboard was set still needs the offer. */
	if (comp->data_selection && dev->resource)
		send_offer_to(dev->resource, 0, comp->data_selection);
 }

static void manager_create_data_source(struct wl_client *client,
				       struct wl_resource *resource,
				       uint32_t id)
{ 
	struct hc_data_source *__single src = ((struct hc_data_source *__single)(calloc(1, sizeof *src)));
	if (!src)
		return;
	src->mimes = NULL;
	wl_list_init(&src->offers);
	src->comp = hc_get_compositor( resource);
	src->resource = ( wl_resource_create(client, &wl_data_source_interface,
					   ( wl_resource_get_version(resource)), id));
	wl_resource_set_implementation(src->resource, &data_source_implementation,
				       hc_wl_void_data_source(src), data_source_destroyed);
 }

static const struct wl_data_device_manager_interface manager_implementation = {
	.create_data_source = manager_create_data_source,
	.get_data_device = manager_get_data_device,
};

void bind_data_device_manager(struct wl_client *client, void *data,
				     uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(( wl_resource_create(client,
			&wl_data_device_manager_interface, MIN(version, 3), id))));
	wl_resource_set_implementation(resource, &manager_implementation, data,
				       NULL);
 }

/* --- primary selection manager --- */

static void primary_manager_get_device(struct wl_client *client,
				       struct wl_resource *resource,
				       uint32_t id, struct wl_resource *seat)
{ 
	struct mw_compositor *__single comp = hc_get_compositor( resource);
	struct hc_data_device *__single dev = ((struct hc_data_device *__single)(calloc(1, sizeof *dev)));
	(void)seat;
	if (!dev || !comp)
		return;
	dev->comp = comp;
	dev->primary = 1;
	dev->resource = ( wl_resource_create(client,
			&zwp_primary_selection_device_v1_interface,
			( wl_resource_get_version(resource)), id));
	wl_resource_set_implementation(dev->resource, &primary_device_implementation,
				       hc_wl_void_data_device(dev), data_device_destroyed);
	wl_list_insert(&comp->primary_devices, &dev->link);

	if (comp->primary_selection && dev->resource)
		send_offer_to(dev->resource, 1, comp->primary_selection);
 }

static void primary_manager_create_source(struct wl_client *client,
					  struct wl_resource *resource,
					  uint32_t id)
{ 
	struct hc_data_source *__single src = ((struct hc_data_source *__single)(calloc(1, sizeof *src)));
	if (!src)
		return;
	src->mimes = NULL;
	wl_list_init(&src->offers);
	src->comp = hc_get_compositor( resource);
	src->primary = 1;
	src->resource = ( wl_resource_create(client,
			&zwp_primary_selection_source_v1_interface,
			( wl_resource_get_version(resource)), id));
	wl_resource_set_implementation(src->resource,
				       &primary_source_implementation, hc_wl_void_data_source(src),
				       data_source_destroyed);
 }

static void primary_manager_destroy(struct wl_client *client,
				    struct wl_resource *resource)
{ 
	(void)client;
	wl_resource_destroy(resource);
 }

static const struct zwp_primary_selection_device_manager_v1_interface
primary_manager_implementation = {
	.create_source = primary_manager_create_source,
	.get_device = primary_manager_get_device,
	.destroy = primary_manager_destroy,
};

void bind_primary_manager(struct wl_client *client, void *data,
				 uint32_t version, uint32_t id)
{ 
	struct wl_resource *__single resource = ((struct wl_resource *__single)(( wl_resource_create(client,
			&zwp_primary_selection_device_manager_v1_interface,
			MIN(version, 1), id))));
	wl_resource_set_implementation(resource, &primary_manager_implementation,
				       data, NULL);
 }

