/*
 * lf-game-survival.c - survival in the game window (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The campfires of the active space, drawn as billboards of the survival
 * table's campfire flat (libregnum's LrgBillboardBatch, rebuilt when the
 * survival state changes, its frames stepped through the flat's
 * animation), and the survival keys: survival-use (eat or drink),
 * camp (make camp for eight hours; the rest window shows the count),
 * campfire (light one).  See docs/survival/survival.org.
 */

#include "lf-game-private.h"
#include "survival/lf-survival-private.h"

#include <libregnum.h>
#include <string.h>

#define SURVIVAL_DRAW_KEY   "lf-game-survival-draw"
#define CAMP_HOURS          (8)
#define FLAME_FPS           (8.0)
#define FLAME_FRAMES_MAX    (16)

/* the campfire billboards of a game */
typedef struct {
	LrgBillboardBatch *batch;       /* owned */
	LfSurvival        *survival;    /* weak pointer while connected */
	gulong             handler;
	gboolean           dirty;
	guint              frames;      /* the flat's animation frames, 0 unknown */
	gint               frame;       /* the frame the materials show */
	gboolean           failed;      /* the flat cannot load: draw nothing */
	gdouble            clock;
} FireDraw;

static void
fire_draw_free(gpointer data)
{
	FireDraw *draw;

	draw = (FireDraw *)data;
	if (draw->survival != NULL) {
		g_signal_handler_disconnect(draw->survival, draw->handler);
		g_object_remove_weak_pointer(G_OBJECT(draw->survival), (gpointer *)&draw->survival);
	}
	g_clear_object(&draw->batch);
	g_free(draw);
}

static void
on_survival_changed(
	LfSurvival *survival,
	gpointer    user_data
){
	(void)survival;
	((FireDraw *)user_data)->dirty = TRUE;
}

/* the flame's texture of @frame on material 0 */
static gboolean
set_frame(
	FireDraw       *draw,
	LfAssets       *assets,
	const LfSvFlat *flat,
	guint           frame
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;

	texture = lf_assets_get_texture(assets, (guint)flat->archive, (guint)flat->record, frame, TRUE, &error);
	if (texture == NULL)
		return FALSE;
	lrg_billboard_batch_set_material_texture(draw->batch, 0, texture);
	draw->frame = (gint)frame;
	return TRUE;
}

static void
rebuild(
	FireDraw   *draw,
	LfSurvival *survival,
	LfAssets   *assets
){
	g_autoptr(GError) error = NULL;
	const LfSvFlat *flat;
	gfloat width;
	gfloat height;
	guint i;

	lrg_billboard_batch_clear(draw->batch);
	draw->dirty = FALSE;
	flat = &lf_survival_get_data(survival)->campfire_flat;
	if (draw->frame < 0) {
		if (!set_frame(draw, assets, flat, 0)) {
			g_debug("survival: the campfire flat TEXTURE.%03d record %d does not load", flat->archive,
			        flat->record);
			draw->failed = TRUE;
			return;
		}
		/* count the flame's frames once (the archive's animation) */
		for (draw->frames = 1; draw->frames < FLAME_FRAMES_MAX; draw->frames++) {
			g_autoptr(GError) none = NULL;

			if (lf_assets_get_texture(assets, (guint)flat->archive, (guint)flat->record, draw->frames, TRUE,
			                          &none) == NULL)
				break;
		}
		set_frame(draw, assets, flat, 0);
	}
	if (!lf_assets_get_billboard_size(assets, (guint)flat->archive, (guint)flat->record, &width, &height, &error)) {
		draw->failed = TRUE;
		return;
	}
	for (i = 0; i < lf_survival_get_fire_count(survival); i++) {
		GrlVector3 position;
		gfloat feet[3];

		if (!lf_survival_get_fire(survival, i, feet, NULL))
			continue;
		position.x = feet[0];
		position.y = feet[1];
		position.z = feet[2];
		lrg_billboard_batch_add(draw->batch, 0, &position, width, height);
	}
}

void
lf_game_draw_world_survival(
	LfGame       *game,
	const gfloat *eye
){
	LfSurvival *survival;
	FireDraw *draw;
	GrlVector3 camera;
	guint frame;

	if (game->session == NULL)
		return;
	survival = lf_survival_get_for_session(game->session);
	if (survival == NULL || !lf_survival_is_enabled(survival) || lf_survival_get_fire_count(survival) == 0)
		return;
	draw = (FireDraw *)g_object_get_data(G_OBJECT(game), SURVIVAL_DRAW_KEY);
	if (draw == NULL) {
		draw = g_new0(FireDraw, 1);
		draw->batch = lrg_billboard_batch_new();
		draw->dirty = TRUE;
		draw->frame = -1;
		draw->survival = survival;
		g_object_add_weak_pointer(G_OBJECT(survival), (gpointer *)&draw->survival);
		draw->handler = g_signal_connect(survival, "changed", G_CALLBACK(on_survival_changed), draw);
		g_object_set_data_full(G_OBJECT(game), SURVIVAL_DRAW_KEY, draw, fire_draw_free);
	}
	if (draw->failed)
		return;
	/* the flames flicker through the flat's frames, by the real clock */
	draw->clock = (gdouble)g_get_monotonic_time() / 1000000.0;
	if (draw->frames > 1) {
		frame = (guint)(draw->clock * FLAME_FPS) % draw->frames;
		if ((gint)frame != draw->frame)
			set_frame(draw, lf_session_get_assets(game->session), &lf_survival_get_data(survival)->campfire_flat,
			          frame);
	}
	if (draw->dirty)
		rebuild(draw, survival, lf_session_get_assets(game->session));
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_billboard_batch_draw(draw->batch, &camera);
}

/* a refusal or a result on the HUD */
static void
say(
	LfGame *game,
	GError *error
){
	const gchar *text;

	if (error == NULL)
		return;
	text = error->message;
	if (g_str_has_prefix(text, "survival: "))
		text += strlen("survival: ");
	if (g_str_has_prefix(text, "rest: "))
		text += strlen("rest: ");
	lf_session_post_message(game->session, text);
}

void
lf_game_input_survival(
	LfGame   *game,
	gboolean  ui_consumed
){
	g_autoptr(GError) error = NULL;
	LfSurvival *survival;

	if (game->session == NULL || game->input == NULL || ui_consumed)
		return;
	survival = lf_survival_get_for_session(game->session);
	if (survival == NULL || !lf_survival_is_enabled(survival))
		return;
	if (game->ui != NULL && lf_ui_windows_any_open(game->ui))
		return;
	if (lf_input_was_pressed(game->input, "survival-use")) {
		if (!lf_survival_use(survival, &error))
			say(game, error);
	} else if (lf_input_was_pressed(game->input, "campfire")) {
		if (!lf_survival_place_campfire(survival, &error))
			say(game, error);
	} else if (lf_input_was_pressed(game->input, "camp")) {
		if (!lf_survival_camp(survival, CAMP_HOURS, &error))
			say(game, error);
		else if (game->ui != NULL)
			lf_ui_windows_open(game->ui, LF_UI_WINDOW_KIND_REST);
	}
}
