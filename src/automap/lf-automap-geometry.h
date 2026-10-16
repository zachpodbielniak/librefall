/*
 * lf-automap-geometry.h - the level geometry an automap reveals and draws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3).  Daggerfall Unity's Automap builds its own
 * copy of the dungeon or interior meshes and reveals them model by
 * model (MIT, Assets/Scripts/Game/Automap.cs).  librefall takes the
 * triangles from the scene's collision sink (the exact drawn surfaces)
 * and groups them into reveal segments.  See docs/automap/automap.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AUTOMAP_GEOMETRY_H
#define LF_AUTOMAP_GEOMETRY_H

#include <glib-object.h>

#include "lf-types.h"
#include "world/lf-collision-geometry.h"
#include "world/lf-scene.h"

G_BEGIN_DECLS

/**
 * LF_AUTOMAP_CELL_SIZE:
 *
 * Edge of the cubic cells (metres) that split collision triangles into
 * reveal segments when no model grouping is known: a segment is one
 * connected piece of surface inside one cell.  Connected pieces are
 * close to Daggerfall's models (Privateer's Hold: 213 pieces); the
 * cells only split the few large ones, so a hall seen through a door
 * does not reveal the whole wing behind it.
 */
#define LF_AUTOMAP_CELL_SIZE (8.0f)

/**
 * LF_AUTOMAP_SEGMENT_NONE:
 *
 * No segment (a ray that hit nothing).
 */
#define LF_AUTOMAP_SEGMENT_NONE (G_MAXUINT)

/**
 * LfAutomapSurface:
 * @LF_AUTOMAP_SURFACE_FLOOR: a horizontal surface (floor, ceiling, step);
 *   classic winding is not reliable enough to tell floors from ceilings,
 *   and the slice plane removes ceilings above the player anyway
 * @LF_AUTOMAP_SURFACE_WALL: a steep surface
 * @LF_AUTOMAP_SURFACE_DOOR: an action door
 * @LF_AUTOMAP_SURFACE_WATER: a water surface (collision tag water)
 * @LF_AUTOMAP_SURFACE_LADDER: a climbable ladder (collision tag ladder)
 *
 * What a triangle shows on the automap; picks its colour.  Value nicks
 * ("floor", "wall", ...) are the names scripts use.
 */
typedef enum {
	LF_AUTOMAP_SURFACE_FLOOR,
	LF_AUTOMAP_SURFACE_WALL,
	LF_AUTOMAP_SURFACE_DOOR,
	LF_AUTOMAP_SURFACE_WATER,
	LF_AUTOMAP_SURFACE_LADDER
} LfAutomapSurface;

GType lf_automap_surface_get_type(void) G_GNUC_CONST;
#define LF_TYPE_AUTOMAP_SURFACE (lf_automap_surface_get_type())

/**
 * lf_automap_surface_classify:
 * @a: (array fixed-size=3): first corner
 * @b: (array fixed-size=3): second corner
 * @c: (array fixed-size=3): third corner
 *
 * %LF_AUTOMAP_SURFACE_FLOOR when the triangle's normal is within 45
 * degrees of vertical (either way up), else %LF_AUTOMAP_SURFACE_WALL.
 * Degenerate triangles are walls.
 *
 * Returns: the surface
 */
LfAutomapSurface
lf_automap_surface_classify(
	const gfloat *a,
	const gfloat *b,
	const gfloat *c
);

#define LF_TYPE_AUTOMAP_GEOMETRY (lf_automap_geometry_get_type())

G_DECLARE_FINAL_TYPE(LfAutomapGeometry, lf_automap_geometry, LF, AUTOMAP_GEOMETRY, GObject)

/**
 * LfAutomapGeometry:
 *
 * A triangle soup in engine space where every triangle carries an
 * #LfAutomapSurface and a segment index.  Segments are the units the
 * automap reveals (Daggerfall Unity reveals whole models; librefall
 * reveals connected pieces of a model inside one #LF_AUTOMAP_CELL_SIZE
 * cell, or explicit groups added with lf_automap_geometry_new_segment()).
 *
 * Ray casts (lf_automap_geometry_raycast()) go through a bounding
 * volume hierarchy built on first use after the last change.  Headless
 * and GPU-free; not thread-safe.
 */

/**
 * lf_automap_geometry_new:
 *
 * Returns: (transfer full): an empty geometry
 */
LfAutomapGeometry *
lf_automap_geometry_new(void);

/**
 * lf_automap_geometry_new_from_scene:
 * @scene: a dungeon or interior scene built by the builders
 *
 * lf_automap_geometry_add_collision() of the scene's collision sink with
 * %LF_AUTOMAP_CELL_SIZE, then lf_automap_geometry_add_scene_objects().
 *
 * Returns: (transfer full): the geometry
 */
LfAutomapGeometry *
lf_automap_geometry_new_from_scene(LfScene *scene);

/**
 * lf_automap_geometry_new_segment:
 * @self: an #LfAutomapGeometry
 *
 * Starts an explicit segment (a model, a door): triangles added with
 * its index are revealed together.
 *
 * Returns: the new segment's index
 */
guint
lf_automap_geometry_new_segment(LfAutomapGeometry *self);

/**
 * lf_automap_geometry_add_triangle:
 * @self: an #LfAutomapGeometry
 * @segment: a segment from lf_automap_geometry_new_segment()
 * @a: (array fixed-size=3): first corner, engine space
 * @b: (array fixed-size=3): second corner
 * @c: (array fixed-size=3): third corner
 * @surface: what it shows
 *
 * Non-finite corners are refused (a warning, nothing added).
 *
 * Returns: %TRUE when the triangle was added
 */
gboolean
lf_automap_geometry_add_triangle(
	LfAutomapGeometry *self,
	guint              segment,
	const gfloat      *a,
	const gfloat      *b,
	const gfloat      *c,
	LfAutomapSurface   surface
);

/**
 * lf_automap_geometry_add_collision:
 * @self: an #LfAutomapGeometry
 * @collision: a collision sink (engine space)
 * @cell_size: segment cell edge in metres (> 0; e.g.
 *   %LF_AUTOMAP_CELL_SIZE)
 *
 * Adds every triangle of @collision.  Surfaces: water and ladder tags
 * map to %LF_AUTOMAP_SURFACE_WATER and %LF_AUTOMAP_SURFACE_LADDER,
 * everything else is classified with lf_automap_surface_classify().
 * Segments: triangles fall into the cell of their centroid; inside a
 * cell, triangles sharing a corner (within a centimetre) join one
 * segment.  Segment numbering follows the first triangle of each
 * segment, so the same input always gives the same segments.
 *
 * Returns: the number of segments added
 */
guint
lf_automap_geometry_add_collision(
	LfAutomapGeometry   *self,
	LfCollisionGeometry *collision,
	gfloat               cell_size
);

/**
 * lf_automap_geometry_add_scene_objects:
 * @self: an #LfAutomapGeometry
 * @scene: a scene
 *
 * Adds the collision of the scene's action models and action doors at
 * the transform they were built with (closed doors, platforms at rest),
 * one segment per object; doors as %LF_AUTOMAP_SURFACE_DOOR.  Objects
 * without collision, containers and static door triggers are skipped.
 *
 * Returns: the number of objects added
 */
guint
lf_automap_geometry_add_scene_objects(
	LfAutomapGeometry *self,
	LfScene           *scene
);

/**
 * lf_automap_geometry_get_triangle_count:
 * @self: an #LfAutomapGeometry
 *
 * Returns: the number of triangles
 */
guint
lf_automap_geometry_get_triangle_count(LfAutomapGeometry *self);

/**
 * lf_automap_geometry_get_segment_count:
 * @self: an #LfAutomapGeometry
 *
 * Returns: the number of segments
 */
guint
lf_automap_geometry_get_segment_count(LfAutomapGeometry *self);

/**
 * lf_automap_geometry_get_triangle:
 * @self: an #LfAutomapGeometry
 * @index: a triangle index
 * @out_corners: (out caller-allocates) (array fixed-size=9) (optional):
 *   the three corners
 * @out_surface: (out) (optional): its surface
 * @out_segment: (out) (optional): its segment
 *
 * Returns: %FALSE for an index out of range
 */
gboolean
lf_automap_geometry_get_triangle(
	LfAutomapGeometry *self,
	guint              index,
	gfloat            *out_corners,
	LfAutomapSurface  *out_surface,
	guint             *out_segment
);

/**
 * lf_automap_geometry_get_vertices:
 * @self: an #LfAutomapGeometry
 * @n_floats: (out): nine per triangle
 *
 * Returns: (transfer none) (array length=n_floats): every corner
 */
const gfloat *
lf_automap_geometry_get_vertices(
	LfAutomapGeometry *self,
	guint             *n_floats
);

/**
 * lf_automap_geometry_get_segments:
 * @self: an #LfAutomapGeometry
 * @n_segments: (out): one per triangle
 *
 * Returns: (transfer none) (array length=n_segments): the segment of
 *   every triangle
 */
const guint32 *
lf_automap_geometry_get_segments(
	LfAutomapGeometry *self,
	guint             *n_segments
);

/**
 * lf_automap_geometry_get_surfaces:
 * @self: an #LfAutomapGeometry
 * @n_surfaces: (out): one per triangle
 *
 * Returns: (transfer none) (array length=n_surfaces): the
 *   #LfAutomapSurface of every triangle, one byte each
 */
const guint8 *
lf_automap_geometry_get_surfaces(
	LfAutomapGeometry *self,
	guint             *n_surfaces
);

/**
 * lf_automap_geometry_get_segment_bounds:
 * @self: an #LfAutomapGeometry
 * @segment: a segment index
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * Returns: %FALSE for an unknown or empty segment
 */
gboolean
lf_automap_geometry_get_segment_bounds(
	LfAutomapGeometry *self,
	guint              segment,
	gfloat            *min,
	gfloat            *max
);

/**
 * lf_automap_geometry_get_bounds:
 * @self: an #LfAutomapGeometry
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * Returns: %FALSE when empty
 */
gboolean
lf_automap_geometry_get_bounds(
	LfAutomapGeometry *self,
	gfloat            *min,
	gfloat            *max
);

/**
 * lf_automap_geometry_raycast:
 * @self: an #LfAutomapGeometry
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): direction, any non-zero length
 * @max_distance: longest hit accepted
 * @out_segment: (out) (optional): segment hit, %LF_AUTOMAP_SEGMENT_NONE
 *   on a miss
 * @out_distance: (out) (optional): distance to the hit
 *
 * Nearest double-sided triangle along the ray.
 *
 * Returns: %TRUE when something was hit
 */
gboolean
lf_automap_geometry_raycast(
	LfAutomapGeometry *self,
	const gfloat      *origin,
	const gfloat      *direction,
	gfloat             max_distance,
	guint             *out_segment,
	gfloat            *out_distance
);

G_END_DECLS

#endif /* LF_AUTOMAP_GEOMETRY_H */
