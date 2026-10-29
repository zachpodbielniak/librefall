/*
 * lf-agent-private.h - the agent walker's collision tests (M24)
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

G_END_DECLS

#endif /* LF_AGENT_PRIVATE_H */
