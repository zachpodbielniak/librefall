/*
 * lf-quest-certify.h - the certification harness: drive and watch quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.2 (m7-certify) implements the stubs.  The
 * certification scripts (the Lua scripts of tests/certify, `make test-certify`) play
 * the opening, each guild's first quest, the main quest and every ending
 * headless on the user's data.  A full play-through by walking is out of
 * reach for a script, so the harness lets a script do what the player
 * would do at each step, through the game's own paths: go to a quest's
 * place (enter its dungeon, building or town at the quest marker), meet
 * a quest person (stand next to them and click), fight a quest foe to
 * death, take a quest item, and watch what the quests answer (messages,
 * tasks, globals, cinematics) with an #LfQuestRecorder.  Nothing here
 * sets a quest's task directly: lf.quest.set_task() stays the explicit
 * shortcut, so a certification that uses it says so.  See
 * docs/testing/certification.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_CERTIFY_H
#define LF_QUEST_CERTIFY_H

#include <glib-object.h>

#include "lf-types.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

#define LF_TYPE_QUEST_RECORDER (lf_quest_recorder_get_type())
G_DECLARE_FINAL_TYPE(LfQuestRecorder, lf_quest_recorder, LF, QUEST_RECORDER, GObject)

/**
 * LfQuestRecorder:
 *
 * Remembers what the quests did, from their hooks: %LF_HOOK_QUEST_STARTED,
 * %LF_HOOK_QUEST_ENDED, %LF_HOOK_QUEST_TASK_SET, %LF_HOOK_QUEST_MESSAGE,
 * %LF_HOOK_QUEST_VIDEO and %LF_HOOK_GAME_COMPLETED (broadcast handlers;
 * it never consumes).  Each event is one line of the log:
 * "started:QUEST:UID", "ended:QUEST:1|0", "task:QUEST:TASK:1|0",
 * "message:QUEST:ID", "video:QUEST:NAME", "completed:ENDING".  The
 * lf.test quest helpers keep one per script.
 */

/**
 * lf_quest_recorder_new:
 * @hooks: the bus to listen on
 *
 * Returns: (transfer full): a recorder, listening from now on
 */
LfQuestRecorder *
lf_quest_recorder_new(LfHookBus *hooks);

/**
 * lf_quest_recorder_has_message:
 * @self: an #LfQuestRecorder
 * @quest: (nullable): a quest name, %NULL for any
 * @message: a message id (QRC record, e.g. 1011)
 *
 * Returns: whether that quest showed @message since the last clear
 */
gboolean
lf_quest_recorder_has_message(
	LfQuestRecorder *self,
	const gchar     *quest,
	gint             message
);

/**
 * lf_quest_recorder_has_task:
 * @self: an #LfQuestRecorder
 * @quest: (nullable): a quest name, %NULL for any
 * @task: a task symbol ("S.05")
 *
 * Returns: whether that task was set since the last clear
 */
gboolean
lf_quest_recorder_has_task(
	LfQuestRecorder *self,
	const gchar     *quest,
	const gchar     *task
);

/**
 * lf_quest_recorder_has_ended:
 * @self: an #LfQuestRecorder
 * @quest: a quest name
 * @success: (out) (optional): whether it ended successfully
 *
 * Returns: whether a run of @quest ended since the last clear
 */
gboolean
lf_quest_recorder_has_ended(
	LfQuestRecorder *self,
	const gchar     *quest,
	gboolean        *success
);

/**
 * lf_quest_recorder_get_log:
 * @self: an #LfQuestRecorder
 *
 * Returns: (transfer full): every line since the last clear, joined by
 *   "\n" ("" when empty)
 */
gchar *
lf_quest_recorder_get_log(LfQuestRecorder *self);

/**
 * lf_quest_recorder_get_line_count:
 * @self: an #LfQuestRecorder
 *
 * Returns: lines recorded since the last clear
 */
guint
lf_quest_recorder_get_line_count(LfQuestRecorder *self);

/**
 * lf_quest_recorder_clear:
 * @self: an #LfQuestRecorder
 *
 * Forgets every line.
 */
void
lf_quest_recorder_clear(LfQuestRecorder *self);

/* --- acting for the player (U7.2) --- */

/**
 * lf_quest_certify_goto:
 * @session: the session
 * @uid: a quest run
 * @symbol: a Place resource of the run ("_dungeon_", "_inn_")
 * @error: return location for a #GError
 *
 * Takes the player to the place the run bound @symbol to, as fast
 * travel and a door would: the exterior of its town (travel's arrival
 * rule), then into its building or dungeon, at the quest marker the
 * place uses (or the dungeon's start marker).  Time passes as for fast
 * travel unless the place is in the current town.  (M7 contract stub:
 * U7.2 implements it.)
 *
 * Returns: %TRUE when the player stands there; %FALSE with
 *   %LF_ERROR_NOT_FOUND for an unknown run or symbol or a place that is
 *   not bound yet
 */
gboolean
lf_quest_certify_goto(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
);

/**
 * lf_quest_certify_meet:
 * @session: the session
 * @uid: a quest run
 * @symbol: a Person resource of the run
 * @error: return location for a #GError
 *
 * Goes to the person's place (lf_quest_certify_goto() of its site),
 * stands in front of them and clicks them in talk mode, as the player
 * does (%LF_HOOK_NPC_CLICKED, the quest's "clicked npc" conditions).
 * (M7 contract stub: U7.2 implements it.)
 *
 * Returns: %TRUE when the person was clicked
 */
gboolean
lf_quest_certify_meet(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
);

/**
 * lf_quest_certify_defeat:
 * @session: the session
 * @uid: a quest run
 * @symbol: a Foe resource of the run
 * @error: return location for a #GError
 *
 * Goes to the foe, and kills every spawned instance of it through the
 * damage path (lf_entity_damage() from the player: %LF_HOOK_DAMAGE,
 * %LF_HOOK_ENTITY_DIED, the quest's "killed foe" conditions).  (M7
 * contract stub: U7.2 implements it.)
 *
 * Returns: %TRUE when the foe is dead
 */
gboolean
lf_quest_certify_defeat(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
);

/**
 * lf_quest_certify_take:
 * @session: the session
 * @uid: a quest run
 * @symbol: an Item resource of the run
 * @error: return location for a #GError
 *
 * Takes the quest item where it lies (its container, its holder's
 * corpse or the person who gives it), as the loot window does.  (M7
 * contract stub: U7.2 implements it.)
 *
 * Returns: %TRUE when the player carries it
 */
gboolean
lf_quest_certify_take(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
);

/**
 * lf_quest_certify_describe:
 * @session: the session
 * @uid: a quest run
 *
 * A human-readable state of a run for a failing certification's log:
 * its tasks (set or not), its timers, its resources and where they are
 * bound.  (M7 contract stub: U7.2 implements it; the stub returns
 * %NULL.)
 *
 * Returns: (transfer full) (nullable): the description, %NULL for an
 *   unknown run
 */
gchar *
lf_quest_certify_describe(
	LfSession *session,
	guint64    uid
);

G_END_DECLS

#endif /* LF_QUEST_CERTIFY_H */
