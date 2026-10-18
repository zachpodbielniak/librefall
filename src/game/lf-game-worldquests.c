/*
 * lf-game-worldquests.c - the world quest board in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org): the "world-quests"
 * action opens and closes the board.  The quests' waypoint, map marks
 * and log rows come through the guidance (lf-game-m8.c draws the
 * beacon).
 */

#include "lf-game-private.h"

void
lf_game_input_world_quests(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed)
		return;
	/* the board's key also closes the board */
	if (lf_input_was_pressed(game->input, "world-quests") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_WORLD_QUESTS)))
		lf_ui_windows_handle_action(game->ui, "world-quests");
}
