/*
 * lf-game-sea.c - the sea in the game window: the ships, harbours and
 * lighthouses drawn, the helm's line on the HUD, the sailing keys
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/00_index.org).  The shapes are lf_sea_draw()'s;
 * the HUD line is lf_sea_describe_helm()'s, at the top of the screen while
 * the player holds a helm; the unbound sailing actions (ship-helm,
 * ship-anchor, ship-sail-raise, ship-sail-lower) go to
 * lf_ui_sea_handle_action().
 */

#include "lf-game-private.h"

#include <libregnum.h>

void
lf_game_draw_world_sea(
	LfGame       *game,
	const gfloat *eye
){
	LfSea *sea;

	if (game->session == NULL)
		return;
	sea = lf_sea_get_for_session(game->session);
	if (sea != NULL)
		lf_sea_draw(sea, lf_session_get_assets(game->session), eye, lf_session_get_time(game->session));
}

void
lf_game_draw_ui_sea(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autofree gchar *line = NULL;
	GrlColor ink = { 230, 236, 240, 255 };
	GrlColor shadow = { 0, 0, 0, 200 };
	LfSea *sea;
	gint x;

	(void)height;
	if (game->session == NULL)
		return;
	sea = lf_sea_get_for_session(game->session);
	line = sea != NULL ? lf_sea_describe_helm(sea) : NULL;
	if (line == NULL)
		return;
	x = MAX(10, (width - grl_measure_text(line, 14)) / 2);
	grl_draw_text(line, x + 1, 23, 14, &shadow);
	grl_draw_text(line, x, 22, 14, &ink);
}

void
lf_game_input_sea(
	LfGame   *game,
	gboolean  ui_consumed
){
	static const gchar * const actions[] = { "ship-helm", "ship-anchor", "ship-sail-raise", "ship-sail-lower" };
	guint i;

	if (game->ui == NULL || game->session == NULL || ui_consumed || lf_ui_windows_any_open(game->ui))
		return;
	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		if (lf_input_was_pressed(game->input, actions[i]))
			(void)lf_ui_windows_handle_action(game->ui, actions[i]);
	}
}

void
lf_game_shutdown_sea(LfGame *game)
{
	LfSea *sea;

	if (game->session == NULL)
		return;
	sea = lf_sea_get_for_session(game->session);
	if (sea != NULL)
		lf_sea_release_gpu(sea);
}
