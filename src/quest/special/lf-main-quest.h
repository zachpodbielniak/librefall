/*
 * lf-main-quest.h - the main quest's special systems and the endings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0); U7.1 (m7-mainquest) implemented the rest.  The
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
 * follows.  The RDB "show text" actions of the story's people (the
 * castle gate guard, the Benefactor, Sheogorath) show TEXT.RSC records
 * and ask the riddles whose answers open the way
 * (DaggerfallAction.ShowText / ShowTextWithInput).  See
 * docs/quests/main-quest.org.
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

/**
 * LF_MAIN_QUEST_TEXT_SHOW_BASE:
 *
 * TEXT.RSC record of a "show text" action (RDB action 0x0B) is this
 * plus the action's index (DaggerfallAction TYPE_11_TEXT_INDEX).
 */
#define LF_MAIN_QUEST_TEXT_SHOW_BASE (8600)

/**
 * LF_MAIN_QUEST_TEXT_QUESTION_BASE:
 *
 * TEXT.RSC record of a "show text with input" action (RDB action 0x0C,
 * a riddle) is this plus the action's index (TYPE_12_TEXT_INDEX).
 */
#define LF_MAIN_QUEST_TEXT_QUESTION_BASE (5400)

/**
 * LF_MAIN_QUEST_TEXT_ANSWER_OFFSET:
 *
 * The record holding a riddle's accepted answers (a quoted, comma
 * separated list) follows its question by this many ids.
 */
#define LF_MAIN_QUEST_TEXT_ANSWER_OFFSET (256)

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
 * - #LfMainQuest::text-shown (#GStrv lines, gboolean question): an RDB
 *   "show text" action showed a TEXT.RSC record; @question is %TRUE for
 *   a riddle that waits for lf_main_quest_answer().  The windows show
 *   the lines in a message box.
 */

/**
 * lf_main_quest_new:
 * @session: the session (weak; it owns the main quest)
 *
 * Connects to the session's hooks: %LF_HOOK_ACTION_TRIGGERED (the
 * "show text" actions).  The quest machine and the cinematics are read
 * from the session when needed.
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
 * The session's tick, after the quest machine, the quest world and the
 * cinematics.  The ending detection: an ending's global variable
 * (lf_ending_get_global_var()) that was not set before marks the ending
 * pending; the cinematic the final quest plays for it (in the same quest
 * tick, see lf_main_quest_play_video()) is its ending cinematic.  When
 * that cinematic is no longer queued (played, skipped, or forgotten by a
 * load) and no other cinematic waits (the final quest may queue more
 * behind it), the game is completed (lf_main_quest_complete()).  A pending
 * ending without a cinematic completes after
 * %LF_MAIN_QUEST_ENDING_GRACE seconds (a script set the global and no
 * quest answered with a video).
 */
void
lf_main_quest_update(
	LfMainQuest *self,
	gdouble      delta
);

/**
 * LF_MAIN_QUEST_ENDING_GRACE:
 *
 * Seconds a pending ending waits for its cinematic (a few quest ticks).
 */
#define LF_MAIN_QUEST_ENDING_GRACE (0.5)

/**
 * lf_main_quest_get_pending_ending:
 * @self: an #LfMainQuest
 *
 * Returns: the ending whose global was set and whose cinematic has not
 *   finished yet, %LF_ENDING_NONE when none waits
 */
LfEnding
lf_main_quest_get_pending_ending(LfMainQuest *self);

/**
 * lf_main_quest_reset:
 * @self: an #LfMainQuest
 *
 * A new game: no ending, not completed, no ending pending, no riddle,
 * no quest song.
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
 * %LF_QUEST_MEDIA_VIDEO here.  A video played while an ending's global
 * variable has just been set (by the task running this action, or
 * earlier by a script) is that ending's cinematic: it is queued with
 * %LF_CINEMATIC_REASON_ENDING and the quest that sets the global as
 * its quest (when @quest is %NULL).  Other videos are
 * %LF_CINEMATIC_REASON_QUEST.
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
 * one: the name (Daggerfall Unity's SongFiles member, "song_d1") is
 * turned into its MIDI.BSA record (lf_main_quest_song_to_file(),
 * "D1.HMI"), which must exist in the user's MIDI.BSA; then
 * %LF_HOOK_MUSIC_CHANGED (fields as #LfMusic emits them, plus `quest`
 * TRUE) and #LfMusic::song-changed are emitted, so the music player
 * switches to it.  #LfMusic keeps its own choice and picks the next
 * song when its context changes or the song ends (DFU's
 * DaggerfallSongPlayer.Play likewise only replaces the playing song).
 *
 * Returns: %TRUE when the song plays; %FALSE with %LF_ERROR_NOT_FOUND
 *   for an unknown name or without MIDI.BSA
 */
gboolean
lf_main_quest_play_song(
	LfMainQuest  *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_main_quest_get_song:
 * @self: an #LfMainQuest
 *
 * Returns: (transfer none) (nullable): the MIDI.BSA record of the last
 *   song a quest played ("D1.HMI"), %NULL before
 */
const gchar *
lf_main_quest_get_song(LfMainQuest *self);

/**
 * lf_main_quest_song_to_file:
 * @name: a quest song name ("song_d1", case-insensitive)
 *
 * Daggerfall Unity's SongFiles naming: the member name without its
 * "song_" prefix, upper-cased, with ".HMI" (MIDI.BSA's record names).
 *
 * Returns: (transfer full) (nullable): the record name, %NULL when
 *   @name is not of that form
 */
gchar *
lf_main_quest_song_to_file(const gchar *name);

/* --- the "show text" actions --- */

/**
 * lf_main_quest_show_text:
 * @self: an #LfMainQuest
 * @index: the action's text index (#LfSceneObjectAction sound index)
 * @question: %TRUE for "show text with input" (a riddle)
 * @object_load_id: the action object (its chain goes on after a right
 *   answer), 0 for none
 * @error: return location for a #GError
 *
 * DaggerfallAction.ShowText: TEXT.RSC record
 * %LF_MAIN_QUEST_TEXT_SHOW_BASE + @index; ShowTextWithInput: record
 * %LF_MAIN_QUEST_TEXT_QUESTION_BASE + @index, and the answers of record
 * question + %LF_MAIN_QUEST_TEXT_ANSWER_OFFSET become the pending
 * question (replacing an older one).  The lines are expanded with the
 * session's macros ("%pcn") and emitted as #LfMainQuest::text-shown.
 * The main quest calls it for every %LF_HOOK_ACTION_TRIGGERED of those
 * kinds.
 *
 * Returns: %TRUE when the text was shown; %FALSE with
 *   %LF_ERROR_NOT_FOUND when TEXT.RSC lacks the record
 */
gboolean
lf_main_quest_show_text(
	LfMainQuest  *self,
	guint         index,
	gboolean      question,
	guint64       object_load_id,
	GError      **error
);

/**
 * lf_main_quest_get_question:
 * @self: an #LfMainQuest
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   lines of the riddle waiting for an answer, %NULL when none waits
 */
const gchar * const *
lf_main_quest_get_question(LfMainQuest *self);

/**
 * lf_main_quest_get_answers:
 * @self: an #LfMainQuest
 *
 * The answers the waiting riddle accepts, as the user's TEXT.RSC lists
 * them (record 5400 + index + 256).  The certification's walk through
 * the Mantellan Crux answers as a player who knows the riddles
 * (lf.mainquest.answers(), M7 acceptance).
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   accepted answers, %NULL when no riddle waits
 */
const gchar * const *
lf_main_quest_get_answers(LfMainQuest *self);

/**
 * lf_main_quest_get_text:
 * @self: an #LfMainQuest
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   lines of the last text an action showed, %NULL before
 */
const gchar * const *
lf_main_quest_get_text(LfMainQuest *self);

/**
 * lf_main_quest_answer:
 * @self: an #LfMainQuest
 * @answer: what the player typed
 *
 * DaggerfallAction.UserInputHandler: an answer equal (ignoring case and
 * surrounding spaces) to one of the accepted answers triggers the next
 * object of the riddle's action chain (lf_action_system_trigger()) and
 * clears the question; a wrong answer clears it too (the box closes, as
 * in Daggerfall Unity; asking again means activating the person again).
 *
 * Returns: %TRUE for a right answer
 */
gboolean
lf_main_quest_answer(
	LfMainQuest *self,
	const gchar *answer
);

/**
 * lf_main_quest_save_state:
 * @self: an #LfMainQuest
 *
 * Returns: (transfer full): the state as a{sv}: "version",
 *   "ending" (int32), "completed" (boolean), "seen" (uint32: the bits
 *   1 << ending of the endings whose global was already noticed),
 *   "pending" (int32: the pending ending), "song" (string, may be empty)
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
 * lf_main_quest_get_court:
 * @faction_id: a FACTION.TXT individual (a ruler, Nulfaga, the King of
 *   Worms)
 * @out_map_x: (out) (optional): the world map pixel X of the location
 *   whose dungeon the individual stands in
 * @out_map_y: (out) (optional): its map pixel Y
 *
 * Where a story individual holds court (`courts` of
 * data/tables/main-quest.yaml): Queen Aubk-i in Castle Daggerfall, the
 * dungeon of the city of Daggerfall, and so on.  The quest guidance
 * points the main quest's "when NPC is available" conditions there.
 *
 * Returns: %TRUE when the table knows @faction_id
 */
gboolean
lf_main_quest_get_court(
	gint  faction_id,
	gint *out_map_x,
	gint *out_map_y
);

/**
 * lf_main_quest_is_story_dungeon:
 * @location_id: a location's MAPS location id
 *
 * The dungeons of the main story (Daggerfall Unity
 * DaggerfallDungeon.IsMainStoryDungeon; `story-dungeons` of
 * data/tables/main-quest.yaml): they keep their classic textures and are
 * never made smaller.  @location_id is the location's MAPS.BSA map id
 * (#LfLocationSummary map_id, DFU's DFLocation.MapTableData.MapId; 1001
 * is the Mantellan Crux).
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
 * (PlayerEnterExit.SpecialAreaCheck: the Daggerfall treasure room,
 * `special-areas` of data/tables/main-quest.yaml); DFU lights them with
 * its special area ambient light.  Case-insensitive.
 *
 * Returns: whether the block is a special area
 */
gboolean
lf_main_quest_is_special_area(const gchar *block_name);

/**
 * lf_main_quest_resolve_place:
 * @p1: a fixed (permanent) place's p1
 * @p2: its p2
 *
 * The classic S0000016 codes the Mantellan Crux as p1 0xc352 (Castle
 * Llugwych's id) with p2 0xfa01 (Template's "Mantellan_Crux" entry;
 * its teleport names the Crux itself); Daggerfall Unity's quest text
 * uses %LF_MAIN_QUEST_MANTELLAN_CRUX_SITE.  The pair comes from the
 * `mantellan-crux` entry of data/tables/main-quest.yaml.
 *
 * Returns: the place id to bind: %LF_MAIN_QUEST_MANTELLAN_CRUX_SITE for
 *   that coding, @p1 otherwise
 */
gint
lf_main_quest_resolve_place(
	gint p1,
	gint p2
);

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
