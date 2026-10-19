/*
 * lf-game-parkour.c - the parkour's camera feel and sounds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M10 U10.4).  Daggerfall Online's Parkour-Arc dips and sways
 * the camera on its moves and sounds them.  Both are presentation, so they
 * live here, watching the player motor's parkour state after each update
 * (post-update hook) and reacting to its changes:
 *
 *   enhancements.parkour-feel    a small sway of the view (the camera rig's
 *                                recoil at its lowest strength) on a catch,
 *                                a landing on top and a leap
 *   enhancements.parkour-sounds  Daggerfall's own clips: a hand slap on a
 *                                catch, a footfall on top of a mantle, a
 *                                swing for a vault or a leap, handholds
 *                                while climbing
 *
 * Both are off by default.  See docs/physics/parkour.org.
 */

#include "librefall.h"
#include "game/lf-game-private.h"

#define CLIMB_SOUND_SECONDS (0.75)

static gboolean
option(
	LfGame      *game,
	const gchar *name
){
	gboolean value;

	value = FALSE;
	g_object_get(game->config, name, &value, NULL);
	return value;
}

static void
sound(
	LfGame *game,
	gint    clip,
	gfloat  volume
){
	if (game->session != NULL)
		lf_session_play_sound(game->session, clip, NULL, volume);
}

static void
sway(
	LfGame *game,
	gfloat  strength
){
	/* a11y.reduced-motion scales the shake (0 for none) */
	strength *= (gfloat)lf_a11y_get_motion_scale(game->config, LF_MOTION_EFFECT_CAMERA_SHAKE);
	if (game->rig != NULL && strength > 0.0f)
		lf_camera_rig_add_recoil(game->rig, LF_CAMERA_RECOIL_LOW, strength);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGame *game;
	LfPlayerMotor *motor;
	gboolean feel;
	gboolean sounds;
	gint state;
	gint last;

	game = (LfGame *)user_data;
	motor = game->session != NULL ? lf_session_get_player_motor(game->session) : NULL;
	if (motor == NULL)
		return FALSE;
	state = (gint)lf_player_motor_get_parkour_state(motor);
	last = game->pk_last_state;
	game->pk_last_state = state;
	feel = option(game, "enhancements-parkour-feel");
	sounds = option(game, "enhancements-parkour-sounds");
	if (!feel && !sounds)
		return FALSE;

	if (state != last) {
		switch ((LfParkourState)state) {
		case LF_PARKOUR_STATE_HANG:
			/* a catch (not the end of a mantle: that comes from none) */
			if (last != (gint)LF_PARKOUR_STATE_NONE) {
				if (sounds)
					sound(game, 108, 0.35f);
				if (feel)
					sway(game, 0.05f);
			}
			break;
		case LF_PARKOUR_STATE_VAULT:
		case LF_PARKOUR_STATE_LEAP:
		case LF_PARKOUR_STATE_FLIGHT:
		case LF_PARKOUR_STATE_WALL_RUN:
			if (sounds)
				sound(game, 106, 0.3f);
			break;
		case LF_PARKOUR_STATE_NONE:
			/* arriving on top of a mantle, a clamber, a vault, a leap */
			if (last == (gint)LF_PARKOUR_STATE_MANTLE || last == (gint)LF_PARKOUR_STATE_CLAMBER ||
			    last == (gint)LF_PARKOUR_STATE_VAULT || last == (gint)LF_PARKOUR_STATE_FLIGHT ||
			    last == (gint)LF_PARKOUR_STATE_LEAP) {
				if (sounds)
					sound(game, 22, 0.4f);
				if (feel)
					sway(game, 0.08f);
			}
			break;
		case LF_PARKOUR_STATE_CLIMB:
			game->pk_climb_clock = 0.0;
			break;
		default:
			break;
		}
	}
	/* handholds while climbing */
	if (sounds && state == (gint)LF_PARKOUR_STATE_CLIMB) {
		game->pk_climb_clock -= lf_hook_event_get_double(event, "delta", 0.0);
		if (game->pk_climb_clock <= 0.0) {
			sound(game, 23, 0.2f);
			game->pk_climb_clock = CLIMB_SOUND_SECONDS;
		}
	}
	return FALSE;
}

void
lf_game_setup_parkour_feel(LfGame *game)
{
	if (game->hooks == NULL || game->pk_feel_hook != 0)
		return;
	game->pk_feel_hook = lf_hook_bus_connect(game->hooks, LF_HOOK_POST_UPDATE, on_post_update, game, NULL,
	                                         LF_HOOK_PRIORITY_LATE);
}

void
lf_game_shutdown_parkour_feel(LfGame *game)
{
	if (game->pk_feel_hook != 0 && game->hooks != NULL)
		lf_hook_bus_disconnect(game->hooks, game->pk_feel_hook);
	game->pk_feel_hook = 0;
}
