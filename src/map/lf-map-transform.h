/*
 * lf-map-transform.h - the affine maps between a map tab's plane and its sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_TRANSFORM_H
#define LF_MAP_TRANSFORM_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_MAP_PIXEL_METRES:
 *
 * The side of one world map pixel in engine metres (32768 Daggerfall
 * units at %LF_WORLD_SCALE).
 */
#define LF_MAP_PIXEL_METRES (819.2)

/**
 * LF_MAP_WORLD_WIDTH:
 *
 * The world map's width in map pixels.
 */
#define LF_MAP_WORLD_WIDTH (1000)

/**
 * LF_MAP_WORLD_HEIGHT:
 *
 * The world map's height in map pixels.
 */
#define LF_MAP_WORLD_HEIGHT (500)

/**
 * LfMapTransform:
 * @xx: the source X's share of the sheet X
 * @xy: the source Y's share of the sheet X
 * @x0: the sheet X of the source origin
 * @yx: the source X's share of the sheet Y
 * @yy: the source Y's share of the sheet Y
 * @y0: the sheet Y of the source origin
 *
 * An affine map from a map tab's own plane (world map pixels on the
 * world and region tabs, the town layout's pixels on the town tab,
 * engine X / Z metres on the dungeon tab) to the pixels of the sheet it
 * is painted on: `sheet_x = xx * x + xy * y + x0`, `sheet_y = yx * x +
 * yy * y + y0`.  A plain value type (copy it with `=`), boxed for
 * bindings.
 */
typedef struct {
	gdouble xx;
	gdouble xy;
	gdouble x0;
	gdouble yx;
	gdouble yy;
	gdouble y0;
} LfMapTransform;

GType
lf_map_transform_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_TRANSFORM (lf_map_transform_get_type())

/**
 * lf_map_transform_copy:
 * @self: a transform
 *
 * Returns: (transfer full): a copy, free with lf_map_transform_free()
 */
LfMapTransform *
lf_map_transform_copy(const LfMapTransform *self);

/**
 * lf_map_transform_free:
 * @self: (nullable): a transform from lf_map_transform_copy()
 */
void
lf_map_transform_free(LfMapTransform *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMapTransform, lf_map_transform_free)

/**
 * lf_map_transform_init_identity:
 * @self: (out caller-allocates): the transform
 */
void
lf_map_transform_init_identity(LfMapTransform *self);

/**
 * lf_map_transform_init_view:
 * @self: (out caller-allocates): the transform
 * @centre_x: the source point shown at the sheet's centre
 * @centre_y: its Y
 * @scale: sheet pixels per source unit (> 0)
 * @rotation: degrees, clockwise on the y-down sheet
 * @sheet_width: the sheet's width in pixels
 * @sheet_height: the sheet's height in pixels
 *
 * The view that puts (@centre_x, @centre_y) at the sheet's centre,
 * scaled by @scale and turned by @rotation (the town map's convention,
 * lf_exterior_automap_layout_to_view()).  A non-positive or non-finite
 * @scale gives scale 1.
 */
void
lf_map_transform_init_view(
	LfMapTransform *self,
	gdouble         centre_x,
	gdouble         centre_y,
	gdouble         scale,
	gdouble         rotation,
	gdouble         sheet_width,
	gdouble         sheet_height
);

/**
 * lf_map_transform_fit_scale:
 * @src_width: the source rectangle's width
 * @src_height: its height
 * @sheet_width: the sheet's width
 * @sheet_height: the sheet's height
 * @margin: sheet pixels kept free on every side
 *
 * The largest scale that shows the whole source rectangle on the
 * sheet inside the margin ("contain").
 *
 * Returns: the scale, 1 for an empty rectangle or sheet
 */
gdouble
lf_map_transform_fit_scale(
	gdouble src_width,
	gdouble src_height,
	gdouble sheet_width,
	gdouble sheet_height,
	gdouble margin
);

/**
 * lf_map_transform_apply:
 * @self: a transform
 * @x: source X
 * @y: source Y
 * @out_x: (out) (optional): sheet X
 * @out_y: (out) (optional): sheet Y
 */
void
lf_map_transform_apply(
	const LfMapTransform *self,
	gdouble               x,
	gdouble               y,
	gdouble              *out_x,
	gdouble              *out_y
);

/**
 * lf_map_transform_invert:
 * @self: a transform
 * @out_inverse: (out caller-allocates): the inverse
 *
 * Returns: %FALSE (and the identity) for a singular transform
 */
gboolean
lf_map_transform_invert(
	const LfMapTransform *self,
	LfMapTransform       *out_inverse
);

/**
 * lf_map_transform_unapply:
 * @self: a transform
 * @sheet_x: sheet X
 * @sheet_y: sheet Y
 * @out_x: (out) (optional): source X
 * @out_y: (out) (optional): source Y
 *
 * The source point drawn at a sheet point (picking).
 *
 * Returns: %FALSE for a singular transform
 */
gboolean
lf_map_transform_unapply(
	const LfMapTransform *self,
	gdouble               sheet_x,
	gdouble               sheet_y,
	gdouble              *out_x,
	gdouble              *out_y
);

/**
 * lf_map_transform_get_scale:
 * @self: a transform
 *
 * Returns: sheet pixels per source unit (the length of the first column)
 */
gdouble
lf_map_transform_get_scale(const LfMapTransform *self);

/**
 * lf_map_engine_to_map_pixel:
 * @pixel_x: a map pixel X whose south-west corner is at @corner
 * @pixel_y: its map pixel Y
 * @corner: (array fixed-size=3): the engine position of that pixel's
 *   south-west corner
 * @position: (array fixed-size=3): an engine position
 * @out_x: (out): the world map X of @position, fractional
 * @out_y: (out): the world map Y (south is down)
 *
 * Engine X is east and -Z north, a map pixel is %LF_MAP_PIXEL_METRES
 * wide and map Y grows southwards, so the map point of an engine
 * position follows from one known pixel corner.
 */
void
lf_map_engine_to_map_pixel(
	gint          pixel_x,
	gint          pixel_y,
	const gfloat *corner,
	const gfloat *position,
	gdouble      *out_x,
	gdouble      *out_y
);

G_END_DECLS

#endif /* LF_MAP_TRANSFORM_H */
