/*
 * lf-game-m12.c - the M12 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U12.5 (delves, docs/delves/delves.org): the delve-board key opens the
 * delve window where the board stands (and closes it).  G9: the placed
 * delve board (a notice board on two posts) and delve stone (a standing
 * stone with a glowing rune), drawn from primitives (our own shapes).
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <math.h>

static void
box(
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          w,
	gfloat          h,
	gfloat          l,
	const GrlColor *color
){
	GrlVector3 at;

	at.x = x;
	at.y = y;
	at.z = z;
	grl_draw_cube(&at, w, h, l, color);
}

static void
glow(
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          radius,
	const GrlColor *color
){
	GrlVector3 at;

	at.x = x;
	at.y = y;
	at.z = z;
	grl_draw_sphere(&at, radius, color);
}

void
lf_game_draw_world_m12(
	LfGame       *game,
	const gfloat *eye
){
	static const GrlColor wood = { 96, 64, 36, 255 };
	static const GrlColor plank = { 140, 104, 62, 255 };
	static const GrlColor stone = { 112, 112, 120, 255 };
	GrlColor rune;
	LfDelves *delves;
	gfloat pulse;
	guint i;

	(void)eye;
	if (game->session == NULL)
		return;
	delves = lf_delves_get_for_session(game->session);
	if (delves == NULL || !lf_delves_is_enabled(delves))
		return;
	/* the rune breathes on the real clock */
	pulse = 0.5f + 0.5f * sinf((gfloat)((gdouble)g_get_monotonic_time() / 1000000.0 * 2.0));
	rune.r = 90;
	rune.g = (guint8)(160 + 80 * pulse);
	rune.b = 255;
	rune.a = 255;
	for (i = 0; i < lf_delves_get_board_spot_count(delves); i++) {
		gfloat at[3];
		gfloat h;

		if (!lf_delves_get_board_spot(delves, i, at))
			continue;
		h = LF_DELVES_BOARD_HEIGHT;
		if (i == 0) {
			/* the board: two posts, a plank, the rune at its top */
			box(at[0] - 0.55f, at[1] + h * 0.5f, at[2], 0.1f, h, 0.1f, &wood);
			box(at[0] + 0.55f, at[1] + h * 0.5f, at[2], 0.1f, h, 0.1f, &wood);
			box(at[0], at[1] + h * 0.65f, at[2], 1.3f, 0.8f, 0.06f, &plank);
			glow(at[0], at[1] + h * 0.95f, at[2], 0.09f, &rune);
		} else {
			/* the stone: a standing stone, the rune on its face */
			box(at[0], at[1] + h * 0.45f, at[2], 0.7f, h * 0.9f, 0.45f, &stone);
			glow(at[0], at[1] + h * 0.6f, at[2] - 0.25f, 0.12f, &rune);
		}
	}
}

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
