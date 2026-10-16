/*
 * lf-script-api-mainquest.c - lf.mainquest.*: endings and the story
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M7 contract; U7.1 owns it
 * and added pending() .. special_area()).  Thin wrappers over the
 * session's #LfMainQuest (quest/special/lf-main-quest.h):
 *
 *   ending() -> string           LfEnding nick ("none" before the end)
 *   completed() -> bool          an ending played to its end
 *   complete(ending) -> true     completes the game with an ending nick
 *                                (game-completed fires; certification
 *                                and mods)
 *   global(ending) -> int        the ending's global quest variable
 *   story(name) -> bool          a classic story quest (S0000...)
 *   protected(name) -> bool      a quest that never ends early
 *   play_video(n) -> int         queues ANIM<n>.VID as a quest video;
 *                                the cinematic's id, 0 when skipped
 *   pending() -> string          the ending waiting for its cinematic
 *                                ("none" when none waits)
 *   play_song(name) -> true      a quest's "play song" (song_d1); an
 *                                unknown song raises
 *   song() -> string|nil         the MIDI.BSA record a quest last played
 *   text() -> string|nil         the last "show text" lines ("\n")
 *   question() -> string|nil     the riddle waiting for an answer
 *   answers() -> string|nil      its accepted answers, one per line (M7
 *                                acceptance: the certification's Crux walk)
 *   answer(text) -> bool         answers it (true: right, the way opens)
 *   story_dungeon(map_id) -> bool  a main story dungeon (MAPS map id)
 *   special_area(block) -> bool  a special area block ("S0000161.RDB")
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's main quest (after an arity check), or an error */
static LfMainQuest *
require_main_quest(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfMainQuest *main_quest;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	main_quest = lf_session_get_main_quest(session);
	if (main_quest == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the session has no main quest", name);
	return main_quest;
}

/* an ending nick argument (not "none") */
static gboolean
require_ending(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	LfEnding      *out,
	GError       **error
){
	const gchar *nick;
	gint value;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ENDING, nick, &value) || value == (gint)LF_ENDING_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: unknown ending \"%s\"", name, nick);
		return FALSE;
	}
	*out = (LfEnding)value;
	return TRUE;
}

static gboolean
host_mainquest_ending(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.ending", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ENDING,
	                                        (gint)lf_main_quest_get_ending(main_quest)));
	return TRUE;
}

static gboolean
host_mainquest_completed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.completed", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_main_quest_is_completed(main_quest));
	return TRUE;
}

static gboolean
host_mainquest_complete(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;
	LfEnding ending;

	(void)scripting;
	main_quest = require_main_quest(user_data, "lf.mainquest.complete", n_args, 1, 1, error);
	if (main_quest == NULL || !require_ending("lf.mainquest.complete", args, 0, &ending, error))
		return FALSE;
	lf_main_quest_complete(main_quest, ending);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_mainquest_global(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEnding ending;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.mainquest.global", n_args, 1, 1, error) ||
	    !require_ending("lf.mainquest.global", args, 0, &ending, error))
		return FALSE;
	lf_script_return_int(return_value, lf_ending_get_global_var(ending));
	return TRUE;
}

static gboolean
host_mainquest_story(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *name;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.mainquest.story", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.mainquest.story", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_main_quest_is_story_quest(name));
	return TRUE;
}

static gboolean
host_mainquest_protected(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *name;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.mainquest.protected", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.mainquest.protected", args, 0, error);
	if (name == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_main_quest_is_protected_quest(name));
	return TRUE;
}

static gboolean
host_mainquest_play_video(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;
	gint64 number;

	(void)scripting;
	main_quest = require_main_quest(user_data, "lf.mainquest.play_video", n_args, 1, 1, error);
	if (main_quest == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &number) || number < 0 || number > 9999) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.mainquest.play_video: argument 1 must be a video number 0 .. 9999");
		return FALSE;
	}
	lf_script_return_int(return_value,
	                     (gint64)lf_main_quest_play_video(main_quest, (gint)number, NULL));
	return TRUE;
}

static gboolean
host_mainquest_pending(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.pending", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_ENDING,
	                                        (gint)lf_main_quest_get_pending_ending(main_quest)));
	return TRUE;
}

static gboolean
host_mainquest_play_song(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;
	const gchar *name;

	(void)scripting;
	main_quest = require_main_quest(user_data, "lf.mainquest.play_song", n_args, 1, 1, error);
	if (main_quest == NULL)
		return FALSE;
	name = lf_script_require_string("lf.mainquest.play_song", args, 0, error);
	if (name == NULL || !lf_main_quest_play_song(main_quest, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_mainquest_song(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.song", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	if (lf_main_quest_get_song(main_quest) != NULL)
		lf_script_return_string(return_value, lf_main_quest_get_song(main_quest));
	return TRUE;
}

/* lines joined with "\n"; nothing (nil) for NULL */
static void
return_lines(
	GValue              *return_value,
	const gchar * const *lines
){
	g_autofree gchar *joined = NULL;

	if (lines == NULL)
		return;
	joined = g_strjoinv("\n", (gchar **)lines);
	lf_script_return_string(return_value, joined);
}

static gboolean
host_mainquest_text(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.text", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	return_lines(return_value, lf_main_quest_get_text(main_quest));
	return TRUE;
}

static gboolean
host_mainquest_question(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.question", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	return_lines(return_value, lf_main_quest_get_question(main_quest));
	return TRUE;
}

/* lf.mainquest.answers() -> "a\nb\n..." or nil: the waiting riddle's answers */
static gboolean
host_mainquest_answers(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;

	(void)scripting;
	(void)args;
	main_quest = require_main_quest(user_data, "lf.mainquest.answers", n_args, 0, 0, error);
	if (main_quest == NULL)
		return FALSE;
	return_lines(return_value, lf_main_quest_get_answers(main_quest));
	return TRUE;
}

static gboolean
host_mainquest_answer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfMainQuest *main_quest;
	const gchar *text;

	(void)scripting;
	main_quest = require_main_quest(user_data, "lf.mainquest.answer", n_args, 1, 1, error);
	if (main_quest == NULL)
		return FALSE;
	text = lf_script_require_string("lf.mainquest.answer", args, 0, error);
	if (text == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_main_quest_answer(main_quest, text));
	return TRUE;
}

static gboolean
host_mainquest_story_dungeon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint64 map_id;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.mainquest.story_dungeon", n_args, 1, 1, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &map_id) || map_id < 0 || map_id > G_MAXUINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.mainquest.story_dungeon: argument 1 must be a map id");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_main_quest_is_story_dungeon((guint32)map_id));
	return TRUE;
}

static gboolean
host_mainquest_special_area(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *block;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.mainquest.special_area", n_args, 1, 1, error))
		return FALSE;
	block = lf_script_require_string("lf.mainquest.special_area", args, 0, error);
	if (block == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_main_quest_is_special_area(block));
	return TRUE;
}

const LfHostFunction lf_script_api_mainquest_functions[] = {
	{ "lf_mainquest_ending", host_mainquest_ending },
	{ "lf_mainquest_completed", host_mainquest_completed },
	{ "lf_mainquest_complete", host_mainquest_complete },
	{ "lf_mainquest_global", host_mainquest_global },
	{ "lf_mainquest_story", host_mainquest_story },
	{ "lf_mainquest_protected", host_mainquest_protected },
	{ "lf_mainquest_play_video", host_mainquest_play_video },
	{ "lf_mainquest_pending", host_mainquest_pending },
	{ "lf_mainquest_play_song", host_mainquest_play_song },
	{ "lf_mainquest_song", host_mainquest_song },
	{ "lf_mainquest_text", host_mainquest_text },
	{ "lf_mainquest_question", host_mainquest_question },
	{ "lf_mainquest_answers", host_mainquest_answers },
	{ "lf_mainquest_answer", host_mainquest_answer },
	{ "lf_mainquest_story_dungeon", host_mainquest_story_dungeon },
	{ "lf_mainquest_special_area", host_mainquest_special_area },
	{ NULL, NULL }
};
