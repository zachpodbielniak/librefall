/*
 * lf-navigator.h - the navigation interface of dungeons and interiors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 U12.1.  Enemies (LfEnemyAi), the agent (LfAgent, M8), the quest
 * guidance's next step (M8), the way-out compass and lf.nav ask one
 * interface for paths; two navigators implement it: the walk grid
 * (#LfNavGrid) and the navigation mesh (#LfNavMesh).  `ai.navigation`
 * chooses which one lf_navigator_ensure_for_world() bakes when a space
 * is entered; see docs/entity/navigation.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAVIGATOR_H
#define LF_NAVIGATOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LfNavObjectFunc:
 * @load_id: the load id of the scene object (a door) a way crosses
 * @user_data: data given to lf_navigator_find_path()
 *
 * Decides whether a way blocked by a scene object can be used now:
 * the walker opens the door, or the door is already open.
 *
 * Returns: %TRUE when the way may be walked
 */
typedef gboolean (*LfNavObjectFunc)(guint64 load_id, gpointer user_data);

#define LF_TYPE_NAVIGATOR (lf_navigator_get_type())

G_DECLARE_INTERFACE(LfNavigator, lf_navigator, LF, NAVIGATOR, GObject)

/**
 * LfNavigatorInterface:
 * @parent_iface: the parent interface
 * @get_kind: which navigator this is
 * @get_node_count: samples (grid) or polygons (mesh)
 * @get_bake_seconds: the last bake's duration
 * @project: the floor under a feet position (lf_navigator_project())
 * @project_near: the floor nearest a point, reachable from @from
 * @get_region: the connected region under a feet position
 * @find_path: a path between two feet positions
 * @block: path repair: forget the way from one point toward another
 *
 * Every function works on engine-space feet positions of the space the
 * navigator was baked for.  Headless and single-threaded.
 */
struct _LfNavigatorInterface {
	GTypeInterface parent_iface;

	LfNavigatorKind (*get_kind)(LfNavigator *self);
	guint    (*get_node_count)(LfNavigator *self);
	gdouble  (*get_bake_seconds)(LfNavigator *self);
	gboolean (*project)(LfNavigator *self, const gfloat *position, gfloat *out);
	gboolean (*project_near)(LfNavigator *self, const gfloat *position, const gfloat *from,
	                         gfloat radius, gfloat *out);
	guint    (*get_region)(LfNavigator *self, const gfloat *position);
	gfloat  *(*find_path)(LfNavigator *self, const gfloat *start, const gfloat *goal,
	                      guint max_search, LfNavObjectFunc object_func, gpointer user_data,
	                      guint *out_expanded, guint *n_floats, GError **error);
	gboolean (*block)(LfNavigator *self, const gfloat *from, const gfloat *toward);

	/*< private >*/
	gpointer padding[8];
};

/**
 * lf_navigator_get_kind:
 * @self: an #LfNavigator
 *
 * Returns: %LF_NAVIGATOR_KIND_GRID or %LF_NAVIGATOR_KIND_NAVMESH
 */
LfNavigatorKind
lf_navigator_get_kind(LfNavigator *self);

/**
 * lf_navigator_get_node_count:
 * @self: an #LfNavigator
 *
 * Returns: the walkable samples of a grid, the polygons of a mesh
 *   (0 before a bake)
 */
guint
lf_navigator_get_node_count(LfNavigator *self);

/**
 * lf_navigator_get_bake_seconds:
 * @self: an #LfNavigator
 *
 * Returns: how long the last bake took (0 for a mesh read from the
 *   cache)
 */
gdouble
lf_navigator_get_bake_seconds(LfNavigator *self);

/**
 * lf_navigator_project:
 * @self: an #LfNavigator
 * @position: (array fixed-size=3): feet position, engine space
 * @out: (out caller-allocates) (array fixed-size=3) (optional): the
 *   floor point found
 *
 * The walkable floor under @position: within a metre or so, at most a
 * step above the feet and not more than 3 m below them.
 *
 * Returns: %TRUE when there is one
 */
gboolean
lf_navigator_project(
	LfNavigator  *self,
	const gfloat *position,
	gfloat       *out
);

/**
 * lf_navigator_project_near:
 * @self: an #LfNavigator
 * @position: (array fixed-size=3): a point (a door's middle, a person
 *   standing on furniture)
 * @from: (array fixed-size=3) (nullable): a feet position whose region
 *   the floor must be in, %NULL for any
 * @radius: how far (flat, metres) from @position to look
 * @out: (out caller-allocates) (array fixed-size=3) (optional): the
 *   floor point found
 *
 * The walkable floor nearest to @position within @radius that @from
 * can reach: where a walker stands to use a door set in a wall.
 *
 * Returns: %TRUE when there is one
 */
gboolean
lf_navigator_project_near(
	LfNavigator  *self,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
);

/**
 * lf_navigator_get_region:
 * @self: an #LfNavigator
 * @position: (array fixed-size=3): feet position
 *
 * The connected region of the floor under @position (doors count as
 * connected).  Region numbers are per navigator.
 *
 * Returns: the region, 1 or more, 0 without a floor
 */
guint
lf_navigator_get_region(
	LfNavigator  *self,
	const gfloat *position
);

/**
 * lf_navigator_is_connected:
 * @self: an #LfNavigator
 * @a: (array fixed-size=3): a feet position
 * @b: (array fixed-size=3): another one
 *
 * Returns: %TRUE when both have a floor of one region (a path may exist)
 */
gboolean
lf_navigator_is_connected(
	LfNavigator  *self,
	const gfloat *a,
	const gfloat *b
);

/**
 * lf_navigator_find_path:
 * @self: an #LfNavigator
 * @start: (array fixed-size=3): start feet position
 * @goal: (array fixed-size=3): goal feet position
 * @max_search: nodes expanded at most, 0 for the navigator's default
 * @object_func: (scope call) (closure user_data) (nullable): decides
 *   doors, %NULL to never pass a door
 * @user_data: data for @object_func
 * @out_expanded: (out) (optional): nodes the search expanded
 * @n_floats: (out): number of floats returned (three per waypoint)
 * @error: return location for a #GError
 *
 * A path from the floor under @start to the floor under @goal: the
 * waypoints (engine-space feet positions on the floor) start after
 * @start and end on the goal's floor.  %LF_ERROR_NOT_FOUND when either
 * end has no floor, they are not connected or the search ran out.
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   waypoints, %NULL on error
 */
gfloat *
lf_navigator_find_path(
	LfNavigator      *self,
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
 * lf_navigator_block:
 * @self: an #LfNavigator
 * @from: (array fixed-size=3): a feet position
 * @toward: (array fixed-size=3): the point the blocked way leads to
 *
 * Path repair: forgets the way from the floor under @from that points
 * most nearly towards @toward (both directions), for walkers whose
 * capsule could not take a leg the navigator offered.
 *
 * Returns: %TRUE when a way was removed
 */
gboolean
lf_navigator_block(
	LfNavigator  *self,
	const gfloat *from,
	const gfloat *toward
);

/**
 * lf_navigator_get_configured_kind:
 * @world: (nullable): the game world
 *
 * Returns: the world configuration's `ai.navigation`, the grid without
 *   a world or a configuration that lacks the option
 */
LfNavigatorKind
lf_navigator_get_configured_kind(LfWorld *world);

/**
 * lf_navigator_ensure_for_world:
 * @world: the game world (its scene and collision world)
 * @error: return location for a #GError
 *
 * The navigator of the world's current dungeon or interior, of the kind
 * `ai.navigation` names: the one attached to the collision world, or one
 * baked now and attached (lf_nav_grid_ensure_for_world(),
 * lf_nav_mesh_ensure_for_world()).  Exteriors have none (%NULL without
 * error).  The session's space transition calls it, so the bake happens
 * while the space loads.
 *
 * Returns: (transfer none) (nullable): the navigator
 */
LfNavigator *
lf_navigator_ensure_for_world(
	LfWorld  *world,
	GError  **error
);

/**
 * lf_navigator_lookup:
 * @collision: a collision world
 * @scene: (nullable): the scene now shown, %NULL to accept any
 *
 * The navigator attached to @collision for @scene: the mesh when one is
 * attached, otherwise the grid.
 *
 * Returns: (transfer none) (nullable): the navigator
 */
LfNavigator *
lf_navigator_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
);

/**
 * lf_navigator_forget_for_world:
 * @world: an #LfWorld
 *
 * Drops both navigators baked for the current space (and remembered
 * failures), so the next lf_navigator_ensure_for_world() bakes again
 * with the action models where they stand now.
 */
void
lf_navigator_forget_for_world(LfWorld *world);

G_END_DECLS

#endif /* LF_NAVIGATOR_H */
