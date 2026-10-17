/*
 * lf-flight-path.h - routes through free space for a flying capsule
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The walk grid (#LfNavGrid) only knows floors.  A levitating player
 * (or anything else that flies) crosses chasms, shafts and gaps the
 * walk grid cannot join; this finds such a route through the collision
 * world itself.  See docs/physics/flight-path.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FLIGHT_PATH_H
#define LF_FLIGHT_PATH_H

#include <glib.h>
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LF_FLIGHT_PATH_DEFAULT_SPACING:
 *
 * Metres between the lattice points the search visits.
 */
#define LF_FLIGHT_PATH_DEFAULT_SPACING (1.0f)

/**
 * LF_FLIGHT_PATH_DEFAULT_SEARCH:
 *
 * Lattice points the search may expand before it gives up.
 */
#define LF_FLIGHT_PATH_DEFAULT_SEARCH (400000)

/**
 * lf_flight_path_find:
 * @collision: the space's #LfCollisionWorld
 * @start: (array fixed-size=3): the flyer's feet now
 * @goal: (array fixed-size=3): the feet position to reach
 * @radius: the flyer's capsule radius
 * @height: the flyer's capsule height, feet to top
 * @spacing: lattice spacing in metres (0 for
 *   %LF_FLIGHT_PATH_DEFAULT_SPACING)
 * @max_search: lattice points the search may expand (0 for
 *   %LF_FLIGHT_PATH_DEFAULT_SEARCH)
 * @out_n_floats: (out): number of floats returned (3 per waypoint)
 * @error: return location for a #GError, or %NULL
 *
 * A* over a lattice anchored at @start, 26 neighbours per point; a step
 * between two points is flown only when the capsule sweeps it
 * (lf_collision_world_move_capsule() with no step and no ground snap)
 * without touching a wall, a ceiling or a floor.  The lattice route is
 * then shortened: each waypoint is joined to the furthest later one a
 * single clear sweep reaches.  Objects with collision (platforms,
 * doors) block the route where they are now.
 *
 * The first waypoint is @start, the last @goal.
 *
 * Returns: (transfer full) (array length=out_n_floats) (nullable): the
 *   waypoints, or %NULL with @error set (%LF_ERROR_NOT_FOUND when no
 *   route exists within @max_search, %LF_ERROR_INVALID_DATA for a
 *   bad capsule, spacing or position)
 */
gfloat *
lf_flight_path_find(
	LfCollisionWorld  *collision,
	const gfloat      *start,
	const gfloat      *goal,
	gfloat             radius,
	gfloat             height,
	gfloat             spacing,
	guint              max_search,
	guint             *out_n_floats,
	GError           **error
);

/**
 * lf_flight_path_reach:
 * @collision: the space's #LfCollisionWorld
 * @start: (array fixed-size=3): the flyer's feet now
 * @goals: (array length=n_goals_floats): feet positions, 3 floats each
 * @n_goals_floats: number of floats in @goals (a multiple of 3)
 * @radius: the flyer's capsule radius
 * @height: the flyer's capsule height, feet to top
 * @spacing: lattice spacing in metres (0 for
 *   %LF_FLIGHT_PATH_DEFAULT_SPACING)
 * @max_search: lattice points the flood may visit (0 for
 *   %LF_FLIGHT_PATH_DEFAULT_SEARCH)
 * @out_reached: (array length=n_goals_floats) (out caller-allocates):
 *   one #gboolean per goal (the first n_goals_floats / 3 entries)
 * @error: return location for a #GError, or %NULL
 *
 * Which of many goals a flight from @start reaches, in one flood of the
 * lattice lf_flight_path_find() searches (cheaper than one search per
 * goal when most lie outside the volume the flyer is in).  The flood
 * stops when every goal is reached, the volume is exhausted or
 * @max_search points were visited.
 *
 * Returns: the goals reached; -1 with @error set for bad arguments
 *   (%LF_ERROR_INVALID_DATA); 0 (no error) when the start has no room
 */
gint
lf_flight_path_reach(
	LfCollisionWorld  *collision,
	const gfloat      *start,
	const gfloat      *goals,
	guint              n_goals_floats,
	gfloat             radius,
	gfloat             height,
	gfloat             spacing,
	guint              max_search,
	gboolean          *out_reached,
	GError           **error
);

/**
 * lf_flight_path_is_clear:
 * @collision: the space's #LfCollisionWorld
 * @from: (array fixed-size=3): feet position
 * @to: (array fixed-size=3): feet position
 * @radius: capsule radius
 * @height: capsule height, feet to top
 *
 * Returns: %TRUE when the capsule flies straight from @from to @to
 *   without touching anything
 */
gboolean
lf_flight_path_is_clear(
	LfCollisionWorld *collision,
	const gfloat     *from,
	const gfloat     *to,
	gfloat            radius,
	gfloat            height
);

G_END_DECLS

#endif /* LF_FLIGHT_PATH_H */
