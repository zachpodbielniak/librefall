/*
 * lf-game-look.c - U8.8 in the game window: the colour grade of the 3D
 * view, the chosen map pin's beacon, the sense and echo marks, the keys
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The grade: when colour.* is not the identity the 3D pass draws into a
 * render texture of the window's size (retro mode's own low target is
 * graded as well) and lf_game_look_draw_view() draws it to the screen
 * through libregnum's #LrgColorGrade shader; the HUD is drawn after it,
 * ungraded.  The identity grade keeps the classic direct path: nothing
 * changes for a plain run.
 *
 * The sense pulse's and the lever echo's marks are drawn over the 3D
 * view (so through walls) as small diamonds at the projected points,
 * with the view the 3D pass last used.
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define LOOK_VIEW_KEY "lf-game-look-view"
/* M14 (U14.3): the heat haze's own target when a grade follows it */
#define HAZE_TARGET_KEY "lf-game-look-haze-target"

/* the chosen pin's beacon: the cyan of its compass mark */
#define PIN_R (80)
#define PIN_G (215)
#define PIN_B (255)

/* the view of the last 3D pass, for the 2D marks */
typedef struct {
	gboolean valid;
	gfloat   eye[3];
	gfloat   target[3];
	gfloat   fovy;
} LookView;

static LookView *
look_view(LfGame *game)
{
	LookView *view;

	view = (LookView *)g_object_get_data(G_OBJECT(game), LOOK_VIEW_KEY);
	if (view == NULL) {
		view = g_new0(LookView, 1);
		g_object_set_data_full(G_OBJECT(game), LOOK_VIEW_KEY, view, g_free);
	}
	return view;
}

/*
 * current_lut:
 * M14 (U14.1): the lookup table of video.lut-time-of-day and
 * video.colour-lut for the session's hour, weather and space (NULL when
 * both are off or there is no session).
 */
static LrgColorLut *
current_lut(LfGame *game)
{
	LfLookLuts *luts;
	LfWorldTime *clock;
	LfWeatherType weather;
	LfSpace space;
	gboolean time_of_day;
	gdouble hour;

	g_object_get(game->config, "video-lut-time-of-day", &time_of_day, NULL);
	luts = lf_look_luts_get_for_config(game->config);
	if (!time_of_day && lf_look_luts_get_user(luts) == NULL)
		return NULL;

	hour = 12.0;
	weather = LF_WEATHER_TYPE_SUNNY;
	space = LF_SPACE_EXTERIOR;
	if (game->session != NULL) {
		clock = lf_session_get_world_time(game->session);
		if (clock != NULL)
			hour = (gdouble)lf_world_time_get_hour(clock) +
			       (gdouble)lf_world_time_get_minute(clock) / 60.0;
		if (lf_session_get_weather(game->session) != NULL)
			weather = lf_weather_get_weather(lf_session_get_weather(game->session));
		if (lf_session_get_world(game->session) != NULL)
			space = lf_world_get_space(lf_session_get_world(game->session));
	}
	return lf_look_luts_compose(luts, time_of_day, hour, weather, space);
}

/* the effect, following colour.* every frame (cheap: a few properties),
 * with the M14 lookup table after it */
static LrgColorGrade *
current_grade(LfGame *game)
{
	g_autoptr(LfColourGrade) look = NULL;
	g_autoptr(LrgColorLut) lut = NULL;
	gdouble strength;

	look = lf_colour_grade_new_from_config(game->config);
	/* M13 (U13.4): an Oblivion plane burns red */
	if (game->session != NULL && lf_gates_get_for_session(game->session) != NULL)
		lf_gates_apply_look(lf_gates_get_for_session(game->session), look);
	lut = current_lut(game);
	g_object_get(game->config, "video-lut-strength", &strength, NULL);
	if (lf_colour_grade_is_identity(look) && (lut == NULL || strength <= 0.0)) {
		/* keep the effect (and its compiled shader) for a later change */
		return NULL;
	}

	if (game->colour_grade == NULL)
		game->colour_grade = lrg_color_grade_new();
	lf_colour_grade_configure(look, game->colour_grade);
	lrg_color_grade_set_lut(game->colour_grade, lut, (gfloat)strength);
	return game->colour_grade;
}

/* M14 (U14.3): the haze effect when this frame has heat haze */
static LrgHeatHaze *
current_haze(LfGame *game)
{
	LfWorldLook *look;

	look = lf_game_get_world_look(game);
	if (look == NULL || lf_world_look_get_heat_haze(look) <= 0.0)
		return NULL;
	return lf_world_look_get_heat_haze_effect(look);
}

gboolean
lf_game_look_target_size(
	LfGame *game,
	gint    width,
	gint    height,
	gint   *out_width,
	gint   *out_height
){
	if (width <= 0 || height <= 0 || (current_grade(game) == NULL && current_haze(game) == NULL))
		return FALSE;
	*out_width = width;
	*out_height = height;
	return TRUE;
}

gboolean
lf_game_look_draw_view(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest
){
	LrgColorGrade *grade;
	LrgHeatHaze *haze;

	grade = current_grade(game);
	haze = current_haze(game);
	if (grade == NULL && haze == NULL)
		return FALSE;
	if (haze != NULL && grade == NULL) {
		/* M14 (U14.3): the shimmer straight to the screen */
		lrg_heat_haze_draw_texture(haze, texture, source, dest);
		return TRUE;
	}
	if (haze != NULL) {
		GrlRenderTexture *target;
		GrlRectangle full;
		GrlRectangle flipped;
		gint w;
		gint h;

		/* haze first into a target of the destination's size, then
		 * the grade of that (render textures are stored bottom up) */
		w = (gint)dest->width;
		h = (gint)dest->height;
		target = (GrlRenderTexture *)g_object_get_data(G_OBJECT(game), HAZE_TARGET_KEY);
		if (target != NULL && (grl_render_texture_get_width(target) != w ||
		                       grl_render_texture_get_height(target) != h)) {
			g_object_set_data(G_OBJECT(game), HAZE_TARGET_KEY, NULL);
			target = NULL;
		}
		if (target == NULL && w > 0 && h > 0) {
			target = grl_render_texture_new(w, h);
			if (target != NULL && !grl_render_texture_is_valid(target))
				g_clear_object(&target);
			if (target != NULL)
				g_object_set_data_full(G_OBJECT(game), HAZE_TARGET_KEY, target, g_object_unref);
		}
		if (target != NULL) {
			full.x = 0.0f;
			full.y = 0.0f;
			full.width = (gfloat)w;
			full.height = (gfloat)h;
			grl_render_texture_begin(target);
			lrg_heat_haze_draw_texture(haze, texture, source, &full);
			grl_render_texture_end(target);
			flipped = full;
			flipped.height = -(gfloat)h;
			lrg_color_grade_draw_texture(grade, grl_render_texture_get_texture(target), &flipped, dest);
			return TRUE;
		}
	}
	/* draws plainly itself when the shader is missing */
	lrg_color_grade_draw_texture(grade, texture, source, dest);
	return TRUE;
}

void
lf_game_draw_world_look(
	LfGame       *game,
	const gfloat *eye
){
	LrgBeaconShape shape;
	LookView *view;
	LfMapPins *pins;
	gdouble fov;
	gfloat target[3];
	gfloat where[3];

	if (game->session == NULL)
		return;
	g_object_get(game->config, "video-fov", &fov, NULL);
	lf_camera_rig_get_target(game->rig, target);
	view = look_view(game);
	memcpy(view->eye, eye, sizeof(view->eye));
	memcpy(view->target, target, sizeof(view->target));
	view->fovy = (gfloat)fov;
	view->valid = TRUE;
	if (game->ui != NULL)
		lf_ui_explore_set_view(game->ui, eye, target, (gfloat)fov);

	/* the chosen pin's column of light */
	pins = lf_map_pins_get_for_session(game->session);
	if (pins == NULL || lf_map_pins_get_chosen(pins) == 0 ||
	    (game->ui != NULL && lf_ui_windows_any_open(game->ui)) ||
	    !lf_map_pins_resolve(pins, game->session, lf_map_pins_get_chosen(pins), where))
		return;
	if (lrg_beacon_compute(NULL, eye, where, lf_session_get_time(game->session), &shape))
		lrg_beacon_draw(&shape, PIN_R, PIN_G, PIN_B);
}

void
lf_game_input_look(
	LfGame   *game,
	gboolean  ui_consumed
){
	if (game->ui == NULL || game->session == NULL || ui_consumed || game->paused ||
	    lf_ui_windows_any_open(game->ui))
		return;
	if (lf_input_was_pressed(game->input, "map-pin"))
		lf_ui_windows_handle_action(game->ui, "map-pin");
	if (lf_input_was_pressed(game->input, "sense-pulse"))
		lf_ui_windows_handle_action(game->ui, "sense-pulse");
	/* M10 (U10.3): the holdings window and the call */
	if (lf_input_was_pressed(game->input, "holdings"))
		lf_ui_windows_handle_action(game->ui, "holdings");
	if (lf_input_was_pressed(game->input, "call-steed"))
		lf_ui_windows_handle_action(game->ui, "call-steed");
}

/* M13 (U13.5): the estate key also closes an open estate window */
void
lf_game_input_estate(
	LfGame   *game,
	gboolean  ui_consumed
){
	guint kind;

	if (game->ui == NULL || game->session == NULL || ui_consumed || game->paused ||
	    !lf_input_was_pressed(game->input, "estate"))
		return;
	for (kind = LF_UI_WINDOW_KIND_PROPERTY_MARKET; kind <= LF_UI_WINDOW_KIND_LEDGER; kind++)
		if (lf_ui_windows_is_open(game->ui, (LfUiWindowKind)kind))
			break;
	if (lf_ui_windows_any_open(game->ui) && kind > LF_UI_WINDOW_KIND_LEDGER)
		return;
	lf_ui_windows_handle_action(game->ui, "estate");
}

/* the colour of a mark's kind */
static void
mark_colour(
	LfSenseKind  kind,
	GrlColor    *out
){
	switch (kind) {
	case LF_SENSE_KIND_DOOR:
		out->r = 120; out->g = 200; out->b = 255;
		break;
	case LF_SENSE_KIND_MECHANISM:
		out->r = 255; out->g = 170; out->b = 60;
		break;
	case LF_SENSE_KIND_ITEM:
		out->r = 250; out->g = 225; out->b = 90;
		break;
	case LF_SENSE_KIND_MOVED:
	default:
		out->r = 120; out->g = 255; out->b = 140;
		break;
	}
}

/* diamonds at the projected marks that are in front of the camera */
static void
draw_marks(
	LookView  *view,
	GPtrArray *marks,
	gint       width,
	gint       height,
	gfloat     alpha,
	gfloat     size
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	guint i;

	for (i = 0; i < marks->len; i++) {
		const LfSenseMark *mark;
		LrgWaypointIndicator ind;
		GrlVector2 centre;
		GrlColor colour;
		GrlColor edge;

		mark = (const LfSenseMark *)g_ptr_array_index(marks, i);
		if (!lrg_waypoint_indicator_compute(&ind, view->eye, view->target, up, view->fovy,
		                                    (gfloat)width, (gfloat)height, 0.0f, mark->position) ||
		    !ind.on_screen)
			continue;
		mark_colour(mark->kind, &colour);
		colour.a = (guint8)CLAMP(alpha * 255.0f, 0.0f, 255.0f);
		edge.r = 0;
		edge.g = 0;
		edge.b = 0;
		edge.a = colour.a;
		centre.x = ind.x;
		centre.y = ind.y;
		grl_draw_poly(&centre, 4, size + 1.5f, 45.0f, &edge);
		grl_draw_poly(&centre, 4, size, 45.0f, &colour);
	}
}

void
lf_game_draw_ui_look(
	LfGame *game,
	gint    width,
	gint    height
){
	g_autoptr(GPtrArray) marks = NULL;
	g_autoptr(GPtrArray) echoes = NULL;
	LfDungeonSense *sense;
	LookView *view;
	gdouble left;
	gfloat size;

	if (game->session == NULL || (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return;
	view = look_view(game);
	sense = lf_dungeon_sense_get_for_session(game->session);
	if (!view->valid || sense == NULL)
		return;
	size = MAX((gfloat)height / 90.0f, 4.0f);
	/* the pulse fades over its last second */
	left = lf_dungeon_sense_get_reveal_left(sense);
	if (left > 0.0) {
		marks = lf_dungeon_sense_get_marks(sense);
		draw_marks(view, marks, width, height, (gfloat)MIN(left, 1.0) * 0.9f, size);
	}
	echoes = lf_dungeon_sense_get_echoes(sense);
	if (echoes->len > 0)
		draw_marks(view, echoes, width, height, 0.95f, size * 1.4f);
}
