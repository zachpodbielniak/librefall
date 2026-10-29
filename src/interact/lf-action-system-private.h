/*
 * lf-action-system-private.h - action objects put at rest for a plan
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed, not scanned.  M24: the agent's mechanism planner
 * (src/agent/lf-agent-mechanisms.c) asks what the dungeon would look
 * like with some of its movers at the other end of their moves: it puts
 * them there at rest (pose and collision, no hook, no message, no
 * activation counted), bakes a navigation mesh, and puts them back.
 * See docs/mods/agent.org ("The mechanism planner").
 */

#ifndef LF_ACTION_SYSTEM_PRIVATE_H
#define LF_ACTION_SYSTEM_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * lf_action_system_get_rest:
 * Where @object's own action move rests: 0 at its start pose, 1 at its
 * end pose, -1 while it moves.
 */
gint
lf_action_system_get_rest(
	LfActionSystem *self,
	LfSceneObject  *object
);

/*
 * lf_action_system_set_rest:
 * Puts @object's action move at rest at its end pose (@end) or its
 * start pose, with its collision; nothing is emitted or counted.  An
 * object put back at its start pose that the system had not touched
 * before (@forget) loses the entry the call made.
 */
void
lf_action_system_set_rest(
	LfActionSystem *self,
	LfSceneObject  *object,
	gboolean        end,
	gboolean        forget
);

/*
 * lf_action_system_has_entry:
 * Whether the system has touched @object (it has a state of its own).
 */
gboolean
lf_action_system_has_entry(
	LfActionSystem *self,
	LfSceneObject  *object
);

G_END_DECLS

#endif /* LF_ACTION_SYSTEM_PRIVATE_H */
