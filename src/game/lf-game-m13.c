/*
 * lf-game-m13.c - the M13 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U13.1 (professions and fishing, docs/professions/professions.org): the
 * gather nodes of the active space that are ready, drawn as billboards
 * of their table flats (libregnum's LrgBillboardBatch, rebuilt when the
 * professions change); the fish key (press: cast, reel, toggle the
 * repeat; held: the hold repeat), the professions and materials-bag
 * keys.
 */

#include "lf-game-private.h"
#include "professions/lf-professions-private.h"

#include <libregnum.h>

#define M13_DRAW_KEY "lf-game-m13-draw"

/* the node billboards of a game */
typedef struct {
	LrgBillboardBatch *batch;       /* owned */
	GHashTable        *materials;   /* (archive << 8 | record) -> material + 1, -1 + 1 failed */
	LfProfessions     *professions; /* weak pointer while connected */
	gulong             handler;
	gboolean           dirty;
	guint64            built_at;    /* world seconds of the last build (respawns show) */
} NodeDraw;

static void
node_draw_free(gpointer data)
{
	NodeDraw *draw;

	draw = (NodeDraw *)data;
	if (draw->professions != NULL) {
		g_signal_handler_disconnect(draw->professions, draw->handler);
		g_object_remove_weak_pointer(G_OBJECT(draw->professions), (gpointer *)&draw->professions);
	}
	g_clear_object(&draw->batch);
	g_hash_table_unref(draw->materials);
	g_free(draw);
}

static void
on_professions_changed(
	LfProfessions *professions,
	gpointer       user_data
){
	(void)professions;
	((NodeDraw *)user_data)->dirty = TRUE;
}

/* the batch material of a flat texture, -1 when it cannot load */
static gint
material_for(
	NodeDraw *draw,
	LfAssets *assets,
	gint      archive,
	gint      record
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;
	gpointer stored;
	guint key;
	guint material;

	key = ((guint)archive << 8) | ((guint)record & 0xff);
	stored = g_hash_table_lookup(draw->materials, GUINT_TO_POINTER(key));
	if (stored != NULL)
		return MAX(GPOINTER_TO_INT(stored) - 1, -1);
	material = g_hash_table_size(draw->materials);
	texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, 0, TRUE, &error);
	if (texture == NULL) {
		g_debug("professions: TEXTURE.%03d record %d: %s", archive, record, error->message);
		g_hash_table_insert(draw->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER(0));
		return -1;
	}
	lrg_billboard_batch_set_material_texture(draw->batch, material, texture);
	g_hash_table_insert(draw->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER((gint)material + 1));
	return (gint)material;
}

static void
rebuild(
	NodeDraw      *draw,
	LfProfessions *professions,
	LfAssets      *assets
){
	LfProfessionsTable *table;
	guint i;

	lrg_billboard_batch_clear(draw->batch);
	table = lf_professions_get_table(professions);
	for (i = 0; i < lf_professions_get_node_count(professions); i++) {
		g_autoptr(GError) error = NULL;
		const LfPtNode *node;
		const gchar *id;
		GrlVector3 position;
		gfloat feet[3];
		gfloat width;
		gfloat height;
		gboolean ready;
		gint material;

		if (!lf_professions_get_node(professions, i, &id, feet, &ready, NULL) || !ready)
			continue;
		node = lf_professions_table_find_node(table, id);
		if (node == NULL || node->archive < 0)
			continue;
		material = material_for(draw, assets, node->archive, node->record);
		if (material < 0 ||
		    !lf_assets_get_billboard_size(assets, (guint)node->archive, (guint)node->record, &width, &height, &error))
			continue;
		position.x = feet[0];
		position.y = feet[1];
		position.z = feet[2];
		lrg_billboard_batch_add(draw->batch, (guint)material, &position, width, height);
	}
	draw->dirty = FALSE;
	draw->built_at = lf_professions_get_time(professions);
}

void
lf_game_draw_world_m13(
	LfGame       *game,
	const gfloat *eye
){
	LfProfessions *professions;
	NodeDraw *draw;
	GrlVector3 camera;

	if (game->session == NULL)
		return;
	professions = lf_professions_get_for_session(game->session);
	if (professions == NULL || !lf_professions_is_enabled(professions) ||
	    lf_professions_get_node_count(professions) == 0)
		return;
	draw = (NodeDraw *)g_object_get_data(G_OBJECT(game), M13_DRAW_KEY);
	if (draw == NULL) {
		draw = g_new0(NodeDraw, 1);
		draw->batch = lrg_billboard_batch_new();
		draw->materials = g_hash_table_new(g_direct_hash, g_direct_equal);
		draw->dirty = TRUE;
		draw->professions = professions;
		g_object_add_weak_pointer(G_OBJECT(professions), (gpointer *)&draw->professions);
		draw->handler = g_signal_connect(professions, "changed", G_CALLBACK(on_professions_changed), draw);
		g_object_set_data_full(G_OBJECT(game), M13_DRAW_KEY, draw, node_draw_free);
	}
	/* a node that grew back since the last build shows again (an hour's check) */
	if (lf_professions_get_time(professions) >= draw->built_at + 3600)
		draw->dirty = TRUE;
	if (draw->dirty)
		rebuild(draw, professions, lf_session_get_assets(game->session));
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_billboard_batch_draw(draw->batch, &camera);
}

void
lf_game_input_m13(
	LfGame   *game,
	gboolean  ui_consumed
){
	LfFishing *fishing;

	if (game->session == NULL || game->input == NULL)
		return;
	fishing = lf_fishing_get_for_session(game->session);

	/* the window keys toggle their windows */
	if (game->ui != NULL && !ui_consumed) {
		if (lf_input_was_pressed(game->input, "professions") &&
		    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_PROFESSIONS) ||
		     lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_RECIPES)))
			lf_ui_windows_handle_action(game->ui, "professions");
		if (lf_input_was_pressed(game->input, "materials-bag") &&
		    (!lf_ui_windows_any_open(game->ui) || lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_MATERIALS_BAG)))
			lf_ui_windows_handle_action(game->ui, "materials-bag");
	}

	/* the fish key: a craft's strike while the recipes window shows its act */
	if (lf_input_was_pressed(game->input, "fish") && game->ui != NULL &&
	    lf_ui_windows_is_open(game->ui, LF_UI_WINDOW_KIND_RECIPES)) {
		lf_ui_windows_handle_action(game->ui, "fish");
		return;
	}
	if (fishing == NULL || !lf_fishing_is_enabled(fishing))
		return;
	/* any window open stops fishing; otherwise the key casts and reels */
	if (game->ui != NULL && lf_ui_windows_any_open(game->ui)) {
		if (lf_fishing_get_state(fishing) != LF_FISHING_STATE_IDLE)
			lf_fishing_cancel(fishing);
		return;
	}
	if (!ui_consumed && lf_input_was_pressed(game->input, "fish"))
		lf_fishing_press(fishing);
	lf_fishing_set_held(fishing, lf_input_is_down(game->input, "fish"));
}
