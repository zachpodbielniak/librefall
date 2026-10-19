/*
 * lf-game-transmog.c - the appearance collection's and transmogrifier's keys
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.2 (docs/items/transmog.org).  The "collections" and
 * "transmog" actions are unbound by default (every free key is taken and
 * the binding catalogue has no chords); the key binding window lists
 * them.  Each key also closes its window.
 */

#include "lf-game-private.h"

void
lf_game_input_transmog(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed)
		return;
	if (lf_input_was_pressed(game->input, "collections") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_COLLECTIONS)))
		lf_ui_windows_handle_action(game->ui, "collections");
	if (lf_input_was_pressed(game->input, "transmog") &&
	    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_TRANSMOG)))
		lf_ui_windows_handle_action(game->ui, "transmog");
}
