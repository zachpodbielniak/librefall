/*
 * lf-main-quest.h - the main quest's special systems and the endings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.1 (m7-mainquest) implements the stubs.  The
 * main quest is the classic story chain S0000001 .. S0000999 run by the
 * quest machine from the user's QBN/QRC files.  What the quest files do
 * not say and Daggerfall Unity hard-codes lives here: the story quests
 * that a new game may not drop (QuestMachine.IsProtectedQuest), the
 * main story dungeons (DaggerfallDungeon.IsMainStoryDungeon), the
 * Mantellan Crux's site (Place.cs p1 50000), the Daggerfall treasure
 * room (PlayerEnterExit special area), the quest media ("play video",
 * "play song"), the Totem and the Mantella (classic item group 25,
 * Totem 280, Mantella 282 in DFU's enum numbering), and the endings: the
 * final quest sets one global variable per ending and plays its ending
 * cinematic; when that cinematic finishes the game is completed
 * (%LF_HOOK_GAME_COMPLETED) and `quests.after-ending` decides what
 * follows.  See docs/quests/main-quest.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAIN_QUEST_H
#define LF_MAIN_QUEST_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_MAIN_QUEST_SAVE_SECTION:
 *
 * The session save section of the main quest's state.
 */
#define LF_MAIN_QUEST_SAVE_SECTION "mainquest"

/**
 * LF_MAIN_QUEST_STATE_VERSION:
 *
 * The "version" of the main quest's save state.
 */
#define LF_MAIN_QUEST_STATE_VERSION (1)

/**
 * LF_MAIN_QUEST_PREFIX:
 *
 * Names of the classic story quests start with this (Daggerfall Unity
 * keeps them over a "clear quests" with keepStoryQuests).
 */
#define LF_MAIN_QUEST_PREFIX "S0000"

/**
 * LF_MAIN_QUEST_ITEM_TOTEM:
 *
 * The Totem of Tiber Septim's classic item number in the quest item
 * group (Daggerfall Unity ItemEnums.QuestItems.Totem).
 */
#define LF_MAIN_QUEST_ITEM_TOTEM (280)

/**
 * LF_MAIN_QUEST_ITEM_MANTELLA:
 *
 * The Mantella's classic item number (ItemEnums.QuestItems.Mantella).
 */
#define LF_MAIN_QUEST_ITEM_MANTELLA (282)

/**
 * LF_MAIN_QUEST_MANTELLAN_CRUX_SITE:
 *
 * The place id ("p1") quests use for the Mantellan Crux, which the game
 * data does not resolve (Place.cs hard-codes it).
 */
#define LF_MAIN_QUEST_MANTELLAN_CRUX_SITE (50000)

#define LF_TYPE_MAIN_QUEST (lf_main_quest_get_type())
G_DECLARE_FINAL_TYPE(LfMainQuest, lf_main_quest, LF, MAIN_QUEST, GObject)

/**
 * LfMainQuest:
 *
 * The session's main quest companion (the session owns one; GPU-free,
 * single-threaded).  It does not run quests: the quest machine does.
 * It listens to the quest machine and the session (quest ends, task and
 * global changes, the cinematics), carries the endings and the
 * completion state, and answers the questions other subsystems ask about
 * the story (protected quests, story dungeons, special sites).
 *
 * Signals:
 *
 * - #LfMainQuest::completed (#LfEnding): the game was completed, after
 *   %LF_HOOK_GAME_COMPLETED; the presentation follows
 *   `quests.after-ending`.
 */

/**
 * lf_main_quest_new:
 * @session: the session (weak; it owns the main quest)
 *
 * Connects to the session's quest machine and cinematics when they
 * exist.  (U7.1 adds its listeners; the contract's object keeps the
 * ending and the completion only.)
 *
 * Returns: (transfer full): the main quest companion of @session
 */
LfMainQuest *
lf_main_quest_new(LfSession *session);

/**
 * lf_main_quest_detach:
 * @self: an #LfMainQuest
 *
 * Disconnects every listener (the session calls it before it drops the
 * quest machine).
 */
void
lf_main_quest_detach(LfMainQuest *self);

/**
 * lf_main_quest_update:
 * @self: an #LfMainQuest
 * @delta: seconds of the tick
 *
 * The session's tick, after the quest machine and the quest world:
 * notices an ending global set by the final quest and waits for its
 * cinematic, and runs the story's hard-coded behaviours.  (U7.1; the
 * contract's stub does nothing.)
 */
void
lf_main_quest_update(
	LfMainQuest *self,
	gdouble      delta
);

/**
 * lf_main_quest_reset:
 * @self: an #LfMainQuest
 *
 * A new game: no ending, not completed.
 */
void
lf_main_quest_reset(LfMainQuest *self);

/**
 * lf_main_quest_get_ending:
 * @self: an #LfMainQuest
 *
 * Returns: the ending the game was completed with, %LF_ENDING_NONE
 *   before
 */
LfEnding
lf_main_quest_get_ending(LfMainQuest *self);

/**
 * lf_main_quest_is_completed:
 * @self: an #LfMainQuest
 *
 * Returns: whether an ending played to its end
 */
gboolean
lf_main_quest_is_completed(LfMainQuest *self);

/**
 * lf_main_quest_complete:
 * @self: an #LfMainQuest
 * @ending: the ending (not %LF_ENDING_NONE)
 *
 * Marks the game completed: emits %LF_HOOK_GAME_COMPLETED (fields
 * `ending` (#LfEnding nick), `global` (int, the ending's global
 * variable), `after` (#LfAfterEnding nick of `quests.after-ending`)),
 * then #LfMainQuest::completed.  A second completion (another ending
 * after continuing) replaces the ending and fires again.  U7.1 calls it
 * when the ending cinematic finishes; scripts call it through
 * lf.mainquest.complete().
 */
void
lf_main_quest_complete(
	LfMainQuest *self,
	LfEnding     ending
);

/**
 * lf_main_quest_play_video:
 * @self: an #LfMainQuest
 * @number: the quest's video number ("play video 5")
 * @quest: (nullable): the quest that asked
 *
 * A quest's "play video": queues ANIM@number.VID on the session's
 * cinematics (not skippable).  The quest world routes
 * %LF_QUEST_MEDIA_VIDEO here.  U7.1 adds the ending detection (an ending
 * video of the final quest is %LF_CINEMATIC_REASON_ENDING).
 *
 * Returns: the cinematic request id, 0 when none was queued
 */
guint
lf_main_quest_play_video(
	LfMainQuest *self,
	gint         number,
	const gchar *quest
);

/**
 * lf_main_quest_play_song:
 * @self: an #LfMainQuest
 * @name: the quest's song name ("play song NAME", Daggerfall Unity
 *   Questing/Actions/PlaySong.cs)
 * @error: return location for a #GError
 *
 * Plays a song the quest names until the song manager picks the next
 * one (the music follows #LfMusic).  (U7.1; the contract's stub fails
 * with %LF_ERROR_NOT_IMPLEMENTED.)
 *
 * Returns: %TRUE when the song plays; %FALSE with %LF_ERROR_NOT_FOUND
 *   for an unknown name
 */
gboolean
lf_main_quest_play_song(
	LfMainQuest  *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_main_quest_save_state:
 * @self: an #LfMainQuest
 *
 * Returns: (transfer full): the state as a{sv}: "version",
 *   "ending" (int32), "completed" (boolean); U7.1 may add keys
 */
GVariant *
lf_main_quest_save_state(LfMainQuest *self);

/**
 * lf_main_quest_restore_state:
 * @self: an #LfMainQuest
 * @state: a state of lf_main_quest_save_state()
 * @error: return location for a #GError
 *
 * Returns: %FALSE with %LF_ERROR_INVALID_DATA for a malformed state (nothing
 *   changes)
 */
gboolean
lf_main_quest_restore_state(
	LfMainQuest  *self,
	GVariant     *state,
	GError      **error
);

/* --- the story's facts (no session needed) --- */

/**
 * lf_main_quest_is_story_quest:
 * @name: a quest name
 *
 * Returns: %TRUE for the classic story quests (%LF_MAIN_QUEST_PREFIX)
 */
gboolean
lf_main_quest_is_story_quest(const gchar *name);

/**
 * lf_main_quest_is_protected_quest:
 * @name: a quest name
 *
 * Returns: %TRUE for the quests that never end early (Daggerfall Unity
 *   QuestMachine.IsProtectedQuest: S0000999, S0000977, _BRISIEN;
 *   case-insensitive)
 */
gboolean
lf_main_quest_is_protected_quest(const gchar *name);

/**
 * lf_main_quest_is_story_dungeon:
 * @location_id: a location's MAPS location id
 *
 * The dungeons of the main story (Daggerfall Unity
 * DaggerfallDungeon.IsMainStoryDungeon; data/tables/main-quest.yaml):
 * they keep their own textures and never get a random dungeon's
 * (U7.1).  The contract's stub returns %FALSE.
 *
 * Returns: whether @location_id is a story dungeon
 */
gboolean
lf_main_quest_is_story_dungeon(guint32 location_id);

/**
 * lf_main_quest_is_special_area:
 * @block_name: an RDB block name ("S0000161.RDB")
 *
 * The dungeon blocks Daggerfall Unity treats as a special area
 * (PlayerEnterExit: the Daggerfall treasure room), where the player may
 * not rest or travel (U7.1).  The contract's stub returns %FALSE.
 *
 * Returns: whether the block is a special area
 */
gboolean
lf_main_quest_is_special_area(const gchar *block_name);

/**
 * lf_ending_get_global_var:
 * @ending: an ending
 *
 * Returns: the global quest variable the final quest sets for @ending
 *   (Daggerfall Unity Quests-GlobalVars.txt), -1 for %LF_ENDING_NONE
 */
gint
lf_ending_get_global_var(LfEnding ending);

/**
 * lf_ending_from_global_var:
 * @global_var: a global quest variable (0 .. 63)
 *
 * Returns: the ending @global_var marks, %LF_ENDING_NONE for others
 */
LfEnding
lf_ending_from_global_var(gint global_var);

G_END_DECLS

#endif /* LF_MAIN_QUEST_H */
