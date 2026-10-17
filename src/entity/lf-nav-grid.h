/*
 * lf-nav-grid.h - a layered walk grid for enemy path finding
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Enemy AI lane.  Daggerfall Unity's enemies only steer (EnemyMotor's
 * ObstacleCheck, FallCheck and FindDetour); librefall adds a walk grid
 * so enemies that lost sight of their target follow the dungeon's
 * corridors to where it was last seen instead of walking into walls.
 * The grid is baked from the space's collision triangles and the
 * collision world; see docs/entity/navigation.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAV_GRID_H
#define LF_NAV_GRID_H

#include <glib-object.h>

#include "lf-types.h"
#include "physics/lf-collision-world.h"
#include "world/lf-collision-geometry.h"

G_BEGIN_DECLS

/**
 * LF_NAV_GRID_CELL_SIZE:
 *
 * Edge of one grid cell in metres.  Every walkable surface is sampled
 * at the centres of the cells it covers.
 */
#define LF_NAV_GRID_CELL_SIZE (0.5f)

/**
 * LF_NAV_GRID_CLIMB:
 *
 * Largest height difference in metres between two neighbouring
 * samples that are linked directly: the 0.4 m step an enemy's capsule
 * climbs, with a little tolerance.  Larger differences (ramps, stairs
 * whose treads are narrower than a cell) need %LF_NAV_GRID_STAIR's
 * tread test.
 */
#define LF_NAV_GRID_CLIMB (0.42f)

/**
 * LF_NAV_GRID_STAIR:
 *
 * Largest height difference in metres between neighbouring samples on
 * a ramp or a staircase: linked only when the ground half way between
 * them lies within %LF_NAV_GRID_CLIMB of both (a slope, or the tread
 * between two risers), never across a single taller step.
 */
#define LF_NAV_GRID_STAIR (1.2f)

/**
 * LF_NAV_GRID_CLEARANCE:
 *
 * Free height in metres a sample needs above it; lower gaps (under
 * tables, the slab between two floors) are not walkable.
 */
#define LF_NAV_GRID_CLEARANCE (1.0f)

/**
 * LF_NAV_GRID_ROOF:
 *
 * A sample must have something above it within this many metres:
 * inside a dungeon or a building every floor has a ceiling, while the
 * outer side of a ceiling (which is as flat as a floor) faces the
 * void.
 */
#define LF_NAV_GRID_ROOF (40.0f)

/**
 * LF_NAV_GRID_KNEE:
 *
 * Height in metres above the higher of two samples at which their link
 * is tested for walls.
 */
#define LF_NAV_GRID_KNEE (0.7f)

/**
 * LF_NAV_GRID_AGENT_RADIUS:
 *
 * Radius in metres of the capsule paths are straightened for (an
 * enemy's, %LF_ENEMY_AI_RADIUS): a shortcut must leave this much room
 * on both sides.
 */
#define LF_NAV_GRID_AGENT_RADIUS (0.35f)

/**
 * LF_NAV_GRID_MAX_SLOPE:
 *
 * Steepest walkable triangle in degrees (as the enemies' capsule).
 */
#define LF_NAV_GRID_MAX_SLOPE (50.0f)

/**
 * LF_NAV_GRID_DEFAULT_SEARCH:
 *
 * Samples one path query expands at most when the caller passes 0.
 */
#define LF_NAV_GRID_DEFAULT_SEARCH (40000u)

/**
 * LfNavObjectFunc:
 * @load_id: the load id of the scene object (a door) a link crosses
 * @user_data: data given to lf_nav_grid_find_path()
 *
 * Decides whether a link blocked by a scene object can be used now:
 * the enemy opens the door, or the door is already open.
 *
 * Returns: %TRUE when the link may be walked
 */
typedef gboolean (*LfNavObjectFunc)(guint64 load_id, gpointer user_data);

#define LF_TYPE_NAV_GRID (lf_nav_grid_get_type())

G_DECLARE_FINAL_TYPE(LfNavGrid, lf_nav_grid, LF, NAV_GRID, GObject)

/**
 * LfNavGrid:
 *
 * A 2.5D grid of walkable samples: every cell of
 * %LF_NAV_GRID_CELL_SIZE holds the heights of the floors above each
 * other in it (several storeys of a dungeon share a column).  Two
 * samples of neighbouring cells (eight directions) are linked when
 * their heights differ by at most %LF_NAV_GRID_CLIMB and a ray at
 * %LF_NAV_GRID_KNEE between them meets no static wall.  A link whose
 * ray meets a scene object (a closed door) remembers the object's load
 * id; path queries ask an #LfNavObjectFunc whether it is usable.
 *
 * Baking reads the triangles of an #LfCollisionGeometry (walkable
 * ones, water excluded) and casts rays through an #LfCollisionWorld
 * for clearance and walls.  Queries run A* over the samples (octile
 * distance, a small cost for samples beside walls) and straighten the
 * result where the straight line stays over linked ground.
 *
 * The grid is a plain value of engine-space positions: it does not
 * follow floating origin shifts, which only exteriors use (enemies of
 * exteriors steer without it).  Headless and single-threaded.
 */

/**
 * lf_nav_grid_new:
 *
 * Returns: (transfer full): an empty grid (every query fails)
 */
LfNavGrid *
lf_nav_grid_new(void);

/**
 * lf_nav_grid_bake:
 * @self: an #LfNavGrid
 * @geometry: the space's static triangles
 * @collision: the collision world built from @geometry (rays for
 *   clearance and walls; its objects become door links)
 * @scene: (nullable): the scene whose objects @collision holds: links
 *   away from walls, steep slopes and the scene's objects skip their
 *   ray test; %NULL tests every link (slower, same result)
 * @error: return location for a #GError
 *
 * Replaces the grid.  An empty or non-walkable @geometry gives an empty
 * grid and %LF_ERROR_NOT_FOUND; the previous grid is kept on failure.
 * The ray tests run on up to eight worker threads; nothing may change
 * @collision during the call.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_nav_grid_bake(
	LfNavGrid            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	GError              **error
);

/**
 * lf_nav_grid_get_sample_count:
 * @self: an #LfNavGrid
 *
 * Returns: the number of walkable samples
 */
guint
lf_nav_grid_get_sample_count(LfNavGrid *self);

/**
 * lf_nav_grid_get_link_count:
 * @self: an #LfNavGrid
 *
 * Returns: the number of links (each counted once)
 */
guint
lf_nav_grid_get_link_count(LfNavGrid *self);

/**
 * lf_nav_grid_get_door_link_count:
 * @self: an #LfNavGrid
 *
 * Returns: the number of links that cross a scene object
 */
guint
lf_nav_grid_get_door_link_count(LfNavGrid *self);

/**
 * lf_nav_grid_get_bake_seconds:
 * @self: an #LfNavGrid
 *
 * Returns: how long the last successful bake took (monotonic clock)
 */
gdouble
lf_nav_grid_get_bake_seconds(LfNavGrid *self);

/**
 * lf_nav_grid_project:
 * @self: an #LfNavGrid
 * @position: (array fixed-size=3): feet position, engine space
 * @out: (out caller-allocates) (array fixed-size=3) (optional): the
 *   sample found
 *
 * The sample under @position: in @position's cell or its neighbours
 * within one metre, the floor at most %LF_NAV_GRID_CLIMB above the feet
 * and not more than 3 m below them (the nearest such floor).
 *
 * Returns: %TRUE when a sample was found
 */
gboolean
lf_nav_grid_project(
	LfNavGrid    *self,
	const gfloat *position,
	gfloat       *out
);

/**
 * lf_nav_grid_project_near:
 * @self: an #LfNavGrid
 * @position: (array fixed-size=3): a point, engine space (a door's
 *   middle, a person standing on furniture)
 * @from: (array fixed-size=3) (nullable): a feet position whose region
 *   the sample must be in, %NULL for any
 * @radius: how far (flat, metres) from @position to look
 * @out: (out caller-allocates) (array fixed-size=3) (optional): the
 *   sample found
 *
 * The walkable sample nearest to @position within @radius (floors at
 * most %LF_NAV_GRID_CLIMB above it and 3 m below) that the feet at
 * @from can reach, where a walker stands to use a door set in a wall
 * or to reach something off the grid.  The quest guidance and the agent (M8) aim
 * their paths there.
 *
 * Returns: %TRUE when a sample was found
 */
gboolean
lf_nav_grid_project_near(
	LfNavGrid    *self,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
);

/**
 * lf_nav_grid_get_region:
 * @self: an #LfNavGrid
 * @position: (array fixed-size=3): feet position, engine space
 *
 * The connected region of the sample under @position
 * (lf_nav_grid_project()): two positions of one region are joined by
 * walkable floor (door links count).  The certification's walk through
 * the Mantellan Crux plans with it (M7 acceptance).
 *
 * Returns: the region, 1 or more, or 0 without a sample
 */
guint
lf_nav_grid_get_region(
	LfNavGrid    *self,
	const gfloat *position
);

/**
 * lf_nav_grid_is_connected:
 * @self: an #LfNavGrid
 * @a: (array fixed-size=3): a feet position
 * @b: (array fixed-size=3): another one
 *
 * Whether both project onto samples of one connected region (door links
 * count as connected).
 *
 * Returns: %TRUE when a path may exist
 */
gboolean
lf_nav_grid_is_connected(
	LfNavGrid    *self,
	const gfloat *a,
	const gfloat *b
);

/**
 * lf_nav_grid_find_path:
 * @self: an #LfNavGrid
 * @start: (array fixed-size=3): start feet position
 * @goal: (array fixed-size=3): goal feet position
 * @max_search: samples expanded at most, 0 for
 *   %LF_NAV_GRID_DEFAULT_SEARCH
 * @object_func: (scope call) (closure user_data) (nullable): decides
 *   door links, %NULL to never use them
 * @user_data: data for @object_func
 * @out_expanded: (out) (optional): samples the search expanded
 * @n_floats: (out): number of floats returned (three per waypoint)
 * @error: return location for a #GError
 *
 * A* from the sample under @start to the sample under @goal, then
 * straightened.  The waypoints (engine-space feet positions on the
 * floor samples) start after @start and end on the goal's sample.
 * %LF_ERROR_NOT_FOUND when either end has no sample, the two are not
 * connected or the search ran out of @max_search.
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   waypoints, %NULL on error
 */
gfloat *
lf_nav_grid_find_path(
	LfNavGrid        *self,
	const gfloat     *start,
	const gfloat     *goal,
	guint             max_search,
	LfNavObjectFunc   object_func,
	gpointer          user_data,
	guint            *out_expanded,
	guint            *n_floats,
	GError          **error
);

/**
 * lf_nav_grid_block:
 * @self: an #LfNavGrid
 * @from: (array fixed-size=3): a feet position (the sample under it)
 * @toward: (array fixed-size=3): the point the blocked way leads to
 *
 * Path repair: removes the link of the sample under @from that points
 * most nearly towards @toward (both ways), when it has one.  Enemies
 * call it when their capsule cannot walk a leg the grid offered (a sill
 * between two samples, a gap narrower than the capsule); later queries
 * of every enemy avoid it.
 *
 * Returns: %TRUE when a link was removed
 */
gboolean
lf_nav_grid_block(
	LfNavGrid    *self,
	const gfloat *from,
	const gfloat *toward
);

/**
 * lf_nav_grid_attach:
 * @self: an #LfNavGrid
 * @collision: the collision world the grid was baked against
 * @scene: (nullable): the scene whose geometry it was baked from
 *
 * Remembers the grid as @collision's navigation (object data, the
 * collision world keeps a reference) for lf_nav_grid_lookup().  @scene,
 * when given, ties the grid to that scene: a lookup for another scene
 * (the world entered another space and rebuilt the same collision
 * world) does not return it.
 */
void
lf_nav_grid_attach(
	LfNavGrid        *self,
	LfCollisionWorld *collision,
	LfScene          *scene
);

/**
 * lf_nav_grid_lookup:
 * @collision: a collision world
 * @scene: (nullable): the scene now shown, %NULL to accept any
 *
 * Returns: (transfer none) (nullable): the grid attached to @collision
 *   for @scene
 */
LfNavGrid *
lf_nav_grid_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
);

/**
 * lf_nav_grid_ensure_for_world:
 * @world: the game world (its scene and collision world)
 * @error: return location for a #GError
 *
 * The grid of the world's current dungeon or interior: the attached
 * one, or one baked now from lf_scene_get_collision_geometry() and
 * attached.  Exteriors have none (%NULL without error).  A failed bake
 * is remembered for the scene, so it is not retried every frame.
 *
 * Returns: (transfer none) (nullable): the grid
 */
LfNavGrid *
lf_nav_grid_ensure_for_world(
	LfWorld  *world,
	GError  **error
);

/**
 * lf_nav_grid_forget_for_world:
 * @world: an #LfWorld
 *
 * Drops the grid lf_nav_grid_ensure_for_world() baked for the current
 * space, so the next call bakes it again with the action models where
 * they stand now (a lever moved a bridge; M7 acceptance: the
 * certification's walk through the Mantellan Crux).  Enemies holding a
 * path keep it until they ask again.
 */
void
lf_nav_grid_forget_for_world(LfWorld *world);

G_END_DECLS

#endif /* LF_NAV_GRID_H */
