/*
 * lf-script-api-mainquest.c - lf.mainquest.*: endings and the story
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M7 contract; U7.1 owns it
 * afterwards).  Thin wrappers over the session's #LfMainQuest
 * (quest/special/lf-main-quest.h):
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

const LfHostFunction lf_script_api_mainquest_functions[] = {
	{ "lf_mainquest_ending", host_mainquest_ending },
	{ "lf_mainquest_completed", host_mainquest_completed },
	{ "lf_mainquest_complete", host_mainquest_complete },
	{ "lf_mainquest_global", host_mainquest_global },
	{ "lf_mainquest_story", host_mainquest_story },
	{ "lf_mainquest_protected", host_mainquest_protected },
	{ "lf_mainquest_play_video", host_mainquest_play_video },
	{ NULL, NULL }
};
