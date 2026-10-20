/*
 * lf-quest-library.c - loading quests by name from the selected sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Names are matched case-insensitively against NAME.QBN in ARENA2 and
 * NAME.txt in the Daggerfall Unity quest directory.  The qbn+dfu-override
 * mode prefers the text when both exist, so a user can fix one quest by
 * dropping a text file next to the others.
 */

#include "librefall.h"
#include "quest/lf-quest-library.h"
#include "quest/lf-quest-qbn.h"

#include <string.h>

struct _LfQuestLibrary {
	GObject             parent_instance;

	gchar              *arena2;
	gchar              *quests_dir;     /* Daggerfall Unity quest texts */
	LfQuestDfuTables   *tables;
	LfQuestSourceMode   mode;
	GHashTable         *cache;          /* upper-case name -> LfQuest */
};

G_DEFINE_FINAL_TYPE(LfQuestLibrary, lf_quest_library, G_TYPE_OBJECT)

static void
lf_quest_library_finalize(GObject *object)
{
	LfQuestLibrary *self;

	self = LF_QUEST_LIBRARY(object);
	g_free(self->arena2);
	g_free(self->quests_dir);
	g_clear_object(&self->tables);
	g_hash_table_unref(self->cache);
	G_OBJECT_CLASS(lf_quest_library_parent_class)->finalize(object);
}

static void
lf_quest_library_class_init(LfQuestLibraryClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_quest_library_finalize;
}

static void
lf_quest_library_init(LfQuestLibrary *self)
{
	self->cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
}

/* LfL10n::changed: the quests loaded keep their objects but take the new text */
static void
on_l10n_changed(
	LfQuestLibrary *self,
	LfL10n         *l10n
){
	(void)l10n;
	lf_quest_library_relocalize(self);
}

LfQuestLibrary *
lf_quest_library_new(
	const gchar        *arena2,
	const gchar        *dfu_path,
	LfQuestSourceMode   mode,
	GError            **error
){
	g_autoptr(LfQuestLibrary) self = NULL;
	g_autofree gchar *expanded_dfu = NULL;

	/* a leading ~/ is the home directory; the stored option stays as written */
	expanded_dfu = lf_fs_expand_user_path(dfu_path);
	if (expanded_dfu != NULL)
		dfu_path = expanded_dfu;

	self = (LfQuestLibrary *)g_object_new(LF_TYPE_QUEST_LIBRARY, NULL);
	self->mode = mode;
	self->arena2 = g_strdup(arena2);

	if (mode != LF_QUEST_SOURCE_MODE_DFU && arena2 == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "quest source %s needs an ARENA2 directory",
		            lf_enum_to_nick(LF_TYPE_QUEST_SOURCE_MODE, (gint)mode));
		return NULL;
	}
	if (dfu_path != NULL) {
		g_autofree gchar *tables_dir = NULL;

		self->quests_dir = lf_quest_dfu_find_quests_dir(dfu_path);
		tables_dir = lf_quest_dfu_find_tables_dir(dfu_path);
		if (self->quests_dir == NULL || tables_dir == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s is not a Daggerfall Unity install (no Quests and Tables)", dfu_path);
			return NULL;
		}
		self->tables = lf_quest_dfu_tables_new_from_dir(tables_dir, error);
		if (self->tables == NULL)
			return NULL;
	} else if (mode == LF_QUEST_SOURCE_MODE_DFU) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "quest source dfu needs a Daggerfall Unity path");
		return NULL;
	}
	/* G7: a language switch re-texts the quests already loaded */
	g_signal_connect_object(lf_l10n_get_default(), "changed", G_CALLBACK(on_l10n_changed), self,
	                        G_CONNECT_SWAPPED);
	return (LfQuestLibrary *)g_steal_pointer(&self);
}

LfQuestSourceMode
lf_quest_library_get_mode(LfQuestLibrary *self)
{
	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), LF_QUEST_SOURCE_MODE_QBN);
	return self->mode;
}

LfQuestDfuTables *
lf_quest_library_get_tables(LfQuestLibrary *self)
{
	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), NULL);
	return self->tables;
}

/* the Daggerfall Unity text of @name, or NULL */
static gchar *
dfu_file(
	LfQuestLibrary *self,
	const gchar    *name
){
	g_autofree gchar *file = NULL;

	if (self->quests_dir == NULL)
		return NULL;
	file = g_strconcat(name, ".txt", NULL);
	return lf_fs_find_child_ci(self->quests_dir, file);
}

/* the classic logic file of @name, or NULL */
static gchar *
qbn_file(
	LfQuestLibrary *self,
	const gchar    *name
){
	g_autofree gchar *file = NULL;

	if (self->arena2 == NULL)
		return NULL;
	file = g_strconcat(name, ".QBN", NULL);
	return lf_fs_find_child_ci(self->arena2, file);
}

/* which source the mode takes @name from: 'q', 'd' or 0 */
static gchar
pick_source(
	LfQuestLibrary *self,
	const gchar    *name
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *qbn = NULL;

	if (self->mode != LF_QUEST_SOURCE_MODE_QBN)
		dfu = dfu_file(self, name);
	if (self->mode != LF_QUEST_SOURCE_MODE_DFU)
		qbn = qbn_file(self, name);
	if (dfu != NULL && self->mode != LF_QUEST_SOURCE_MODE_QBN)
		return 'd';
	if (qbn != NULL)
		return 'q';
	return 0;
}

gboolean
lf_quest_library_has(
	LfQuestLibrary *self,
	const gchar    *name
){
	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	return pick_source(self, name) != 0;
}

/* adds the stems of @dir's files ending in @suffix (case-insensitive) */
static void
add_stems(
	GHashTable  *names,
	const gchar *dir,
	const gchar *suffix
){
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;
	gsize suffix_len;

	if (dir == NULL)
		return;
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return;
	suffix_len = strlen(suffix);
	while ((entry = g_dir_read_name(handle)) != NULL) {
		gsize len;

		len = strlen(entry);
		if (len > suffix_len && g_ascii_strcasecmp(entry + len - suffix_len, suffix) == 0)
			g_hash_table_add(names, g_ascii_strup(entry, (gssize)(len - suffix_len)));
	}
}

gchar **
lf_quest_library_list(LfQuestLibrary *self)
{
	g_autoptr(GHashTable) names = NULL;
	g_autoptr(GPtrArray) list = NULL;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), NULL);

	names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	if (self->mode != LF_QUEST_SOURCE_MODE_DFU)
		add_stems(names, self->arena2, ".QBN");
	if (self->mode != LF_QUEST_SOURCE_MODE_QBN)
		add_stems(names, self->quests_dir, ".txt");
	list = g_ptr_array_new();
	g_hash_table_iter_init(&iter, names);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(list, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(list, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(list, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&list), FALSE);
}

/*
 * build_quest:
 * @name's quest from its source, with the translation pack's text over it
 * when @localize (M9: Text/Quests/NAME-LOC.txt); not cached.
 */
static LfQuest *
build_quest(
	LfQuestLibrary  *self,
	const gchar     *name,
	gboolean         localize,
	GError         **error
){
	LfQuest *quest;
	gchar source;

	source = pick_source(self, name);
	if (source == 'd') {
		g_autofree gchar *path = NULL;
		g_auto(GStrv) warnings = NULL;
		guint i;

		path = dfu_file(self, name);
		quest = lf_quest_new_from_dfu_file(path, self->tables, 0, &warnings, error);
		for (i = 0; warnings != NULL && warnings[i] != NULL; i++)
			g_debug("quest %s: %s", name, warnings[i]);
	} else if (source == 'q') {
		quest = lf_quest_new_from_arena2(self->arena2, name, error);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no quest %s in the %s sources", name,
		            lf_enum_to_nick(LF_TYPE_QUEST_SOURCE_MODE, (gint)self->mode));
		return NULL;
	}
	if (quest == NULL)
		return NULL;

	/* M9: a translation pack's Text/Quests/NAME-LOC.txt replaces the text */
	if (localize) {
		g_autofree gchar *localized = NULL;

		localized = lf_l10n_get_quest_text(lf_l10n_get_default(), name);
		if (localized != NULL) {
			g_autoptr(GError) local = NULL;

			if (lf_quest_apply_localized(quest, localized, self->tables, &local) < 0)
				g_warning("quest %s: localized text ignored: %s", name, local->message);
		}
	}
	return quest;
}

LfQuest *
lf_quest_library_load(
	LfQuestLibrary  *self,
	const gchar     *name,
	GError         **error
){
	g_autofree gchar *key = NULL;
	LfQuest *quest;

	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	key = g_ascii_strup(name, -1);
	quest = (LfQuest *)g_hash_table_lookup(self->cache, key);
	if (quest != NULL)
		return (LfQuest *)g_object_ref(quest);

	quest = build_quest(self, name, TRUE, error);
	if (quest == NULL)
		return NULL;
	g_hash_table_insert(self->cache, g_steal_pointer(&key), g_object_ref(quest));
	return quest;
}

guint
lf_quest_library_relocalize(LfQuestLibrary *self)
{
	GHashTableIter iter;
	gpointer value;
	guint changed;

	g_return_val_if_fail(LF_IS_QUEST_LIBRARY(self), 0);

	/* the quests the machine holds are these same objects: their display names and
	 * messages are replaced in place, by the text of the language now (the pack's
	 * Text/Quests, else the quest's own) */
	changed = 0;
	g_hash_table_iter_init(&iter, self->cache);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		g_autoptr(LfQuest) fresh = NULL;
		g_autoptr(GError) error = NULL;
		LfQuest *quest;
		guint i;

		quest = LF_QUEST(value);
		fresh = build_quest(self, lf_quest_get_name(quest), TRUE, &error);
		if (fresh == NULL) {
			g_debug("quest %s: not re-texted: %s", lf_quest_get_name(quest), error->message);
			continue;
		}
		lf_quest_set_display_name(quest, lf_quest_get_display_name(fresh));
		for (i = 0; i < lf_quest_get_message_count(fresh); i++) {
			const LfQuestMessage *message;

			message = lf_quest_get_message_at(fresh, i);
			if (message != NULL)
				lf_quest_set_message(quest, message->id, (const gchar * const *)message->lines);
		}
		changed++;
	}
	return changed;
}

static LfQuest *
library_loader(
	LfQuestMachine  *machine,
	const gchar     *name,
	gpointer         user_data,
	GError         **error
){
	(void)machine;
	return lf_quest_library_load(LF_QUEST_LIBRARY(user_data), name, error);
}

void
lf_quest_library_attach(
	LfQuestLibrary *self,
	LfQuestMachine *machine
){
	g_return_if_fail(LF_IS_QUEST_LIBRARY(self));
	g_return_if_fail(LF_IS_QUEST_MACHINE(machine));

	lf_quest_machine_set_loader(machine, library_loader, g_object_ref(self), g_object_unref);
}
