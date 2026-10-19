/*
 * lf-game-captain.c - Captain's Sea in the game window: the shapes, the
 * contract's line on the HUD, the ship-cabin key
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org).  The shapes are
 * lf_captain_draw()'s; the HUD line is lf_captain_describe_objective()'s,
 * under the helm's line; the unbound ship-cabin action goes to
 * lf_ui_captain_handle_action().
 */

#include "lf-game-private.h"

#include <libregnum.h>

void
lf_game_draw_world_captain(
	LfGame       *game,
	const gfloat *eye
){
	LfCaptain *captain;

	if (game->session == NULL)
		return;
	captain = lf_captain_get_for_session(game->session);
	if (captain != NULL)
		lf_captain_draw(captain, lf_session_get_assets(game->session), eye, lf_session_get_time(game->session));
}

void
lf_game_draw_ui_captain(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autofree gchar *line = NULL;
	GrlColor ink = { 236, 220, 170, 255 };
	GrlColor shadow = { 0, 0, 0, 200 };
	LfCaptain *captain;
	gint x;

	(void)height;
	if (game->session == NULL)
		return;
	captain = lf_captain_get_for_session(game->session);
	line = captain != NULL ? lf_captain_describe_objective(captain) : NULL;
	if (line == NULL)
		return;
	/* the HUD layout's "captain-line" in the banner band */
	if (game->ui != NULL) {
		(void)lf_ui_hud_pieces_draw_line(game->ui, "captain-line", line, 3.0f, 0, 0xECDCAAFFu);
		return;
	}
	x = MAX(10, (width - grl_measure_text(line, 12)) / 2);
	grl_draw_text(line, x + 1, 41, 12, &shadow);
	grl_draw_text(line, x, 40, 12, &ink);
}

void
lf_game_input_captain(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed || lf_ui_windows_any_open(game->ui))
		return;
	if (lf_input_was_pressed(game->input, "ship-cabin"))
		(void)lf_ui_windows_handle_action(game->ui, "ship-cabin");
}

void
lf_game_shutdown_captain(LfGame *game)
{
	LfCaptain *captain;

	if (game->session == NULL)
		return;
	captain = lf_captain_get_for_session(game->session);
	if (captain != NULL)
		lf_captain_release_gpu(captain);
}
