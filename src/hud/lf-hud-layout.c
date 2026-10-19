/*
 * lf-hud-layout.c - where the HUD's pieces sit, and the file that keeps it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  An LrgHudLayout plus, per piece, its frame name and
 * whether the layout places it.  Every mutator the player reaches saves
 * the file afterwards (learning defaults does not).
 */

#include "librefall.h"

#include <libregnum.h>

typedef struct {
	gchar    *frame;
	gboolean  placed;
} Piece;

struct _LfHudLayout {
	GObject       parent_instance;

	LrgHudLayout *model;    /* owned */
	GHashTable   *pieces;   /* id -> Piece * */
	gchar        *path;
};

G_DEFINE_FINAL_TYPE(LfHudLayout, lf_hud_layout, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the built-in pieces, in the editor's order */
static const struct {
	const gchar  *id;
	const gchar  *label;
	const gchar  *frame;
	gboolean      placed;
	LrgHudAnchor  anchor;
	gfloat        x;
	gfloat        y;
} builtin_pieces[] = {
	{ "compass", "Compass", "HudCompass", FALSE, LRG_HUD_ANCHOR_BOTTOM_RIGHT, 0.0f, 0.0f },
	{ "vitals", "Vitals", "HudVitals", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f },
	{ "messages", "Messages", "HudMessages", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f },
	{ "mode-icon", "Mode icon", "HudModeIcon", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f },
	{ "quest-tracker", "Quest tracker", "HudQuestTracker", FALSE, LRG_HUD_ANCHOR_TOP_RIGHT, 0.0f, 0.0f },
	{ "quest-herald", "Herald", "HudQuestHerald", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f },
	{ "action-bars", "Action bars", "HudActionBars", FALSE, LRG_HUD_ANCHOR_BOTTOM, 0.0f, 0.0f },
	{ "world-tooltip", "Tooltip", "HudWorldTooltip", TRUE, LRG_HUD_ANCHOR_CENTER, 0.0f, 32.0f },
	{ "quick-loot", "Quick loot", "HudQuickLoot", TRUE, LRG_HUD_ANCHOR_CENTER, 100.0f, -8.0f },
	{ "target-frame", "Target", "HudTargetFrame", TRUE, LRG_HUD_ANCHOR_TOP, 0.0f, 30.0f },
	{ "pickup-feed", "Pickups", "HudPickupFeed", TRUE, LRG_HUD_ANCHOR_BOTTOM_RIGHT, -4.0f, -34.0f },
	{ "mode-wheel", "Mode wheel", "HudModeWheel", TRUE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f },
	/* G7: the achievement toast, and the character windows that open over the view:
	 * registered only (their own code's default position stands until the player
	 * moves them; the default regions and priorities are the modern UI's) */
	{ "achievement-toast", "Achievement toast", "HudAchievementToastBox", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f },
	{ "skills-window", "Skills window", "SkillsWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f },
	{ "reputation-window", "Reputation window", "ReputationWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f },
	{ "achievements-window", "Achievements window", "AchievementsWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f }
};

static void
piece_free(gpointer data)
{
	Piece *piece;

	piece = (Piece *)data;
	g_free(piece->frame);
	g_free(piece);
}

static void
on_model_changed(
	LrgHudLayout *model,
	const gchar  *piece_id,
	gpointer      user_data
){
	(void)model;
	g_signal_emit(LF_HUD_LAYOUT(user_data), signals[SIGNAL_CHANGED], 0, piece_id);
}

static void
lf_hud_layout_dispose(GObject *object)
{
	LfHudLayout *self;

	self = LF_HUD_LAYOUT(object);
	if (self->model != NULL)
		g_signal_handlers_disconnect_by_data(self->model, self);
	g_clear_object(&self->model);
	G_OBJECT_CLASS(lf_hud_layout_parent_class)->dispose(object);
}

static void
lf_hud_layout_finalize(GObject *object)
{
	LfHudLayout *self;

	self = LF_HUD_LAYOUT(object);
	g_hash_table_unref(self->pieces);
	g_free(self->path);
	G_OBJECT_CLASS(lf_hud_layout_parent_class)->finalize(object);
}

static void
lf_hud_layout_class_init(LfHudLayoutClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_hud_layout_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_hud_layout_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_hud_layout_init(LfHudLayout *self)
{
	guint i;

	self->model = lrg_hud_layout_new();
	self->pieces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, piece_free);
	g_signal_connect(self->model, "changed", G_CALLBACK(on_model_changed), self);
	for (i = 0; i < G_N_ELEMENTS(builtin_pieces); i++)
		lf_hud_layout_add_piece(self, builtin_pieces[i].id, builtin_pieces[i].label,
		                        builtin_pieces[i].frame, builtin_pieces[i].placed,
		                        builtin_pieces[i].anchor, builtin_pieces[i].x, builtin_pieces[i].y);
}

LfHudLayout *
lf_hud_layout_new(void)
{
	return (LfHudLayout *)g_object_new(LF_TYPE_HUD_LAYOUT, NULL);
}

gpointer
lf_hud_layout_get_model(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return self->model;
}

gboolean
lf_hud_layout_add_piece(
	LfHudLayout  *self,
	const gchar  *piece_id,
	const gchar  *label,
	const gchar  *frame_name,
	gboolean      placed,
	gint          anchor,
	gfloat        x,
	gfloat        y
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (frame_name == NULL || *frame_name == '\0' || piece_id == NULL ||
	    g_hash_table_contains(self->pieces, piece_id))
		return FALSE;
	if (!lrg_hud_layout_add_piece(self->model, piece_id, label, (LrgHudAnchor)anchor, x, y))
		return FALSE;
	piece = g_new0(Piece, 1);
	piece->frame = g_strdup(frame_name);
	piece->placed = placed != FALSE;
	g_hash_table_insert(self->pieces, g_strdup(piece_id), piece);
	return TRUE;
}

gchar **
lf_hud_layout_get_pieces(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return lrg_hud_layout_get_pieces(self->model);
}

const gchar *
lf_hud_layout_get_frame_name(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	piece = piece_id != NULL ? (Piece *)g_hash_table_lookup(self->pieces, piece_id) : NULL;
	return piece != NULL ? piece->frame : NULL;
}

const gchar *
lf_hud_layout_find_by_frame(
	LfHudLayout *self,
	const gchar *frame_name
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);

	if (frame_name == NULL)
		return NULL;
	g_hash_table_iter_init(&iter, self->pieces);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_strcmp0(((Piece *)value)->frame, frame_name) == 0)
			return (const gchar *)key;
	}
	return NULL;
}

gboolean
lf_hud_layout_is_placed(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	piece = piece_id != NULL ? (Piece *)g_hash_table_lookup(self->pieces, piece_id) : NULL;
	return piece != NULL && piece->placed;
}

gboolean
lf_hud_layout_learn_default(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
){
	g_autoptr(LrgHudLayout) scratch = NULL;
	LrgHudAnchor anchor;
	gfloat x;
	gfloat y;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_has_piece(self->model, piece_id) || lf_hud_layout_is_placed(self, piece_id))
		return FALSE;
	/* the anchor a drag to this rectangle would choose (a scratch layout) */
	scratch = lrg_hud_layout_new();
	lrg_hud_layout_add_piece(scratch, "piece", NULL, LRG_HUD_ANCHOR_TOP_LEFT, 0.0f, 0.0f);
	if (!lrg_hud_layout_place_rect(scratch, "piece", left, top, width, height, canvas_width, canvas_height))
		return FALSE;
	lrg_hud_layout_get_position(scratch, "piece", &anchor, &x, &y);
	return lrg_hud_layout_set_default(self->model, piece_id, anchor, x, y);
}

/* writes the file after a change of the player's (warnings only) */
static void
autosave(LfHudLayout *self)
{
	g_autoptr(GError) error = NULL;

	if (self->path != NULL && !lf_hud_layout_save(self, &error))
		g_warning("HUD layout: %s", error->message);
}

gboolean
lf_hud_layout_get_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint         *anchor,
	gfloat       *x,
	gfloat       *y
){
	LrgHudAnchor value;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_get_position(self->model, piece_id, &value, x, y))
		return FALSE;
	if (anchor != NULL)
		*anchor = (gint)value;
	return TRUE;
}

gboolean
lf_hud_layout_set_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint          anchor,
	gfloat        x,
	gfloat        y
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_position(self->model, piece_id, (LrgHudAnchor)anchor, x, y))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_move_by(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_move_by(self->model, piece_id, dx, dy))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_place_rect(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_place_rect(self->model, piece_id, left, top, width, height, canvas_width,
	                               canvas_height))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_is_modified(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_is_modified(self->model, piece_id);
}

gboolean
lf_hud_layout_set_locked(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     locked
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_locked(self->model, piece_id, locked))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_get_locked(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_get_locked(self->model, piece_id);
}

gboolean
lf_hud_layout_set_hidden(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     hidden
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_hidden(self->model, piece_id, hidden))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_get_hidden(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_get_hidden(self->model, piece_id);
}

gboolean
lf_hud_layout_reset(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (piece_id == NULL)
		lrg_hud_layout_reset_all(self->model);
	else if (!lrg_hud_layout_reset(self->model, piece_id))
		return FALSE;
	autosave(self);
	return TRUE;
}

const gchar *
lf_hud_layout_get_path(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return self->path;
}

void
lf_hud_layout_set_path(
	LfHudLayout *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_HUD_LAYOUT(self));

	g_free(self->path);
	self->path = g_strdup(path);
}

gboolean
lf_hud_layout_load(
	LfHudLayout  *self,
	GError      **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->path == NULL)
		return TRUE;
	if (lrg_hud_layout_load_from_file(self->model, self->path, &local))
		return TRUE;
	g_set_error(error, LF_ERROR,
	            g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED) ? LF_ERROR_INCOMPATIBLE
	            : g_error_matches(local, G_IO_ERROR, G_IO_ERROR_INVALID_DATA) ? LF_ERROR_INVALID_DATA
	            : LF_ERROR_IO,
	            "%s", local->message);
	return FALSE;
}

gboolean
lf_hud_layout_save(
	LfHudLayout  *self,
	GError      **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->path == NULL)
		return TRUE;
	if (lrg_hud_layout_save_to_file(self->model, self->path, &local))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->path, local->message);
	return FALSE;
}
