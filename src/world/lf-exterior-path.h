/*
 * lf-exterior-path.h - a cheap walking planner for exteriors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps unit G7 (U8.2 / U8.7 / U8.9 / U10.5).  Exteriors have no walk
 * grid; this plans on the collision world's ground instead.  A straight
 * line is tried first (two rays and a ground probe per step, nothing
 * else), the grid search only runs when the line is blocked.  The agent
 * walks the corners, the quest guidance points the waypoint at the next
 * one.  See docs/world/exterior-path.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EXTERIOR_PATH_H
#define LF_EXTERIOR_PATH_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_EXTERIOR_PATH_CELL:
 *
 * Metres of a planning cell.
 */
#define LF_EXTERIOR_PATH_CELL (2.0f)

/**
 * LfExteriorPathStats:
 * @straight: the path is the straight line (no search ran)
 * @expanded: cells the search expanded
 * @probes: ground probes made
 * @rays: rays cast
 * @short_by: metres the path ends short of the goal before the goal
 *   itself is appended (a door set in a wall)
 *
 * What a plan cost; plain value type.
 */
typedef struct {
	gboolean straight;
	guint    expanded;
	guint    probes;
	guint    rays;
	gfloat   short_by;
} LfExteriorPathStats;

/**
 * lf_exterior_path_plan:
 * @collision: the exterior's collision world
 * @feet: (array fixed-size=3): where the walker stands (engine space)
 * @goal: (array fixed-size=3): where it goes
 * @n_floats: (out): the number of floats returned (three per corner)
 * @out_stats: (out caller-allocates) (optional): what the plan cost
 *
 * Plans a walk over the ground: the straight line when it is clear, else
 * an A* over a grid of %LF_EXTERIOR_PATH_CELL cells around feet and
 * goal (a far goal is clamped into the grid and the next plan goes on).
 * The path ends at the reached cell nearest the goal and then the goal
 * itself, so a door set in a wall still works.
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   corners from the feet to the goal, %NULL when the feet have no ground
 */
gfloat *
lf_exterior_path_plan(
	LfCollisionWorld    *collision,
	const gfloat        *feet,
	const gfloat        *goal,
	guint               *n_floats,
	LfExteriorPathStats *out_stats
);

/**
 * lf_exterior_path_next_corner:
 * @path: (array length=n_floats): a planned path, three floats a corner
 * @n_floats: the number of floats in @path
 * @feet: (array fixed-size=3): where the walker stands now
 * @reached_radius: a corner this near (flat metres) counts as passed
 * @reached: (inout): the first float index not passed yet; only grows
 *
 * The corner a walker heads for next: from the corner nearest @feet on
 * (never before @reached), the first one farther than @reached_radius;
 * the last corner (the goal) when every other one is passed.  @reached
 * is monotonic, so a walker standing on the edge of the reached circle,
 * or one that steps back, does not make the corner flicker between two
 * corners frame by frame.
 *
 * Returns: the float index of the corner in @path (a multiple of three)
 */
guint
lf_exterior_path_next_corner(
	const gfloat *path,
	guint         n_floats,
	const gfloat *feet,
	gfloat        reached_radius,
	guint        *reached
);

G_END_DECLS

#endif
