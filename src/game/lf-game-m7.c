/*
 * lf-game-m7.c - the M7 contract's presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0).  What the merged lanes and the main quest show:
 *
 * - the movement lane's water surfaces (after the lit world), the
 *   underwater tint (under the weapon and the HUD) and the head bob
 *   (LfHeadBobber, Daggerfall Unity's HeadBobber, through the rig's view
 *   offset);
 * - the session's cinematics: the current request plays over everything
 *   with the session held, a key skips it only when the request allows
 *   (Daggerfall Unity's DaggerfallVidPlayerWindow with EndOnAnyKey false
 *   for quests and curses), then lf_cinematics_finish();
 * - the special lane's Daedra summoned window: its FLC animation under
 *   the frames;
 * - the weather's rain and snow in the 3D pass (libregnum renderers).
 */

#include "lf-game-private.h"
#include "media/lf-video-player-private.h"

/* the longest step one frame plays of a cinematic (a hitch must not
 * skip frames of a video the player cannot skip) */
#define CINEMATIC_MAX_STEP (0.1)

void
lf_game_setup_m7(LfGame *game)
{
	LfWorld *world;

	if (game->water == NULL)
		game->water = lf_water_renderer_new();
	/* the window streams the overworld on worker threads (headless runs
	 * keep the deterministic synchronous default) */
	world = game->session != NULL ? lf_session_get_world(game->session) : NULL;
	if (world != NULL && lf_world_get_overworld(world) != NULL)
		lf_overworld_set_threaded(lf_world_get_overworld(world), TRUE);
	if (game->overworld != NULL)
		lf_overworld_set_threaded(game->overworld, TRUE);
	if (game->session != NULL && lf_session_get_cinematics(game->session) != NULL)
		lf_cinematics_set_presenter(lf_session_get_cinematics(game->session), TRUE);
}

/* audio.sfx-volume x audio.master-volume, as the intro uses */
static gfloat
cinematic_volume(LfGame *game)
{
	gdouble master;
	gdouble sfx;

	g_object_get(game->config,
	             "audio-master-volume", &master,
	             "audio-sfx-volume", &sfx,
	             NULL);
	return (gfloat)(master * sfx);
}

/* audio.enabled off (--no-sound): the stream is never opened */
static gboolean
cinematic_sound(LfGame *game)
{
	gboolean enabled;

	enabled = TRUE;
	g_object_get(game->config, "audio-enabled", &enabled, NULL);
	return enabled;
}

/* any key or mouse button pressed this frame (every queued key counts) */
static gboolean
any_key_pressed(void)
{
	gboolean pressed;

	pressed = FALSE;
	while (grl_input_get_key_pressed() != 0)
		pressed = TRUE;
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT) ||
	    grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_RIGHT))
		pressed = TRUE;
	return pressed;
}

/* ends the playing cinematic and tells the session */
static void
end_cinematic(
	LfGame   *game,
	gboolean  skipped
){
	LfCinematics *cinematics;
	guint id;

	id = game->cinematic_id;
	if (game->cinematic != NULL)
		lf_video_sequence_release_gpu(game->cinematic);
	g_clear_object(&game->cinematic);
	game->cinematic_id = 0;
	cinematics = lf_session_get_cinematics(game->session);
	if (cinematics != NULL && id != 0)
		lf_cinematics_finish(cinematics, id, skipped);
}

/*
 * lf_game_present_m7:
 * 1. a new current request starts a video sequence (the keys queued
 *    before it are dropped, so the key that triggered a quest does not
 *    skip its video);
 * 2. a skippable one ends on a key; every one advances and plays its
 *    sound; a finished sequence finishes the request;
 * 3. an open Daedra window's animation advances.
 */
gboolean
lf_game_present_m7(
	LfGame  *game,
	gdouble  delta
){
	LfCinematics *cinematics;
	LfVideoPlayer *player;

	if (game->session == NULL)
		return FALSE;

	/* --- 3. the Daedra speaking over its animation --- */
	if (game->ui != NULL && lf_ui_daedra_window_get_open(game->ui) != NULL)
		lf_ui_daedra_window_advance(lf_ui_daedra_window_get_open(game->ui), delta);

	cinematics = lf_session_get_cinematics(game->session);
	if (cinematics == NULL)
		return FALSE;

	/* --- 1. start the current request --- */
	if (game->cinematic == NULL) {
		const gchar * const *names;
		guint id;

		id = lf_cinematics_get_current(cinematics);
		if (id == 0)
			return FALSE;
		names = lf_cinematics_get_names(cinematics, id);
		if (names == NULL) {
			lf_cinematics_finish(cinematics, id, TRUE);
			return FALSE;
		}
		while (grl_input_get_key_pressed() != 0)
			;
		game->cinematic = lf_video_sequence_new(lf_session_get_vfs(game->session), game->hooks,
		                                        names);
		game->cinematic_id = id;
		game->cinematic_skippable = lf_cinematics_get_skippable(cinematics, id);
	}

	/* --- 2. play, skip, finish --- */
	if (game->cinematic_skippable && any_key_pressed())
		lf_video_sequence_skip(game->cinematic);
	lf_video_sequence_advance(game->cinematic, CLAMP(delta, 0.0, CINEMATIC_MAX_STEP));
	player = lf_video_sequence_get_current(game->cinematic);
	if (player != NULL && cinematic_sound(game))
		lf_video_player_update_audio(player, cinematic_volume(game));
	if (lf_video_sequence_is_finished(game->cinematic))
		end_cinematic(game, lf_video_sequence_was_skipped(game->cinematic));
	return TRUE;
}

void
lf_game_draw_world_m7(
	LfGame       *game,
	const gfloat *eye
){
	if (game->session == NULL)
		return;
	/* movement lane: the space's water surfaces (translucent, last) */
	if (game->water != NULL)
		lf_water_renderer_draw_session_from(game->water, game->session, eye);
	/* rain and snow around the eye (libregnum's weather renderers) */
	if (game->weather_view != NULL)
		lf_weather_view_draw_world(game->weather_view, eye);
}

gboolean
lf_game_draw_ui_m7(
	LfGame *game,
	gint    width,
	gint    height
){
	LfMovement *movement;

	if (game->session == NULL)
		return FALSE;

	/* --- a cinematic covers the screen --- */
	if (game->cinematic != NULL) {
		LfVideoPlayer *player;
		GrlColor black = { 0, 0, 0, 255 };
		gfloat scale;

		grl_draw_rectangle(0, 0, width, height, &black);
		player = lf_video_sequence_get_current(game->cinematic);
		scale = 0.0f;
		if (game->ui != NULL && lf_ui_manager_get_skin(game->ui) != NULL) {
			gfloat canvas_width;
			gfloat canvas_height;

			lf_ui_skin_get_canvas(lf_ui_manager_get_skin(game->ui), width, height,
			                      &canvas_width, &canvas_height, &scale);
		}
		if (player != NULL)
			lf_video_player_draw_scaled(player, width, height, scale);
		return TRUE;
	}

	/* --- the underwater tint under the weapon and the HUD --- */
	movement = lf_session_get_movement(game->session);
	if (game->water != NULL && movement != NULL) {
		gfloat eye[3];

		lf_camera_rig_get_eye(game->rig, eye);
		lf_water_renderer_draw_underwater(game->water, lf_movement_get_water(movement), eye,
		                                  width, height);
	}

	/* --- the Daedra's animation under the window's frames --- */
	if (game->ui != NULL && lf_ui_daedra_window_get_open(game->ui) != NULL)
		lf_ui_daedra_window_draw(lf_ui_daedra_window_get_open(game->ui), width, height);
	return FALSE;
}

/*
 * lf_game_head_bob_m7:
 * controls.head-bobbing, first person, alive: the bobber follows the
 * motor; otherwise it goes back to rest.
 */
gfloat
lf_game_head_bob_m7(
	LfGame  *game,
	gdouble  delta
){
	LfPlayerMotor *motor;
	gboolean enabled;
	gfloat offset[2];
	gfloat nod[2];
	gfloat scale;

	if (game->bobber == NULL || game->session == NULL)
		return 0.0f;
	motor = lf_session_get_player_motor(game->session);
	g_object_get(game->config, "controls-head-bobbing", &enabled, NULL);
	/* M14 (U14.8): a11y.reduced-motion stills the bob (it settles to rest) */
	scale = (gfloat)lf_a11y_get_motion_scale(game->config, LF_MOTION_EFFECT_HEAD_BOB);
	enabled = enabled && scale > 0.0f && lf_camera_rig_get_mode(game->rig) == LF_CAMERA_MODE_FIRST_PERSON &&
	          !lf_session_is_player_dead(game->session);
	lf_head_bobber_update(game->bobber, motor, enabled, (gfloat)delta);
	lf_head_bobber_get_offset(game->bobber, offset);
	lf_head_bobber_get_nod(game->bobber, nod);
	if (scale <= 0.0f) {
		/* no settling either: the eye stays put at once */
		offset[0] = offset[1] = 0.0f;
		nod[0] = nod[1] = 0.0f;
	}
	lf_camera_rig_set_view_offset(game->rig, offset[0], nod[0], nod[1]);
	return offset[1];
}

void
lf_game_shutdown_m7(LfGame *game)
{
	if (game->cinematic != NULL) {
		lf_video_sequence_release_gpu(game->cinematic);
		g_clear_object(&game->cinematic);
	}
	game->cinematic_id = 0;
	if (game->water != NULL)
		lf_water_renderer_release_gpu(game->water);
	if (game->session != NULL && lf_session_get_cinematics(game->session) != NULL)
		lf_cinematics_set_presenter(lf_session_get_cinematics(game->session), FALSE);
}
