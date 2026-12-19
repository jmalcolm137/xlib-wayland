/* hc_capture.c — PNG screenshot capture for headless-compositor. */
#include "mw_safe.h"
#include "hc.h"
#include <errno.h>

/* ------------------------------------------------------------------ */
/* PNG output                                                          */
/* ------------------------------------------------------------------ */

static int write_png(const char *__null_terminated path _Noescape,
                     const uint8_t *rgba, int w, int h)
{
	png_image image;

	if (w <= 0 || h <= 0)
		return -1;
	memset(&image, 0, sizeof image);
	image.version = PNG_IMAGE_VERSION;
	image.width = (png_uint_32)w;
	image.height = (png_uint_32)h;
	image.format = PNG_FORMAT_RGBA;
	if (!png_image_write_to_file(&image, path, 0, rgba,
				     (png_int_32)w * 4, NULL)) {
		fprintf(stderr, "headless-compositor: cannot write %s: %s\n",
			path, image.message);
		return -1;
	}
	return 0;
}

static uint8_t unpremultiply(uint8_t c, uint8_t a)
{
	unsigned v;
	if (a == 0)
		return 0;
	if (a == 255)
		return c;
	v = ((unsigned)c * 255u + (unsigned)a / 2u) / (unsigned)a;
	return v > 255u ? 255u : (uint8_t)v;
 }

/*
 * Convert a wl_shm buffer to tightly packed RGBA8888 for PNG.  Returns 0 on
 * success and hands ownership of *out to the caller.
 */
static int buffer_to_rgba(struct mw_buffer *buf, uint8_t *_Nullable *out, int *out_w,
			  int *out_h)
{
	int w, h, x, y;
	int is_argb;
	size_t need, maplen;
	struct stat st;
	uint8_t *__single rgba;

	if (!buf || buf->fd < 0 || buf->stride <= 0 || buf->offset < 0)
		return -1;
	w = buf->width;
	h = buf->height;
	if (w <= 0 || h <= 0)
		return -1;
	/* Never read past a caller-supplied short stride. */
	if ((size_t)w * 4u > (size_t)buf->stride)
		w = buf->stride / 4;
	if (w <= 0)
		return -1;

	if (fstat(buf->fd, &st) < 0)
		return -1;
	need = (size_t)buf->offset + (size_t)buf->stride * (size_t)h;
	if ((size_t)st.st_size < need)
		return -1;
	maplen = (size_t)st.st_size;

	unsigned char *__single base = malloc(maplen);
	if (!base)
		return -1;
	unsigned char *__bidi_indexable basedst = mw_xlib_bytes_mut(base, maplen);
	size_t got = 0;
	while (got < maplen) {
		unsigned char chunk[4096];
		size_t want = maplen - got;
		if (want > sizeof chunk)
			want = sizeof chunk;
		ssize_t n = pread(buf->fd, chunk, want, (off_t)got);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			free(base);
			return -1;
		}
		if (n == 0)
			break;
		size_t take = (size_t)n;
		for (size_t i = 0; i < take; i++)
			basedst[got + i] = chunk[i];
		got += take;
	}
	if (got < need) {
		free(base);
		return -1;
	}

	rgba = malloc((size_t)w * (size_t)h * 4u);
	if (!rgba) {
		free(base);
		return -1;
	}

	const uint8_t *__bidi_indexable src = mw_xlib_text_bytes(base, maplen);
	uint8_t *__bidi_indexable dst =
		mw_xlib_bytes_mut(rgba, (size_t)w * (size_t)h * 4u);
	is_argb = (buf->format == WL_SHM_FORMAT_ARGB8888);
	for (y = 0; y < h; y++) {
		size_t rowoff = (size_t)buf->offset +
				(size_t)y * (size_t)buf->stride;
		size_t dstoff = (size_t)y * (size_t)w * 4u;
		for (x = 0; x < w; x++) {
			/* ARGB8888/XRGB8888 are 32-bit words in host byte order. */
			size_t p = rowoff + (size_t)x * 4u;
			uint8_t r, g, b, a;
#if MW_LITTLE_ENDIAN
			b = src[p];
			g = src[p + 1];
			r = src[p + 2];
			a = src[p + 3];
#else
			a = src[p];
			r = src[p + 1];
			g = src[p + 2];
			b = src[p + 3];
#endif
			if (is_argb) {
				r = unpremultiply(r, a);
				g = unpremultiply(g, a);
				b = unpremultiply(b, a);
			} else {
				a = 255;
			}
			size_t d = dstoff + (size_t)x * 4u;
			dst[d] = r;
			dst[d + 1] = g;
			dst[d + 2] = b;
			dst[d + 3] = a;
		}
	}

	free(base);
	*out = rgba;
	*out_w = w;
	*out_h = h;
	return 0;
}

/*
 * "largest / last-mapped" toplevel: greatest buffer area, breaking ties (and
 * falling back) by most recent map.
 */
static struct mw_surface *_Nullable pick_screenshot_surface(struct mw_compositor *comp)
{

	struct mw_surface *__single best = NULL;
	int64_t best_area = -1;
	uint64_t best_seq = 0;
	int pass;

	int smallest = comp->opt_capture_smallest;

	for (pass = 0; pass < 2; pass++) {
		for (struct wl_list *it = comp->surfaces.next;
		     it != &comp->surfaces; it = it->next) {
			struct mw_surface *s = hc_surface_from_link(it);
			int64_t area;

			if (!s->buffer)
				continue;
			if (pass == 0 && !s->is_toplevel)
				continue;
			area = (int64_t)s->buf_w * (int64_t)s->buf_h;
			/* Tiny helper windows are not interesting; skip them. */
			if (smallest && (s->buf_w < 40 || s->buf_h < 40))
				continue;
			if ((smallest && (best_area < 0 || area < best_area)) ||
			    (!smallest &&
			     (area > best_area ||
			      (area == best_area && s->map_seq > best_seq)))) {
				best = s;
				best_area = area;
				best_seq = s->map_seq;
			}
		}
		if (best)
			return best;
	}
	return best;
 }

/* A mapped surface's pixels as RGBA, cropped to its viewport source, in
 * buffer pixels.  0 on success. */
static int surface_to_rgba(struct mw_surface *s, uint8_t *_Nullable *out, int *ow,
			   int *oh)
{
	struct mw_buffer *__single _Nullable buf =
		s && s->buffer ? hc_get_buffer(s->buffer) : NULL;
	uint8_t *__single _Nullable rgba = NULL;
	int w = 0, h = 0;

	if (!buf || buffer_to_rgba(buf, &rgba, &w, &h) != 0 || !rgba)
		return -1;
	/* A viewport crops the (possibly larger) buffer down to the window:
	 * present only the source rectangle.  The source rect is in
	 * surface-local coordinates, so it is scaled by the surface's buffer
	 * scale to reach buffer (physical) pixels. */
	int64_t bfs = s->buffer_scale > 0 ? s->buffer_scale : 1;
	int64_t vsx = s->vp_sx * bfs, vsy = s->vp_sy * bfs;
	int64_t vsw = s->vp_sw * bfs, vsh = s->vp_sh * bfs;
	if (s->has_vp_source && s->vp_sw > 0 && s->vp_sh > 0 &&
	    vsx >= 0 && vsy >= 0 && vsx < w && vsy < h &&
	    (vsw < w || vsh < h || vsx || vsy)) {
		int cw = (int)(vsw < w - vsx ? vsw : w - vsx);
		int ch = (int)(vsh < h - vsy ? vsh : h - vsy);
		int y;
		uint8_t *__single _Nullable crop =
			malloc((size_t)cw * (size_t)ch * 4u);
		if (crop) {
			uint8_t *__bidi_indexable cv =
				mw_xlib_bytes_mut(crop, (size_t)cw * (size_t)ch * 4u);
			const uint8_t *__bidi_indexable rv =
				mw_xlib_text_bytes(rgba, (size_t)w * (size_t)h * 4u);
			for (y = 0; y < ch; y++) {
				size_t doff = (size_t)y * (size_t)cw * 4u;
				size_t soff = ((size_t)(y + vsy) * (size_t)w +
					       (size_t)vsx) * 4u;
				for (size_t k = 0; k < (size_t)cw * 4u; k++)
					cv[doff + k] = rv[soff + k];
			}
			free(rgba);
			rgba = crop;
			w = cw;
			h = ch;
		}
	}
	*out = rgba;
	*ow = w;
	*oh = h;
	return 0;
}

static struct mw_surface *_Nullable surface_of_xdg(struct mw_compositor *comp,
					 const struct mw_xdg_surface *xdg)
{

	if (!xdg)
		return NULL;
	for (struct wl_list *it = comp->surfaces.next; it != &comp->surfaces;
	     it = it->next) {
		struct mw_surface *s = hc_surface_from_link(it);
		if (s->xdg_surface == xdg)
			return s;
	}
	return NULL;
 }

/* Where popup p sits in base's surface-local coordinates, following the
 * parent chain (a submenu's parent is a menu).  Returns its depth (1 for a
 * direct child), or 0 when the chain does not lead to base. */
static int popup_origin(struct mw_compositor *comp, struct mw_surface *p,
			struct mw_surface *base, int *x, int *y)
{
	int depth, ox = 0, oy = 0;

	for (depth = 1; depth <= 8; depth++) {
		struct mw_popup *_Nullable pop = p->xdg_surface ? p->xdg_surface->popup : NULL;
		struct mw_surface *__single parent;
		if (!pop)
			return 0;
		parent = surface_of_xdg(comp, pop->parent);
		if (!parent)
			return 0;
		/* xdg_popup positions are relative to the parent's window
		 * geometry; the popup's own geometry offset moves it back. */
		ox += pop->x;
		oy += pop->y;
		if (p->geom_w > 0 && p->geom_h > 0) {
			ox -= p->geom_x;
			oy -= p->geom_y;
		}
		if (parent->geom_w > 0 && parent->geom_h > 0) {
			ox += parent->geom_x;
			oy += parent->geom_y;
		}
		if (parent == base) {
			*x = ox;
			*y = oy;
			return depth;
		}
		p = parent;
	}
	return 0;
 }

/* Draw the open popups (menus) over the captured toplevel, parents before
 * their submenus, so a screenshot shows what a user would see. */
static void composite_popups(struct mw_compositor *comp,
			     struct mw_surface *base, uint8_t *rgba, int w,
			     int h)
{
	int64_t bfs = base->buffer_scale > 0 ? base->buffer_scale : 1;
	int depth;
	uint8_t *__bidi_indexable dst =
		mw_xlib_bytes_mut(rgba, (size_t)w * (size_t)h * 4u);

	for (depth = 1; depth <= 8; depth++) {
		for (struct wl_list *it = comp->surfaces.next;
		     it != &comp->surfaces; it = it->next) {
			struct mw_surface *p = hc_surface_from_link(it);
			uint8_t *__single _Nullable src = NULL;
			int px = 0, py = 0, pw, ph, x, y;

			if (!p->is_popup || !p->mapped || !p->buffer)
				continue;
			if (popup_origin(comp, p, base, &px, &py) != depth)
				continue;
			if (surface_to_rgba(p, &src, &pw, &ph) != 0 || !src)
				continue;
			px = (int)(px * bfs);
			py = (int)(py * bfs);
			const uint8_t *__bidi_indexable sv =
				mw_xlib_text_bytes(src, (size_t)pw * (size_t)ph * 4u);
			for (y = 0; y < ph; y++) {
				if (py + y < 0 || py + y >= h)
					continue;
				for (x = 0; x < pw; x++) {
					size_t so = ((size_t)y * (size_t)pw +
						     (size_t)x) * 4u;
					unsigned a = sv[so + 3], c;
					if (px + x < 0 || px + x >= w || a == 0)
						continue;
					size_t d = ((size_t)(py + y) * (size_t)w +
						    (size_t)(px + x)) * 4u;
					for (c = 0; c < 3; c++)
						dst[d + c] =
							(uint8_t)((sv[so + c] * a +
								  dst[d + c] * (255u - a)) / 255u);
					dst[d + 3] = 255;
				}
			}
			free(src);
			if (hc_trace)
				fprintf(stderr, "HC: composited popup %dx%d at %d,%d\n",
					pw, ph, px, py);
		}
	}
}

void save_screenshot_path(struct mw_compositor *comp, const char *path _Noescape)
{

	struct mw_surface *__single s = ((struct mw_surface *__single)(pick_screenshot_surface(comp)));
	uint8_t *__single rgba = ((uint8_t *__single)(NULL));
	int w = 0, h = 0;

	if (s && s->buffer) {
		if (surface_to_rgba(s, &rgba, &w, &h) == 0) {
			if (s->is_toplevel)
				composite_popups(comp, s, rgba, w, h);
			if (write_png(path, rgba, w, h) == 0)
				fprintf(stderr,
					"headless-compositor: captured %dx%d -> %s\n",
					w, h, path);
		} else {
			fprintf(stderr,
				"headless-compositor: could not read the mapped buffer\n");
		}
	} else {
		fprintf(stderr,
			"headless-compositor: no mapped surface; writing a blank frame\n");
		/* Scripted input needs a window to go to; if none was ever
		 * mapped, every step was silently dropped. */
		if (comp->action_count > 0 && comp->n_mapped == 0 &&
		    !comp->exit_status)
			comp->exit_status = HC_EXIT_NOWINDOW;
	}

	if (!rgba) {
		size_t i, n;
		w = comp->width > 0 ? comp->width : 1;
		h = comp->height > 0 ? comp->height : 1;
		n = (size_t)w * (size_t)h;
		rgba = malloc(n * 4u);
		if (rgba) {
			uint8_t *__bidi_indexable fv =
				mw_xlib_bytes_mut(rgba, n * 4u);
			for (i = 0; i < n; i++) {
				fv[i * 4u + 0] = 0;
				fv[i * 4u + 1] = 0;
				fv[i * 4u + 2] = 0;
				fv[i * 4u + 3] = 255;
			}
			write_png(path, rgba, w, h);
		}
	}
	free(rgba);
 }

static void save_screenshot(struct mw_compositor *comp)
{
	if (!comp->output_path) return;
	save_screenshot_path(comp, comp->output_path);
 }

void capture_and_exit(struct mw_compositor *comp)
{

	if (comp->captured)
		return;
	comp->captured = 1;
	save_screenshot(comp);
	wl_display_terminate(comp->display);
 }

