/* hc_script.c — scripted input parser, wait gates and event replay. */
#include "mw_safe.h"
#include "hc.h"
#include "mw_parse.h"

/* ------------------------------------------------------------------ */
/* Scripted input                                                      */
/* ------------------------------------------------------------------ */

static uint32_t parse_press_state(const char *__null_terminated _Nullable s _Noescape)
{
	if (!s)
		return 0;
	if (!strcasecmp(s, "press") || !strcmp(s, "1") || !strcasecmp(s, "pressed"))
		return WL_POINTER_BUTTON_STATE_PRESSED;
	return WL_POINTER_BUTTON_STATE_RELEASED;
 }

static uint32_t parse_button_code(const char *__null_terminated _Nullable s _Noescape)
{
	if (!s)
		return 0;
	if (!strcasecmp(s, "left") || !strcasecmp(s, "btn_left"))
		return 0x110;
	if (!strcasecmp(s, "right") || !strcasecmp(s, "btn_right"))
		return 0x111;
	if (!strcasecmp(s, "middle") || !strcasecmp(s, "btn_middle"))
		return 0x112;
	if (!strcasecmp(s, "back") || !strcasecmp(s, "btn_side"))
		return 0x116;
	if (!strcasecmp(s, "forward") || !strcasecmp(s, "btn_extra"))
		return 0x115;
	return (uint32_t)strtoul(s, NULL, 0);
 }

static bool hc_next_token(const char *__null_terminated line _Noescape,
                          size_t *cursor,
                          const char *__null_terminated delims _Noescape,
                          char *out _Noescape, size_t cap)
{
	const char *__bidi_indexable l = __null_terminated_to_indexable(line);
	const char *__bidi_indexable d = __null_terminated_to_indexable(delims);
	size_t n = strlen(line);
	size_t p = *cursor;
	while (p < n) {
		char c = l[p];
		bool isd = false;
		for (size_t k = 0; d[k]; k++)
			if (d[k] == c) { isd = true; break; }
		if (!isd) break;
		p++;
	}
	if (p >= n) { *cursor = p; return false; }
	size_t start = p;
	while (p < n) {
		char c = l[p];
		bool isd = false;
		for (size_t k = 0; d[k]; k++)
			if (d[k] == c) { isd = true; break; }
		if (isd) break;
		p++;
	}
	size_t len = p - start;
	if (len >= cap) len = cap - 1;
	for (size_t i = 0; i < len; i++) *MW_AT(char, out, i) = l[start + i];
	*MW_AT(char, out, len) = 0;
	*cursor = (p < n) ? p + 1 : p;
	return true;
}

/* Parse the --input script.  Returns 0, or -1 after reporting the first
 * unreadable file, unknown command or malformed line: a script that silently
 * dropped a step would make its test fail later for a reason nobody can see. */
int parse_script(struct mw_compositor *comp, const char *path)
{
	const char *__null_terminated p =
		MW_FORGE_PTR(const char *__null_terminated, path);
	FILE *__single fp = fopen(p, "r");
	char line[256];
	int cap = 16;
	int lineno = 0;
	int pending_delay = -1;     /* set by "sleep", applies to the next action */

	if (!fp) {
		fprintf(stderr, "headless-compositor: cannot read %s: errno %d\n",
			p, errno);
		return -1;
	}

	comp->actions = malloc((size_t)cap * sizeof *comp->actions);
	if (!comp->actions) {
		fclose(fp);
		return -1;
	}

#define BAD_LINE(why) do { \
		fprintf(stderr, "headless-compositor: %s:%d: %s\n", \
			p, lineno, why); \
		fclose(fp); \
		return -1; \
	} while (0)

	while (fgets(line, sizeof line, fp)) {
		struct mw_action a;
		char cmd[256], arg1[256], arg2[256];
		size_t cursor = 0;

		lineno++;
		size_t line_len = strlen(line);
		for (size_t i = 0; i < line_len; i++) {
			if (*MW_AT(char, line, i) == '#') {
				*MW_AT(char, line, i) = 0;
				break;
			}
		}
		if (!hc_next_token(line, &cursor, " \t\r\n", cmd, sizeof cmd))
			continue;

		if (!strcmp(cmd, "sleep")) {
			if (hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1))
				pending_delay = mw_parse_int(arg1);
			else
				pending_delay = 100;
			continue;
		}

		memset(&a, 0, sizeof a);
		a.delay_ms = pending_delay >= 0 ? pending_delay : SCRIPT_STEP_MS;
		pending_delay = -1;

		if (!strcmp(cmd, "motion")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected X Y");
			a.kind = ACT_MOTION;
			a.x = mw_parse_int(arg1);
			a.y = mw_parse_int(arg2);
			a.has_xy = 1;
		} else if (!strcmp(cmd, "outside")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected X Y");
			a.kind = ACT_OUTSIDE;
			a.x = mw_parse_int(arg1);
			a.y = mw_parse_int(arg2);
			a.has_xy = 1;
		} else if (!strcmp(cmd, "button")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected press|release BUTTON");
			a.kind = ACT_BUTTON;
			a.state = parse_press_state(arg1);
			a.code = parse_button_code(arg2);
		} else if (!strcmp(cmd, "key")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected press|release KEYCODE");
			a.kind = ACT_KEY;
			a.state = parse_press_state(arg1);
			a.code = (uint32_t)strtoul(arg2, NULL, 0);
		} else if (!strcmp(cmd, "axis")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected vertical|horizontal NOTCHES");
			a.kind = ACT_AXIS;
			a.code = (!strcasecmp(arg1, "horizontal") ||
				  !strcmp(arg1, "h")) ? 1 : 0;
			a.value = mw_parse_int(arg2);
		} else if (!strcmp(cmd, "touch")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected X Y");
			a.kind = ACT_TOUCH;
			a.x = mw_parse_int(arg1);
			a.y = mw_parse_int(arg2);
			a.has_xy = 1;
		} else if (!strcmp(cmd, "frame")) {
			a.kind = ACT_FRAME;
		} else if (!strcmp(cmd, "screenshot")) {
			a.kind = ACT_SCREENSHOT;
		} else if (!strcmp(cmd, "popupdone")) {
			a.kind = ACT_POPUPDONE;
		} else if (!strcmp(cmd, "resize")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected X Y");
			a.kind = ACT_RESIZE;
			a.x = mw_parse_int(arg1);
			a.y = mw_parse_int(arg2);
			a.has_xy = 1;
		} else if (!strcmp(cmd, "resize_begin")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1) ||
			    !hc_next_token(line, &cursor, " \t\r\n", arg2, sizeof arg2))
				BAD_LINE("expected X Y");
			a.kind = ACT_RESIZE;
			a.x = mw_parse_int(arg1);
			a.y = mw_parse_int(arg2);
			a.has_xy = 1;
			a.resizing = 1;
		} else if (!strcmp(cmd, "mark")) {
			if (!hc_next_token(line, &cursor, "\r\n", arg1, sizeof arg1))
				BAD_LINE("expected mark TEXT");
			a.kind = ACT_MARK;
			size_t mlen = strlen(arg1);
			if (mlen >= sizeof a.mark) mlen = sizeof a.mark - 1;
			for (size_t i = 0; i < mlen; i++)
				*MW_AT(char, a.mark, i) = *MW_AT(const char, arg1, i);
			*MW_AT(char, a.mark, mlen) = 0;
		} else if (!strcmp(cmd, "wait")) {
			if (!hc_next_token(line, &cursor, " \t\r\n", arg1, sizeof arg1))
				BAD_LINE("expected mapped|unmapped|configure|commit|popup|nopopup");
			int has_ms = hc_next_token(line, &cursor, " \t\r\n",
						   arg2, sizeof arg2);
			a.kind = ACT_WAIT;
			if (!strcmp(arg1, "mapped"))
				a.code = WAIT_MAPPED;
			else if (!strcmp(arg1, "unmapped"))
				a.code = WAIT_UNMAPPED;
			else if (!strcmp(arg1, "configure"))
				a.code = WAIT_CONFIGURE;
			else if (!strcmp(arg1, "commit"))
				a.code = WAIT_COMMIT;
			else if (!strcmp(arg1, "popup"))
				a.code = WAIT_POPUP;
			else if (!strcmp(arg1, "nopopup"))
				a.code = WAIT_NOPOPUP;
			else
				BAD_LINE("unknown wait condition");
			a.timeout_ms = has_ms ? mw_parse_int(arg2) : WAIT_DEFAULT_MS;
			if (a.timeout_ms <= 0)
				BAD_LINE("bad wait timeout");
		} else {
			BAD_LINE("unknown command");
		}

		if (comp->action_count == cap) {
			void *__single grown_raw;
			cap *= 2;
			grown_raw = realloc(comp->actions,
					    (size_t)cap * sizeof *comp->actions);
			if (!grown_raw)
				BAD_LINE("out of memory");
			comp->actions = MW_FORGE_PTR(struct mw_action *, grown_raw);
		}
		*MW_AT(struct mw_action, comp->actions,
		       (size_t)comp->action_count++) = a;
	}
#undef BAD_LINE
	fclose(fp);
	return 0;
}

static struct mw_device *_Nullable pointer_for_surface(struct mw_compositor *comp,
					     struct mw_surface *_Nullable surface)
{
	struct mw_device *__single dev = NULL;

	if (surface && surface->resource)
		dev = device_for_client(&comp->pointers,
			HC_WL_EXPR(struct wl_client *,
				   wl_resource_get_client(surface->resource)));
	return dev ? dev : first_device(&comp->pointers);
 }

static struct mw_device *_Nullable touch_for_surface(struct mw_compositor *comp,
					   struct mw_surface *_Nullable surface)
{
	struct mw_device *__single dev = NULL;

	if (surface && surface->resource)
		dev = device_for_client(&comp->touches,
			HC_WL_EXPR(struct wl_client *,
				   wl_resource_get_client(surface->resource)));
	return dev ? dev : first_device(&comp->touches);
 }

static struct mw_device *_Nullable keyboard_for_surface(struct mw_compositor *comp,
					      struct mw_surface *_Nullable surface)
{
	struct mw_device *__single dev = NULL;

	if (surface && surface->resource)
		dev = device_for_client(&comp->keyboards,
			HC_WL_EXPR(struct wl_client *,
				   wl_resource_get_client(surface->resource)));
	return dev ? dev : first_device(&comp->keyboards);
 }

static void pointer_enter(struct mw_device *dev, struct mw_surface *surface,
			  int x, int y)
{
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(surface->comp));
	if (!dev || !surface || !comp) return;
	uint32_t serial = wl_display_next_serial(comp->display);
	wl_pointer_send_enter(dev->resource, serial, surface->resource,
			      wl_fixed_from_int(x), wl_fixed_from_int(y));
	dev->entered = 1;
	dev->enter_serial = serial;
 }

void pointer_leave(struct mw_device *dev, struct mw_surface *surface)
{
	if (!dev || !surface) return;
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(surface->comp));
	if (!comp) return;
	wl_pointer_send_leave(dev->resource,
			      wl_display_next_serial(comp->display),
			      surface->resource);
	dev->entered = 0;
	dev->entered_surface = NULL;
	dev->enter_serial = 0;
 }

/* Move pointer focus to `surface`, sending leave/enter as a compositor does
 * when the pointer crosses between surfaces (e.g. into an open popup). */
static void pointer_focus(struct mw_device *dev, struct mw_surface *surface,
			  int x, int y)
{
	if (!dev || !surface) return;
	if (dev->entered_surface == surface) return;
	if (dev->entered_surface) pointer_leave(dev, dev->entered_surface);
	pointer_enter(dev, surface, x, y);
	dev->entered_surface = surface;
 }

static void keyboard_enter(struct mw_device *dev, struct mw_surface *surface)
{
	struct mw_compositor *__single comp =
		((struct mw_compositor *__single)(surface->comp));
	if (!dev || !surface || !comp) return;
	struct wl_array keys;
	uint32_t serial = wl_display_next_serial(comp->display);

	wl_array_init(&keys);
	wl_keyboard_send_enter(dev->resource, serial, surface->resource, &keys);
	wl_array_release(&keys);
	wl_keyboard_send_modifiers(dev->resource,
				   wl_display_next_serial(comp->display),
				   0, 0, 0, 0);
	dev->entered = 1;
 }

void execute_action(struct mw_compositor *comp, struct mw_action *a)
{
	/* The open popup, if any, keeps the focus; otherwise the most recently
	 * mapped ordinary toplevel is the active window. */
	struct mw_surface *__single surface = ((struct mw_surface *__single)(comp->popup_surface ?
		comp->popup_surface : fallback_toplevel(comp, NULL)));
	if (hc_trace)
		fprintf(stderr, "HC: action kind=%d surface=%p %dx%d\n",
			a->kind, (void*)surface, surface ? surface->buf_w : 0,
			surface ? surface->buf_h : 0);

	switch (a->kind) {
	case ACT_MOTION: {
		struct mw_device *__single dev = ((struct mw_device *__single)(pointer_for_surface(comp, surface)));
		if (!dev || !surface)
			return;
		comp->ptr_x = a->x;
		comp->ptr_y = a->y;
		pointer_focus(dev, surface, a->x, a->y);
		wl_pointer_send_motion(dev->resource, now_ms(),
				       wl_fixed_from_int(a->x),
				       wl_fixed_from_int(a->y));
		wl_pointer_send_frame(dev->resource);
		notify_input_observers(comp);
		if (comp->drag_active) {
			if (surface != comp->drag_surface) {
				drag_leave(comp);
				drag_enter(comp, surface, a->x, a->y);
			} else {
				drag_motion(comp, a->x, a->y);
			}
		}
		break;
	}
	case ACT_OUTSIDE: {
		struct mw_device *__single dev = ((struct mw_device *__single)(pointer_for_surface(comp, surface)));
		if (dev && dev->entered && dev->entered_surface &&
		    dev->entered_surface->resource) {
			wl_pointer_send_leave(dev->resource,
					      wl_display_next_serial(comp->display),
					      dev->entered_surface->resource);
			wl_pointer_send_frame(dev->resource);
			dev->entered = 0;
			dev->entered_surface = NULL;
		}
		comp->ptr_x = a->x;
		comp->ptr_y = a->y;
		notify_input_observers(comp);
		break;
	}
	case ACT_BUTTON: {
		struct mw_device *__single dev = ((struct mw_device *__single)(pointer_for_surface(comp, surface)));
		int bx, by;

		if (!dev || !surface)
			return;
		if (comp->drag_active && a->state == WL_POINTER_BUTTON_STATE_RELEASED) {
			drag_drop(comp);
			break;
		}
		/* Clicking outside an open popup dismisses it: the compositor
		 * sends xdg_popup.popup_done and the client is expected to take
		 * the popup down.  Without this the popup would stay up forever
		 * and a client that handles popup_done (as Motif consumers do)
		 * would never be exercised. */
		if (comp->popup_surface && a->state == WL_POINTER_BUTTON_STATE_PRESSED &&
		    (comp->popup_surface != surface ||
		     a->x < 0 || a->y < 0 ||
		     a->x >= comp->popup_surface->buf_w ||
		     a->y >= comp->popup_surface->buf_h)) {
			struct mw_xdg_surface *__single pxdg = ((struct mw_xdg_surface *__single)(comp->popup_surface->xdg_surface));
			if (pxdg && pxdg->popup) {
				xdg_popup_send_popup_done(pxdg->popup->resource);
				comp->popup_surface = NULL;
				comp->input_surface = comp->last_toplevel;
			}
		}
		/* A button with no coordinates of its own acts where the pointer
		 * already is, so scripts read as "move there, then click". */
		bx = a->has_xy ? a->x : comp->ptr_x;
		by = a->has_xy ? a->y : comp->ptr_y;
		comp->ptr_x = bx;
		comp->ptr_y = by;
		pointer_focus(dev, surface, bx, by);
		wl_pointer_send_button(dev->resource,
				       wl_display_next_serial(comp->display),
				       now_ms(), a->code, a->state);
		wl_pointer_send_frame(dev->resource);
		break;
	}
	case ACT_KEY: {
		struct mw_device *__single dev = ((struct mw_device *__single)(keyboard_for_surface(comp, surface)));
		if (!dev || !surface)
			return;
		/* Follow the input target: when the active window or popup
		 * changes (a dialog opened from a menu, say), send the old
		 * surface a leave and enter the new one, so the client routes
		 * keys to the window that is actually in front. */
		if (!dev->entered || dev->entered_surface != surface) {
			if (dev->entered_surface)
				wl_keyboard_send_leave(dev->resource,
						       wl_display_next_serial(comp->display),
						       dev->entered_surface->resource);
			keyboard_enter(dev, surface);
			dev->entered_surface = surface;
			comp->input_surface = surface;
		}
		wl_keyboard_send_key(dev->resource,
				     wl_display_next_serial(comp->display),
				     now_ms(), a->code, a->state);
		break;
	}
	case ACT_FRAME: {
		struct mw_device *__single dev = ((struct mw_device *__single)(pointer_for_surface(comp, surface)));
		if (dev)
			wl_pointer_send_frame(dev->resource);
		break;
	}
	case ACT_AXIS: {
		struct mw_device *__single dev = ((struct mw_device *__single)(pointer_for_surface(comp, surface)));
		int ver;
		if (!dev || !surface)
			return;
		pointer_focus(dev, surface, comp->ptr_x, comp->ptr_y);
		ver = HC_WL_EXPR(int, wl_resource_get_version(dev->resource));
		/* A wheel detent as a compositor delivers it: the continuous axis
		 * value, the discrete step count (axis_value120 on v8, the older
		 * axis_discrete below that), then the frame that batches them. */
		if (ver >= 5)
			wl_pointer_send_axis_source(dev->resource,
						    WL_POINTER_AXIS_SOURCE_WHEEL);
		wl_pointer_send_axis(dev->resource, now_ms(), a->code,
				     wl_fixed_from_int(a->value * 10));
		if (ver >= 8)
			wl_pointer_send_axis_value120(dev->resource, a->code,
						      a->value * 120);
		else if (ver >= 5)
			wl_pointer_send_axis_discrete(dev->resource, a->code,
						      a->value);
		wl_pointer_send_frame(dev->resource);
		break;
	}
	case ACT_TOUCH: {
		struct mw_device *__single dev = ((struct mw_device *__single)(touch_for_surface(comp, surface)));
		uint32_t serial, t;
		if (!dev || !surface)
			return;
		serial = wl_display_next_serial(comp->display);
		t = now_ms();
		/* down, a small motion, up: a complete tap. */
		wl_touch_send_down(dev->resource, serial, t, surface->resource, 0,
				   wl_fixed_from_int(a->x),
				   wl_fixed_from_int(a->y));
		wl_touch_send_frame(dev->resource);
		wl_touch_send_motion(dev->resource, t + 1, 0,
				     wl_fixed_from_int(a->x + 5),
				     wl_fixed_from_int(a->y + 5));
		wl_touch_send_frame(dev->resource);
		wl_touch_send_up(dev->resource, serial, t + 2, 0);
		wl_touch_send_frame(dev->resource);
		break;
	}
	case ACT_SLEEP:
	case ACT_WAIT:      /* handled by script_timer_func */
		break;
	case ACT_MARK:
		fprintf(stderr, "HC: mark %s\n", a->mark);
		break;
	case ACT_SCREENSHOT:
		capture_and_exit(comp);
		break;
	case ACT_RESIZE: {
		/* A compositor-driven resize: send a fresh xdg_toplevel.configure
		 * carrying the new size, then the xdg_surface.configure that
		 * completes it.  Only a toplevel can be resized this way. */
		struct mw_xdg_surface *__single xdg = ((struct mw_xdg_surface *__single)(surface ? surface->xdg_surface : NULL));
		if (xdg && xdg->toplevel) {
			struct wl_array states;
			wl_array_init(&states);
			if (a->resizing) {
				uint32_t *__single s = MW_FORGE_PTR(uint32_t *, wl_array_add(&states, sizeof(uint32_t)));
				if (s)
					*s = XDG_TOPLEVEL_STATE_RESIZING;
			}
			xdg_toplevel_send_configure(xdg->toplevel->resource,
						    a->x, a->y, &states);
			wl_array_release(&states);
			xdg_surface_send_configure(xdg->resource,
				wl_display_next_serial(comp->display));
			xdg->configured = 1;
		}
		break;
	}
	case ACT_POPUPDONE:
		if (comp->popup_surface) {
			struct mw_xdg_surface *__single pxdg = ((struct mw_xdg_surface *__single)(comp->popup_surface->xdg_surface));
			if (pxdg && pxdg->popup)
				xdg_popup_send_popup_done(pxdg->popup->resource);
			comp->popup_surface = NULL;
			comp->input_surface = comp->last_toplevel;
		}
		break;
	}
}

/* Walks the compositor surfaces list through Wayland's unchecked list macro. */
static int popup_mapped(struct mw_compositor *comp)
{

	struct mw_surface *__single s;
	MW_WL_LIST_FOR_EACH(s, &comp->surfaces, link)
		if (s->is_popup && s->mapped)
			return 1;
	return 0;
 }

static int wait_met(struct mw_compositor *comp, const struct mw_action *a)
{
	switch (a->code) {
	case WAIT_POPUP:     return popup_mapped(comp);
	case WAIT_NOPOPUP:   return !popup_mapped(comp);
	case WAIT_MAPPED:    return comp->n_mapped > comp->snap_mapped;
	case WAIT_UNMAPPED:  return comp->n_unmapped > comp->snap_unmapped;
	case WAIT_CONFIGURE: return comp->n_configured > comp->snap_configured;
	case WAIT_COMMIT:    return comp->n_commits > comp->snap_commits;
	}
	return 1;
 }

static const char *wait_name(uint32_t code)
{
	static const char *const names[] = {
		"mapped", "unmapped", "configure", "commit", "popup", "nopopup"
	};
	return code < sizeof names / sizeof names[0] ? names[code] : "?";
 }

static void snapshot_counters(struct mw_compositor *comp)
{
	comp->snap_mapped = comp->n_mapped;
	comp->snap_unmapped = comp->n_unmapped;
	comp->snap_configured = comp->n_configured;
	comp->snap_commits = comp->n_commits;
 }

/* Timer callback indexes the action array; action ownership stays with the
 * compositor. */
int script_timer_func(void *data)
{
	struct mw_compositor *__single comp =
		MW_FORGE_PTR(struct mw_compositor *, data);
	struct mw_action *a;

	if (comp->captured)
		return 0;
	if (comp->action_index >= comp->action_count)
		return 0;

	a = MW_AT(struct mw_action, comp->actions,
		  (size_t)comp->action_index);
	if (a->kind == ACT_WAIT) {
		if (!comp->wait_start_ms)
			comp->wait_start_ms = now_ms();
		if (!wait_met(comp, a)) {
			if (now_ms() - comp->wait_start_ms < (uint64_t)a->timeout_ms) {
				wl_event_source_timer_update(comp->script_timer,
							     WAIT_POLL_MS);
				return 0;
			}
			fprintf(stderr, "headless-compositor: script step %d: "
				"wait %s timed out after %d ms\n",
				comp->action_index + 1, wait_name(a->code),
				a->timeout_ms);
			comp->exit_status = HC_EXIT_WAIT;
		} else if (hc_trace) {
			fprintf(stderr, "HC: wait %s met after %u ms\n",
				wait_name(a->code),
				(unsigned)(now_ms() - comp->wait_start_ms));
		}
		comp->wait_start_ms = 0;
		comp->action_index++;
	} else {
		execute_action(comp, MW_AT(struct mw_action, comp->actions,
					   (size_t)comp->action_index++));
	}
	/* A following wait counts only what the client does from here on. */
	snapshot_counters(comp);

	if (comp->captured)
		return 0;
	if (comp->action_index < comp->action_count) {
		int delay = MW_AT(struct mw_action, comp->actions,
				  (size_t)comp->action_index)->delay_ms;
		if (delay <= 0)
			delay = SCRIPT_STEP_MS;
		wl_event_source_timer_update(comp->script_timer, delay);
	}
	return 0;
}

/* Starts the timer from the raw action array's first step delay. */
static void start_script(struct mw_compositor *comp)
{

	int delay;

	if (comp->script_started || comp->action_count == 0)
		return;
	comp->script_started = 1;
	/* A wait in the first step counts from startup: the script itself may
	 * only have started because the first window mapped. */
	comp->snap_mapped = comp->snap_unmapped = 0;
	comp->snap_configured = comp->snap_commits = 0;
	if (hc_trace)
		fprintf(stderr, "HC: script start\n");
	delay = HC_AT(struct mw_action, comp->actions, 0)->delay_ms;
	if (delay <= 0)
		delay = SCRIPT_STEP_MS;
	wl_event_source_timer_update(comp->script_timer, delay);
 }

/* Is there anything an input action could be delivered to?  Delivering motion or
 * a button to no surface is a silent no-op, so a script that starts before the
 * client has mapped its first toplevel loses those actions -- which looks
 * exactly like a client that ignored the input.  A slow starter (XForms spends
 * its first few hundred milliseconds in Xrm, the font list and the colormap
 * before it maps anything) needs the script to wait for the window. */
/* Queries fallback_toplevel with a NULL exclusion marker and depending on
 * the legacy raw surface list state. */
static int script_has_target(struct mw_compositor *comp)
{

	return comp->popup_surface != NULL ||
	       fallback_toplevel(comp, NULL) != NULL;
 }

int script_gate_func(void *data)
{
	struct mw_compositor *__single comp = HC_FORGE_PTR(struct mw_compositor *, data);

	/* Wait for a window to exist before delivering input, but not forever:
	 * a client that maps late still gets its script, and one that never
	 * maps at all does not hang the run past the backstop. */
	if (script_has_target(comp) ||
	    now_ms() - comp->script_gate_start_ms >= SCRIPT_BACKSTOP_MS)
		start_script(comp);
	else
		wl_event_source_timer_update(comp->script_gate,
					     SCRIPT_GATE_POLL_MS);
	return 0;
 }

/* Called when a surface becomes visible: start the script right away instead of
 * waiting for the next poll, so the first action lands as soon as possible. */
void script_gate_kick(struct mw_compositor *comp)
{
	if (!comp->script_started && comp->script_gate)
		HC_WL_VOID(script_gate_func(comp));
 }

