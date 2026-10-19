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
	/* M15 (U15.2): the AI ships and the shots in flight */
	if (lf_naval_get_for_session(game->session) != NULL)
		lf_naval_draw(lf_naval_get_for_session(game->session), eye, lf_session_get_time(game->session));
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
	/* HUD layout pieces "helm-line" and "naval-line" in the banner band */
	if (game->ui != NULL) {
		(void)lf_ui_hud_pieces_draw_line(game->ui, "helm-line", line, 3.5f, 0, 0xE6ECF0FFu);
		if (lf_naval_get_for_session(game->session) != NULL) {
			g_autofree gchar *naval = NULL;

			naval = lf_naval_describe(lf_naval_get_for_session(game->session));
			(void)lf_ui_hud_pieces_draw_line(game->ui, "naval-line", naval, 3.5f, 0, 0xF0C8A0FFu);
		}
		return;
	}
	if (line != NULL) {
		x = MAX(10, (width - grl_measure_text(line, 14)) / 2);
		grl_draw_text(line, x + 1, 23, 14, &shadow);
		grl_draw_text(line, x, 22, 14, &ink);
	}
	/* M15 (U15.2): the broadsides, the crew and the nearest foe below it */
	if (lf_naval_get_for_session(game->session) != NULL) {
		g_autofree gchar *naval = NULL;
		GrlColor red = { 240, 200, 160, 255 };

		naval = lf_naval_describe(lf_naval_get_for_session(game->session));
		if (naval != NULL) {
			x = MAX(10, (width - grl_measure_text(naval, 14)) / 2);
			grl_draw_text(naval, x + 1, 41, 14, &shadow);
			grl_draw_text(naval, x, 40, 14, &red);
		}
	}
}

/* M15 (U15.2): the won ship's message box: her hull or her hold */
static void
on_prize_answer(
	gint     button,
	gpointer user_data
){
	g_autoptr(GError) error = NULL;
	LfNaval *naval;

	naval = LF_NAVAL(user_data);
	if (button < 0 || lf_naval_get_prize(naval) == 0)
		return;
	if (lf_naval_claim_prize(naval, button == 0 ? LF_NAVAL_PRIZE_SHIP : LF_NAVAL_PRIZE_CARGO, &error) == 0 &&
	    error != NULL)
		g_message("naval: %s", error->message);
}

static void
ask_prize(LfGame *game)
{
	static const gchar *const buttons[] = { "Take her", "Her cargo", NULL };
	g_autofree gchar *head = NULL;
	const gchar *lines[4];
	LfNavalShip *ns;
	LfNaval *naval;
	guint prize;

	naval = lf_naval_get_for_session(game->session);
	prize = naval != NULL ? lf_naval_get_prize(naval) : 0;
	if (prize == GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(naval), "lf-game-prize-asked")))
		return;
	g_object_set_data(G_OBJECT(naval), "lf-game-prize-asked", GUINT_TO_POINTER(prize));
	ns = prize != 0 ? lf_naval_find_ship(naval, prize) : NULL;
	if (ns == NULL)
		return;
	head = g_strdup_printf("<ce>The %s has struck her colours.", ns->ship->name);
	lines[0] = head;
	lines[1] = "";
	lines[2] = "<ce>Take her into your fleet, or her cargo?";
	lines[3] = NULL;
	lf_ui_message_box_show(game->ui, lines, buttons, on_prize_answer, g_object_ref(naval), g_object_unref);
}

void
lf_game_input_sea(
	LfGame   *game,
	gboolean  ui_consumed
){
	static const gchar * const actions[] = { "ship-helm", "ship-anchor", "ship-sail-raise", "ship-sail-lower" };
	LfNaval *naval;
	guint i;

	if (game->ui == NULL || game->session == NULL)
		return;
	naval = lf_naval_get_for_session(game->session);
	if (naval != NULL && lf_naval_get_prize(naval) != 0)
		ask_prize(game);
	if (ui_consumed || lf_ui_windows_any_open(game->ui))
		return;
	/* M15 (U15.2): the broadsides and the grapples (unbound by default) */
	if (naval != NULL && lf_naval_is_enabled(naval)) {
		g_autoptr(GError) error = NULL;

		if (lf_input_was_pressed(game->input, "naval-fire-port") &&
		    lf_naval_fire(naval, 0, LF_NAVAL_SIDE_PORT, LF_NAVAL_SHOT_BOLT, &error) == 0)
			lf_session_post_message(game->session, error->message);
		g_clear_error(&error);
		if (lf_input_was_pressed(game->input, "naval-fire-starboard") &&
		    lf_naval_fire(naval, 0, LF_NAVAL_SIDE_STARBOARD, LF_NAVAL_SHOT_BOLT, &error) == 0)
			lf_session_post_message(game->session, error->message);
		g_clear_error(&error);
		if (lf_input_was_pressed(game->input, "naval-grapple") && !lf_naval_grapple(naval, 0, &error))
			lf_session_post_message(game->session, error->message);
	}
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
