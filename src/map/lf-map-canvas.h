/*
 * lf-map-canvas.h - a CPU RGBA sheet the maps are inked on
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_CANVAS_H
#define LF_MAP_CANVAS_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_MAP_CANVAS_MAX_SIDE:
 *
 * The widest or tallest canvas (larger sizes are clamped).
 */
#define LF_MAP_CANVAS_MAX_SIDE (4096u)

/**
 * LfMapGlyph:
 * @LF_MAP_GLYPH_DOT: a round dot
 * @LF_MAP_GLYPH_SQUARE: a square (a town)
 * @LF_MAP_GLYPH_DIAMOND: a diamond (a quest)
 * @LF_MAP_GLYPH_TRIANGLE: a triangle pointing up (a dungeon)
 * @LF_MAP_GLYPH_CROSS: a cross (a temple, a graveyard)
 * @LF_MAP_GLYPH_STAR: a four-pointed star (a coven)
 * @LF_MAP_GLYPH_HOUSE: a square under a roof (a home, a tavern)
 * @LF_MAP_GLYPH_FLAG: a pennant on a staff (a map pin)
 * @LF_MAP_GLYPH_RING: a ring (a selection, a city)
 *
 * The small marks the ink painter stamps.
 */
typedef enum {
	LF_MAP_GLYPH_DOT,
	LF_MAP_GLYPH_SQUARE,
	LF_MAP_GLYPH_DIAMOND,
	LF_MAP_GLYPH_TRIANGLE,
	LF_MAP_GLYPH_CROSS,
	LF_MAP_GLYPH_STAR,
	LF_MAP_GLYPH_HOUSE,
	LF_MAP_GLYPH_FLAG,
	LF_MAP_GLYPH_RING
} LfMapGlyph;

GType lf_map_glyph_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_GLYPH (lf_map_glyph_get_type())

#define LF_TYPE_MAP_CANVAS (lf_map_canvas_get_type())

G_DECLARE_FINAL_TYPE(LfMapCanvas, lf_map_canvas, LF, MAP_CANVAS, GObject)

/**
 * LfMapCanvas:
 *
 * A width x height RGBA (8 bits a channel, rows top to bottom) sheet
 * drawn on the CPU: procedural parchment, alpha-blended pixels,
 * rectangles, thick lines, triangles, circles and glyphs.  The map tabs
 * and the held map are painted on one and uploaded as a texture; tests
 * read its pixels.  Every change bumps the serial, so a view uploads
 * only what changed.  Headless.
 */

/**
 * lf_map_canvas_new:
 * @width: pixels (1 .. %LF_MAP_CANVAS_MAX_SIDE, clamped)
 * @height: pixels (clamped likewise)
 *
 * Returns: (transfer full): a transparent canvas
 */
LfMapCanvas *
lf_map_canvas_new(
	guint width,
	guint height
);

/**
 * lf_map_canvas_get_width:
 * @self: an #LfMapCanvas
 *
 * Returns: the width in pixels
 */
guint
lf_map_canvas_get_width(LfMapCanvas *self);

/**
 * lf_map_canvas_get_height:
 * @self: an #LfMapCanvas
 *
 * Returns: the height in pixels
 */
guint
lf_map_canvas_get_height(LfMapCanvas *self);

/**
 * lf_map_canvas_resize:
 * @self: an #LfMapCanvas
 * @width: new width (clamped as in lf_map_canvas_new())
 * @height: new height
 *
 * Changes the size; the pixels become transparent.
 */
void
lf_map_canvas_resize(
	LfMapCanvas *self,
	guint        width,
	guint        height
);

/**
 * lf_map_canvas_get_serial:
 * @self: an #LfMapCanvas
 *
 * Returns: a number that changes with every drawing call
 */
guint
lf_map_canvas_get_serial(LfMapCanvas *self);

/**
 * lf_map_canvas_get_data:
 * @self: an #LfMapCanvas
 * @n_bytes: (out): width x height x 4
 *
 * Painters may write the pixels directly, then call
 * lf_map_canvas_touch().
 *
 * Returns: (transfer none) (array length=n_bytes): the pixels
 */
guint8 *
lf_map_canvas_get_data(
	LfMapCanvas *self,
	gsize       *n_bytes
);

/**
 * lf_map_canvas_get_bytes:
 * @self: an #LfMapCanvas
 *
 * Returns: (transfer full): a copy of the pixels
 */
GBytes *
lf_map_canvas_get_bytes(LfMapCanvas *self);

/**
 * lf_map_canvas_get_pixel:
 * @self: an #LfMapCanvas
 * @x: column
 * @y: row
 * @out_rgba: (out caller-allocates) (array fixed-size=4): the pixel
 *
 * Returns: %FALSE (and transparent black) outside the canvas
 */
gboolean
lf_map_canvas_get_pixel(
	LfMapCanvas *self,
	gint         x,
	gint         y,
	guint8      *out_rgba
);

/**
 * lf_map_canvas_count_near:
 * @self: an #LfMapCanvas
 * @rgba: (array fixed-size=4): a colour (its alpha ignored)
 * @tolerance: the largest difference per channel
 *
 * Returns: the pixels within @tolerance of @rgba
 */
guint
lf_map_canvas_count_near(
	LfMapCanvas  *self,
	const guint8 *rgba,
	guint         tolerance
);

/**
 * lf_map_canvas_clear:
 * @self: an #LfMapCanvas
 * @rgba: (array fixed-size=4): the colour every pixel takes
 */
void
lf_map_canvas_clear(
	LfMapCanvas  *self,
	const guint8 *rgba
);

/**
 * lf_map_canvas_paint_parchment:
 * @self: an #LfMapCanvas
 * @seed: picks the paper's grain (the same seed paints the same sheet)
 *
 * Our own procedural paper: a warm base, two octaves of value noise for
 * blotches, short fibres, and edges darkened like an old sheet.
 */
void
lf_map_canvas_paint_parchment(
	LfMapCanvas *self,
	guint32      seed
);

/**
 * lf_map_canvas_blend_pixel:
 * @self: an #LfMapCanvas
 * @x: column (outside: nothing)
 * @y: row
 * @rgba: (array fixed-size=4): the colour, its alpha the coverage
 */
void
lf_map_canvas_blend_pixel(
	LfMapCanvas  *self,
	gint          x,
	gint          y,
	const guint8 *rgba
);

/**
 * lf_map_canvas_fill_rect:
 * @self: an #LfMapCanvas
 * @x: left edge
 * @y: top edge
 * @width: width
 * @height: height
 * @rgba: (array fixed-size=4): the colour (blended)
 */
void
lf_map_canvas_fill_rect(
	LfMapCanvas  *self,
	gdouble       x,
	gdouble       y,
	gdouble       width,
	gdouble       height,
	const guint8 *rgba
);

/**
 * lf_map_canvas_fill_triangle:
 * @self: an #LfMapCanvas
 * @points: (array fixed-size=6): x0, y0, x1, y1, x2, y2
 * @rgba: (array fixed-size=4): the colour (blended)
 *
 * Pixels whose centres lie inside, either winding.
 */
void
lf_map_canvas_fill_triangle(
	LfMapCanvas   *self,
	const gdouble *points,
	const guint8  *rgba
);

/**
 * lf_map_canvas_fill_circle:
 * @self: an #LfMapCanvas
 * @cx: centre X
 * @cy: centre Y
 * @radius: radius (> 0)
 * @rgba: (array fixed-size=4): the colour (blended)
 */
void
lf_map_canvas_fill_circle(
	LfMapCanvas  *self,
	gdouble       cx,
	gdouble       cy,
	gdouble       radius,
	const guint8 *rgba
);

/**
 * lf_map_canvas_draw_line:
 * @self: an #LfMapCanvas
 * @x0: start X
 * @y0: start Y
 * @x1: end X
 * @y1: end Y
 * @width: the pen's width in pixels
 * @dash: 0 for a solid line, else the length of its dashes and gaps
 * @rgba: (array fixed-size=4): the ink (blended)
 *
 * A line drawn with a round pen; segments of more than 8192 pixels are
 * refused.
 */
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
);

/**
 * lf_map_canvas_draw_glyph:
 * @self: an #LfMapCanvas
 * @glyph: the mark
 * @cx: its centre X
 * @cy: its centre Y
 * @size: its height in pixels
 * @fill: (array fixed-size=4): the fill colour
 * @outline: (array fixed-size=4) (nullable): the outline ink
 */
void
lf_map_canvas_draw_glyph(
	LfMapCanvas  *self,
	LfMapGlyph    glyph,
	gdouble       cx,
	gdouble       cy,
	gdouble       size,
	const guint8 *fill,
	const guint8 *outline
);

/**
 * lf_map_canvas_touch:
 * @self: an #LfMapCanvas
 *
 * Bumps the serial after writing through lf_map_canvas_get_data()'s
 * pixels directly.
 */
void
lf_map_canvas_touch(LfMapCanvas *self);

/**
 * lf_map_canvas_noise:
 * @seed: a seed
 * @x: column
 * @y: row
 *
 * The canvas' hash noise: deterministic, 0 .. 1.
 *
 * Returns: the noise value
 */
gdouble
lf_map_canvas_noise(
	guint32 seed,
	gint    x,
	gint    y
);

G_END_DECLS

#endif /* LF_MAP_CANVAS_H */
