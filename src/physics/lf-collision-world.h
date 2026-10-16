/*
 * lf-collision-world.h - static, terrain and dynamic collision of one space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.3 (physics) on libregnum's
 * LrgCollisionMesh (U2.1).  See docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COLLISION_WORLD_H
#define LF_COLLISION_WORLD_H

#include <glib-object.h>
#include "lf-types.h"
#include "world/lf-collision-geometry.h"
#include "world/lf-scene-object.h"
#include "game/lf-camera-rig.h"
#include "physics/lf-water.h"

G_BEGIN_DECLS

/**
 * LfCollisionHit:
 * @position: (array fixed-size=3): hit point, engine space
 * @normal: (array fixed-size=3): unit surface normal at the hit
 * @distance: distance from the ray origin (or sweep start)
 * @tag: triangle tag (%LF_COLLISION_TAG_STATIC, ...); terrain hits
 *   report %LF_COLLISION_TAG_STATIC
 * @object_load_id: load id of the #LfSceneObject hit, or
 *   %LF_SCENE_OBJECT_LOAD_ID_NONE for static geometry and terrain
 * @terrain: whether the terrain height function was hit
 *
 * Result of a ray cast or sweep.  Plain value type.
 */
typedef struct {
	gfloat   position[3];
	gfloat   normal[3];
	gfloat   distance;
	guint32  tag;
	guint64  object_load_id;
	gboolean terrain;
} LfCollisionHit;

/**
 * LfCollisionMove:
 * @position: (array fixed-size=3): feet position after the move
 * @grounded: whether the capsule stands on walkable ground afterwards
 * @ground_normal: (array fixed-size=3): normal of the ground, up when
 *   not grounded
 * @ground_load_id: load id of the scene object stood on (moving
 *   platforms carry the player), or %LF_SCENE_OBJECT_LOAD_ID_NONE
 * @hit_wall: the move slid along at least one wall
 * @hit_ceiling: the upward part of the move was blocked
 * @stepped: the move climbed a step
 *
 * Result of lf_collision_world_move_capsule().  Plain value type.
 */
typedef struct {
	gfloat   position[3];
	gboolean grounded;
	gfloat   ground_normal[3];
	guint64  ground_load_id;
	gboolean hit_wall;
	gboolean hit_ceiling;
	gboolean stepped;
} LfCollisionMove;

#define LF_TYPE_COLLISION_WORLD (lf_collision_world_get_type())

G_DECLARE_FINAL_TYPE(LfCollisionWorld, lf_collision_world, LF, COLLISION_WORLD, GObject)

/**
 * LfCollisionWorld:
 *
 * Everything the player (and later enemies and missiles) collides with
 * in the active space:
 *
 * - one static mesh built from the space's #LfCollisionGeometry (BVH in
 *   libregnum's `LrgCollisionMesh`);
 * - an optional terrain height function (the exterior's
 *   lf_overworld_ground_func());
 * - dynamic instances: one per #LfSceneObject with collision, at the
 *   object's current transform.
 *
 * Queries are a ray cast and a capsule move-and-slide (libregnum's
 * `LrgCharacterController`).  #LfWorld owns one collision world and
 * rebuilds it on every space change.  Positions are engine space and
 * follow floating origin shifts through lf_collision_world_translate().
 *
 * Headless and single-threaded.
 */

/**
 * lf_collision_world_new:
 *
 * Returns: (transfer full): an empty collision world (nothing blocks)
 */
LfCollisionWorld *
lf_collision_world_new(void);

/**
 * lf_collision_world_set_static:
 * @self: an #LfCollisionWorld
 * @geometry: (nullable): the space's static triangles, %NULL to clear
 * @error: return location for a #GError
 *
 * Builds the static mesh from a copy of @geometry's triangles,
 * replacing the previous one.  Later changes to @geometry are not seen.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_collision_world_set_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	GError              **error
);

/**
 * lf_collision_world_add_static:
 * @self: an #LfCollisionWorld
 * @geometry: more static triangles (an exterior map pixel's location)
 * @origin: (array fixed-size=3) (nullable): engine offset of
 *   @geometry's local frame, %NULL for none
 * @error: return location for a #GError
 *
 * Adds a static chunk (exterior streaming adds and removes one per map
 * pixel).
 *
 * Returns: a chunk id for lf_collision_world_remove_static(), 0 on error
 */
guint
lf_collision_world_add_static(
	LfCollisionWorld     *self,
	LfCollisionGeometry  *geometry,
	const gfloat         *origin,
	GError              **error
);

/**
 * lf_collision_world_remove_static:
 * @self: an #LfCollisionWorld
 * @chunk_id: an id from lf_collision_world_add_static()
 *
 * Returns: %TRUE when the chunk existed
 */
gboolean
lf_collision_world_remove_static(
	LfCollisionWorld *self,
	guint             chunk_id
);

/**
 * lf_collision_world_set_terrain_func:
 * @self: an #LfCollisionWorld
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   terrain height sampler, %NULL for none
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Terrain is a height field: everything below it is solid.
 */
void
lf_collision_world_set_terrain_func(
	LfCollisionWorld *self,
	LfGroundFunc      func,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_collision_world_add_object:
 * @self: an #LfCollisionWorld
 * @object: a scene object with lf_scene_object_get_collision() geometry
 * @error: return location for a #GError
 *
 * Instances the object's model-space collision at its current
 * transform.  Objects without collision geometry are accepted and only
 * take part in ray casts through their local bounds (static doors).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_collision_world_add_object(
	LfCollisionWorld  *self,
	LfSceneObject     *object,
	GError           **error
);

/**
 * lf_collision_world_update_object:
 * @self: an #LfCollisionWorld
 * @object: an object previously added
 *
 * Re-reads the object's transform after it moved.
 */
void
lf_collision_world_update_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
);

/**
 * lf_collision_world_remove_object:
 * @self: an #LfCollisionWorld
 * @object: an object previously added
 *
 * Returns: %TRUE when it was present
 */
gboolean
lf_collision_world_remove_object(
	LfCollisionWorld *self,
	LfSceneObject    *object
);

/**
 * lf_collision_world_clear:
 * @self: an #LfCollisionWorld
 *
 * Drops the static mesh, every static chunk, every object and the
 * terrain function.
 */
void
lf_collision_world_clear(LfCollisionWorld *self);

/**
 * lf_collision_world_translate:
 * @self: an #LfCollisionWorld
 * @offset: (array fixed-size=3): engine offset (a floating origin shift)
 *
 * Moves every static chunk; objects follow their own transforms and
 * the terrain function its own origin.
 */
void
lf_collision_world_translate(
	LfCollisionWorld *self,
	const gfloat     *offset
);

/**
 * lf_collision_world_raycast:
 * @self: an #LfCollisionWorld
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): ray direction (need not be unit length)
 * @max_distance: longest hit accepted
 * @out_hit: (out caller-allocates) (optional): the nearest hit
 *
 * Nearest hit against static triangles, objects (their collision, or
 * their local bounds when they have none) and terrain.  Triangles are
 * double-sided (the Daggerfall-to-engine mirror flips winding, and
 * classic data is not consistently wound).
 *
 * Returns: %TRUE when something was hit within @max_distance
 */
gboolean
lf_collision_world_raycast(
	LfCollisionWorld *self,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	LfCollisionHit   *out_hit
);

/**
 * lf_collision_world_move_capsule:
 * @self: an #LfCollisionWorld
 * @feet: (array fixed-size=3): capsule bottom (feet) position
 * @radius: capsule radius
 * @height: capsule height, feet to top
 * @motion: (array fixed-size=3): desired displacement this step
 * @step_height: highest step climbed without jumping
 * @max_slope_degrees: steepest walkable slope
 * @out_move: (out caller-allocates): where the capsule ended and why
 *
 * Move-and-slide: sweeps the capsule along @motion, slides along walls,
 * climbs steps up to @step_height, snaps down to ground within
 * @step_height while walking (whenever @motion does not go up), and
 * reports the ground (Unity CharacterController semantics, as
 * Daggerfall Unity relies on).  Objects without collision geometry
 * never block.
 *
 * Returns: %TRUE when the move ran (it always does once implemented)
 */
gboolean
lf_collision_world_move_capsule(
	LfCollisionWorld *self,
	const gfloat     *feet,
	gfloat            radius,
	gfloat            height,
	const gfloat     *motion,
	gfloat            step_height,
	gfloat            max_slope_degrees,
	LfCollisionMove  *out_move
);

/**
 * lf_collision_world_probe_ground:
 * @self: an #LfCollisionWorld
 * @position: (array fixed-size=3): a point (feet, an object, a marker)
 * @max_drop: how far below @position to look
 * @out_height: (out) (optional): engine Y of the first walkable surface
 *
 * Returns: %TRUE when ground lies within @max_drop below @position
 */
gboolean
lf_collision_world_probe_ground(
	LfCollisionWorld *self,
	const gfloat     *position,
	gfloat            max_drop,
	gfloat           *out_height
);

/**
 * lf_collision_world_get_triangle_count:
 * @self: an #LfCollisionWorld
 *
 * Returns: static triangles plus instanced object triangles
 */
guint
lf_collision_world_get_triangle_count(LfCollisionWorld *self);

/**
 * lf_collision_world_get_object_count:
 * @self: an #LfCollisionWorld
 *
 * Returns: the number of instanced scene objects
 */
guint
lf_collision_world_get_object_count(LfCollisionWorld *self);

/* ------------------------------------------------------------------ */
/* Movement lane: water                                                 */

/**
 * lf_collision_world_get_water_surface:
 * @self: an #LfCollisionWorld
 * @position: (array fixed-size=3): an engine position (X and Z are read)
 * @out_surface: (out) (optional): engine Y of the highest water surface
 *   over @position
 *
 * Static triangles tagged %LF_COLLISION_TAG_WATER are water, not
 * surfaces: ray casts and capsule moves pass through them (Daggerfall
 * Unity's water plane has no collider) and each becomes a water
 * rectangle (its X/Z bounds at its height).  A position is under water
 * when this returns %TRUE and @out_surface is above it.
 *
 * Returns: %TRUE when water lies over @position's X/Z
 */
gboolean
lf_collision_world_get_water_surface(
	LfCollisionWorld *self,
	const gfloat     *position,
	gfloat           *out_surface
);

/**
 * lf_collision_world_fill_water:
 * @self: an #LfCollisionWorld
 * @water: the water to replace with this world's water rectangles
 *
 * Clears @water and adds every water rectangle of the static geometry
 * in engine space (their classic levels recomputed from the heights).
 */
void
lf_collision_world_fill_water(
	LfCollisionWorld *self,
	LfWater          *water
);

/**
 * lf_collision_world_get_water_count:
 * @self: an #LfCollisionWorld
 *
 * Returns: the number of water rectangles of the static geometry
 */
guint
lf_collision_world_get_water_count(LfCollisionWorld *self);

G_END_DECLS

#endif /* LF_COLLISION_WORLD_H */
