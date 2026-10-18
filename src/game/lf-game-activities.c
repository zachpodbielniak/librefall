/*
 * lf-game-activities.c - the activities' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9 (docs/activities/00_index.org): the items lying in the
 * active space, drawn as billboards of their templates' world textures
 * (libregnum's LrgBillboardBatch, rebuilt when the activities change);
 * the windows and texts the activities asked for (a bounty board's
 * window, a gravestone's epitaph in a message box); the "activities"
 * key.
 */

#include "lf-game-private.h"
#include "ui/windows/quest/lf-ui-message-box.h"

#include <libregnum.h>

#define ACTIVITIES_DRAW_KEY "lf-game-activities-draw"

typedef struct {
	LrgBillboardBatch *batch;      /* owned */
	GHashTable        *materials;  /* (archive << 8 | record) -> material + 1, 0 failed */
	LfActivities      *activities; /* weak pointer while connected */
	gulong             handler;
	gboolean           dirty;
	gchar             *space;      /* the space the batch was built for */
} ItemDraw;

static void
item_draw_free(gpointer data)
{
	ItemDraw *draw;

	draw = (ItemDraw *)data;
	if (draw->activities != NULL) {
		g_signal_handler_disconnect(draw->activities, draw->handler);
		g_object_remove_weak_pointer(G_OBJECT(draw->activities), (gpointer *)&draw->activities);
	}
	g_clear_object(&draw->batch);
	g_hash_table_unref(draw->materials);
	g_free(draw->space);
	g_free(draw);
}

static void
on_activities_changed(
	LfActivities *activities,
	gpointer      user_data
){
	(void)activities;
	((ItemDraw *)user_data)->dirty = TRUE;
}

/* the batch material of a flat texture, -1 when it cannot load */
static gint
material_for(
	ItemDraw *draw,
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
	if (g_hash_table_lookup_extended(draw->materials, GUINT_TO_POINTER(key), NULL, &stored))
		return GPOINTER_TO_INT(stored) - 1;
	material = g_hash_table_size(draw->materials);
	texture = lf_assets_get_texture(assets, (guint)archive, (guint)record, 0, TRUE, &error);
	if (texture == NULL) {
		g_debug("activities: TEXTURE.%03d record %d: %s", archive, record, error->message);
		g_hash_table_insert(draw->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER(0));
		return -1;
	}
	lrg_billboard_batch_set_material_texture(draw->batch, material, texture);
	g_hash_table_insert(draw->materials, GUINT_TO_POINTER(key), GINT_TO_POINTER((gint)material + 1));
	return (gint)material;
}

static void
rebuild(
	ItemDraw     *draw,
	LfActivities *activities,
	LfSession    *session
){
	g_autoptr(GPtrArray) items = NULL;
	LfItemTemplateTable *templates;
	LfAssets *assets;
	guint i;

	lrg_billboard_batch_clear(draw->batch);
	draw->dirty = FALSE;
	templates = lf_session_get_item_templates(session);
	assets = lf_session_get_assets(session);
	if (templates == NULL || assets == NULL)
		return;
	items = lf_activities_get_world_items(activities);
	for (i = 0; i < items->len; i++) {
		g_autoptr(GError) error = NULL;
		const LfWorldItem *w = (const LfWorldItem *)g_ptr_array_index(items, i);
		const LfItemTemplate *t;
		GrlVector3 position;
		gfloat width;
		gfloat height;
		gint material;

		t = lf_item_template_table_get_template(templates, lf_item_get_template_index(w->item));
		if (t == NULL || t->world_texture_archive <= 0)
			continue;
		material = material_for(draw, assets, t->world_texture_archive, t->world_texture_record);
		if (material < 0 || !lf_assets_get_billboard_size(assets, (guint)t->world_texture_archive,
		                                                  (guint)t->world_texture_record, &width, &height, &error))
			continue;
		position.x = w->position[0];
		position.y = w->position[1];
		position.z = w->position[2];
		lrg_billboard_batch_add(draw->batch, (guint)material, &position, width, height);
	}
}

void
lf_game_draw_world_activities(
	LfGame       *game,
	const gfloat *eye
){
	g_autofree gchar *space = NULL;
	LfActivities *activities;
	ItemDraw *draw;
	GrlVector3 camera;

	if (game->session == NULL)
		return;
	activities = lf_activities_get_for_session(game->session);
	if (activities == NULL || lf_activities_get_world_item_count(activities) == 0)
		return;
	draw = (ItemDraw *)g_object_get_data(G_OBJECT(game), ACTIVITIES_DRAW_KEY);
	if (draw == NULL) {
		draw = g_new0(ItemDraw, 1);
		draw->batch = lrg_billboard_batch_new();
		draw->materials = g_hash_table_new(g_direct_hash, g_direct_equal);
		draw->dirty = TRUE;
		draw->activities = activities;
		g_object_add_weak_pointer(G_OBJECT(activities), (gpointer *)&draw->activities);
		draw->handler = g_signal_connect(activities, "changed", G_CALLBACK(on_activities_changed), draw);
		g_object_set_data_full(G_OBJECT(game), ACTIVITIES_DRAW_KEY, draw, item_draw_free);
	}
	/* another space: other items */
	space = lf_session_get_world(game->session) != NULL ? lf_world_get_space_key(lf_session_get_world(game->session))
	                                                     : NULL;
	if (g_strcmp0(space, draw->space) != 0) {
		g_free(draw->space);
		draw->space = g_steal_pointer(&space);
		draw->dirty = TRUE;
	}
	if (draw->dirty)
		rebuild(draw, activities, game->session);
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_billboard_batch_draw(draw->batch, &camera);
}

void
lf_game_input_activities(
	LfGame   *game,
	gboolean  ui_consumed
){
	LfActivities *activities;
	LfUiWindowKind kind;
	gchar *text;

	if (game->session == NULL || game->ui == NULL)
		return;
	activities = lf_activities_get_for_session(game->session);
	if (activities == NULL)
		return;

	/* --- what the activities asked for: a window, a text --- */
	if (lf_activities_take_window(activities, &kind))
		lf_ui_windows_open(game->ui, kind);
	text = lf_activities_take_text(activities);
	if (text != NULL) {
		g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
		guint i;

		/* an epitaph reads centred, as a stone is cut */
		for (i = 0; lines[i] != NULL; i++) {
			gchar *centred = g_strconcat("<ce>", lines[i], NULL);

			g_free(lines[i]);
			lines[i] = centred;
		}
		lf_ui_message_box_show(game->ui, (const gchar * const *)lines, NULL, NULL, NULL, NULL);
		g_free(text);
	}

	/* --- the activities key --- */
	if (!ui_consumed && game->input != NULL && lf_input_was_pressed(game->input, "activities"))
		lf_ui_windows_handle_action(game->ui, "activities");
}
