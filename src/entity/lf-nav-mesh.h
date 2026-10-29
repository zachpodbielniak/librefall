/*
 * lf-nav-mesh.h - the navigation mesh of a dungeon or interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 U12.1.  The space's collision triangles voxel-baked by
 * libregnum's LrgNavPolyMesh for the enemies' capsule into convex
 * polygons, with the action doors as tagged areas (dynamic obstacles),
 * drops down ledges and ladders as off-mesh links.  An #LfNavigator,
 * chosen with `ai.navigation: navmesh`; see docs/entity/navigation.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAV_MESH_H
#define LF_NAV_MESH_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "entity/lf-navigator.h"
#include "physics/lf-collision-world.h"
#include "world/lf-collision-geometry.h"

G_BEGIN_DECLS

/**
 * LF_NAV_MESH_CELL_SIZE:
 *
 * Edge of a heightfield column in metres.
 */
#define LF_NAV_MESH_CELL_SIZE (0.2f)

/**
 * LF_NAV_MESH_CELL_HEIGHT:
 *
 * Height of a heightfield layer in metres (head room is measured in
 * layers; floors and steps use the real heights).
 */
#define LF_NAV_MESH_CELL_HEIGHT (0.1f)

/**
 * LF_NAV_MESH_AGENT_RADIUS:
 *
 * Radius the walkable surface is eroded by: one cell, so the doorways
 * of Daggerfall's dungeons stay open; %LF_NAV_MESH_CORNER_MARGIN keeps
 * paths off the corners for the rest of an enemy's capsule
 * (%LF_ENEMY_AI_RADIUS).
 */
#define LF_NAV_MESH_AGENT_RADIUS (0.2f)

/**
 * LF_NAV_MESH_CORNER_MARGIN:
 *
 * How far paths keep from the corners they turn round.
 */
#define LF_NAV_MESH_CORNER_MARGIN (0.25f)

/**
 * LF_NAV_MESH_AGENT_HEIGHT:
 *
 * Free height a floor needs, as the grid's %LF_NAV_GRID_CLEARANCE.
 */
#define LF_NAV_MESH_AGENT_HEIGHT (1.0f)

/**
 * LF_NAV_MESH_MAX_CLIMB:
 *
 * Largest step between neighbouring floors, as %LF_NAV_GRID_CLIMB.
 */
#define LF_NAV_MESH_MAX_CLIMB (0.42f)

/**
 * LF_NAV_MESH_MAX_SLOPE:
 *
 * Steepest walkable triangle in degrees, as %LF_NAV_GRID_MAX_SLOPE.
 */
#define LF_NAV_MESH_MAX_SLOPE (50.0f)

/**
 * LF_NAV_MESH_MAX_DROP:
 *
 * Highest ledge paths drop down (one way), well under the 5 m from
 * which falling hurts.
 */
#define LF_NAV_MESH_MAX_DROP (2.5f)

/**
 * LF_NAV_MESH_DEFAULT_SEARCH:
 *
 * Polygons one path query expands at most when the caller passes 0.
 */
#define LF_NAV_MESH_DEFAULT_SEARCH (20000u)

#define LF_TYPE_NAV_MESH (lf_nav_mesh_get_type())

G_DECLARE_FINAL_TYPE(LfNavMesh, lf_nav_mesh, LF, NAV_MESH, GObject)

/**
 * LfNavMesh:
 *
 * The navigation mesh of one space.  Baking hands libregnum the
 * space's static triangles (water left out, ladder models as obstacles),
 * the collision of its action models (platforms, bridges, moving walls)
 * and containers where they stand, an area box per action door in its
 * closed pose, a link per ladder and the drop links the bake finds.
 * Doors are polygons tagged with the door: paths cross them when the
 * caller's #LfNavObjectFunc allows the door's load id, or never without
 * one, and lf_nav_mesh_set_door_blocked() closes one for every query.
 * Ladder links are kept off (no walker climbs yet) until
 * lf_nav_mesh_set_ladders_enabled().
 *
 * Positions are engine space; the mesh does not follow floating origin
 * shifts (only exteriors shift, and they have no navigator).
 */

/**
 * lf_nav_mesh_new:
 *
 * Returns: (transfer full): an empty mesh (every query fails)
 */
LfNavMesh *
lf_nav_mesh_new(void);

/**
 * lf_nav_mesh_bake:
 * @self: an #LfNavMesh
 * @geometry: the space's static triangles
 * @collision: (nullable): the collision world built from @geometry, for
 *   the current poses of the scene's objects
 * @scene: (nullable): the scene whose objects become doors, platforms
 *   and obstacles; %NULL bakes the static triangles alone
 * @error: return location for a #GError
 *
 * Replaces the mesh; on failure the previous one is kept.
 * %LF_ERROR_NOT_FOUND when the space has no triangles or nothing is
 * walkable, %LF_ERROR_INVALID_DATA when libregnum refuses the input
 * (a level too large for the cell size).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_nav_mesh_bake(
	LfNavMesh            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	GError              **error
);

/**
 * lf_nav_mesh_get_poly_mesh: (skip)
 * @self: an #LfNavMesh
 *
 * Returns: (transfer none): the libregnum mesh (statistics, raycasts,
 *   random points, the OBJ export)
 */
LrgNavPolyMesh *
lf_nav_mesh_get_poly_mesh(LfNavMesh *self);

/**
 * lf_nav_mesh_get_door_count:
 * @self: an #LfNavMesh
 *
 * Returns: the action doors of the last bake (each a tagged area)
 */
guint
lf_nav_mesh_get_door_count(LfNavMesh *self);

/**
 * lf_nav_mesh_get_ladder_count:
 * @self: an #LfNavMesh
 *
 * Returns: the ladder links of the last bake whose ends found floors
 */
guint
lf_nav_mesh_get_ladder_count(LfNavMesh *self);

/**
 * lf_nav_mesh_set_door_blocked:
 * @self: an #LfNavMesh
 * @load_id: an action door's load id
 * @blocked: %TRUE to close its way for every query whatever the
 *   #LfNavObjectFunc says
 *
 * A dynamic obstacle, without a rebake.
 *
 * Returns: %FALSE when the last bake had no such door
 */
gboolean
lf_nav_mesh_set_door_blocked(
	LfNavMesh *self,
	guint64    load_id,
	gboolean   blocked
);

/**
 * LF_NAV_MESH_LEAP_ID:
 *
 * The load id the door filter (#LfNavObjectFunc) is asked about for a
 * leap link (M24): a drop of 2.5 to 6.6 m off a ledge onto the floor
 * below, which the player survives, and the climb back up the wall;
 * also both ways over a step of 0.42 to 1.2 m the bake joins neither
 * way (a stair's riser just over the climb).
 * A planner whose function answers %TRUE for it takes leaps (the
 * player's agent and quest guidance); one that looks the id up among
 * the scene's objects finds none and never does (the enemies).
 */
#define LF_NAV_MESH_LEAP_ID (G_GUINT64_CONSTANT(0xfffffffffffffffe))

/**
 * LF_NAV_MESH_DROP_ID:
 *
 * As %LF_NAV_MESH_LEAP_ID, for a leap's drop that has no wall to climb
 * back up (off a balcony's edge): a one-way way down.
 */
#define LF_NAV_MESH_DROP_ID (G_GUINT64_CONSTANT(0xfffffffffffffffd))

/**
 * LF_NAV_MESH_JUMP_ID:
 *
 * M24: the base of the load ids the door filter (#LfNavObjectFunc) is
 * asked about for a jump link: a running jump over a gap onto a floor
 * of about the same height or lower.  The id carries the gap and the
 * rise (lf_nav_mesh_decode_jump()), so the caller judges it by its own
 * jump (lf_player_motor_get_jump_reach()); the enemies never take one.
 */
#define LF_NAV_MESH_JUMP_ID (G_GUINT64_CONSTANT(0xfffffffff0000000))

/**
 * LF_NAV_MESH_FALL_ID:
 *
 * M24: the base of the load ids the door filter is asked about for a
 * long fall: one way off a ledge onto a floor 6.6 to 40 m below.  The id
 * carries the height (lf_nav_mesh_decode_fall()), so the caller judges
 * the landing (a player in god mode, or whose health outlasts
 * lf_formulas_fall_damage()); the enemies never take one.
 */
#define LF_NAV_MESH_FALL_ID (G_GUINT64_CONSTANT(0xffffffffe0000000))

/**
 * lf_nav_mesh_decode_fall:
 * @load_id: a load id a door filter is asked about
 * @height: (out) (optional): the fall's height, metres
 *
 * Returns: %TRUE when @load_id is a long fall's (#LF_NAV_MESH_FALL_ID)
 */
gboolean
lf_nav_mesh_decode_fall(
	guint64  load_id,
	gfloat  *height
);

/**
 * lf_nav_mesh_decode_jump:
 * @load_id: a load id a door filter is asked about
 * @gap: (out) (optional): the jump's reach needed, flat metres
 * @rise: (out) (optional): the landing's height over the take-off
 *
 * Returns: %TRUE when @load_id is a jump link's (#LF_NAV_MESH_JUMP_ID)
 */
gboolean
lf_nav_mesh_decode_jump(
	guint64  load_id,
	gfloat  *gap,
	gfloat  *rise
);

/**
 * lf_nav_mesh_get_leap_count:
 * @self: an #LfNavMesh
 *
 * Returns: the leap links the last bake added (see %LF_NAV_MESH_LEAP_ID)
 */
guint
lf_nav_mesh_get_leap_count(LfNavMesh *self);

/**
 * lf_nav_mesh_set_ladders_enabled:
 * @self: an #LfNavMesh
 * @enabled: whether paths may climb the ladder links
 */
void
lf_nav_mesh_set_ladders_enabled(
	LfNavMesh *self,
	gboolean   enabled
);

/**
 * lf_nav_mesh_get_ladders_enabled:
 * @self: an #LfNavMesh
 *
 * Returns: whether paths may climb the ladder links (off until
 *   lf_nav_mesh_set_ladders_enabled(); `ai.climb-ladders` switches it
 *   through lf_navigator_ensure_for_world())
 */
gboolean
lf_nav_mesh_get_ladders_enabled(LfNavMesh *self);

/**
 * lf_nav_mesh_is_ladder_leg:
 * @self: an #LfNavMesh
 * @from: (array fixed-size=3): a path point
 * @to: (array fixed-size=3): the next path point
 *
 * Whether the leg from @from to @to is one of the mesh's ladder links
 * (its foot and its top, either way): a walker climbs it.
 *
 * Returns: %TRUE for a ladder leg
 */
gboolean
lf_nav_mesh_is_ladder_leg(
	LfNavMesh    *self,
	const gfloat *from,
	const gfloat *to
);

/**
 * lf_nav_mesh_attach:
 * @self: an #LfNavMesh
 * @collision: the collision world the mesh was baked against
 * @scene: (nullable): the scene it was baked from
 *
 * Remembers the mesh as @collision's navigation mesh (object data; the
 * collision world keeps a reference) for lf_nav_mesh_lookup(), tied to
 * @scene when given.
 */
void
lf_nav_mesh_attach(
	LfNavMesh        *self,
	LfCollisionWorld *collision,
	LfScene          *scene
);

/**
 * lf_nav_mesh_lookup:
 * @collision: a collision world
 * @scene: (nullable): the scene now shown, %NULL to accept any
 *
 * Returns: (transfer none) (nullable): the mesh attached to @collision
 *   for @scene
 */
LfNavMesh *
lf_nav_mesh_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
);

/**
 * lf_nav_mesh_ensure_for_world:
 * @world: the game world
 * @error: return location for a #GError
 *
 * The mesh of the world's current dungeon or interior: the attached
 * one, or one baked now (and attached).  Exteriors have none (%NULL
 * without error); a failed bake is remembered for the scene.
 *
 * Returns: (transfer none) (nullable): the mesh
 */
LfNavMesh *
lf_nav_mesh_ensure_for_world(
	LfWorld  *world,
	GError  **error
);

/**
 * lf_nav_mesh_forget_for_world:
 * @world: an #LfWorld
 *
 * Drops the mesh baked for the current space and a remembered failure.
 */
void
lf_nav_mesh_forget_for_world(LfWorld *world);

G_END_DECLS

#endif /* LF_NAV_MESH_H */
