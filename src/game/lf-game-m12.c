/*
 * lf-game-m12.c - the M12 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U12.5 (delves, docs/delves/delves.org): the delve-board key opens the
 * delve window where the board stands (and closes it).
 */

#include "lf-game-private.h"

void
lf_game_input_m12(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed)
		return;
	/* the board key also closes the delve window */
	if (lf_input_was_pressed(game->input, "delve-board") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_DELVES)))
		lf_ui_windows_handle_action(game->ui, "delve-board");
}
