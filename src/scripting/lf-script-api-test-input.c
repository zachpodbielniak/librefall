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
 *   controller(family) -> string        (M21, U21.1) stands a made-up pad of
 *                                       @family ("dualsense", "xbox-series",
 *                                       "steam-deck", ...; "none" takes it
 *                                       away) in for the game's controller
 *                                       watch and returns the family nick it
 *                                       reports from the next frame on; pad
 *                                       buttons are press_key() names ("PadA",
 *                                       "PadLB+PadA" is not one: hold PadLB
 *                                       and PadA together)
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

/*
 * lf.test.controller(family): a made-up pad for the game's LfController
 * (window scripts show the prompts and glyphs of each family without
 * hardware).  "none" disconnects it; an unknown nick raises.
 */
gboolean
lf_script_test_controller(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfGame *game;
	LfController *controller;
	LfControllerFamily family;
	const gchar *nick;

	(void)scripting;
	if (!lf_script_check_arity("lf.test.controller", n_args, 1, 1, error))
		return FALSE;
	nick = lf_script_require_string("lf.test.controller", args, 0, error);
	if (nick == NULL)
		return FALSE;
	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), "lf.test.controller", error);
	if (game == NULL)
		return FALSE;
	controller = lf_game_get_controller(game);
	if (g_strcmp0(nick, "none") == 0) {
		lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_UNKNOWN, FALSE);
		lf_script_return_string(return_value, "none");
		return TRUE;
	}
	if (!lf_controller_family_from_nick(nick, &family) || family == LF_CONTROLLER_FAMILY_UNKNOWN) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.test.controller: unknown family '%s'", nick);
		return FALSE;
	}
	lf_controller_set_test_pad(controller, family, TRUE);
	lf_script_return_string(return_value, lf_controller_family_get_nick(family));
	return TRUE;
}
