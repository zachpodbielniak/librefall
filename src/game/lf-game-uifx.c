/*
 * lf-game-uifx.c - the M14 UI and effects unit's presentation in the window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U14.5: the blood decals (video.blood-decals) follow the session's hits
 * and are drawn in the 3D pass; the first-person widgets (the shield,
 * the handheld light, the condition bars) are drawn with the weapon
 * view, and a held flame makes the player's light flicker.  The weapon
 * glow lives in LfWeaponView; the Plus skin in the UI manager.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* both objects come with the first presented frame of a session */
static void
ensure_uifx(LfGame *game)
{
	if (game->session == NULL || game->config == NULL)
		return;
	if (game->decals == NULL) {
		game->decals = lf_decals_new(game->config);
		lf_decals_attach(game->decals, game->session);
	}
	if (game->fp_widgets == NULL)
		game->fp_widgets = lf_fp_widgets_new(game->config);
}

void
lf_game_present_uifx(
	LfGame  *game,
	gdouble  delta
){
	LfPlayerMotor *motor;
	gboolean first_person;

	ensure_uifx(game);
	if (game->decals == NULL || game->fp_widgets == NULL)
		return;

	lf_decals_update(game->decals, (gfloat)delta);

	/* the hands show as the weapon does: first person, alive, no Daedra */
	first_person = lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FIRST_PERSON &&
	               !lf_session_is_player_dead(game->session) &&
	               !(game->ui != NULL && lf_ui_daedra_window_get_open(game->ui) != NULL);
	lf_fp_widgets_set_visible(game->fp_widgets, first_person);
	motor = lf_session_get_player_motor(game->session);
	lf_fp_widgets_update(game->fp_widgets, game->session, (gfloat)delta,
	                     motor != NULL && lf_player_motor_get_state(motor) != LF_MOTOR_STATE_IDLE);

	/* a held flame flickers the player's light (1: steady) */
	if (lf_session_get_lighting(game->session) != NULL)
		lf_lighting_set_torch_flicker(lf_session_get_lighting(game->session),
		                              first_person ?
		                              lf_fp_widgets_get_light_flicker(game->fp_widgets) : 1.0f);
}

void
lf_game_draw_world_uifx(
	LfGame       *game,
	const gfloat *eye
){
	gfloat ambient[3];

	if (game->decals == NULL || lf_decals_get_count(game->decals) == 0)
		return;
	/* the splats draw unlit: darken them with the space's light */
	if (lf_session_get_lighting(game->session) != NULL) {
		lf_lighting_get_ambient(lf_session_get_lighting(game->session), ambient);
		lf_decals_set_shade(game->decals,
		                    0.3f + 0.7f * MAX(ambient[0], MAX(ambient[1], ambient[2])));
	}
	lf_decals_draw(game->decals, eye);
}

void
lf_game_draw_ui_uifx(
	LfGame   *game,
	gint      width,
	gint      height,
	gfloat    bottom_offset,
	gboolean  shown
){
	if (game->fp_widgets == NULL || !shown)
		return;
	/* the condition bars are the HUD layout's "condition" piece */
	if (game->ui != NULL) {
		gfloat scale;
		gfloat need_w;
		gfloat need_h;
		gint x;
		gint y;

		scale = lf_ui_manager_get_canvas_scale(game->ui);
		if (lf_fp_widgets_measure_bars(game->fp_widgets, scale, &need_w, &need_h) &&
		    lf_ui_hud_pieces_claim_pixels(game->ui, "condition", (gint)need_w, (gint)need_h, 0, &x, &y, NULL))
			lf_fp_widgets_place_bars(game->fp_widgets, TRUE, (gfloat)x, (gfloat)y, scale);
		else
			lf_fp_widgets_place_bars(game->fp_widgets, TRUE, 0.0f, 0.0f, 0.0f);
	}
	lf_fp_widgets_draw(game->fp_widgets, width, height, bottom_offset);
}
