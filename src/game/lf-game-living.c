/*
 * lf-game-living.c - the living world in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.6 (docs/living/roads.org): the bodies of the parties near
 * the player, drawn as the townsfolk are (camera-facing billboards of
 * the walking records by the viewing angle, the idle record at camp,
 * libregnum's LrgBillboardBatch), the caravan's horse with them; and a
 * caravan's trade (#LfLiving::trade-requested) opening the merchant's
 * services on the caravan's shop (its people: talk and sell) or the
 * trade window buying its goods (its wagon, as a shop's shelves).
 * Hostile bands are the engine's own enemies and draw with them.
 */

#include "lf-game-private.h"
#include "entity/lf-npc-private.h"
#include "living/lf-living-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>

#define LIVING_DRAW_KEY   "lf-game-living-draw"
#define TRADER_KEY        "lf-game-living-trader"
#define WALK_FPS          (4.0f)

typedef struct {
	LrgBillboardBatch *batch;      /* owned */
	LfLiving          *living;     /* weak pointer while connected */
	gulong             handler;
	gdouble            anim;       /* seconds of the walk cycle */
} LivingDraw;

static void
living_draw_free(gpointer data)
{
	LivingDraw *draw;

	draw = (LivingDraw *)data;
	if (draw->living != NULL) {
		g_signal_handler_disconnect(draw->living, draw->handler);
		g_object_remove_weak_pointer(G_OBJECT(draw->living), (gpointer *)&draw->living);
	}
	g_clear_object(&draw->batch);
	g_free(draw);
}

/* #LfLiving::trade-requested: the wagon's goods, or the merchant's services */
static void
on_trade_requested(
	LfLiving      *living,
	LfLivingGroup *group,
	gint           building_key,
	gboolean       goods,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfGame *game;
	LfNpc *trader;

	(void)living;
	game = (LfGame *)user_data;
	if (game->ui == NULL)
		return;
	if (goods) {
		if (!lf_ui_trade_window_open(game->ui, LF_TRADE_MODE_BUY, building_key, &error))
			g_debug("living: no trade window: %s", error->message);
		return;
	}

	/* --- the caravan's merchant, kept while the window may use it --- */
	trader = lf_npc_new(LF_NPC_KIND_STATIC, (guint64)(guint)building_key);
	name = g_strdup_printf(LF_TR("Caravan merchant bound for %s"), lf_living_group_get_destination(group));
	lf_npc_set_name(trader, name);
	lf_npc_set_service(trader, LF_NPC_SERVICE_MERCHANT);
	lf_npc_set_building_key(trader, building_key);
	g_object_set_data_full(G_OBJECT(game), TRADER_KEY, trader, g_object_unref);
	if (!lf_ui_merchant_services_open(game->ui, trader, &error))
		g_debug("living: no trade window: %s", error->message);
}

/* the frame count of a billboard record */
static guint
record_frames(
	LfAssets *assets,
	gint      archive,
	gint      record
){
	LfTextureFile *file;
	guint frames;

	file = lf_assets_get_texture_file(assets, (guint)archive, NULL);
	frames = file != NULL && record >= 0 && (guint)record < lf_texture_file_get_record_count(file)
	         ? lf_texture_file_get_frame_count(file, (guint)record) : 1;
	return MAX(frames, 1u);
}

void
lf_game_draw_world_living(
	LfGame       *game,
	const gfloat *eye
){
	GrlVector3 camera;
	GPtrArray *groups;
	LivingDraw *draw;
	LfLiving *living;
	LfAssets *assets;
	guint material;
	guint i;

	if (game->session == NULL)
		return;
	living = lf_living_get_for_session(game->session);
	if (living == NULL)
		return;
	draw = (LivingDraw *)g_object_get_data(G_OBJECT(game), LIVING_DRAW_KEY);
	if (draw == NULL) {
		draw = g_new0(LivingDraw, 1);
		draw->batch = lrg_billboard_batch_new();
		draw->living = living;
		g_object_add_weak_pointer(G_OBJECT(living), (gpointer *)&draw->living);
		draw->handler = g_signal_connect(living, "trade-requested", G_CALLBACK(on_trade_requested), game);
		g_object_set_data_full(G_OBJECT(game), LIVING_DRAW_KEY, draw, living_draw_free);
	}
	groups = lf_living_get_groups(living);
	if (groups->len == 0)
		return;
	assets = lf_session_get_assets(game->session);
	draw->anim += 1.0 / 60.0;
	lrg_billboard_batch_clear(draw->batch);
	material = 0;

	for (i = 0; i < groups->len; i++) {
		LfLivingGroup *group;
		guint b;

		group = (LfLivingGroup *)g_ptr_array_index(groups, i);
		for (b = 0; b < lf_living_group_get_body_count(group); b++) {
			GrlTexture *texture;
			GrlVector3 position;
			GrlRectangle uv;
			gfloat feet[3];
			gfloat yaw;
			gfloat width;
			gfloat height;
			gboolean flip;
			gint archive;
			gint record;
			gint frame;
			guint index;

			if (!lf_living_group_get_body(group, b, feet, &yaw, &archive, &record))
				continue;
			flip = FALSE;
			frame = 0;
			/* walking townsfolk and guards turn with the view, as in town */
			if (record == 0 && archive != 201) {
				lf_npc_mobile_view(lf_npc_view_orientation(feet, yaw, eye), &record, &flip);
				frame = (gint)(draw->anim * WALK_FPS);
			} else if (archive != 201) {
				frame = (gint)draw->anim;
			}
			frame %= (gint)record_frames(assets, archive, record);
			texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, (guint)frame, TRUE, NULL);
			if (texture == NULL ||
			    !lf_assets_get_billboard_size(assets, (guint)archive, (guint)record, &width, &height, NULL))
				continue;
			position.x = feet[0];
			position.y = feet[1];
			position.z = feet[2];
			index = lrg_billboard_batch_add(draw->batch, material, &position, width, height);
			lrg_billboard_batch_set_material_texture(draw->batch, material, texture);
			uv.x = flip ? 1.0f : 0.0f;
			uv.y = 0.0f;
			uv.width = flip ? -1.0f : 1.0f;
			uv.height = 1.0f;
			lrg_billboard_batch_set_uv(draw->batch, index, &uv);
			material++;
		}
	}
	if (lrg_billboard_batch_get_count(draw->batch) == 0)
		return;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	/* gaps G8: receives the sun's shadows and casts next frame */
	lf_lighting_billboard_actor(draw->batch);
	lrg_billboard_batch_draw(draw->batch, &camera);
}
