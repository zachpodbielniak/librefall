/*
 * lf-agent-private.h - the agent walker's collision tests and mechanism planner (M24)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned: the pieces of #LfAgent's walker that only
 * ask the collision world, shared with tests/test-agent-walk.c.  See
 * docs/mods/agent.org ("Walking a dungeon").
 */

#ifndef LF_AGENT_PRIVATE_H
#define LF_AGENT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_agent_sight_clear:
 * @collision: the space's collision world
 * @feet: (array fixed-size=3): the player's feet
 * @corner: (array fixed-size=3): a path corner (feet height)
 *
 * Whether the player's capsule walks straight from @feet to @corner:
 * rays just over the motor's step and at the chest, from the middle and
 * a little past the capsule's radius to either side, meet nothing.  The
 * walker turns toward the next corner early only when it is in sight.
 *
 * Returns: %TRUE when nothing is in the way
 */
gboolean
lf_agent_sight_clear(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	const gfloat     *corner
);

/*
 * lf_agent_edge_lean:
 * @collision: the space's collision world
 * @feet: (array fixed-size=3): the player's feet
 * @yaw: the heading walked, degrees (atan2(dx, dz))
 *
 * Returns: the sideways input (positive right) away from a side without
 *   floor when the other side has floor, else 0
 */
gfloat
lf_agent_edge_lean(
	LfCollisionWorld *collision,
	const gfloat     *feet,
	gdouble           yaw
);

/*
 * LF_AGENT_MECH_PLAN_DEPTH:
 * How many uses deep the mechanism planner searches.
 */
#define LF_AGENT_MECH_PLAN_DEPTH (7u)

/*
 * LfAgentMechStep:
 * One use of a mechanism planned by lf_agent_plan_mechanisms(): the
 * trigger (a lever, a button, a plate stood on, a teleporter), the
 * floor it is used from, whether the feet set it off (walk_on) rather
 * than the hand, whether it teleports the player or carries them on a
 * mover they stand on (rides: its floor is walked to exactly), and where the player
 * stands once it ran (the arrival, the top of the lift ridden, else the
 * floor it was used from).  A ride stepped off on the way (step_off):
 * the floor @off beside the shaft, walked onto as the mover passes its
 * height (Woodborne Hall's long lift passes the corridor at 38.4 that
 * leads to the Parchment's lift; it rests only below and above it).
 */
typedef struct {
	guint64  trigger;
	gfloat   stand[3];
	gfloat   arrive[3];
	gboolean walk_on;
	gboolean teleports;
	gboolean rides;
	gboolean step_off;
	gfloat   off[3];
} LfAgentMechStep;

/*
 * lf_agent_plan_mechanisms:
 * @world: the game world (a dungeon or interior on the mesh)
 * @actions: the session's action system
 * @feet: (array fixed-size=3): the player's feet
 * @goal: (array fixed-size=3): the goal no route reaches
 * @func: (nullable): the walker's door filter
 * @data: its data
 * @max_bakes: how many navigation meshes the search may bake
 *
 * M24: the uses of the dungeon's mechanisms that open a route from
 * @feet to @goal, searched without using anything
 * (src/agent/lf-agent-mechanisms.c).
 *
 * Returns: (transfer full) (nullable): the #LfAgentMechStep uses in
 *   order, %NULL when none was found
 */
GArray *
lf_agent_plan_mechanisms(
	LfWorld         *world,
	LfActionSystem  *actions,
	const gfloat    *feet,
	const gfloat    *goal,
	LfNavObjectFunc  func,
	gpointer         data,
	guint            max_bakes
);

G_END_DECLS

#endif /* LF_AGENT_PRIVATE_H */
