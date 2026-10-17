/*
 * lf-map-canvas.c - a CPU RGBA sheet the maps are inked on
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Small software rasteriser: everything blends with straight alpha over
 * what is there.  Lines are stamped with a round pen every half pixel,
 * which is slow for long lines and plenty for map sheets of a few
 * hundred pixels repainted only when something changed.  The parchment
 * is ours: hashed value noise, no picture.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define MAX_LINE (8192.0)

G_DEFINE_ENUM_TYPE(LfMapGlyph, lf_map_glyph,
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_DOT, "dot"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_SQUARE, "square"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_DIAMOND, "diamond"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_TRIANGLE, "triangle"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_CROSS, "cross"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_STAR, "star"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_HOUSE, "house"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_FLAG, "flag"),
	G_DEFINE_ENUM_VALUE(LF_MAP_GLYPH_RING, "ring"))

struct _LfMapCanvas {
	GObject  parent_instance;

	guint    width;
	guint    height;
	guint8  *pixels;
	guint    serial;
	guint8  *paper;       /* the last parchment painted, NULL for none */
	guint32  paper_seed;
};

G_DEFINE_FINAL_TYPE(LfMapCanvas, lf_map_canvas, G_TYPE_OBJECT)

static void
lf_map_canvas_finalize(GObject *object)
{
	g_free(LF_MAP_CANVAS(object)->pixels);
	g_free(LF_MAP_CANVAS(object)->paper);

	G_OBJECT_CLASS(lf_map_canvas_parent_class)->finalize(object);
}

static void
lf_map_canvas_class_init(LfMapCanvasClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_map_canvas_finalize;
}

static void
lf_map_canvas_init(LfMapCanvas *self)
{
	(void)self;
}

LfMapCanvas *
lf_map_canvas_new(
	guint width,
	guint height
){
	LfMapCanvas *self;

	self = (LfMapCanvas *)g_object_new(LF_TYPE_MAP_CANVAS, NULL);
	lf_map_canvas_resize(self, width, height);
	return self;
}

guint
lf_map_canvas_get_width(LfMapCanvas *self)
{
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), 0);

	return self->width;
}

guint
lf_map_canvas_get_height(LfMapCanvas *self)
{
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), 0);

	return self->height;
}

void
lf_map_canvas_resize(
	LfMapCanvas *self,
	guint        width,
	guint        height
){
	g_return_if_fail(LF_IS_MAP_CANVAS(self));

	width = CLAMP(width, 1u, LF_MAP_CANVAS_MAX_SIDE);
	height = CLAMP(height, 1u, LF_MAP_CANVAS_MAX_SIDE);
	g_free(self->pixels);
	g_clear_pointer(&self->paper, g_free);
	self->width = width;
	self->height = height;
	self->pixels = (guint8 *)g_malloc0((gsize)width * height * 4u);
	self->serial++;
}

guint
lf_map_canvas_get_serial(LfMapCanvas *self)
{
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), 0);

	return self->serial;
}

guint8 *
lf_map_canvas_get_data(
	LfMapCanvas *self,
	gsize       *n_bytes
){
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), NULL);
	g_return_val_if_fail(n_bytes != NULL, NULL);

	*n_bytes = (gsize)self->width * self->height * 4u;
	return self->pixels;
}

GBytes *
lf_map_canvas_get_bytes(LfMapCanvas *self)
{
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), NULL);

	return g_bytes_new(self->pixels, (gsize)self->width * self->height * 4u);
}

gboolean
lf_map_canvas_get_pixel(
	LfMapCanvas *self,
	gint         x,
	gint         y,
	guint8      *out_rgba
){
	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), FALSE);
	g_return_val_if_fail(out_rgba != NULL, FALSE);

	if (x < 0 || y < 0 || (guint)x >= self->width || (guint)y >= self->height) {
		memset(out_rgba, 0, 4);
		return FALSE;
	}
	memcpy(out_rgba, &self->pixels[((gsize)y * self->width + (guint)x) * 4u], 4);
	return TRUE;
}

guint
lf_map_canvas_count_near(
	LfMapCanvas  *self,
	const guint8 *rgba,
	guint         tolerance
){
	gsize i;
	gsize n;
	guint count;

	g_return_val_if_fail(LF_IS_MAP_CANVAS(self), 0);
	g_return_val_if_fail(rgba != NULL, 0);

	count = 0;
	n = (gsize)self->width * self->height;
	for (i = 0; i < n; i++) {
		const guint8 *p = &self->pixels[i * 4u];

		if ((guint)ABS((gint)p[0] - (gint)rgba[0]) <= tolerance &&
		    (guint)ABS((gint)p[1] - (gint)rgba[1]) <= tolerance &&
		    (guint)ABS((gint)p[2] - (gint)rgba[2]) <= tolerance)
			count++;
	}
	return count;
}

void
lf_map_canvas_clear(
	LfMapCanvas  *self,
	const guint8 *rgba
){
	gsize i;
	gsize n;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(rgba != NULL);

	n = (gsize)self->width * self->height;
	for (i = 0; i < n; i++)
		memcpy(&self->pixels[i * 4u], rgba, 4);
	self->serial++;
}

void
lf_map_canvas_touch(LfMapCanvas *self)
{
	g_return_if_fail(LF_IS_MAP_CANVAS(self));

	self->serial++;
}

/* --- noise --- */

/* a 32-bit integer hash of the cell and seed (lowbias32-style) */
static guint32
hash3(
	guint32 seed,
	gint    x,
	gint    y
){
	guint32 h;

	h = seed * 0x9e3779b9u ^ (guint32)x * 0x85ebca6bu ^ (guint32)y * 0xc2b2ae35u;
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

gdouble
lf_map_canvas_noise(
	guint32 seed,
	gint    x,
	gint    y
){
	return (gdouble)(hash3(seed, x, y) & 0xffffffu) / (gdouble)0xffffffu;
}

/* value noise: hashed lattice values at @cell spacing, smoothly blended */
static gdouble
value_noise(
	guint32 seed,
	gdouble x,
	gdouble y,
	gdouble cell
){
	gdouble fx;
	gdouble fy;
	gint ix;
	gint iy;
	gdouble a;
	gdouble b;
	gdouble c;
	gdouble d;

	x /= cell;
	y /= cell;
	ix = (gint)floor(x);
	iy = (gint)floor(y);
	fx = x - (gdouble)ix;
	fy = y - (gdouble)iy;
	fx = fx * fx * (3.0 - 2.0 * fx);
	fy = fy * fy * (3.0 - 2.0 * fy);
	a = lf_map_canvas_noise(seed, ix, iy);
	b = lf_map_canvas_noise(seed, ix + 1, iy);
	c = lf_map_canvas_noise(seed, ix, iy + 1);
	d = lf_map_canvas_noise(seed, ix + 1, iy + 1);
	return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

void
lf_map_canvas_paint_parchment(
	LfMapCanvas *self,
	guint32      seed
){
	guint x;
	guint y;
	guint f;
	gdouble cx;
	gdouble cy;
	guint fibres;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));

	/* the same sheet again: copied from the last one (a repaint of a map
	 * costs its ink, not its paper) */
	if (self->paper != NULL && self->paper_seed == seed) {
		memcpy(self->pixels, self->paper, (gsize)self->width * self->height * 4u);
		self->serial++;
		return;
	}
	cx = (gdouble)self->width * 0.5;
	cy = (gdouble)self->height * 0.5;
	for (y = 0; y < self->height; y++) {
		for (x = 0; x < self->width; x++) {
			guint8 *p;
			gdouble n;
			gdouble edge;
			gdouble dx;
			gdouble dy;
			gdouble tone;

			/* blotches: two octaves; grain: per-pixel hash */
			n = 0.65 * value_noise(seed, (gdouble)x, (gdouble)y, 48.0) +
			    0.35 * value_noise(seed + 17u, (gdouble)x, (gdouble)y, 13.0);
			n += (lf_map_canvas_noise(seed + 101u, (gint)x, (gint)y) - 0.5) * 0.12;
			/* the sheet darkens towards its edges */
			dx = ((gdouble)x - cx) / cx;
			dy = ((gdouble)y - cy) / cy;
			edge = MAX(fabs(dx), fabs(dy));
			edge = edge > 0.8 ? (edge - 0.8) / 0.2 : 0.0;
			tone = 1.0 - 0.10 * (n - 0.5) * 2.0 - 0.22 * edge * edge;
			tone = CLAMP(tone, 0.55, 1.05);
			p = &self->pixels[((gsize)y * self->width + x) * 4u];
			p[0] = (guint8)CLAMP(228.0 * tone, 0.0, 255.0);
			p[1] = (guint8)CLAMP(209.0 * tone, 0.0, 255.0);
			p[2] = (guint8)CLAMP(164.0 * tone, 0.0, 255.0);
			p[3] = 255;
		}
	}
	/* fibres: short faint strokes */
	fibres = (self->width * self->height) / 900u;
	for (f = 0; f < fibres; f++) {
		static const guint8 fibre[4] = { 150, 120, 80, 28 };
		gdouble x0;
		gdouble y0;
		gdouble angle;
		gdouble length;

		x0 = lf_map_canvas_noise(seed + 211u, (gint)f, 0) * (gdouble)self->width;
		y0 = lf_map_canvas_noise(seed + 223u, (gint)f, 1) * (gdouble)self->height;
		angle = lf_map_canvas_noise(seed + 227u, (gint)f, 2) * G_PI;
		length = 3.0 + lf_map_canvas_noise(seed + 229u, (gint)f, 3) * 9.0;
		lf_map_canvas_draw_line(self, x0, y0, x0 + cos(angle) * length, y0 + sin(angle) * length,
		                        1.0, 0.0, fibre);
	}
	g_free(self->paper);
	self->paper = (guint8 *)g_memdup2(self->pixels, (gsize)self->width * self->height * 4u);
	self->paper_seed = seed;
	self->serial++;
}

/* --- primitives --- */

/* straight alpha over: out = src * a + dst * (1 - a) */
static void
blend(
	LfMapCanvas  *self,
	gint          x,
	gint          y,
	const guint8 *rgba,
	gdouble       coverage
){
	guint8 *p;
	gdouble a;
	guint k;

	if (x < 0 || y < 0 || (guint)x >= self->width || (guint)y >= self->height)
		return;
	a = (gdouble)rgba[3] / 255.0 * coverage;
	if (a <= 0.0)
		return;
	p = &self->pixels[((gsize)y * self->width + (guint)x) * 4u];
	for (k = 0; k < 3; k++)
		p[k] = (guint8)lround((gdouble)rgba[k] * a + (gdouble)p[k] * (1.0 - a));
	p[3] = (guint8)MIN(255.0, (gdouble)p[3] + 255.0 * a * (1.0 - (gdouble)p[3] / 255.0) + 0.5);
}

void
lf_map_canvas_blend_pixel(
	LfMapCanvas  *self,
	gint          x,
	gint          y,
	const guint8 *rgba
){
	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(rgba != NULL);

	blend(self, x, y, rgba, 1.0);
	self->serial++;
}

void
lf_map_canvas_fill_rect(
	LfMapCanvas  *self,
	gdouble       x,
	gdouble       y,
	gdouble       width,
	gdouble       height,
	const guint8 *rgba
){
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	gint px;
	gint py;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(rgba != NULL);

	if (!isfinite(x) || !isfinite(y) || !isfinite(width) || !isfinite(height) || width <= 0.0 ||
	    height <= 0.0)
		return;
	x0 = (gint)MAX(floor(x + 0.5), 0.0);
	y0 = (gint)MAX(floor(y + 0.5), 0.0);
	x1 = (gint)MIN(floor(x + width + 0.5), (gdouble)self->width);
	y1 = (gint)MIN(floor(y + height + 0.5), (gdouble)self->height);
	for (py = y0; py < y1; py++)
		for (px = x0; px < x1; px++)
			blend(self, px, py, rgba, 1.0);
	self->serial++;
}

static gdouble
edge_fn(
	gdouble ax,
	gdouble ay,
	gdouble bx,
	gdouble by,
	gdouble px,
	gdouble py
){
	return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

void
lf_map_canvas_fill_triangle(
	LfMapCanvas   *self,
	const gdouble *points,
	const guint8  *rgba
){
	gdouble min_x;
	gdouble max_x;
	gdouble min_y;
	gdouble max_y;
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint x;
	gint y;
	guint k;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(points != NULL && rgba != NULL);

	for (k = 0; k < 6; k++) {
		if (!isfinite(points[k]))
			return;
	}
	min_x = MIN(points[0], MIN(points[2], points[4]));
	max_x = MAX(points[0], MAX(points[2], points[4]));
	min_y = MIN(points[1], MIN(points[3], points[5]));
	max_y = MAX(points[1], MAX(points[3], points[5]));
	x0 = (gint)MAX(floor(min_x), 0.0);
	y0 = (gint)MAX(floor(min_y), 0.0);
	x1 = (gint)MIN(ceil(max_x), (gdouble)self->width - 1.0);
	y1 = (gint)MIN(ceil(max_y), (gdouble)self->height - 1.0);
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			gdouble px;
			gdouble py;
			gdouble w0;
			gdouble w1;
			gdouble w2;

			px = (gdouble)x + 0.5;
			py = (gdouble)y + 0.5;
			w0 = edge_fn(points[2], points[3], points[4], points[5], px, py);
			w1 = edge_fn(points[4], points[5], points[0], points[1], px, py);
			w2 = edge_fn(points[0], points[1], points[2], points[3], px, py);
			if ((w0 >= 0.0 && w1 >= 0.0 && w2 >= 0.0) || (w0 <= 0.0 && w1 <= 0.0 && w2 <= 0.0))
				blend(self, x, y, rgba, 1.0);
		}
	}
	self->serial++;
}

void
lf_map_canvas_fill_circle(
	LfMapCanvas  *self,
	gdouble       cx,
	gdouble       cy,
	gdouble       radius,
	const guint8 *rgba
){
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint x;
	gint y;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(rgba != NULL);

	if (!isfinite(cx) || !isfinite(cy) || !isfinite(radius) || radius <= 0.0 || radius > MAX_LINE)
		return;
	x0 = (gint)MAX(floor(cx - radius - 1.0), 0.0);
	y0 = (gint)MAX(floor(cy - radius - 1.0), 0.0);
	x1 = (gint)MIN(ceil(cx + radius + 1.0), (gdouble)self->width - 1.0);
	y1 = (gint)MIN(ceil(cy + radius + 1.0), (gdouble)self->height - 1.0);
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			gdouble d;
			gdouble coverage;

			d = hypot((gdouble)x + 0.5 - cx, (gdouble)y + 0.5 - cy);
			/* one pixel of soft edge */
			coverage = CLAMP(radius + 0.5 - d, 0.0, 1.0);
			if (coverage > 0.0)
				blend(self, x, y, rgba, coverage);
		}
	}
	self->serial++;
}

/* one pen stamp: a disc of @radius, at least one pixel */
static void
stamp(
	LfMapCanvas  *self,
	gdouble       cx,
	gdouble       cy,
	gdouble       radius,
	const guint8 *rgba,
	guint8       *mask,
	gint          mask_x,
	gint          mask_y,
	gint          mask_w,
	gint          mask_h
){
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint x;
	gint y;

	x0 = (gint)floor(cx - radius);
	y0 = (gint)floor(cy - radius);
	x1 = (gint)floor(cx + radius);
	y1 = (gint)floor(cy + radius);
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			gint mi;

			if (hypot((gdouble)x + 0.5 - cx, (gdouble)y + 0.5 - cy) > radius + 0.35)
				continue;
			/* each pixel inked once per line, so the alpha does not pile up */
			if (x - mask_x < 0 || y - mask_y < 0 || x - mask_x >= mask_w || y - mask_y >= mask_h)
				continue;
			mi = (y - mask_y) * mask_w + (x - mask_x);
			if (mask[mi])
				continue;
			mask[mi] = 1;
			blend(self, x, y, rgba, 1.0);
		}
	}
}

void
lf_map_canvas_draw_line(
	LfMapCanvas  *self,
	gdouble       x0,
	gdouble       y0,
	gdouble       x1,
	gdouble       y1,
	gdouble       width,
	gdouble       dash,
	const guint8 *rgba
){
	g_autofree guint8 *mask = NULL;
	gdouble length;
	gdouble radius;
	gdouble t;
	gdouble step;
	gint mask_x;
	gint mask_y;
	gint mask_w;
	gint mask_h;

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(rgba != NULL);

	if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1) || !isfinite(width) ||
	    !isfinite(dash))
		return;
	length = hypot(x1 - x0, y1 - y0);
	if (length > MAX_LINE)
		return;
	radius = MAX(width, 1.0) * 0.5;
	/* skip lines wholly off the canvas */
	if (MAX(x0, x1) + radius < 0.0 || MAX(y0, y1) + radius < 0.0 ||
	    MIN(x0, x1) - radius > (gdouble)self->width || MIN(y0, y1) - radius > (gdouble)self->height)
		return;
	mask_x = (gint)floor(MIN(x0, x1) - radius - 1.0);
	mask_y = (gint)floor(MIN(y0, y1) - radius - 1.0);
	mask_w = (gint)ceil(fabs(x1 - x0) + 2.0 * radius + 3.0);
	mask_h = (gint)ceil(fabs(y1 - y0) + 2.0 * radius + 3.0);
	mask = (guint8 *)g_malloc0((gsize)mask_w * (gsize)mask_h);
	step = 0.5;
	for (t = 0.0; t <= length; t += step) {
		gdouble k;

		if (dash > 0.0 && fmod(t, dash * 2.0) >= dash)
			continue;
		k = length > 0.0 ? t / length : 0.0;
		stamp(self, x0 + (x1 - x0) * k, y0 + (y1 - y0) * k, radius, rgba, mask, mask_x, mask_y,
		      mask_w, mask_h);
	}
	if (dash <= 0.0 || fmod(length, dash * 2.0) < dash)
		stamp(self, x1, y1, radius, rgba, mask, mask_x, mask_y, mask_w, mask_h);
	self->serial++;
}

/* --- glyphs --- */

static void
outline_poly(
	LfMapCanvas   *self,
	const gdouble *xy,
	guint          n,
	const guint8  *ink
){
	guint i;

	for (i = 0; i < n; i++)
		lf_map_canvas_draw_line(self, xy[i * 2], xy[i * 2 + 1], xy[((i + 1) % n) * 2],
		                        xy[((i + 1) % n) * 2 + 1], 1.0, 0.0, ink);
}

static void
fill_quad(
	LfMapCanvas   *self,
	const gdouble *xy,
	const guint8  *fill
){
	gdouble t[6];

	t[0] = xy[0];
	t[1] = xy[1];
	t[2] = xy[2];
	t[3] = xy[3];
	t[4] = xy[4];
	t[5] = xy[5];
	lf_map_canvas_fill_triangle(self, t, fill);
	t[2] = xy[4];
	t[3] = xy[5];
	t[4] = xy[6];
	t[5] = xy[7];
	lf_map_canvas_fill_triangle(self, t, fill);
}

void
lf_map_canvas_draw_glyph(
	LfMapCanvas  *self,
	LfMapGlyph    glyph,
	gdouble       cx,
	gdouble       cy,
	gdouble       size,
	const guint8 *fill,
	const guint8 *outline
){
	gdouble h;
	gdouble xy[10];

	g_return_if_fail(LF_IS_MAP_CANVAS(self));
	g_return_if_fail(fill != NULL);

	if (!isfinite(cx) || !isfinite(cy) || !isfinite(size) || size <= 0.0 || size > 512.0)
		return;
	h = size * 0.5;
	switch (glyph) {
	case LF_MAP_GLYPH_SQUARE:
		xy[0] = cx - h; xy[1] = cy - h;
		xy[2] = cx + h; xy[3] = cy - h;
		xy[4] = cx + h; xy[5] = cy + h;
		xy[6] = cx - h; xy[7] = cy + h;
		fill_quad(self, xy, fill);
		if (outline != NULL)
			outline_poly(self, xy, 4, outline);
		break;
	case LF_MAP_GLYPH_DIAMOND:
		xy[0] = cx; xy[1] = cy - h;
		xy[2] = cx + h; xy[3] = cy;
		xy[4] = cx; xy[5] = cy + h;
		xy[6] = cx - h; xy[7] = cy;
		fill_quad(self, xy, fill);
		if (outline != NULL)
			outline_poly(self, xy, 4, outline);
		break;
	case LF_MAP_GLYPH_TRIANGLE:
		xy[0] = cx; xy[1] = cy - h;
		xy[2] = cx + h; xy[3] = cy + h;
		xy[4] = cx - h; xy[5] = cy + h;
		lf_map_canvas_fill_triangle(self, xy, fill);
		if (outline != NULL)
			outline_poly(self, xy, 3, outline);
		break;
	case LF_MAP_GLYPH_CROSS:
		lf_map_canvas_draw_line(self, cx, cy - h, cx, cy + h, MAX(size / 4.0, 1.0), 0.0,
		                        outline != NULL ? outline : fill);
		lf_map_canvas_draw_line(self, cx - h * 0.7, cy - h * 0.2, cx + h * 0.7, cy - h * 0.2,
		                        MAX(size / 4.0, 1.0), 0.0, outline != NULL ? outline : fill);
		break;
	case LF_MAP_GLYPH_STAR:
		xy[0] = cx; xy[1] = cy - h;
		xy[2] = cx + h * 0.25; xy[3] = cy;
		xy[4] = cx; xy[5] = cy + h;
		xy[6] = cx - h * 0.25; xy[7] = cy;
		fill_quad(self, xy, fill);
		xy[0] = cx - h; xy[1] = cy;
		xy[2] = cx; xy[3] = cy - h * 0.25;
		xy[4] = cx + h; xy[5] = cy;
		xy[6] = cx; xy[7] = cy + h * 0.25;
		fill_quad(self, xy, fill);
		break;
	case LF_MAP_GLYPH_HOUSE:
		xy[0] = cx - h * 0.8; xy[1] = cy - h * 0.1;
		xy[2] = cx + h * 0.8; xy[3] = cy - h * 0.1;
		xy[4] = cx + h * 0.8; xy[5] = cy + h;
		xy[6] = cx - h * 0.8; xy[7] = cy + h;
		fill_quad(self, xy, fill);
		if (outline != NULL)
			outline_poly(self, xy, 4, outline);
		xy[0] = cx - h; xy[1] = cy - h * 0.1;
		xy[2] = cx; xy[3] = cy - h;
		xy[4] = cx + h; xy[5] = cy - h * 0.1;
		lf_map_canvas_fill_triangle(self, xy, outline != NULL ? outline : fill);
		break;
	case LF_MAP_GLYPH_FLAG:
		lf_map_canvas_draw_line(self, cx - h * 0.5, cy + h, cx - h * 0.5, cy - h, MAX(size / 6.0, 1.0),
		                        0.0, outline != NULL ? outline : fill);
		xy[0] = cx - h * 0.5; xy[1] = cy - h;
		xy[2] = cx + h; xy[3] = cy - h * 0.55;
		xy[4] = cx - h * 0.5; xy[5] = cy - h * 0.1;
		lf_map_canvas_fill_triangle(self, xy, fill);
		break;
	case LF_MAP_GLYPH_RING: {
		gint i;
		const guint8 *ink;

		ink = outline != NULL ? outline : fill;
		for (i = 0; i < 24; i++) {
			gdouble a0;
			gdouble a1;

			a0 = (gdouble)i * G_PI / 12.0;
			a1 = (gdouble)(i + 1) * G_PI / 12.0;
			lf_map_canvas_draw_line(self, cx + cos(a0) * h, cy + sin(a0) * h, cx + cos(a1) * h,
			                        cy + sin(a1) * h, MAX(size / 8.0, 1.0), 0.0, ink);
		}
		break;
	}
	case LF_MAP_GLYPH_DOT:
	default:
		if (outline != NULL)
			lf_map_canvas_fill_circle(self, cx, cy, h + 0.8, outline);
		lf_map_canvas_fill_circle(self, cx, cy, h, fill);
		break;
	}
	self->serial++;
}
