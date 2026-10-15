/*
 * lf-save-game.c - save slots: quicksave, quickload, autosave, manual
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.6's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <string.h>

/* --- LfSaveSlotInfo (boxed) --- */

LfSaveSlotInfo *
lf_save_slot_info_copy(const LfSaveSlotInfo *self)
{
	LfSaveSlotInfo *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfSaveSlotInfo *)g_memdup2(self, sizeof(LfSaveSlotInfo));
	copy->slot = g_strdup(self->slot);
	copy->description = g_strdup(self->description);
	copy->character_name = g_strdup(self->character_name);
	copy->location_name = g_strdup(self->location_name);
	copy->path = g_strdup(self->path);
	return copy;
}

void
lf_save_slot_info_free(LfSaveSlotInfo *self)
{
	if (self == NULL)
		return;
	g_free(self->slot);
	g_free(self->description);
	g_free(self->character_name);
	g_free(self->location_name);
	g_free(self->path);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfSaveSlotInfo, lf_save_slot_info, lf_save_slot_info_copy, lf_save_slot_info_free)

/* --- LfSaveGame --- */

typedef struct {
	LfSaveSectionSave save_func;
	LfSaveSectionLoad load_func;
	gpointer          user_data;
	GDestroyNotify    destroy;
} Section;

static void
section_free(gpointer data)
{
	Section *section;

	section = (Section *)data;
	if (section->destroy != NULL)
		section->destroy(section->user_data);
	g_free(section);
}

struct _LfSaveGame {
	GObject     parent_instance;

	LfSession  *session;     /* weak: the session owns the save game */
	gchar      *directory;
	GHashTable *sections;    /* name -> Section (owned) */
	gboolean    loading;
};

G_DEFINE_FINAL_TYPE(LfSaveGame, lf_save_game, G_TYPE_OBJECT)

enum {
	SIGNAL_SAVED,
	SIGNAL_LOADED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* built-in section names a registration may not take */
static const gchar * const builtin_sections[] = {
	"header", "session", "time", "world", "player", "entities", "loot", "actions",
	"hooks", "sections", NULL
};

static void
lf_save_game_dispose(GObject *object)
{
	LfSaveGame *self;

	self = LF_SAVE_GAME(object);
	g_clear_weak_pointer(&self->session);
	if (self->sections != NULL)
		g_hash_table_remove_all(self->sections);
	G_OBJECT_CLASS(lf_save_game_parent_class)->dispose(object);
}

static void
lf_save_game_finalize(GObject *object)
{
	LfSaveGame *self;

	self = LF_SAVE_GAME(object);
	g_free(self->directory);
	g_hash_table_unref(self->sections);
	G_OBJECT_CLASS(lf_save_game_parent_class)->finalize(object);
}

static void
lf_save_game_class_init(LfSaveGameClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_save_game_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_save_game_finalize;

	/**
	 * LfSaveGame::saved:
	 * @save: the save game
	 * @slot: the slot written
	 */
	signals[SIGNAL_SAVED] = g_signal_new("saved", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * LfSaveGame::loaded:
	 * @save: the save game
	 * @slot: the slot restored
	 */
	signals[SIGNAL_LOADED] = g_signal_new("loaded", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_save_game_init(LfSaveGame *self)
{
	self->sections = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, section_free);
}

/* implemented by the contract (the session owns one) */
LfSaveGame *
lf_save_game_new(LfSession *session)
{
	LfSaveGame *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfSaveGame *)g_object_new(LF_TYPE_SAVE_GAME, NULL);
	g_set_weak_pointer(&self->session, session);
	lf_save_game_set_directory(self, NULL);
	return self;
}

gchar *
lf_save_game_default_directory(void)
{
	return g_build_filename(g_get_user_data_dir(), "librefall", "saves", NULL);
}

const gchar *
lf_save_game_get_directory(LfSaveGame *self)
{
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);

	return self->directory;
}

/* NULL reads saves.dir, whose NULL is the XDG default */
void
lf_save_game_set_directory(
	LfSaveGame  *self,
	const gchar *directory
){
	g_autofree gchar *configured = NULL;

	g_return_if_fail(LF_IS_SAVE_GAME(self));

	g_free(self->directory);
	if (directory != NULL) {
		self->directory = g_strdup(directory);
		return;
	}
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), "saves-dir", &configured, NULL);
	self->directory = configured != NULL ? (gchar *)g_steal_pointer(&configured)
	                                     : lf_save_game_default_directory();
}

/* the rule is the contract's: main.c validates --load with it */
gboolean
lf_save_game_is_valid_slot_name(const gchar *slot)
{
	const gchar *c;
	gsize length;

	if (slot == NULL)
		return FALSE;
	length = strlen(slot);
	if (length == 0 || length > 64)
		return FALSE;
	for (c = slot; *c != '\0'; c++) {
		if (!g_ascii_isalnum(*c) && *c != '-' && *c != '_')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_save_game_register_section(
	LfSaveGame        *self,
	const gchar       *name,
	LfSaveSectionSave  save_func,
	LfSaveSectionLoad  load_func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	Section *section;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(save_func != NULL && load_func != NULL, FALSE);

	if (g_strv_contains(builtin_sections, name) ||
	    g_hash_table_contains(self->sections, name))
		return FALSE;
	section = g_new0(Section, 1);
	section->save_func = save_func;
	section->load_func = load_func;
	section->user_data = user_data;
	section->destroy = destroy;
	g_hash_table_insert(self->sections, g_strdup(name), section);
	return TRUE;
}

gboolean
lf_save_game_unregister_section(
	LfSaveGame  *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	return g_hash_table_remove(self->sections, name);
}

gboolean
lf_save_game_is_loading(LfSaveGame *self)
{
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);

	return self->loading;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_save(
	LfSaveGame   *self,
	const gchar  *slot,
	LfSaveKind    kind,
	const gchar  *description,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	(void)slot;
	(void)kind;
	(void)description;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_save is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_load(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	(void)slot;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_load is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_quicksave(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_quicksave is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_quickload(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_quickload is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_autosave(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_autosave is not implemented yet (M3 unit U3.6)");
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
GPtrArray *
lf_save_game_list_slots(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_list_slots is not implemented yet (M3 unit U3.6)");
	return NULL;
}

/* M3 contract stub: U3.6 implements it */
GPtrArray *
lf_save_game_list_directory(
	const gchar  *directory,
	GError      **error
){
	(void)directory;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_list_directory is not implemented yet (M3 unit U3.6)");
	return NULL;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_slot_exists(
	LfSaveGame  *self,
	const gchar *slot
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	(void)slot;
	return FALSE;
}

/* M3 contract stub: U3.6 implements it */
gboolean
lf_save_game_delete_slot(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	(void)slot;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_save_game_delete_slot is not implemented yet (M3 unit U3.6)");
	return FALSE;
}
