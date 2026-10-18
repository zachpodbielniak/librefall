/*
 * lf-game-sky.c - M14 U14.2 in the game window: the enhanced sky
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The game keeps one #LfSkyView (object data, made on the first
 * presented frame), hands it to the exterior overworld and syncs it
 * every frame; the weather view's storm gets its bolts and its
 * distance-delayed thunder from `weather.thunder-delay`.  With every
 * video.sky-* and weather.* option off the view draws nothing and the
 * overworld draws as before.  See docs/world/sky.org.
 */

#include "lf-game-private.h"
#include "world/lf-sky-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>

#define SKY_VIEW_KEY "lf-game-sky-view"

/* DAGGER.SND's thunder clap (lf-sound-clips.c) */
#define CLIP_THUNDER (349)

/* a bolt overhead: its thunder at full volume within this many metres */
#define NEAR_THUNDER (150.0f)
#define FAR_THUNDER  (1500.0f)

/* LfWeatherView::thunder: the storm's thunder after its flash */
static void
on_view_thunder(
	LfWeatherView *view,
	gfloat         distance,
	gpointer       user_data
){
	LfGame *game;
	gfloat volume;

	(void)view;
	game = (LfGame *)user_data;
	if (game->session == NULL)
		return;
	volume = 1.0f - CLAMP((distance - NEAR_THUNDER) / (FAR_THUNDER - NEAR_THUNDER), 0.0f, 0.7f);
	lf_session_play_sound(game->session, CLIP_THUNDER, NULL, volume);
}

LfSkyView *
lf_game_get_sky_view(LfGame *game)
{
	LfSkyView *view;

	view = (LfSkyView *)g_object_get_data(G_OBJECT(game), SKY_VIEW_KEY);
	if (view == NULL) {
		view = lf_sky_view_new();
		g_object_set_data_full(G_OBJECT(game), SKY_VIEW_KEY, view, g_object_unref);
	}
	return view;
}

void
lf_game_present_sky(
	LfGame  *game,
	gdouble  delta
){
	LfOverworld *overworld;
	LfSkyView *view;
	LfWorld *world;
	gboolean delayed;

	if (game->session == NULL)
		return;
	world = lf_session_get_world(game->session);
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	view = lf_game_get_sky_view(game);
	if (overworld != NULL)
		lf_overworld_set_sky_view(overworld, view);
	lf_sky_view_sync(view, game->session, overworld, delta);

	/* U14.10: the lit shader lays the snow and the clouds' shadows over
	 * terrain, buildings and props itself (nothing drawn twice); outside
	 * only */
	{
		LfLighting *lighting;

		lighting = lf_session_get_lighting(game->session);
		if (lighting != NULL && lf_lighting_get_light_set(lighting) != NULL)
			lrg_light_set_set_ground_overlay(lf_lighting_get_light_set(lighting),
			                                 lf_sky_view_get_lit_overlay(view));
	}

	/* the storm overhead: bolts and thunder by distance */
	if (game->weather_view != NULL) {
		delayed = FALSE;
		g_object_get(game->config, "weather-thunder-delay", &delayed, NULL);
		if (delayed && !lf_weather_view_get_thunder_delay(game->weather_view))
			g_signal_connect_object(game->weather_view, "thunder", G_CALLBACK(on_view_thunder),
			                        game, 0);
		else if (!delayed && lf_weather_view_get_thunder_delay(game->weather_view))
			g_signal_handlers_disconnect_by_func(game->weather_view, on_view_thunder, game);
		lf_weather_view_set_thunder_delay(game->weather_view, delayed);
	}
}

void
lf_game_shutdown_sky(LfGame *game)
{
	LfSkyView *view;
	LfWorld *world;

	view = (LfSkyView *)g_object_get_data(G_OBJECT(game), SKY_VIEW_KEY);
	if (view == NULL)
		return;
	/* the lighting must not keep the overlay (and its shader) past the window */
	if (game->session != NULL && lf_session_get_lighting(game->session) != NULL &&
	    lf_lighting_get_light_set(lf_session_get_lighting(game->session)) != NULL)
		lrg_light_set_set_ground_overlay(lf_lighting_get_light_set(lf_session_get_lighting(game->session)),
		                                 NULL);
	lf_sky_view_release_gpu(view);
	world = game->session != NULL ? lf_session_get_world(game->session) : NULL;
	if (world != NULL && lf_world_get_overworld(world) != NULL)
		lf_overworld_set_sky_view(lf_world_get_overworld(world), NULL);
}
