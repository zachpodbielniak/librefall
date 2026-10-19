/*
 * lf-save-upgrade.c - converting whole save directories, describing saves
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion).  Both work without a session: the migrator is
 * the built-in one (lf_save_migrations_new_migrator()), which knows every
 * built-in section, so mod sections pass through at their stored
 * versions.  G7: lf_save_upgrade_directory_with() asks its callback for
 * a migrator with the mods' steps when a slot holds a mod's section (the
 * caller opens a headless session per slot, so the mods register their
 * sections and steps).  A slot is converted completely in memory (read, document,
 * conversion, the states written back) before anything is written; only
 * then the original is kept as <slot>.v<N>.yaml and the slot rewritten
 * atomically, so a failing slot is never touched.
 */

#include "librefall.h"
#include "save/lf-save-file-private.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

/* --- LfSaveUpgradeResult (boxed) --- */

LfSaveUpgradeResult *
lf_save_upgrade_result_copy(const LfSaveUpgradeResult *self)
{
	LfSaveUpgradeResult *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfSaveUpgradeResult *)g_memdup2(self, sizeof(LfSaveUpgradeResult));
	copy->slot = g_strdup(self->slot);
	copy->path = g_strdup(self->path);
	copy->backup = g_strdup(self->backup);
	copy->message = g_strdup(self->message);
	return copy;
}

void
lf_save_upgrade_result_free(LfSaveUpgradeResult *self)
{
	if (self == NULL)
		return;
	g_free(self->slot);
	g_free(self->path);
	g_free(self->backup);
	g_free(self->message);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfSaveUpgradeResult, lf_save_upgrade_result, lf_save_upgrade_result_copy,
                    lf_save_upgrade_result_free)

/* --- one slot --- */

/* marks @result failed with @error's message (consumed) */
static void
fail(
	LfSaveUpgradeResult *result,
	GError              *error
){
	result->status = LF_SAVE_UPGRADE_FAILED;
	result->to_format = result->from_format;
	result->message = g_strdup(error->message);
	g_error_free(error);
}

/*
 * upgrade_slot:
 * Read, convert and validate in memory; then the backup, then the
 * atomic rewrite.  Any failure before the rewrite leaves the file as it
 * was.
 */
static void
upgrade_slot(
	LrgSaveMigrator          *builtin,
	const gchar              *directory,
	LfSaveUpgradeResult      *result,
	LfSaveUpgradeMigratorFunc func,
	gpointer                  user_data
){
	g_autoptr(LrgSaveMigrator) mods = NULL;
	LrgSaveMigrator *migrator;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	g_autofree gchar *backup = NULL;
	LfSaveFileStates states;
	LfSaveFileStates converted;
	GError *error;
	const gchar *description;
	guint32 format;
	gpointer holder;
	GDestroyNotify release;

	holder = NULL;
	release = NULL;
	migrator = builtin;
	memset(&states, 0, sizeof(states));
	memset(&converted, 0, sizeof(converted));
	error = NULL;

	/* --- read and convert in memory --- */
	if (!lf_save_file_read(result->path, &states, &error)) {
		fail(result, error);
		return;
	}
	if (g_variant_lookup(states.state[LF_SAVE_FILE_HEADER], LF_SAVE_FILE_FORMAT_KEY, "u", &format))
		result->from_format = format;
	document = lf_save_file_to_document(&states, &error);
	if (document == NULL) {
		lf_save_file_states_clear(&states);
		fail(result, error);
		return;
	}

	/* --- a mod's section in the slot: the callback's migrator knows the mods' steps --- */
	if (func != NULL) {
		g_autoptr(GPtrArray) mod_sections = g_ptr_array_new_with_free_func(g_free);
		g_auto(GStrv) names = NULL;
		g_autoptr(GError) mod_error = NULL;
		guint i;

		names = lrg_save_document_get_section_names(document);
		for (i = 0; names != NULL && names[i] != NULL; i++) {
			if (!lf_save_file_is_builtin(names[i]) && lf_save_migrations_builtin_version(names[i]) == 0)
				g_ptr_array_add(mod_sections, g_strdup(names[i]));
		}
		g_ptr_array_add(mod_sections, NULL);
		if (mod_sections->len > 1) {
			mods = func(result->slot, (const gchar * const *)mod_sections->pdata, user_data,
			            &holder, &release, &mod_error);
			if (mods != NULL)
				migrator = mods;
			else
				/* the slot still converts, its mod sections stay at their versions */
				g_message("save: %s: the mods' steps are not available (%s); mod sections kept as they are",
				          result->slot, mod_error != NULL ? mod_error->message : "unknown");
		}
	}
	if (!lrg_save_migrator_needs_migration(migrator, document)) {
		lf_save_file_states_clear(&states);
		result->status = LF_SAVE_UPGRADE_CURRENT;
		result->to_format = result->from_format;
		goto out;
	}
	if (!lf_save_file_convert(migrator, document, &applied, &error) ||
	    !lf_save_file_from_document(document, &converted, &error)) {
		lf_save_file_states_clear(&states);
		fail(result, error);
		goto out;
	}

	/* --- keep the original, then rewrite --- */
	if (!g_variant_lookup(states.state[LF_SAVE_FILE_HEADER], "description", "&s", &description))
		description = result->slot;
	if (!lf_save_file_backup(result->path, migrator, &backup, &error) ||
	    !lf_save_file_write(directory, result->slot, description, &converted, &error)) {
		lf_save_file_states_clear(&states);
		lf_save_file_states_clear(&converted);
		fail(result, error);
		goto out;
	}
	lf_save_file_states_clear(&states);
	lf_save_file_states_clear(&converted);
	result->status = LF_SAVE_UPGRADE_CONVERTED;
	result->to_format = lrg_save_migrator_get_current_format(migrator);
	result->steps = applied->len;
	result->backup = (gchar *)g_steal_pointer(&backup);

out:
	/* the migrator (and the steps of its mods) goes before the session that holds them */
	g_clear_object(&mods);
	if (release != NULL)
		release(holder);
}

static gint
compare_results(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0((*(const LfSaveUpgradeResult * const *)a)->slot,
	                 (*(const LfSaveUpgradeResult * const *)b)->slot);
}

gboolean
lf_save_upgrade_directory(
	const gchar  *directory,
	GPtrArray   **results,
	GError      **error
){
	return lf_save_upgrade_directory_with(directory, NULL, NULL, results, error);
}

gboolean
lf_save_upgrade_directory_with(
	const gchar               *directory,
	LfSaveUpgradeMigratorFunc  func,
	gpointer                   user_data,
	GPtrArray                **results,
	GError                   **error
){
	g_autoptr(LrgSaveMigrator) migrator = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GString) failed = NULL;
	const gchar *name;
	guint i;

	g_return_val_if_fail(directory != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (results != NULL)
		*results = NULL;
	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_save_upgrade_result_free);
	if (g_file_test(directory, G_FILE_TEST_EXISTS)) {
		dir = g_dir_open(directory, 0, &local);
		if (dir == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
			return FALSE;
		}
	}

	/* --- every slot file, in name order --- */
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *stem = NULL;
		g_autofree gchar *path = NULL;
		LfSaveUpgradeResult *result;

		if (!g_str_has_suffix(name, LF_SAVE_FILE_SUFFIX))
			continue;
		stem = g_strndup(name, strlen(name) - strlen(LF_SAVE_FILE_SUFFIX));
		if (!lf_save_game_is_valid_slot_name(stem))
			continue;
		path = g_build_filename(directory, name, NULL);
		if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
			continue;
		result = g_new0(LfSaveUpgradeResult, 1);
		result->slot = (gchar *)g_steal_pointer(&stem);
		result->path = (gchar *)g_steal_pointer(&path);
		g_ptr_array_add(all, result);
	}
	g_ptr_array_sort(all, compare_results);

	/* --- each converted on its own --- */
	migrator = lf_save_migrations_new_migrator();
	failed = g_string_new(NULL);
	for (i = 0; i < all->len; i++) {
		LfSaveUpgradeResult *result;

		result = (LfSaveUpgradeResult *)g_ptr_array_index(all, i);
		upgrade_slot(migrator, directory, result, func, user_data);
		if (result->status == LF_SAVE_UPGRADE_FAILED) {
			g_string_append_printf(failed, "%s%s", failed->len > 0 ? ", " : "", result->slot);
			g_message("save: %s not converted: %s", result->path, result->message);
		}
	}

	if (results != NULL)
		*results = (GPtrArray *)g_steal_pointer(&all);
	if (failed->len > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "cannot convert the save slots %s",
		            failed->str);
		return FALSE;
	}
	return TRUE;
}

/* --- describing a save --- */

gchar *
lf_save_describe_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(LrgSaveMigrator) migrator = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(LrgSaveDocument) work = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	g_autoptr(GError) convert_error = NULL;
	g_auto(GStrv) names = NULL;
	GString *out;
	LfSaveFileStates states;
	GVariant *header;
	const gchar *text;
	gint32 level;
	guint i;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	memset(&states, 0, sizeof(states));
	if (!lf_save_file_read(path, &states, error))
		return NULL;
	document = lf_save_file_to_document(&states, error);
	if (document == NULL) {
		lf_save_file_states_clear(&states);
		return NULL;
	}
	migrator = lf_save_migrations_new_migrator();
	out = g_string_new(NULL);

	/* --- who --- */
	header = states.state[LF_SAVE_FILE_HEADER];
	g_string_append_printf(out, "%s\n", path);
	g_string_append_printf(out, "  slot:        %s\n",
	                       g_variant_lookup(header, "slot", "&s", &text) ? text : "?");
	if (g_variant_lookup(header, "description", "&s", &text))
		g_string_append_printf(out, "  description: %s\n", text);
	if (g_variant_lookup(header, "character-name", "&s", &text))
		g_string_append_printf(out, "  character:   %s, level %d\n", text,
		                       g_variant_lookup(header, "level", "i", &level) ? level : 1);
	g_string_append_printf(out, "  format:      %u (this librefall writes %d)\n",
	                       lrg_save_document_get_format_version(document), LF_SAVE_FORMAT_VERSION);

	/* --- every section, stored and current --- */
	g_string_append(out, "  sections:    stored  current\n");
	names = lrg_save_document_get_section_names(document);
	for (i = 0; names[i] != NULL; i++) {
		guint stored;
		guint current;
		g_autofree gchar *stored_text = NULL;
		g_autofree gchar *current_text = NULL;

		stored = lrg_save_document_get_section_version(document, names[i]);
		current = lrg_save_migrator_get_section_version(migrator, names[i]);
		stored_text = stored > 0 ? g_strdup_printf("%u", stored) : g_strdup("-");
		current_text = current > 0 ? g_strdup_printf("%u", current) : g_strdup("mod: kept");
		g_string_append_printf(out, "    %-18s %-7s %s\n", names[i], stored_text, current_text);
	}

	/* --- what a load would do, on a copy --- */
	work = lrg_save_document_copy(document);
	if (!lf_save_file_convert(migrator, work, &applied, &convert_error)) {
		g_string_append_printf(out, "  conversion:  fails: %s\n", convert_error->message);
	} else if (applied->len == 0) {
		g_string_append(out, "  conversion:  none needed\n");
	} else {
		g_string_append_printf(out, "  conversion:  %u step%s\n", applied->len,
		                       applied->len == 1 ? "" : "s");
		for (i = 0; i < applied->len; i++) {
			g_autofree gchar *step = NULL;

			step = lrg_save_migration_to_string((LrgSaveMigration *)g_ptr_array_index(applied, i));
			g_string_append_printf(out, "    %s\n", step);
		}
	}
	lf_save_file_states_clear(&states);
	return g_string_free(out, FALSE);
}
