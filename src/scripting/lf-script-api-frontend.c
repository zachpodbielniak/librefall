/*
 * lf-script-api-frontend.c - lf.frontend.*: the windowed front end
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M4, U4.7), bound as the nested
 * table lf.frontend and as the flat names lf_frontend_*.  Everything acts
 * on the LfFrontEnd of the running LfGame (lf_game_get_front_end()):
 *
 *   stage() -> "intro" | "title" | "chargen" | "game"
 *   new_game() -> true            the title menu's New Game
 *   load(slot) -> true            the title menu's Load
 *   title() -> true               back to the title (not once the game runs)
 *   skip_video() -> bool          ends the intro (the title follows);
 *                                 true when the intro was playing
 *
 * A run without a front end (headless --no-window, --load, a viewer)
 * raises a script error from every function, so scripts can pcall()
 * them to find out.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the game's front end, or LF_ERROR_UNSUPPORTED without one */
static LfFrontEnd *
require_front_end(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfFrontEnd *front_end;
	LfGame *game;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	if (game == NULL)
		return NULL;
	front_end = lf_game_get_front_end(game);
	if (front_end == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: this run has no front end (headless, --load or a viewer)", name);
	return front_end;
}

/* lf.frontend.stage() -> nick */
static gboolean
host_frontend_stage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.stage", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.stage", error);
	if (front_end == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_FRONT_END_STAGE,
	                                        (gint)lf_front_end_get_stage(front_end)));
	return TRUE;
}

/* lf.frontend.new_game() -> true */
static gboolean
host_frontend_new_game(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.new_game", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.new_game", error);
	if (front_end == NULL || !lf_front_end_new_game(front_end, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.load(slot) -> true */
static gboolean
host_frontend_load(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;
	const gchar *slot;

	(void)scripting;
	if (!lf_script_check_arity("lf.frontend.load", n_args, 1, 1, error))
		return FALSE;
	slot = lf_script_require_string("lf.frontend.load", args, 0, error);
	if (slot == NULL)
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.load", error);
	if (front_end == NULL || !lf_front_end_load_game(front_end, slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.title() -> true; an error once the game runs */
static gboolean
host_frontend_title(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.title", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.title", error);
	if (front_end == NULL)
		return FALSE;
	if (lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_GAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "lf.frontend.title: the game runs already");
		return FALSE;
	}
	if (lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_INTRO)
		lf_front_end_intro_finished(front_end);
	else
		lf_front_end_return_to_title(front_end);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.frontend.skip_video() -> true when the intro was playing */
static gboolean
host_frontend_skip_video(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfFrontEnd *front_end;
	gboolean playing;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.frontend.skip_video", n_args, 0, 0, error))
		return FALSE;
	front_end = require_front_end(user_data, "lf.frontend.skip_video", error);
	if (front_end == NULL)
		return FALSE;
	playing = lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_INTRO;
	lf_front_end_intro_finished(front_end);
	lf_script_return_boolean(return_value, playing);
	return TRUE;
}

const LfHostFunction lf_script_api_frontend_functions[] = {
	{ "lf_frontend_stage", host_frontend_stage },
	{ "lf_frontend_new_game", host_frontend_new_game },
	{ "lf_frontend_load", host_frontend_load },
	{ "lf_frontend_title", host_frontend_title },
	{ "lf_frontend_skip_video", host_frontend_skip_video },
	{ NULL, NULL }
};
