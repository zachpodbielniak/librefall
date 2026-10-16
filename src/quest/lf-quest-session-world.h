/*
 * lf-quest-session-world.h - the quest world on an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_SESSION_WORLD_H
#define LF_QUEST_SESSION_WORLD_H

#include <glib-object.h>
#include "lf-types.h"
#include "quest/lf-quest-world.h"
#include "quest/lf-quest-machine.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_SESSION_WORLD (lf_quest_session_world_get_type())

G_DECLARE_FINAL_TYPE(LfQuestSessionWorld, lf_quest_session_world, LF, QUEST_SESSION_WORLD, GObject)

/**
 * LfQuestSessionWorld:
 *
 * #LfQuestWorld implemented with what an #LfSession has today: world
 * time and season (#LfWorldTime), the player's level, skills,
 * attributes and gold, quest items made from FALL.EXE templates in the
 * player's inventory, foes spawned through the #LfEntityManager next to
 * the player (their deaths and injuries come back through the hook bus
 * as kills and injuries), the player's spell casts (the M5 spell-cast
 * and effect-started hooks), foes placed at a site spawned when the
 * player is there, and the HUD message line.
 *
 * What needs later milestones is not faked: places are not bound to
 * sites (towns, M6/M8), persons keep their symbol names (NPCs, M6),
 * reputation lives in a small per-world table until factions exist
 * (M6).  Message boxes, prompts and the requests no subsystem handles
 * yet (talk, faces, map reveals, media, player effects) are emitted as
 * signals for the presentation and scripts; see
 * docs/quests/world.org for the list.
 *
 * The world holds the session weakly (the session owns the machine,
 * which owns the world).
 */

/**
 * LfQuestSessionWorld::show-message:
 * @world: the world
 * @uid: the quest run
 * @kind: the #LfQuestMessageKind
 * @message: the message id
 * @lines: (array zero-terminated=1): the expanded text
 *
 * A quest message for the presentation (message box, notebook, rumour).
 */

/**
 * LfQuestSessionWorld::show-prompt:
 * @world: the world
 * @uid: the quest run
 * @prompt: the id to answer with lf_quest_machine_answer_prompt()
 * @message: the question's message id
 * @lines: (array zero-terminated=1): the expanded question
 *
 * A question for the player.
 */

/**
 * LfQuestSessionWorld::request:
 * @world: the world
 * @uid: the quest run, 0 when the request is not tied to one
 * @request: what is asked: "talk:<kind>", "face:add", "face:drop",
 *   "reveal", "teleport", "media:<kind>", "effect:<effect>",
 *   "foe:<command>"
 * @value: the request's number (a resource index, an id), -1
 * @text: (nullable): the request's text
 *
 * A request no simulation subsystem handles yet.
 */

/**
 * lf_quest_session_world_new:
 * @session: the session
 *
 * Returns: (transfer full): the world
 */
LfQuestSessionWorld *
lf_quest_session_world_new(LfSession *session);

/**
 * lf_quest_session_world_get_session:
 * @self: an #LfQuestSessionWorld
 *
 * Returns: (transfer none) (nullable): the session, %NULL once it is
 *   gone
 */
LfSession *
lf_quest_session_world_get_session(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_attach:
 * @self: an #LfQuestSessionWorld
 * @machine: (nullable): the machine to report kills and injuries to
 *
 * Connects to the session's hook bus and reports to @machine the kills
 * (entity-died) and injuries (damage) of the foes this world spawned
 * and the player's spell casts (spell-cast: the standard spell id;
 * effect-started: the effect key); %NULL detaches.
 * The machine is held weakly.
 */
void
lf_quest_session_world_attach(
	LfQuestSessionWorld *self,
	LfQuestMachine      *machine
);

/**
 * lf_quest_session_world_update:
 * @self: an #LfQuestSessionWorld
 *
 * Spawns the foes placed at the site the player is at.  The session
 * calls it once per simulation step (requested wiring).
 *
 * Returns: the number of enemies spawned
 */
guint
lf_quest_session_world_update(LfQuestSessionWorld *self);

/**
 * lf_quest_session_world_find_foe:
 * @self: an #LfQuestSessionWorld
 * @load_id: an entity load id
 * @uid: (out) (optional): the quest run
 * @foe: (out) (optional): the foe resource
 *
 * Returns: %TRUE when @load_id is an enemy this world spawned for a
 *   quest foe
 */
gboolean
lf_quest_session_world_find_foe(
	LfQuestSessionWorld *self,
	guint64              load_id,
	guint64             *uid,
	guint               *foe
);

G_END_DECLS

#endif /* LF_QUEST_SESSION_WORLD_H */
