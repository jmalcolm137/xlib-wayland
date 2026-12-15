/* hc_capture.c — PNG screenshot capture for headless-compositor. */
#include "mw_safe.h"
#include "hc.h"

/* ------------------------------------------------------------------ */
/* PNG output                                                          */
/* ------------------------------------------------------------------ */

static int write_png(const char *path, const uint8_t *rgba, int w, int h)
{__unsafe { 
	FILE *__single fp;
	png_structp png;
	png_infop info;
	png_bytep *__single rows;
	int y;
	volatile int rc = -1;   /* survives png's longjmp on error */

	if (w <= 0 || h <= 0)
		return -1;

	fp = fopen(path, "wb");
	if (!fp) {
		fprintf(stderr, "headless-compositor: cannot open %s: %s\n",
			path, strerror(errno));
		return -1;
	}
	png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	if (!png)
		goto out_fp;
	info = png_create_info_struct(png);
	if (!info)
		goto out_png;
	if (setjmp(png_jmpbuf(png)))
		goto out_info;

	png_init_io(png, fp);
	png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, 8,
		     PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
		     PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png, info);

	rows = malloc(sizeof(png_bytep) * (size_t)h);
	if (!rows)
		goto out_info;
	for (y = 0; y < h; y++)
		((png_bytep *__unsafe_indexable)(rows))[y] = (png_bytep)(((const uint8_t *)mw_forge((( (const uint8_t *__unsafe_indexable)(rgba)) + ((size_t)y * (size_t)w * 4u)))));
	png_write_image(png, rows);
	png_write_end(png, NULL);
	free(rows);
	rc = 0;

out_info:
	png_destroy_write_struct(&png, &info);
	goto out_fp;
out_png:
	png_destroy_write_struct(&png, NULL);
out_fp:
	fclose(fp);
	return rc;
 }}

static uint8_t unpremultiply(uint8_t c, uint8_t a)
{__unsafe { 
	unsigned v;
	if (a == 0)
		return 0;
	if (a == 255)
		return c;
	v = ((unsigned)c * 255u + (unsigned)a / 2u) / (unsigned)a;
	return v > 255u ? 255u : (uint8_t)v;
 }}

/*
 * Convert a wl_shm buffer to tightly packed RGBA8888 for PNG.  Returns 0 on
 * success and hands ownership of *out to the caller.
 */
static int buffer_to_rgba(struct mw_buffer *buf, uint8_t **out, int *out_w,
			  int *out_h)
{__unsafe { 
	int w, h, x, y;
	int is_argb;
	size_t need, maplen;
	struct stat st;
	void *__single base;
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

	base = mmap(NULL, maplen, PROT_READ, MAP_SHARED, buf->fd, 0);
	if (base == MAP_FAILED)
		return -1;

	rgba = malloc((size_t)w * (size_t)h * 4u);
	if (!rgba) {
		munmap(base, maplen);
		return -1;
	}

	is_argb = (buf->format == WL_SHM_FORMAT_ARGB8888);
	for (y = 0; y < h; y++) {
		const uint8_t *__single row = ((const uint8_t *__single)(((const uint8_t *)mw_forge((( (const uint8_t *__unsafe_indexable)(((const uint8_t *)mw_forge((( (const uint8_t *__unsafe_indexable)((const uint8_t *)base)) + (buf->offset)))))) + ((size_t)y * (size_t)buf->stride))))));
		uint8_t *__single dst = ((uint8_t *__single)(((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(rgba)) + ((size_t)y * (size_t)w * 4u))))));

		for (x = 0; x < w; x++) {
			/* ARGB8888/XRGB8888 are 32-bit words in host byte order. */
			const uint8_t *__single p = ((const uint8_t *__single)(((const uint8_t *)mw_forge((( (const uint8_t *__unsafe_indexable)(row)) + ((size_t)x * 4u))))));
			uint8_t r, g, b, a;
#if MW_LITTLE_ENDIAN
			b = ((const uint8_t *__unsafe_indexable)(p))[0]; g = ((const uint8_t *__unsafe_indexable)(p))[1]; r = ((const uint8_t *__unsafe_indexable)(p))[2]; a = ((const uint8_t *__unsafe_indexable)(p))[3];
#else
			a = p[0]; r = p[1]; g = p[2]; b = p[3];
#endif
			if (is_argb) {
				r = unpremultiply(r, a);
				g = unpremultiply(g, a);
				b = unpremultiply(b, a);
			} else {
				a = 255;
			}
			((uint8_t *__unsafe_indexable)(dst))[0] = r;
			((uint8_t *__unsafe_indexable)(dst))[1] = g;
			((uint8_t *__unsafe_indexable)(dst))[2] = b;
			((uint8_t *__unsafe_indexable)(dst))[3] = a;
			(dst = ((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(dst)) + (4)))));
		}
	}

	munmap(base, maplen);
	*out = rgba;
	*out_w = w;
	*out_h = h;
	return 0;
 }}

/*
 * "largest / last-mapped" toplevel: greatest buffer area, breaking ties (and
 * falling back) by most recent map.
 */
static struct mw_surface *pick_screenshot_surface(struct mw_compositor *comp)
{__unsafe { 
	struct mw_surface *__single s, *best = NULL;
	int64_t best_area = -1;
	uint64_t best_seq = 0;
	int pass;

	int smallest = comp->opt_capture_smallest;

	for (pass = 0; pass < 2; pass++) {
		MW_WL_LIST_FOR_EACH(s, &comp->surfaces, link) {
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
 }}

/* A mapped surface's pixels as RGBA, cropped to its viewport source, in
 * buffer pixels.  0 on success. */
static int surface_to_rgba(struct mw_surface *s, uint8_t **out, int *ow,
			   int *oh)
{__unsafe { 
	struct mw_buffer *__single buf = ((struct mw_buffer *__single)(s && s->buffer ?
		wl_resource_get_user_data(s->buffer) : NULL));
	uint8_t *__single rgba = ((uint8_t *__single)(NULL));
	int w = 0, h = 0;

	if (!buf || buffer_to_rgba(buf, &rgba, &w, &h) != 0)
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
		uint8_t *__single crop = ((uint8_t *__single)(malloc((size_t)cw * (size_t)ch * 4u)));
		if (crop) {
			for (y = 0; y < ch; y++)
				mw_memcpy(((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(crop)) + ((size_t)y * cw * 4u)))),
				       ((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(rgba)) + (((size_t)(y + vsy) * w + vsx) * 4u)))),
				       (size_t)cw * 4u);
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
 }}

static struct mw_surface *surface_of_xdg(struct mw_compositor *comp,
					 const struct mw_xdg_surface *xdg)
{__unsafe { 
	struct mw_surface *__single s;
	if (!xdg)
		return NULL;
	MW_WL_LIST_FOR_EACH(s, &comp->surfaces, link)
		if (s->xdg_surface == xdg)
			return s;
	return NULL;
 }}

/* Where popup p sits in base's surface-local coordinates, following the
 * parent chain (a submenu's parent is a menu).  Returns its depth (1 for a
 * direct child), or 0 when the chain does not lead to base. */
static int popup_origin(struct mw_compositor *comp, struct mw_surface *p,
			struct mw_surface *base, int *x, int *y)
{__unsafe { 
	int depth, ox = 0, oy = 0;

	for (depth = 1; depth <= 8; depth++) {
		struct mw_popup *__single pop = ((struct mw_popup *__single)(p->xdg_surface ? p->xdg_surface->popup : NULL));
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
 }}

/* Draw the open popups (menus) over the captured toplevel, parents before
 * their submenus, so a screenshot shows what a user would see. */
static void composite_popups(struct mw_compositor *comp,
			     struct mw_surface *base, uint8_t *rgba, int w,
			     int h)
{__unsafe { 
	int64_t bfs = base->buffer_scale > 0 ? base->buffer_scale : 1;
	int depth;

	for (depth = 1; depth <= 8; depth++) {
		struct mw_surface *__single p;
		MW_WL_LIST_FOR_EACH(p, &comp->surfaces, link) {
			uint8_t *__single src;
			int px = 0, py = 0, pw, ph, x, y;

			if (!p->is_popup || !p->mapped || !p->buffer)
				continue;
			if (popup_origin(comp, p, base, &px, &py) != depth)
				continue;
			if (surface_to_rgba(p, &src, &pw, &ph) != 0)
				continue;
			px = (int)(px * bfs);
			py = (int)(py * bfs);
			for (y = 0; y < ph; y++) {
				if (py + y < 0 || py + y >= h)
					continue;
				for (x = 0; x < pw; x++) {
					const uint8_t *__single sp = ((const uint8_t *__single)(((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(src)) + (((size_t)y * pw + x) * 4u))))));
					uint8_t *__single dp;
					unsigned a = ((const uint8_t *__unsafe_indexable)(sp))[3], c;
					if (px + x < 0 || px + x >= w || a == 0)
						continue;
					dp = ((uint8_t *)mw_forge((( (uint8_t *__unsafe_indexable)(rgba)) + (((size_t)(py + y) * w + px + x) * 4u))));
					for (c = 0; c < 3; c++)
						((uint8_t *__unsafe_indexable)(dp))[c] = (uint8_t)((((const uint8_t *__unsafe_indexable)(sp))[c] * a +
							((uint8_t *__unsafe_indexable)(dp))[c] * (255u - a)) / 255u);
					((uint8_t *__unsafe_indexable)(dp))[3] = 255;
				}
			}
			free(src);
			if (hc_trace)
				fprintf(stderr, "HC: composited popup %dx%d at %d,%d\n",
					pw, ph, px, py);
		}
	}
 }}

void save_screenshot_path(struct mw_compositor *comp, const char *path)
{__unsafe { 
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
			for (i = 0; i < n; i++) {
				((uint8_t *__unsafe_indexable)(rgba))[i * 4u + 0] = 0;
				((uint8_t *__unsafe_indexable)(rgba))[i * 4u + 1] = 0;
				((uint8_t *__unsafe_indexable)(rgba))[i * 4u + 2] = 0;
				((uint8_t *__unsafe_indexable)(rgba))[i * 4u + 3] = 255;
			}
			write_png(path, rgba, w, h);
		}
	}
	free(rgba);
 }}

static void save_screenshot(struct mw_compositor *comp)
{__unsafe { 
	save_screenshot_path(comp, comp->output_path);
 }}

void capture_and_exit(struct mw_compositor *comp)
{__unsafe { 
	if (comp->captured)
		return;
	comp->captured = 1;
	save_screenshot(comp);
	wl_display_terminate(comp->display);
 }}

