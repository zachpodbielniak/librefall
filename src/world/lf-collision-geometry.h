/*
 * lf-collision-geometry.h - triangle sink filled by the scene builders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0, complete container); the builders fill it in U2.2
 * (scene geometry).  See docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COLLISION_GEOMETRY_H
#define LF_COLLISION_GEOMETRY_H

#include <glib-object.h>
#include "lf-types.h"
#include "formats/lf-mesh.h"
#include "world/lf-transform.h"

G_BEGIN_DECLS

/**
 * LF_COLLISION_TAG_STATIC:
 *
 * Tag of plain static world triangles (walls, floors, ceilings).
 */
#define LF_COLLISION_TAG_STATIC (0u)

/**
 * LF_COLLISION_TAG_WATER:
 *
 * Tag of triangles that bound water (dungeon water planes); swimming
 * (later milestones) tests it, M2 collides with it like any floor.
 */
#define LF_COLLISION_TAG_WATER (1u)

/**
 * LF_COLLISION_TAG_LADDER:
 *
 * Tag of ladder faces (activation climbs them).
 */
#define LF_COLLISION_TAG_LADDER (2u)

/**
 * LF_COLLISION_TAG_USER_FIRST:
 *
 * First tag value free for mods and later milestones; lower values are
 * reserved by librefall.
 */
#define LF_COLLISION_TAG_USER_FIRST (256u)

#define LF_TYPE_COLLISION_GEOMETRY (lf_collision_geometry_get_type())

G_DECLARE_FINAL_TYPE(LfCollisionGeometry, lf_collision_geometry, LF, COLLISION_GEOMETRY, GObject)

/**
 * LfCollisionGeometry:
 *
 * A growing triangle soup: three engine-space vertices per triangle
 * (nine floats; winding carries no meaning, collision is double-sided)
 * plus one #guint32 tag per triangle.  Builders append every static
 * model they place (RMB and RDB models, interior geometry, ground
 * flats that block); #LfCollisionWorld turns it into a static mesh.
 *
 * Movable models (#LfSceneObject) are not appended here: each keeps its
 * own local-space geometry (lf_scene_object_get_collision()) and the
 * collision world instances it.
 *
 * Headless: no graphics context is needed.  Not thread-safe; one
 * builder fills it, then it is read-only.
 */

/**
 * lf_collision_geometry_new:
 *
 * Returns: (transfer full): an empty sink
 */
LfCollisionGeometry *
lf_collision_geometry_new(void);

/**
 * lf_collision_geometry_append_triangle:
 * @self: an #LfCollisionGeometry
 * @a: (array fixed-size=3): first vertex, engine space
 * @b: (array fixed-size=3): second vertex
 * @c: (array fixed-size=3): third vertex
 * @tag: %LF_COLLISION_TAG_STATIC or another tag
 *
 * Appends one triangle.  Degenerate triangles (zero area) are dropped.
 */
void
lf_collision_geometry_append_triangle(
	LfCollisionGeometry *self,
	const gfloat        *a,
	const gfloat        *b,
	const gfloat        *c,
	guint32              tag
);

/**
 * lf_collision_geometry_append_mesh:
 * @self: an #LfCollisionGeometry
 * @mesh: a decoded ARCH3D model (Daggerfall units, Daggerfall axes)
 * @transform: (nullable): engine-space placement applied after the
 *   Daggerfall-to-engine conversion, the same matrix (as an
 *   #LfTransform) the builder gives lf_model_batch_add_mesh(); %NULL
 *   places the mesh at the origin
 * @tag: tag for every triangle of the mesh
 *
 * Triangulates every submesh (lf_mesh_triangulate_submesh()), converts
 * the points with lf_coords_df_to_engine(), applies @transform and
 * appends the triangles.  For a replacement model the triangles come
 * from lf_mesh_get_collision_mesh(): its own (the default), the
 * original ARCH3D model's, or none.
 *
 * Returns: the number of triangles appended
 */
guint
lf_collision_geometry_append_mesh(
	LfCollisionGeometry *self,
	LfMesh              *mesh,
	const LfTransform   *transform,
	guint32              tag
);

/**
 * lf_collision_geometry_append_geometry:
 * @self: an #LfCollisionGeometry
 * @other: another sink
 * @transform: (nullable): applied to @other's vertices, %NULL for none
 *
 * Appends every triangle of @other (tags kept).
 */
void
lf_collision_geometry_append_geometry(
	LfCollisionGeometry       *self,
	LfCollisionGeometry       *other,
	const LfTransform         *transform
);

/**
 * lf_collision_geometry_get_triangle_count:
 * @self: an #LfCollisionGeometry
 *
 * Returns: the number of triangles
 */
guint
lf_collision_geometry_get_triangle_count(LfCollisionGeometry *self);

/**
 * lf_collision_geometry_get_vertices:
 * @self: an #LfCollisionGeometry
 * @n_floats: (out): number of floats (nine per triangle)
 *
 * Returns: (transfer none) (array length=n_floats) (nullable): the
 *   vertex data, valid until the next append or clear; %NULL when empty
 */
const gfloat *
lf_collision_geometry_get_vertices(
	LfCollisionGeometry *self,
	guint               *n_floats
);

/**
 * lf_collision_geometry_get_tags:
 * @self: an #LfCollisionGeometry
 * @n_tags: (out): number of tags (one per triangle)
 *
 * Returns: (transfer none) (array length=n_tags) (nullable): the tags,
 *   valid until the next append or clear; %NULL when empty
 */
const guint32 *
lf_collision_geometry_get_tags(
	LfCollisionGeometry *self,
	guint               *n_tags
);

/**
 * lf_collision_geometry_get_bounds:
 * @self: an #LfCollisionGeometry
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * Returns: %FALSE (and zero corners) when the sink is empty
 */
gboolean
lf_collision_geometry_get_bounds(
	LfCollisionGeometry *self,
	gfloat              *min,
	gfloat              *max
);

/**
 * lf_collision_geometry_clear:
 * @self: an #LfCollisionGeometry
 *
 * Removes every triangle.
 */
void
lf_collision_geometry_clear(LfCollisionGeometry *self);

G_END_DECLS

#endif /* LF_COLLISION_GEOMETRY_H */
