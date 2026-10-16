/*
 * lf-script-api-test-input.c - lf.test.press_key(): keys through the input
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 (U7.4, m7-polish).  Windowed checks used to open windows with
 * lf.ui.open(), which skips the keyboard path the player uses: the
 * action bindings, the input-action hook, the game's routing (a window
 * with the focus, the pause key freeing the pointer).  press_key()
 * holds a physical key down in the game's LfInput (lf_input_inject_key())
 * so the next frames see it exactly as a key press:
 *
 *   press_key(name[, frames]) -> true   holds the key (lf_input_parse_key()
 *                                       names: "V", "M", "L", "I", "F5",
 *                                       "Escape") for @frames polls
 *                                       (default 1), then releases it
 *   keys_held() -> int                  injected keys still held
 *
 * Needs a windowed game (the input exists only with the window); the
 * hook bus sees the press as input-action like a real key.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the longest a script may hold a key, in polls (one a frame) */
#define PRESS_MAX_FRAMES (600)

gboolean
lf_script_test_press_key(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	const gchar *name;
	gint64 frames;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.press_key", n_args, 1, 2, error))
		return FALSE;
	name = lf_script_require_string("lf.test.press_key", args, 0, error);
	if (name == NULL)
		return FALSE;
	frames = 1;
	if (n_args > 1 && !lf_script_value_get_int64(&args[1], &frames)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.press_key: argument 2 (frames) must be a number");
		return FALSE;
	}
	if (frames < 1 || frames > PRESS_MAX_FRAMES) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.test.press_key: frames must be 1 .. %d", PRESS_MAX_FRAMES);
		return FALSE;
	}
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.test.press_key", error);
	if (game == NULL)
		return FALSE;
	if (!lf_input_inject_key(lf_game_get_input(game), name, (guint)frames)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.test.press_key: unknown key '%s'", name);
		return FALSE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

gboolean
lf_script_test_keys_held(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.test.keys_held", n_args, 0, 0, error))
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.test.keys_held", error);
	if (game == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_input_get_injected_count(lf_game_get_input(game)));
	return TRUE;
}
