/*
 * lf-game-frontend.c - the front end's presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  What the window adds to the GPU-free front-end models:
 * the screenshot action (the frame as a PNG in the profile's
 * screenshots directory, through LfGame's pending capture), the save
 * thumbnails (the world without the HUD, lf_save_thumbnail_write(): G7,
 * the first settled world frame at or after the save, never the loading
 * screen or a frame of a place still streaming in after a transition),
 * the loading screen's picture (G7: the loaded save's own thumbnail,
 * else the newest screenshot, lf_screenshots_pick_for()) and the mod
 * host the mods page lists.  The state is object data of the
 * game.  See docs/frontend/screenshots.org.
 */

#include "game/lf-game-private.h"

#include <string.h>

#define FRONTEND_DATA_KEY "lf-game-frontend"

typedef struct {
	gchar      *thumb_slot;     /* the slot saved last, waiting for its thumbnail */
	gchar      *thumb_dir;      /* its save directory */
	GrlTexture *loading;        /* the loading screen's picture, nullable */
	gboolean    loading_tried;  /* picked for this loading screen */
	gchar      *loaded_thumb;   /* G7: the thumbnail of the save loaded last */
	guint       settle;         /* G7: world frames still to draw before a thumbnail */
} FrontendState;

/* G7: world frames a thumbnail waits after a change of space (the new place streams in) */
#define THUMB_SETTLE_FRAMES (3)

static void
frontend_state_free(gpointer data)
{
	FrontendState *state;

	state = (FrontendState *)data;
	g_free(state->thumb_slot);
	g_free(state->thumb_dir);
	g_free(state->loaded_thumb);
	g_clear_object(&state->loading);
	g_free(state);
}

static FrontendState *
frontend_state(LfGame *game)
{
	FrontendState *state;

	state = (FrontendState *)g_object_get_data(G_OBJECT(game), FRONTEND_DATA_KEY);
	if (state == NULL) {
		state = g_new0(FrontendState, 1);
		g_object_set_data_full(G_OBJECT(game), FRONTEND_DATA_KEY, state, frontend_state_free);
	}
	return state;
}

/* LfSaveGame::saved: the next drawn world frame is the slot's thumbnail */
static void
on_saved(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	FrontendState *state;

	state = frontend_state(LF_GAME(user_data));
	g_free(state->thumb_slot);
	g_free(state->thumb_dir);
	state->thumb_slot = g_strdup(slot);
	state->thumb_dir = g_strdup(lf_save_game_get_directory(save));
	g_debug("save thumbnail: %s waits for the next settled frame", slot);
}

/* LfSaveGame::loaded: the loading screen shows that save's own thumbnail */
static void
on_loaded(
	LfSaveGame  *save,
	const gchar *slot,
	gpointer     user_data
){
	FrontendState *state;

	state = frontend_state(LF_GAME(user_data));
	g_free(state->loaded_thumb);
	state->loaded_thumb = slot != NULL && lf_save_game_get_directory(save) != NULL
	                      ? lf_save_thumbnail_path(lf_save_game_get_directory(save), slot) : NULL;
	/* a picture already picked for this screen is picked again */
	if (state->loading_tried) {
		g_clear_object(&state->loading);
		state->loading_tried = FALSE;
	}
}

/* the world changed space: a thumbnail waits for the new place to stream in */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   old_space,
	LfSpace   new_space,
	gpointer  user_data
){
	FrontendState *state;

	(void)world;
	(void)old_space;
	(void)new_space;
	state = frontend_state(LF_GAME(user_data));
	state->settle = THUMB_SETTLE_FRAMES;
}

void
lf_game_frontend_setup(LfGame *game)
{
	LfSaveGame *save;

	g_return_if_fail(LF_IS_GAME(game));

	(void)frontend_state(game);
	if (game->ui != NULL && game->mods != NULL)
		lf_ui_frontend_windows_set_mod_host(game->ui, G_OBJECT(game->mods));
	save = game->session != NULL ? lf_session_get_save_game(game->session) : NULL;
	if (save != NULL) {
		g_signal_connect_object(save, "saved", G_CALLBACK(on_saved), game, (GConnectFlags)0);
		g_signal_connect_object(save, "loaded", G_CALLBACK(on_loaded), game, (GConnectFlags)0);
	}
	if (game->session != NULL && lf_session_get_world(game->session) != NULL)
		g_signal_connect_object(lf_session_get_world(game->session), "space-changed",
		                        G_CALLBACK(on_space_changed), game, (GConnectFlags)0);
}

void
lf_game_frontend_actions(LfGame *game)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;

	g_return_if_fail(LF_IS_GAME(game));

	if (game->input == NULL || !lf_input_was_pressed(game->input, "screenshot") || game->screenshot_path != NULL)
		return;
	/* LfGame's capture writes it at the end of this frame's drawing */
	dir = lf_screenshots_get_dir();
	path = lf_screenshots_new_path(dir, NULL);
	lf_game_request_screenshot(game, path);
	if (game->session != NULL)
		lf_session_post_message(game->session, "Screenshot saved.");
}

void
lf_game_frontend_update_menus(
	LfGame  *game,
	gdouble  delta
){
	LfMacroRunner *runner;

	g_return_if_fail(LF_IS_GAME(game));

	runner = game->session != NULL ? lf_macro_runner_get_for_session(game->session) : NULL;
	if (runner != NULL && lf_dev_console_get_for_session(game->session) != NULL)
		lf_macro_runner_update(runner, delta);
}

void
lf_game_frontend_before_ui(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autoptr(GrlImage) frame = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	FrontendState *state;

	g_return_if_fail(LF_IS_GAME(game));

	(void)width;
	(void)height;
	state = frontend_state(game);
	/* the loading screen is over */
	if (state->loading_tried) {
		g_clear_object(&state->loading);
		state->loading_tried = FALSE;
	}
	/* G7: a place still streaming in after a change of space is not the save's frame */
	if (state->settle > 0) {
		state->settle--;
		return;
	}
	if (state->thumb_slot == NULL)
		return;

	/* the world as drawn so far: flush raylib's batch first (see
	 * take_screenshot() in lf-game.c) */
	grl_draw_end_scissor_mode();
	frame = grl_image_new_from_screen();
	path = lf_save_thumbnail_path(state->thumb_dir, state->thumb_slot);
	g_clear_pointer(&state->thumb_slot, g_free);
	if (frame == NULL || !lf_save_thumbnail_write(frame, path, &error))
		g_message("save thumbnail %s: %s", path, error != NULL ? error->message : "no frame");
	else
		g_debug("save thumbnail %s written", path);
}

void
lf_game_frontend_draw_loading(
	LfGame *game,
	gint    width,
	gint    height
){
	FrontendState *state;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor tint;
	gboolean wanted;
	gfloat tw;
	gfloat th;
	gfloat scale;

	g_return_if_fail(LF_IS_GAME(game));

	state = frontend_state(game);
	if (!state->loading_tried) {
		state->loading_tried = TRUE;
		g_object_get(game->config, "ui-loading-screenshots", &wanted, NULL);
		if (wanted) {
			g_autofree gchar *dir = lf_screenshots_get_dir();
			g_autofree gchar *path = lf_screenshots_pick_for(dir, state->loaded_thumb);
			g_autoptr(GrlImage) image = path != NULL ? grl_image_new_from_file(path) : NULL;

			if (image != NULL && grl_image_is_valid(image))
				state->loading = grl_texture_new_from_image(image);
		}
	}
	if (state->loading == NULL || !grl_texture_is_valid(state->loading))
		return;

	/* --- cover the window, keeping the picture's shape, dimmed --- */
	tw = (gfloat)grl_texture_get_width(state->loading);
	th = (gfloat)grl_texture_get_height(state->loading);
	if (tw <= 0.0f || th <= 0.0f)
		return;
	scale = MAX((gfloat)width / tw, (gfloat)height / th);
	src.x = 0.0f;
	src.y = 0.0f;
	src.width = tw;
	src.height = th;
	dst.width = tw * scale;
	dst.height = th * scale;
	dst.x = ((gfloat)width - dst.width) / 2.0f;
	dst.y = ((gfloat)height - dst.height) / 2.0f;
	origin.x = 0.0f;
	origin.y = 0.0f;
	tint.r = 150;
	tint.g = 150;
	tint.b = 150;
	tint.a = 255;
	grl_draw_texture_pro(state->loading, &src, &dst, &origin, 0.0f, &tint);
}
