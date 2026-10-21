/*
 * lf-quest-certify.h - the certification harness: drive and watch quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.2 (m7-certify) implements the actions.  The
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
 * travel and a door would: out of the building or dungeon the player is
 * in by its door, fast travel (lf_travel_plan() and lf_travel_execute():
 * on foot, reckless, camping, the trip's encounters off) to the exterior
 * of its town (travel's arrival rule), then in through the door of its
 * building or dungeon (lf_world_enter_building(), lf_world_enter_dungeon()).
 * The quest world then places what waits there
 * (lf_quest_session_world_update()) and the player stands next to what
 * the run put at the place (its item's container, a person, a foe: the
 * quest marker the place uses), else at the door's arrival point (the
 * dungeon's start marker).  Time passes as for fast travel unless the
 * place is in the current town; when the travel map refuses the trip
 * (enemies nearby, the gold) the player is carried there and the trip's
 * time passes all the same.  A place the player is at already stays as
 * it is.
 *
 * Returns: %TRUE when the player stands there; %FALSE with
 *   %LF_ERROR_NOT_FOUND for an unknown or finished run, an unknown symbol,
 *   a resource that is not a place or a place that is not bound yet,
 *   %LF_ERROR_NOT_ALLOWED while the player is dead, or the world's error
 *   when the door or the trip fails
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
 * Goes to the person's place (as lf_quest_certify_goto(): where the
 * quest put them with "place npc", else their binding: the questor's
 * hall, a home), stands in front of them and clicks them in talk mode
 * through the NPC manager, as the player does (lf_npc_manager_click():
 * %LF_HOOK_NPC_CLICKED, the quest's "clicked npc" conditions).  When the
 * quest's own person does not stand there, an individual of the
 * person's faction the place shows (a ruler at court) is clicked.
 *
 * Returns: %TRUE when the person was clicked; %FALSE with
 *   %LF_ERROR_NOT_FOUND for an unknown run or symbol, a resource that is
 *   not a person, a person not bound, or nobody standing there for them
 *   (a person the quest never placed: hidden while their hall is closed,
 *   or never placed by the quest world), %LF_ERROR_NOT_ALLOWED for a
 *   hidden or destroyed person or a dead player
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
 * Goes to the foe (the place the quest put it, when the player is not
 * there), and kills every living enemy the quest world spawned for it
 * through the damage path: the player walks up to each and strikes it
 * (lf_entity_damage() from the player, %LF_DAMAGE_SOURCE_MELEE, as many
 * blows as it takes: %LF_HOOK_DAMAGE, %LF_HOOK_ENTITY_DIED, the quest's
 * "killed foe" and "injured foe" conditions). When
 * combat.dramatic-deaths holds the body, that enemy's own update runs
 * until the corpse is made, the same update a frame would run. A body
 * whose knockback is spent but which never grounds is then committed.
 *
 * Returns: %TRUE when the foe is dead (also when its enemies all died
 *   already); %FALSE with %LF_ERROR_NOT_FOUND for an unknown run or
 *   symbol, a resource that is not a foe, or a foe with no enemy spawned
 *   and none killed, %LF_ERROR_FAILED when an enemy survives 64 blows (a
 *   damage hook), %LF_ERROR_NOT_ALLOWED while the player is dead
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
 * Takes the quest item where it lies, as the loot window does: the
 * place the quest put it (when the player is not there), then the
 * container holding it (its own container at an item marker, or a
 * corpse or pile holding it), walked up to, and the item taken
 * (lf_loot_system_take(): %LF_HOOK_ITEM_PICKED_UP,
 * %LF_HOOK_INVENTORY_CHANGED).  An item a person hands over is the
 * person's: lf_quest_certify_meet().
 *
 * Returns: %TRUE when the player carries it (at once when they did
 *   already; gold: when the purse grew); %FALSE with
 *   %LF_ERROR_NOT_FOUND for an unknown run or symbol, a resource that is
 *   not an item or an item lying nowhere the player can take it,
 *   %LF_ERROR_FAILED when the take was refused or the quest does not see
 *   the item carried, %LF_ERROR_NOT_ALLOWED while the player is dead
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
 * A human-readable state of a run for a failing certification's log
 * (and for scripts that decide what to do next): the first line is
 * "NAME (uid U) STATUS" (", succeeded" when it gave its reward), then
 * "tasks set: ..." and "tasks clear: ..." (task names, "-" for none),
 * "resources:" and one line per resource, two spaces in: "KIND SYMBOL
 * "NAME": STATE" with STATE, for places, the site ("dungeon Name at
 * X,Y (region R, location L, building B)", ", the player is here"),
 * for persons where they are ("placed at SITE", "questor at SITE",
 * "home SITE" or "home nowhere") and ", faction F", for items
 * "carried", "placed at SITE" or "not given", for foes "N killed" and
 * ", placed at SITE", for clocks "running" or "stopped" and the seconds
 * left; a resource with presentation flags ends with " [flags 0xF]"
 * (#LfQuestResourceFlags).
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
