/*
 * lf-game-travel.c - U10.2 in the game window: the road autopilot's key,
 * the travel view (lifted camera, click-to-route, far places) and the
 * journey's strip
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The view's geometry is lf-travel-view.c's; this file only reads the
 * keys and the pointer and draws.  The strip is Travel Options'
 * control strip in our own words: where to, the rate, on or off the
 * road, why it stopped and how to go on.
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define TRAVEL_VIEW_KEY "lf-game-travel-view"

typedef struct {
	gboolean open;
	gfloat   eye[3];
	gfloat   target[3];
	gboolean has_view;
	gint     width;    /* the last drawn frame's size */
	gint     height;
} TravelView;

static TravelView *
view_of(LfGame *game)
{
	TravelView *view;

	view = (TravelView *)g_object_get_data(G_OBJECT(game), TRAVEL_VIEW_KEY);
	if (view == NULL) {
		view = g_new0(TravelView, 1);
		g_object_set_data_full(G_OBJECT(game), TRAVEL_VIEW_KEY, view, g_free);
	}
	return view;
}

static gboolean
option(
	LfGame      *game,
	const gchar *name
){
	gboolean on;

	g_object_get(game->config, name, &on, NULL);
	return on;
}

static gboolean
ground_func(
	gfloat    x,
	gfloat    z,
	gfloat   *out_height,
	gpointer  user_data
){
	return lf_overworld_get_ground_height(LF_OVERWORLD(user_data), x, z, out_height);
}

gboolean
lf_game_input_travel(
	LfGame   *game,
	gboolean  ui_consumed,
	gboolean *out_click_taken
){
	TravelView *view;
	LfJourney *journey;
	gboolean opened;

	*out_click_taken = FALSE;
	if (game->session == NULL)
		return FALSE;
	view = view_of(game);
	journey = lf_journey_get_for_session(game->session);
	opened = FALSE;
	if (ui_consumed || game->paused || (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return FALSE;

	/* the follow key: resume a stopped journey, else follow the road */
	if (journey != NULL && lf_input_was_pressed(game->input, "follow-road") &&
	    option(game, "travel-autopilot")) {
		g_autoptr(GError) error = NULL;

		if (lf_journey_get_state(journey) == LF_JOURNEY_STATE_TRAVELLING)
			lf_journey_cancel(journey, LF_JOURNEY_STOP_CANCELLED);
		else if (!(lf_journey_get_state(journey) == LF_JOURNEY_STATE_STOPPED &&
		           lf_journey_resume(journey, NULL)) &&
		         !lf_journey_follow_road(journey, &error))
			lf_session_post_message(game->session, error->message);
	}

	/* the travel view */
	if (lf_input_was_pressed(game->input, "travel-view") && option(game, "travel-view")) {
		view->open = !view->open;
		opened = view->open;
	}
	if (view->open && lf_world_get_space(lf_session_get_world(game->session)) != LF_SPACE_EXTERIOR)
		view->open = FALSE;

	/* a click on the ground: a journey there */
	if (view->open && view->has_view && view->width > 0 &&
	    grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_LEFT)) {
		LfOverworld *ov;
		gdouble fov;
		gfloat dir[3];
		gfloat point[3];

		*out_click_taken = TRUE;
		ov = lf_world_get_overworld(lf_session_get_world(game->session));
		g_object_get(game->config, "video-fov", &fov, NULL);
		if (ov != NULL &&
		    lf_travel_view_pick_ray(view->eye, view->target, (gfloat)fov, (gfloat)view->width,
		                            (gfloat)view->height, (gfloat)grl_input_get_mouse_x(),
		                            (gfloat)grl_input_get_mouse_y(), dir) &&
		    lf_travel_view_pick_ground(view->eye, dir, ground_func, ov, point)) {
			g_autoptr(GError) error = NULL;

			if (!lf_travel_view_click(game->session, point, &error))
				lf_session_post_message(game->session, error->message);
		}
	}
	return opened;
}

void
lf_game_set_travel_view(
	LfGame   *self,
	gboolean  open
){
	g_return_if_fail(LF_IS_GAME(self));
	view_of(self)->open = open;
}

gboolean
lf_game_get_travel_view(LfGame *self)
{
	g_return_val_if_fail(LF_IS_GAME(self), FALSE);
	return view_of(self)->open;
}

gboolean
lf_game_travel_camera(
	LfGame *game,
	gfloat *eye,
	gfloat *target
){
	TravelView *view;
	gfloat feet[3];
	gfloat yaw;

	if (game->session == NULL)
		return FALSE;
	view = view_of(game);
	if (!view->open)
		return FALSE;
	lf_session_get_player_position(game->session, feet);
	lf_session_get_player_look(game->session, &yaw, NULL);
	lf_travel_view_camera(feet, yaw, eye, target);
	memcpy(view->eye, eye, sizeof(view->eye));
	memcpy(view->target, target, sizeof(view->target));
	view->has_view = TRUE;
	return TRUE;
}

/* the far places: a marker and a name each, at the edge when off screen */
static void
draw_far_places(
	LfGame     *game,
	TravelView *view,
	gint        width,
	gint        height
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(GPtrArray) places = NULL;
	GrlColor town;
	GrlColor dungeon;
	GrlColor shadow;
	gdouble fov;
	guint i;

	places = lf_travel_view_far_places(game->session, LF_TRAVEL_VIEW_FAR_RADIUS);
	g_object_get(game->config, "video-fov", &fov, NULL);
	town.r = 250; town.g = 225; town.b = 140; town.a = 230;
	dungeon.r = 230; dungeon.g = 110; dungeon.b = 90; dungeon.a = 230;
	shadow.r = 0; shadow.g = 0; shadow.b = 0; shadow.a = 200;
	for (i = 0; i < places->len && i < 40; i++) {
		const LfTravelViewPlace *p;
		LrgWaypointIndicator ind;
		GrlVector2 centre;
		gboolean is_town;

		p = (const LfTravelViewPlace *)g_ptr_array_index(places, i);
		if (!lrg_waypoint_indicator_compute(&ind, view->eye, view->target, up, (gfloat)fov,
		                                    (gfloat)width, (gfloat)height, 24.0f, p->position))
			continue;
		is_town = p->type == LF_LOCATION_TYPE_TOWN_CITY || p->type == LF_LOCATION_TYPE_TOWN_HAMLET ||
		          p->type == LF_LOCATION_TYPE_TOWN_VILLAGE;
		centre.x = ind.x;
		centre.y = ind.y;
		grl_draw_poly(&centre, 4, 7.0f, 45.0f, &shadow);
		grl_draw_poly(&centre, 4, 5.5f, 45.0f, is_town ? &town : &dungeon);
		/* names for those on screen and the eight nearest at the edge,
		 * kept inside the screen */
		if (ind.on_screen || i < 8) {
			g_autofree gchar *label = NULL;
			gint tx;
			gint ty;
			gint tw;

			label = g_strdup_printf("%s %.0f km", p->name, p->distance / 1000.0);
			tw = grl_measure_text(label, 12);
			tx = CLAMP((gint)ind.x + 8, 4, MAX(4, width - tw - 4));
			ty = CLAMP((gint)ind.y - 7, 26, MAX(26, height - 16));
			grl_draw_text(label, tx + 1, ty + 1, 12, &shadow);
			grl_draw_text(label, tx, ty, 12, is_town ? &town : &dungeon);
		}
	}
}

/* --- gaps G8: the far places' impostors --- */

#define IMPOSTORS_KEY "lf-game-travel-impostors"

typedef struct {
	LrgBillboardBatch *batch;
	GrlTexture        *textures[LF_TRAVEL_VIEW_IMPOSTOR_KINDS];
	gboolean           tried;
} Impostors;

static void
impostors_free(gpointer data)
{
	Impostors *imp = (Impostors *)data;
	guint k;

	g_clear_object(&imp->batch);
	for (k = 0; k < LF_TRAVEL_VIEW_IMPOSTOR_KINDS; k++)
		g_clear_object(&imp->textures[k]);
	g_free(imp);
}

void
lf_game_draw_world_travel(
	LfGame       *game,
	const gfloat *eye
){
	g_autoptr(GPtrArray) places = NULL;
	Impostors *imp;
	GrlVector3 camera;
	guint i;

	g_return_if_fail(LF_IS_GAME(game));
	g_return_if_fail(eye != NULL);

	if (game->session == NULL || !view_of(game)->open)
		return;
	imp = (Impostors *)g_object_get_data(G_OBJECT(game), IMPOSTORS_KEY);
	if (imp == NULL) {
		imp = g_new0(Impostors, 1);
		g_object_set_data_full(G_OBJECT(game), IMPOSTORS_KEY, imp, impostors_free);
	}
	if (!imp->tried) {
		guint k;

		/* our own pictures, uploaded once */
		imp->tried = TRUE;
		imp->batch = lrg_billboard_batch_new();
		for (k = 0; k < LF_TRAVEL_VIEW_IMPOSTOR_KINDS; k++) {
			g_autoptr(GrlImage) image = lf_travel_view_impostor_image(k);

			imp->textures[k] = image != NULL ? grl_texture_new_from_image(image) : NULL;
			if (imp->textures[k] != NULL)
				lrg_billboard_batch_set_material_texture(imp->batch, k, imp->textures[k]);
		}
	}
	lrg_billboard_batch_clear(imp->batch);
	/* standing on the far ground; the horizon ring and the near terrain
	 * hide those behind a hill (depth test) */
	places = lf_travel_view_far_places(game->session, LF_TRAVEL_VIEW_FAR_RADIUS);
	for (i = 0; i < places->len; i++) {
		const LfTravelViewPlace *p = (const LfTravelViewPlace *)g_ptr_array_index(places, i);
		GrlVector3 position;
		gfloat width;
		gfloat height;
		guint kind;

		kind = lf_travel_view_impostor_size(p->type, &width, &height);
		if (imp->textures[kind] == NULL)
			continue;
		position.x = p->position[0];
		position.y = p->position[1];
		position.z = p->position[2];
		(void)lrg_billboard_batch_add(imp->batch, kind, &position, width, height);
	}
	if (lrg_billboard_batch_get_count(imp->batch) == 0)
		return;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_billboard_batch_draw(imp->batch, &camera);
}

/* the journey's strip across the top of the screen */
static void
draw_strip(
	LfGame *game,
	gint    width
){
	g_autofree gchar *text = NULL;
	LfJourney *journey;
	LfJourneyState state;
	const gchar *destination;
	GrlColor back;
	GrlColor ink;

	journey = lf_journey_get_for_session(game->session);
	if (journey == NULL)
		return;
	state = lf_journey_get_state(journey);
	destination = lf_journey_get_destination(journey, NULL, NULL);
	if (state == LF_JOURNEY_STATE_TRAVELLING) {
		if (lf_journey_is_accelerated(journey))
			text = g_strdup_printf("Travelling%s%s  x%.0f %s%s  %.1f km to go",
			                       destination != NULL ? " to " : "", destination != NULL ? destination : "",
			                       lf_journey_get_rate(journey),
			                       lf_journey_is_on_road(journey) ? "on the road" : "off the road",
			                       lf_journey_is_holding(journey) ? " (the land is loading)" : "",
			                       lf_journey_get_remaining(journey) / 1000.0);
		else
			text = g_strdup_printf("Following the road  %.1f km to the next junction",
			                       lf_journey_get_remaining(journey) / 1000.0);
	} else if (state == LF_JOURNEY_STATE_STOPPED) {
		text = g_strdup_printf("Journey stopped (%s%s%s): follow-road goes on",
		                       lf_enum_to_nick(LF_TYPE_JOURNEY_STOP, (gint)lf_journey_get_stop(journey)),
		                       lf_journey_get_stop_place(journey) != NULL ? ", " : "",
		                       lf_journey_get_stop_place(journey) != NULL ? lf_journey_get_stop_place(journey) : "");
	} else {
		return;
	}
	back.r = 20; back.g = 16; back.b = 10; back.a = 170;
	ink.r = 240; ink.g = 220; ink.b = 170; ink.a = 255;
	/* the HUD layout's "journey" at the head of the banner band */
	if (game->ui != NULL) {
		(void)lf_ui_hud_pieces_draw_line(game->ui, "journey", text, 3.5f, 0x14100AAAu, 0xF0DCAAFFu);
		return;
	}
	/* centred, clear of the developer overlay at the top left */
	grl_draw_rectangle(0, 0, width, 22, &back);
	grl_draw_text(text, MAX(10, (width - grl_measure_text(text, 14)) / 2), 4, 14, &ink);
}

void
lf_game_draw_ui_travel(
	LfGame *game,
	gint    width,
	gint    height
){
	TravelView *view;

	if (game->session == NULL || (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return;
	view = view_of(game);
	view->width = width;
	view->height = height;
	if (view->open && view->has_view)
		draw_far_places(game, view, width, height);
	draw_strip(game, width);
}
