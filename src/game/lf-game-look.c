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
 *
 * M14 (U14.8): the view's post passes run in a fixed order, each into a
 * render texture of the view's own size and the last one to the screen:
 * the heat haze (U14.3), the colour grade with its lookup table (U14.1), the palette (video.palettize, video.dither) and the
 * colour-blind filter (a11y.colour-blind) last, so it corrects what the
 * player finally sees.  video.aspect-correct places the view in a
 * centred 4:3 rectangle (lf_a11y_get_view_frame()) with black bars.
 */

#include "lf-game-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define LOOK_VIEW_KEY "lf-game-look-view"
#define A11Y_VIEW_KEY "lf-game-a11y-view"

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
	/* M21 (U21.6): a ghost sees the world grey */
	if (game->session != NULL && lf_spirit_get_for_session(game->session) != NULL)
		lf_spirit_apply_look(lf_spirit_get_for_session(game->session), look);
	lut = current_lut(game);
	g_object_get(game->config, "video-lut-strength", &strength, NULL);
	if (lf_colour_grade_is_identity(look) && (lut == NULL || strength <= 0.0) &&
	    !lf_game_photo_wants_grade(game)) {
		/* keep the effect (and its compiled shader) for a later change */
		return NULL;
	}

	if (game->colour_grade == NULL)
		game->colour_grade = lrg_color_grade_new();
	lf_colour_grade_configure(look, game->colour_grade);
	lrg_color_grade_set_lut(game->colour_grade, lut, (gfloat)strength);
	/* M21 (U21.5): photo mode's adjustments on top, and its table instead */
	lf_game_photo_adjust_grade(game, game->colour_grade);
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

/* --- M14 (U14.8): the view's frame and its accessibility passes --- */

/* the post passes, in their order */
typedef enum {
	PASS_SHARPEN,   /* gaps G8: first, before any grade changes the contrast */
	PASS_HAZE,
	PASS_GRADE,
	PASS_PALETTE,
	PASS_COLOUR_BLIND,
	PASS_FINISH   /* M21 (U21.5): the photo's vignette and grain */
} PassKind;

/* the effects and the intermediate targets; GPU data, freed with the window */
typedef struct {
	LrgSharpen          *sharpen;
	LrgColorblindFilter *colour_blind;
	LrgPalettize        *palettize;
	LfPalette           *palette;   /* the one the effect holds, nullable */
	GrlRenderTexture    *pass[2];
	LfViewFrame          frame;     /* of this frame's 3D pass */
	gboolean             frame_valid;
	gint                 window[2];
	gchar                passes[64];
} A11yView;

static void
a11y_view_free(gpointer data)
{
	A11yView *view;

	view = (A11yView *)data;
	g_clear_object(&view->sharpen);
	g_clear_object(&view->colour_blind);
	g_clear_object(&view->palettize);
	g_clear_pointer(&view->palette, lf_palette_unref);
	g_clear_object(&view->pass[0]);
	g_clear_object(&view->pass[1]);
	g_free(view);
}

static A11yView *
a11y_view(LfGame *game)
{
	A11yView *view;

	view = (A11yView *)g_object_get_data(G_OBJECT(game), A11Y_VIEW_KEY);
	if (view == NULL) {
		view = g_new0(A11yView, 1);
		g_object_set_data_full(G_OBJECT(game), A11Y_VIEW_KEY, view, a11y_view_free);
	}
	return view;
}

static LrgSharpen *
current_sharpen(
	LfGame   *game,
	A11yView *view
);

gboolean
lf_game_look_view_frame(
	LfGame      *game,
	gint         width,
	gint         height,
	LfViewFrame *out
){
	A11yView *view;
	gboolean target;
	gboolean aspect;
	gdouble scale;
	gint mode;

	mode = LF_RETRO_MODE_OFF;
	scale = 1.0;
	aspect = FALSE;
	g_object_get(game->config, "video-retro-mode", &mode, "video-render-scale", &scale,
	             "video-aspect-correct", &aspect, NULL);
	/* M22 (U22.3): a small box of a --multibox launch draws at its slot's
	 * lower scale (never above the configured one) */
	scale = MIN(scale, lf_game_boxes_render_scale(game));
	target = lf_a11y_get_view_frame(aspect, (LfRetroMode)mode, scale, width, height, out);
	/* M21 (U21.5): photo mode's view is the whole window, in a target of its own */
	if (lf_game_photo_view_frame(game, width, height, out))
		target = TRUE;
	/* a grade or a filter needs the view in a texture of the window's size */
	if (!target && width > 0 && height > 0 &&
	    (current_grade(game) != NULL || current_haze(game) != NULL ||
	     current_sharpen(game, a11y_view(game)) != NULL ||
	     lf_a11y_view_needs_target(game->config))) {
		out->target_width = width;
		out->target_height = height;
		out->point = FALSE;
		target = TRUE;
	}
	view = a11y_view(game);
	view->frame = *out;
	view->frame_valid = TRUE;
	view->window[0] = width;
	view->window[1] = height;
	return target;
}

gboolean
lf_game_look_get_view_rect(
	LfGame       *game,
	gint          width,
	gint          height,
	GrlRectangle *out
){
	A11yView *view;

	view = a11y_view(game);
	if (!view->frame_valid || view->window[0] != width || view->window[1] != height) {
		out->x = 0.0f;
		out->y = 0.0f;
		out->width = (gfloat)width;
		out->height = (gfloat)height;
		return FALSE;
	}
	out->x = view->frame.x;
	out->y = view->frame.y;
	out->width = view->frame.width;
	out->height = view->frame.height;
	return TRUE;
}

gfloat
lf_game_look_get_camera_aspect(LfGame *game)
{
	A11yView *view;

	view = a11y_view(game);
	return view->frame_valid ? view->frame.camera_aspect : 0.0f;
}

const gchar *
lf_game_look_get_passes(LfGame *game)
{
	return a11y_view(game)->passes;
}

void
lf_game_look_shutdown(LfGame *game)
{
	/* the effects' shaders and the targets go while the context lives */
	g_object_set_data(G_OBJECT(game), A11Y_VIEW_KEY, NULL);
}

/* video.palettize: the effect with Daggerfall's palette, NULL when off */
static LrgPalettize *
current_palettize(
	LfGame   *game,
	A11yView *view
){
	LfPalette *palette;
	gboolean on;

	on = FALSE;
	g_object_get(game->config, "video-palettize", &on, NULL);
	if (!on || game->session == NULL)
		return NULL;
	if (view->palettize == NULL)
		view->palettize = lrg_palettize_new();
	/* the palette is set (and the table built) only when it changes */
	palette = lf_assets_get_palette(lf_session_get_assets(game->session), NULL);
	if (palette != view->palette) {
		g_clear_pointer(&view->palette, lf_palette_unref);
		if (palette != NULL)
			view->palette = lf_palette_ref(palette);
		else
			lrg_palettize_clear_palette(view->palettize);
		return lf_a11y_configure_palettize(game->config, palette, view->palettize)
		       ? view->palettize : NULL;
	}
	return lf_a11y_configure_palettize(game->config, NULL, view->palettize) ? view->palettize : NULL;
}

/* gaps G8: video.sharpen, the pass NULL when it is 0 */
static LrgSharpen *
current_sharpen(
	LfGame   *game,
	A11yView *view
){
	gdouble strength;

	strength = 0.0;
	g_object_get(game->config, "video-sharpen", &strength, NULL);
	if (strength <= 0.0)
		return NULL;
	if (view->sharpen == NULL)
		view->sharpen = lrg_sharpen_new();
	lrg_sharpen_set_sharpness(view->sharpen, (gfloat)strength);
	return view->sharpen;
}

/* a11y.colour-blind: the filter, NULL when off */
static LrgColorblindFilter *
current_colour_blind(
	LfGame   *game,
	A11yView *view
){
	gint kind;

	kind = LF_COLOUR_BLIND_OFF;
	g_object_get(game->config, "a11y-colour-blind", &kind, NULL);
	if (kind == LF_COLOUR_BLIND_OFF)
		return NULL;
	if (view->colour_blind == NULL)
		view->colour_blind = lrg_colorblind_filter_new();
	return lf_a11y_configure_colour_blind(game->config, view->colour_blind) ? view->colour_blind : NULL;
}

/* one pass of @texture's @source into @dest of the current target */
static void
draw_pass(
	LfGame             *game,
	A11yView           *view,
	PassKind            kind,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest
){
	/* each draws plainly itself when its shader is missing */
	switch (kind) {
	case PASS_SHARPEN:
		(void)lrg_sharpen_draw_texture(view->sharpen, texture, source, dest);
		break;
	case PASS_HAZE:
		/* M14 (U14.3): the heat shimmer, before the grade */
		lrg_heat_haze_draw_texture(current_haze(game), texture, source, dest);
		break;
	case PASS_GRADE:
		lrg_color_grade_draw_texture(game->colour_grade, texture, source, dest);
		break;
	case PASS_PALETTE:
		lrg_palettize_draw_texture(view->palettize, texture, source, dest);
		break;
	case PASS_FINISH:
		/* the grain moves with the clock (a photo keeps the frame it was taken on) */
		(void)lrg_photo_look_draw_finish(lf_game_photo_finish(game), texture, source, dest,
		                                 (guint)(g_get_monotonic_time() / 33000));
		break;
	case PASS_COLOUR_BLIND:
	default:
		lrg_colorblind_filter_draw_texture(view->colour_blind, texture, source, dest);
		break;
	}
}

/* the intermediate target @i of @width x @height, NULL when unavailable */
static GrlRenderTexture *
pass_target(
	A11yView *view,
	guint     i,
	gint      width,
	gint      height,
	gboolean  point
){
	GrlRenderTexture *rt;

	rt = view->pass[i];
	if (rt != NULL && (grl_render_texture_get_width(rt) != width ||
	                   grl_render_texture_get_height(rt) != height))
		g_clear_object(&view->pass[i]);
	if (view->pass[i] == NULL) {
		view->pass[i] = grl_render_texture_new(width, height);
		if (view->pass[i] == NULL || !grl_render_texture_is_valid(view->pass[i])) {
			g_clear_object(&view->pass[i]);
			return NULL;
		}
	}
	grl_texture_set_filter(grl_render_texture_get_texture(view->pass[i]),
	                       point ? GRL_TEXTURE_FILTER_POINT : GRL_TEXTURE_FILTER_BILINEAR);
	return view->pass[i];
}

/*
 * lf_game_look_draw_view_into:
 * lf_game_look_draw_view() whose last pass draws into @final_target (begun
 * and ended here, after the intermediate passes: render texture modes do
 * not nest), or the screen when it is NULL.  M21: the photo's texture.
 */
gboolean
lf_game_look_draw_view_into(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest,
	GrlRenderTexture   *final_target
){
	static const gchar * const names[6] = { "sharpen", "haze", "grade", "palettize",
	                                        "colour-blind", "finish" };
	A11yView *view;
	PassKind kinds[6];
	GrlTexture *from;
	GrlRectangle src;
	GrlRectangle full;
	gint width;
	gint height;
	guint n;
	guint i;

	view = a11y_view(game);
	n = 0;
	if (current_sharpen(game, view) != NULL)
		kinds[n++] = PASS_SHARPEN;
	if (current_haze(game) != NULL)
		kinds[n++] = PASS_HAZE;
	if (current_grade(game) != NULL)
		kinds[n++] = PASS_GRADE;
	/* M21 (U21.5): the photo's vignette and grain, after the grade */
	if (lf_game_photo_finish(game) != NULL)
		kinds[n++] = PASS_FINISH;
	if (current_palettize(game, view) != NULL)
		kinds[n++] = PASS_PALETTE;
	if (current_colour_blind(game, view) != NULL)
		kinds[n++] = PASS_COLOUR_BLIND;
	view->passes[0] = '\0';
	for (i = 0; i < n; i++) {
		g_strlcat(view->passes, i > 0 ? "," : "", sizeof(view->passes));
		g_strlcat(view->passes, names[kinds[i]], sizeof(view->passes));
	}
	if (n == 0)
		return FALSE;

	/* the palette's dither follows the view's pixels where it is drawn */
	width = MAX((gint)fabsf(source->width), 1);
	height = MAX((gint)fabsf(source->height), 1);
	if (view->palettize != NULL)
		lrg_palettize_set_dither_scale(view->palettize,
		                               kinds[n - 1] == PASS_PALETTE ? MAX(dest->width / (gfloat)width, 1.0f)
		                                                            : 1.0f);

	from = texture;
	src = *source;
	full.x = 0.0f;
	full.y = 0.0f;
	full.width = (gfloat)width;
	full.height = (gfloat)height;
	for (i = 0; i + 1 < n; i++) {
		GrlRenderTexture *rt;
		g_autoptr(GrlColor) black = NULL;

		rt = pass_target(view, i % 2, width, height, view->frame_valid && view->frame.point);
		if (rt == NULL)
			break;
		black = grl_color_new(0, 0, 0, 255);
		grl_render_texture_begin(rt);
		grl_draw_clear_background(black);
		draw_pass(game, view, kinds[i], from, &src, &full);
		grl_render_texture_end(rt);
		/* render textures are stored bottom up */
		from = grl_render_texture_get_texture(rt);
		src.x = 0.0f;
		src.y = 0.0f;
		src.width = (gfloat)width;
		src.height = -(gfloat)height;
	}
	/* the last pass (or, without a target, the one reached) to the screen */
	if (final_target != NULL)
		grl_render_texture_begin(final_target);
	draw_pass(game, view, kinds[MIN(i, n - 1)], from, &src, dest);
	if (final_target != NULL)
		grl_render_texture_end(final_target);
	return TRUE;
}

gboolean
lf_game_look_draw_view(
	LfGame             *game,
	GrlTexture         *texture,
	const GrlRectangle *source,
	const GrlRectangle *dest
){
	return lf_game_look_draw_view_into(game, texture, source, dest, NULL);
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
	/* G7: the list of the map pins (unbound until the player binds it) */
	if (lf_input_was_pressed(game->input, "map-pins"))
		lf_ui_windows_handle_action(game->ui, "map-pins");
	/* M10 (U10.3): the holdings window and the call */
	if (lf_input_was_pressed(game->input, "holdings"))
		lf_ui_windows_handle_action(game->ui, "holdings");
	if (lf_input_was_pressed(game->input, "call-steed"))
		lf_ui_windows_handle_action(game->ui, "call-steed");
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
	case LF_SENSE_KIND_LEVER:
		out->r = 255; out->g = 110; out->b = 200;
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

/* M13 (U13.5): the estate key also closes an open estate window */
void
lf_game_input_estate(
	LfGame   *game,
	gboolean  ui_consumed
){
	guint kind;

	/* M13 gaps (U13.11): the move mode, in the world (no window open) */
	if (game->session != NULL && !ui_consumed && !game->paused && lf_input_was_pressed(game->input, "furniture-move") &&
	    (game->ui == NULL || !lf_ui_windows_any_open(game->ui)) && lf_estate_get_for_session(game->session) != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_estate_carry_furniture(lf_estate_get_for_session(game->session), &error))
			lf_session_post_message(game->session, error->message);
		return;
	}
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
