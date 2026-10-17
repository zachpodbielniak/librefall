/*
 * lf-save-file.c - a save file as data: read, convert, write
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion); the reading and writing moved here from
 * U3.6's lf-save-game.c so the save game, --upgrade-saves and
 * lf-dump save share them.  See lf-save-file-private.h for the layout.
 */

#include "librefall.h"
#include "save/lf-save-file-private.h"
#include "save/lf-save-section-private.h"

#include <errno.h>
#include <string.h>

#include <glib/gstdio.h>

const gchar * const lf_save_file_sections[LF_SAVE_FILE_N_SECTIONS + 1] = {
	"header", "session", "time", "world", "player", "entities", "loot", "actions",
	"hooks", "sections", NULL
};

void
lf_save_file_states_clear(LfSaveFileStates *states)
{
	guint i;

	for (i = 0; i < LF_SAVE_FILE_N_SECTIONS; i++)
		g_clear_pointer(&states->state[i], g_variant_unref);
}

gboolean
lf_save_file_is_builtin(const gchar *name)
{
	return name != NULL && g_strv_contains(lf_save_file_sections, name);
}

gchar *
lf_save_file_slot_path(
	const gchar *directory,
	const gchar *slot
){
	g_autofree gchar *name = NULL;

	name = g_strconcat(slot, LF_SAVE_FILE_SUFFIX, NULL);
	return g_build_filename(directory, name, NULL);
}

/* --- reading --- */

gboolean
lf_save_file_read(
	const gchar       *path,
	LfSaveFileStates  *out,
	GError           **error
){
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError) local = NULL;
	guint i;

	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no save at %s", path);
		return FALSE;
	}
	context = lrg_save_context_new_from_file(path, &local);
	if (context == NULL) {
		g_set_error(error, LF_ERROR,
		            local->domain == G_FILE_ERROR ? LF_ERROR_IO : LF_ERROR_INVALID_DATA,
		            "%s: %s", path, local->message);
		return FALSE;
	}
	if (lrg_save_context_get_version(context) > LF_SAVE_FORMAT_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "%s has save format %u, written by a later librefall; this one reads up "
		            "to %d", path, lrg_save_context_get_version(context), LF_SAVE_FORMAT_VERSION);
		return FALSE;
	}

	for (i = 0; i < LF_SAVE_FILE_N_SECTIONS; i++) {
		g_autoptr(LfSaveSection) section = NULL;
		gboolean ok;

		section = lf_save_section_new(lf_save_file_sections[i], G_VARIANT_TYPE_VARDICT);
		if (!lrg_save_context_enter_section(context, lf_save_file_sections[i])) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s has no \"%s\" section", path, lf_save_file_sections[i]);
			lf_save_file_states_clear(out);
			return FALSE;
		}
		ok = lf_save_section_parse(section, context, error);
		lrg_save_context_leave_section(context);
		if (!ok) {
			g_prefix_error(error, "%s: ", path);
			lf_save_file_states_clear(out);
			return FALSE;
		}
		out->state[i] = g_variant_ref(lf_save_section_get_state(section));
	}
	return TRUE;
}

/* --- the document --- */

/* @header without the version fields (they live in the document) */
static GVariant *
header_without_versions(GVariant *header)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, header);
	g_variant_dict_remove(&dict, LF_SAVE_FILE_FORMAT_KEY);
	g_variant_dict_remove(&dict, LF_SAVE_FILE_VERSIONS_KEY);
	return g_variant_dict_end(&dict);
}

/* the version of @name in the header's map, 0 when it has none */
static guint
version_of(
	GVariant    *versions,
	const gchar *name
){
	guint32 version;

	if (versions == NULL || !g_variant_lookup(versions, name, "u", &version))
		return 0;
	return version;
}

LrgSaveDocument *
lf_save_file_to_document(
	LfSaveFileStates  *states,
	GError           **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) versions = NULL;
	GVariant *header;
	GVariantIter iter;
	const gchar *name;
	GVariant *state;
	guint32 format;
	guint i;

	/* --- the versions --- */
	header = states->state[LF_SAVE_FILE_HEADER];
	if (!g_variant_lookup(header, LF_SAVE_FILE_FORMAT_KEY, "u", &format) || format == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the save header has no format version");
		return NULL;
	}
	versions = g_variant_lookup_value(header, LF_SAVE_FILE_VERSIONS_KEY, NULL);
	if (versions != NULL && !g_variant_is_of_type(versions, G_VARIANT_TYPE("a{su}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the save header's section versions are a %s, not a{su}",
		            g_variant_get_type_string(versions));
		return NULL;
	}

	/* --- the built-in sections, then the registered ones beside them --- */
	document = lrg_save_document_new(format);
	for (i = 0; i < LF_SAVE_FILE_SECTIONS; i++) {
		g_autoptr(GVariant) value = NULL;

		value = i == LF_SAVE_FILE_HEADER ? g_variant_ref_sink(header_without_versions(header))
		                                 : g_variant_ref(states->state[i]);
		lrg_save_document_set_section(document, lf_save_file_sections[i], value,
		                              version_of(versions, lf_save_file_sections[i]));
	}
	g_variant_iter_init(&iter, states->state[LF_SAVE_FILE_SECTIONS]);
	while (g_variant_iter_next(&iter, "{&sv}", &name, &state)) {
		if (lf_save_file_is_builtin(name) || *name == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "the save has a registered section named \"%s\"", name);
			g_variant_unref(state);
			return NULL;
		}
		lrg_save_document_set_section(document, name, state, version_of(versions, name));
		g_variant_unref(state);
	}
	return (LrgSaveDocument *)g_steal_pointer(&document);
}

void
lf_save_file_set_versions(
	LfSaveFileStates *states,
	guint             format,
	GVariant         *versions
){
	GVariantDict dict;
	GVariant *header;

	g_variant_dict_init(&dict, states->state[LF_SAVE_FILE_HEADER]);
	g_variant_dict_insert(&dict, LF_SAVE_FILE_FORMAT_KEY, "u", (guint32)format);
	g_variant_dict_insert_value(&dict, LF_SAVE_FILE_VERSIONS_KEY, versions);
	header = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_clear_pointer(&states->state[LF_SAVE_FILE_HEADER], g_variant_unref);
	states->state[LF_SAVE_FILE_HEADER] = header;
}

gboolean
lf_save_file_from_document(
	LrgSaveDocument   *document,
	LfSaveFileStates  *out,
	GError           **error
){
	g_auto(GStrv) names = NULL;
	g_autoptr(GVariant) versions = NULL;
	GVariantBuilder sections;
	guint i;

	/* --- the built-in sections, each an a{sv} --- */
	for (i = 0; i < LF_SAVE_FILE_SECTIONS; i++) {
		GVariant *state;

		state = lrg_save_document_get_section(document, lf_save_file_sections[i]);
		if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            state == NULL ? "the converted save has no \"%s\" section"
			                          : "the converted save's \"%s\" section is no a{sv}",
			            lf_save_file_sections[i]);
			lf_save_file_states_clear(out);
			return FALSE;
		}
		out->state[i] = g_variant_ref(state);
	}

	/* --- every other one is a registered section --- */
	names = lrg_save_document_get_section_names(document);
	g_variant_builder_init(&sections, G_VARIANT_TYPE_VARDICT);
	for (i = 0; names[i] != NULL; i++) {
		if (lf_save_file_is_builtin(names[i]))
			continue;
		g_variant_builder_add(&sections, "{sv}", names[i],
		                      lrg_save_document_get_section(document, names[i]));
	}
	out->state[LF_SAVE_FILE_SECTIONS] = g_variant_ref_sink(g_variant_builder_end(&sections));

	versions = lrg_save_document_get_versions(document);
	lf_save_file_set_versions(out, lrg_save_document_get_format_version(document), versions);
	return TRUE;
}

gboolean
lf_save_file_convert(
	LrgSaveMigrator   *migrator,
	LrgSaveDocument   *document,
	GPtrArray        **applied,
	GError           **error
){
	g_autoptr(GError) local = NULL;
	gint code;

	if (lrg_save_migrator_migrate_document(migrator, document, applied, &local))
		return TRUE;
	code = LF_ERROR_FAILED;
	if (local->domain == LRG_SAVE_ERROR) {
		switch (local->code) {
		case LRG_SAVE_ERROR_VERSION_MISMATCH:
		case LRG_SAVE_ERROR_MISSING_STEP:
			code = LF_ERROR_INCOMPATIBLE;
			break;
		case LRG_SAVE_ERROR_STEP_FAILED:
		case LRG_SAVE_ERROR_CORRUPT:
			code = LF_ERROR_INVALID_DATA;
			break;
		default:
			break;
		}
	}
	g_set_error(error, LF_ERROR, code, "cannot convert the save: %s", local->message);
	return FALSE;
}

/* --- writing --- */

/*
 * lf_save_file_write:
 * A manager of its own with one LfSaveSection per built-in section; the
 * save vfuncs cannot fail (every state exists before the manager runs).
 */
gboolean
lf_save_file_write(
	const gchar       *directory,
	const gchar       *slot,
	const gchar       *description,
	LfSaveFileStates  *states,
	GError           **error
){
	g_autoptr(LrgSaveManager) manager = NULL;
	g_autoptr(GPtrArray) sections = NULL;
	g_autoptr(GError) local = NULL;
	guint i;

	if (g_mkdir_with_parents(directory, 0755) != 0) {
		gint saved_errno;

		saved_errno = errno;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create the save directory %s: %s",
		            directory, g_strerror(saved_errno));
		return FALSE;
	}
	manager = lrg_save_manager_new();
	lrg_save_manager_set_save_version(manager, LF_SAVE_FORMAT_VERSION);
	lrg_save_manager_set_save_directory(manager, directory);
	sections = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < LF_SAVE_FILE_N_SECTIONS; i++) {
		LfSaveSection *section;

		section = lf_save_section_new(lf_save_file_sections[i], G_VARIANT_TYPE_VARDICT);
		lf_save_section_set_state(section, states->state[i]);
		lrg_save_manager_register(manager, LRG_SAVEABLE(section));
		g_ptr_array_add(sections, section);
	}
	if (!lrg_save_manager_save_with_description(manager, slot, description, &local)) {
		g_autofree gchar *path = lf_save_file_slot_path(directory, slot);

		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

/* --- slot information --- */

/* the LfSaveSlotInfo of a parsed header (NULL when it lacks the basics) */
static LfSaveSlotInfo *
info_from_header(
	GVariant    *header,
	const gchar *path
){
	LfSaveSlotInfo *info;
	const gchar *text;
	gint value;
	gint32 level;
	gint64 when;
	guint32 version;

	if (!g_variant_lookup(header, "slot", "&s", &text))
		return NULL;
	info = g_new0(LfSaveSlotInfo, 1);
	info->slot = g_strdup(text);
	info->path = g_strdup(path);
	info->kind = LF_SAVE_KIND_MANUAL;
	if (g_variant_lookup(header, "kind", "&s", &text) &&
	    lf_enum_from_nick(LF_TYPE_SAVE_KIND, text, &value))
		info->kind = (LfSaveKind)value;
	info->description = g_variant_lookup(header, "description", "&s", &text) ?
	                    g_strdup(text) : g_strdup(info->slot);
	info->character_name = g_variant_lookup(header, "character-name", "&s", &text) ?
	                       g_strdup(text) : g_strdup("");
	if (g_variant_lookup(header, "location-name", "&s", &text))
		info->location_name = g_strdup(text);
	info->space = LF_SPACE_NONE;
	if (g_variant_lookup(header, "space", "&s", &text) &&
	    lf_enum_from_nick(LF_TYPE_SPACE, text, &value))
		info->space = (LfSpace)value;
	info->level = g_variant_lookup(header, "level", "i", &level) ? level : 1;
	info->game_time = g_variant_lookup(header, "game-time", "x", &when) ? when : 0;
	info->real_time = g_variant_lookup(header, "real-time", "x", &when) ? when : 0;
	info->format_version = g_variant_lookup(header, LF_SAVE_FILE_FORMAT_KEY, "u", &version) ?
	                       version : 0;
	return info;
}

LfSaveSlotInfo *
lf_save_file_read_info(
	const gchar  *path,
	GVariant    **versions,
	GError      **error
){
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(LfSaveSection) header = NULL;
	g_autoptr(GError) local = NULL;
	LfSaveSlotInfo *info;
	gboolean ok;

	context = lrg_save_context_new_from_file(path, &local);
	if (context == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s", local->message);
		return NULL;
	}
	header = lf_save_section_new(lf_save_file_sections[LF_SAVE_FILE_HEADER],
	                             G_VARIANT_TYPE_VARDICT);
	if (!lrg_save_context_enter_section(context, lf_save_file_sections[LF_SAVE_FILE_HEADER])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no header section");
		return NULL;
	}
	ok = lf_save_section_parse(header, context, error);
	lrg_save_context_leave_section(context);
	if (!ok)
		return NULL;
	info = info_from_header(lf_save_section_get_state(header), path);
	if (info == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the header names no slot");
		return NULL;
	}
	if (versions != NULL) {
		*versions = g_variant_lookup_value(lf_save_section_get_state(header),
		                                   LF_SAVE_FILE_VERSIONS_KEY, G_VARIANT_TYPE("a{su}"));
		if (*versions == NULL)
			*versions = g_variant_ref_sink(g_variant_new("a{su}", NULL));
	}
	return info;
}

/* --- backups --- */

/* the file differs from what @migrator writes now */
static gboolean
is_outdated(
	LfSaveSlotInfo  *info,
	GVariant        *versions,
	LrgSaveMigrator *migrator
){
	GVariantIter iter;
	const gchar *name;
	guint32 version;

	if (info->format_version != lrg_save_migrator_get_current_format(migrator))
		return TRUE;
	g_variant_iter_init(&iter, versions);
	while (g_variant_iter_next(&iter, "{&su}", &name, &version)) {
		guint current;

		current = lrg_save_migrator_get_section_version(migrator, name);
		if (current != 0 && current != version)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_save_file_backup(
	const gchar      *path,
	LrgSaveMigrator  *migrator,
	gchar           **backup,
	GError          **error
){
	g_autoptr(LfSaveSlotInfo) info = NULL;
	g_autoptr(GVariant) versions = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *stem = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *contents = NULL;
	gsize length;

	if (backup != NULL)
		*backup = NULL;
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return TRUE;
	info = lf_save_file_read_info(path, &versions, &local);
	if (info == NULL || !is_outdated(info, versions, migrator))
		return TRUE;

	/* <slot>.v<N>.yaml: never a slot name, so listings skip it */
	stem = g_str_has_suffix(path, LF_SAVE_FILE_SUFFIX) ?
	       g_strndup(path, strlen(path) - strlen(LF_SAVE_FILE_SUFFIX)) : g_strdup(path);
	target = g_strdup_printf("%s.v%u%s", stem, info->format_version, LF_SAVE_FILE_SUFFIX);
	if (!g_file_test(target, G_FILE_TEST_EXISTS)) {
		if (!g_file_get_contents(path, &contents, &length, &local) ||
		    !g_file_set_contents(target, contents, (gssize)length, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO,
			            "cannot keep the older save %s as %s: %s", path, target, local->message);
			return FALSE;
		}
		g_message("save: kept the format %u save %s as %s", info->format_version, path, target);
	}
	if (backup != NULL)
		*backup = (gchar *)g_steal_pointer(&target);
	return TRUE;
}
