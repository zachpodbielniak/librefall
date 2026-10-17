/*
 * lf-player-history.c - the character's backstory (the history window)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's PlayerEntity.BackStory
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop): the lines
 * BiogFile.GenerateBackstory() built during character creation, kept
 * with the character and saved with it.
 *
 * The history is attached to its session as object data.  Hook order of
 * a created character: character-created (with "backstory") then
 * new-game; a quick start has no character-created, so new-game clears
 * the history unless character-created filled it just before.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

#define HISTORY_DATA_KEY "lf-player-history"
#define HISTORY_HOOK_OWNER "player-history"
#define HISTORY_STATE_VERSION (1)

struct _LfPlayerHistory {
	GObject     parent_instance;

	GPtrArray  *lines;        /* gchar *, NULL-terminated */
	LfHookBus  *hooks;        /* owned, for the disconnects */
	GArray     *hook_ids;     /* guint */
	gboolean    fresh;        /* character-created filled it */
	gboolean    restored;     /* the running load restored the section */
};

G_DEFINE_FINAL_TYPE(LfPlayerHistory, lf_player_history, G_TYPE_OBJECT)

static void
lf_player_history_dispose(GObject *object)
{
	LfPlayerHistory *self;
	guint i;

	self = LF_PLAYER_HISTORY(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_player_history_parent_class)->dispose(object);
}

static void
lf_player_history_finalize(GObject *object)
{
	LfPlayerHistory *self;

	self = LF_PLAYER_HISTORY(object);
	g_ptr_array_unref(self->lines);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_player_history_parent_class)->finalize(object);
}

static void
lf_player_history_class_init(LfPlayerHistoryClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_player_history_dispose;
	object_class->finalize = lf_player_history_finalize;
}

static void
lf_player_history_init(LfPlayerHistory *self)
{
	self->lines = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(self->lines, NULL);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

/* --- hooks --- */

static gboolean
on_character_created(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPlayerHistory *self;

	self = LF_PLAYER_HISTORY(user_data);
	lf_player_history_set_text(self, lf_hook_event_get_string(event, "backstory"));
	self->fresh = TRUE;
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPlayerHistory *self;

	(void)event;
	self = LF_PLAYER_HISTORY(user_data);
	if (!self->fresh)
		lf_player_history_set_lines(self, NULL);
	self->fresh = FALSE;
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfPlayerHistory *self;

	(void)event;
	self = LF_PLAYER_HISTORY(user_data);
	if (!self->restored)
		lf_player_history_set_lines(self, NULL);
	self->restored = FALSE;
	self->fresh = FALSE;
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_player_history_save_state(LF_PLAYER_HISTORY(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfPlayerHistory *self;

	self = LF_PLAYER_HISTORY(user_data);
	if (!lf_player_history_restore_state(self, state, error))
		return FALSE;
	self->restored = TRUE;
	return TRUE;
}

static void
connect_hook(
	LfPlayerHistory *self,
	LfHookPoint      point,
	LfHookFunc       func
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, HISTORY_HOOK_OWNER, func, self, NULL, -50);
	g_array_append_val(self->hook_ids, id);
}

LfPlayerHistory *
lf_player_history_attach(LfSession *session)
{
	LfPlayerHistory *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_player_history_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfPlayerHistory *)g_object_new(LF_TYPE_PLAYER_HISTORY, NULL);
	g_object_set_data_full(G_OBJECT(session), HISTORY_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_CHARACTER_CREATED, on_character_created);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game);
		connect_hook(self, LF_HOOK_LOAD, on_load);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_PLAYER_HISTORY_SAVE_SECTION, LF_SAVE_VERSION_HISTORY, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfPlayerHistory *
lf_player_history_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfPlayerHistory *)g_object_get_data(G_OBJECT(session), HISTORY_DATA_KEY);
}

/* --- lines --- */

const gchar * const *
lf_player_history_get_lines(LfPlayerHistory *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_HISTORY(self), NULL);

	return (const gchar * const *)self->lines->pdata;
}

guint
lf_player_history_get_line_count(LfPlayerHistory *self)
{
	g_return_val_if_fail(LF_IS_PLAYER_HISTORY(self), 0);

	return self->lines->len - 1;
}

void
lf_player_history_set_lines(
	LfPlayerHistory     *self,
	const gchar * const *lines
){
	guint i;

	g_return_if_fail(LF_IS_PLAYER_HISTORY(self));

	g_ptr_array_set_size(self->lines, 0);
	for (i = 0; lines != NULL && lines[i] != NULL && i < LF_PLAYER_HISTORY_MAX_LINES; i++)
		g_ptr_array_add(self->lines, g_strdup(lines[i]));
	g_ptr_array_add(self->lines, NULL);
}

void
lf_player_history_set_text(
	LfPlayerHistory *self,
	const gchar     *text
){
	g_auto(GStrv) lines = NULL;
	guint n;

	g_return_if_fail(LF_IS_PLAYER_HISTORY(self));

	if (text == NULL || text[0] == '\0') {
		lf_player_history_set_lines(self, NULL);
		return;
	}
	lines = g_strsplit(text, "\n", -1);
	/* a trailing newline leaves an empty last piece: not a line */
	n = g_strv_length(lines);
	if (n > 0 && lines[n - 1][0] == '\0') {
		g_free(lines[n - 1]);
		lines[n - 1] = NULL;
	}
	lf_player_history_set_lines(self, (const gchar * const *)lines);
}

/* --- state --- */

GVariant *
lf_player_history_save_state(LfPlayerHistory *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_PLAYER_HISTORY(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(HISTORY_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "lines",
	                      g_variant_new_strv((const gchar * const *)self->lines->pdata, -1));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_player_history_restore_state(
	LfPlayerHistory  *self,
	GVariant         *state,
	GError          **error
){
	g_autofree const gchar **lines = NULL;
	guint32 version;
	gsize n;

	g_return_val_if_fail(LF_IS_PLAYER_HISTORY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "version", "u", &version) || version != HISTORY_STATE_VERSION ||
	    !g_variant_lookup(state, "lines", "^a&s", &lines)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "history: malformed state");
		return FALSE;
	}
	n = g_strv_length((gchar **)lines);
	if (n > LF_PLAYER_HISTORY_MAX_LINES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "history: %" G_GSIZE_FORMAT " lines",
		            n);
		return FALSE;
	}
	lf_player_history_set_lines(self, (const gchar * const *)lines);
	return TRUE;
}
