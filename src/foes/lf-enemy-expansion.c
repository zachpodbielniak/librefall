/*
 * lf-enemy-expansion.c - apply our monster-table changes, and add a new
 * id only when the player has supplied its sprite
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). Re-derived. The deltas live only in
 * data/tables/enemy-expansion.yaml and are not a mod's numbers. A new
 * id is a copy of a classic enemy, so nothing new is drawn. The sprite
 * file is a presence gate: the bytes are not read.
 *
 * See docs/entity/enemy-expansion.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <string.h>

static gboolean
require_directory(
	const gchar  *label,
	const gchar  *path,
	gchar       **out_expanded,
	GError      **error
){
	g_autofree gchar *expanded = NULL;
	GDir *dir;
	GError *local;

	expanded = lf_fs_expand_user_path(path);
	local = NULL;
	dir = g_dir_open(expanded, 0, &local);
	if (dir == NULL) {
		if (!g_file_test(expanded, G_FILE_TEST_EXISTS))
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: %s does not exist", label, expanded);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s is not a directory", label, expanded);
		g_clear_error(&local);
		return FALSE;
	}
	g_dir_close(dir);
	if (out_expanded != NULL)
		*out_expanded = g_steal_pointer(&expanded);
	return TRUE;
}

static gboolean
dir_has_name(
	const gchar *directory,
	const gchar *name
){
	GDir *dir;
	const gchar *entry;

	dir = g_dir_open(directory, 0, NULL);
	if (dir == NULL)
		return FALSE;
	while ((entry = g_dir_read_name(dir)) != NULL) {
		if (g_ascii_strcasecmp(entry, name) == 0) {
			g_dir_close(dir);
			return TRUE;
		}
	}
	g_dir_close(dir);
	return FALSE;
}

/*
 * sprite_present:
 * A file at the path; or, the path empty, a file of that name anywhere
 * in the installed enemy-expansion asset pack (@store, see
 * docs/assets/fetching.org), then the same relative name on a mounted
 * bundle.
 */
static gboolean
sprite_present(
	const gchar  *directory,
	LfAssetStore *store,
	LfVfs        *vfs,
	const gchar  *sprite
){
	g_autofree gchar *found = NULL;
	g_autofree gchar *textures = NULL;

	if (sprite == NULL || sprite[0] == '\0')
		return FALSE;
	if (directory != NULL && directory[0] != '\0')
		return dir_has_name(directory, sprite);
	if (store != NULL) {
		g_autofree gchar *in_pack = NULL;

		in_pack = lf_asset_store_find_file(store, LF_ENEMY_EXPANSION_ASSET_PACK, sprite);
		if (in_pack != NULL)
			return TRUE;
	}
	if (vfs == NULL)
		return FALSE;
	found = lf_vfs_find_override(vfs, sprite, NULL);
	if (found != NULL)
		return TRUE;
	textures = g_strdup_printf("Textures/%s", sprite);
	found = lf_vfs_find_override(vfs, textures, NULL);
	return found != NULL;
}

static GVariant *
row_child(
	GVariant *rows,
	gsize     index
){
	g_autoptr(GVariant) boxed = NULL;

	boxed = g_variant_get_child_value(rows, index);
	if (g_variant_is_of_type(boxed, G_VARIANT_TYPE_VARIANT))
		return g_variant_get_variant(boxed);
	return g_variant_ref(boxed);
}

static gboolean
row_int(
	GVariant    *row,
	const gchar *key,
	gint        *out,
	gboolean     required,
	GError     **error
){
	g_autoptr(GVariant) value = NULL;
	gint64 number;

	value = lf_entity_dict_lookup(row, key);
	if (value == NULL) {
		if (!required) {
			*out = 0;
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy expansion: a row is missing \"%s\"", key);
		return FALSE;
	}
	if (!lf_entity_variant_get_int(value, &number)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy expansion: \"%s\" must be an integer", key);
		return FALSE;
	}
	*out = (gint)number;
	return TRUE;
}

static gboolean
read_deltas(
	GVariant *row,
	gint     *id,
	gint     *min_d,
	gint     *max_d,
	gint     *armor_d,
	gint     *copy_of,
	gchar   **sprite,
	gboolean  newcomer,
	GError  **error
){
	g_autoptr(GVariant) sprite_value = NULL;

	if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "enemy expansion: a row is not a mapping");
		return FALSE;
	}
	if (!row_int(row, "id", id, TRUE, error) ||
	    !row_int(row, "min-health-delta", min_d, TRUE, error) ||
	    !row_int(row, "max-health-delta", max_d, TRUE, error) ||
	    !row_int(row, "armor-delta", armor_d, TRUE, error))
		return FALSE;
	*copy_of = -1;
	if (sprite != NULL)
		*sprite = NULL;
	if (!newcomer)
		return TRUE;
	if (!row_int(row, "copy-of", copy_of, TRUE, error))
		return FALSE;
	sprite_value = lf_entity_dict_lookup(row, "sprite");
	if (sprite_value == NULL || !g_variant_is_of_type(sprite_value, G_VARIANT_TYPE_STRING)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy expansion: a new enemy needs a \"sprite\" name");
		return FALSE;
	}
	if (sprite != NULL)
		*sprite = g_variant_dup_string(sprite_value, NULL);
	return TRUE;
}

static GVariant *
sequence_named(
	GVariant     *data,
	const gchar  *key,
	gboolean     *present,
	GError      **error
){
	g_autoptr(GVariant) rows = NULL;

	*present = FALSE;
	rows = lf_entity_dict_lookup(data, key);
	if (rows == NULL)
		return NULL;
	*present = TRUE;
	if (!g_variant_is_of_type(rows, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy expansion: \"%s\" must be a sequence", key);
		return NULL;
	}
	return g_steal_pointer(&rows);
}

/* the first newcomers row, or NULL when the table has none */
static GVariant *
first_newcomer(
	LfTables *tables,
	GError  **error
){
	GVariant *data;
	g_autoptr(GVariant) rows = NULL;
	gboolean present;

	if (!LF_IS_TABLES(tables))
		return NULL;
	data = lf_tables_get_data(tables, LF_ENEMY_EXPANSION_TABLE);
	if (data == NULL || !g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT))
		return NULL;
	rows = sequence_named(data, "newcomers", &present, error);
	if (rows == NULL || g_variant_n_children(rows) == 0)
		return NULL;
	return row_child(rows, 0);
}

gint
lf_enemy_expansion_newcomer_id(LfTables *tables)
{
	g_autoptr(GVariant) row = NULL;
	gint id;
	gint min_d;
	gint max_d;
	gint armor_d;
	gint copy_of;

	row = first_newcomer(tables, NULL);
	if (row == NULL || !read_deltas(row, &id, &min_d, &max_d, &armor_d, &copy_of, NULL, TRUE, NULL))
		return -1;
	return id;
}

gchar *
lf_enemy_expansion_newcomer_sprite(LfTables *tables)
{
	g_autoptr(GVariant) row = NULL;
	g_autofree gchar *sprite = NULL;
	gint id;
	gint min_d;
	gint max_d;
	gint armor_d;
	gint copy_of;

	row = first_newcomer(tables, NULL);
	if (row == NULL ||
	    !read_deltas(row, &id, &min_d, &max_d, &armor_d, &copy_of, &sprite, TRUE, NULL))
		return NULL;
	return g_steal_pointer(&sprite);
}

static gboolean
apply_table(
	LfEnemyCatalog *catalog,
	LfTables       *tables,
	const gchar    *directory,
	LfAssetStore   *store,
	LfVfs          *vfs,
	GError        **error
){
	GVariant *data;
	g_autoptr(GVariant) adjustments = NULL;
	g_autoptr(GVariant) newcomers = NULL;
	gboolean present;
	gboolean skipped;
	gsize n;
	gsize i;

	data = lf_tables_get_data(tables, LF_ENEMY_EXPANSION_TABLE);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "enemy expansion: no \"" LF_ENEMY_EXPANSION_TABLE
		            "\" table");
		return FALSE;
	}
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "enemy expansion: data is not a mapping");
		return FALSE;
	}

	adjustments = sequence_named(data, "adjustments", &present, error);
	if (present && adjustments == NULL)
		return FALSE;
	if (adjustments != NULL) {
		n = g_variant_n_children(adjustments);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) row = NULL;
			gint id;
			gint min_d;
			gint max_d;
			gint armor_d;
			gint copy_of;

			row = row_child(adjustments, i);
			if (!read_deltas(row, &id, &min_d, &max_d, &armor_d, &copy_of, NULL, FALSE, error))
				return FALSE;
			if (!lf_enemy_catalog_adjust(catalog, id, min_d, max_d, armor_d)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "enemy expansion: adjustment id %d is not in the catalog", id);
				return FALSE;
			}
		}
	}

	newcomers = sequence_named(data, "newcomers", &present, error);
	if (present && newcomers == NULL)
		return FALSE;
	skipped = FALSE;
	if (newcomers != NULL) {
		n = g_variant_n_children(newcomers);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) row = NULL;
			g_autofree gchar *sprite = NULL;
			gint id;
			gint min_d;
			gint max_d;
			gint armor_d;
			gint copy_of;

			row = row_child(newcomers, i);
			if (!read_deltas(row, &id, &min_d, &max_d, &armor_d, &copy_of, &sprite, TRUE, error))
				return FALSE;
			if (!sprite_present(directory, store, vfs, sprite)) {
				skipped = TRUE;
				continue;
			}
			if (!lf_enemy_catalog_add_copy(catalog, id, copy_of, min_d, max_d, armor_d)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "enemy expansion: new id %d could not be copied from %d", id, copy_of);
				return FALSE;
			}
		}
	}
	if (skipped)
		g_warning("enemy expansion: foes.expansion is on with no sprites at foes.expansion-path, "
		          "in the enemy-expansion asset pack or in a mounted pack; new enemy ids will not "
		          "spawn (librefall --fetch-assets enemy-expansion)");
	return TRUE;
}

gboolean
lf_enemy_expansion_prepare(
	LfConfig        *config,
	LfVfs           *vfs,
	LfTables        *tables,
	LfEnemyCatalog **catalog,
	GError         **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *expanded = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	gboolean on;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(catalog != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	on = FALSE;
	g_object_get(config, "foes-expansion", &on, "foes-expansion-path", &path, NULL);
	if (!on)
		return TRUE;
	if (path != NULL && path[0] != '\0') {
		if (!require_directory("foes.expansion-path", path, &expanded, error))
			return FALSE;
	} else {
		/* the path empty: the downloaded pack (found nothing when not installed) */
		store = lf_asset_store_new_for_config(config);
	}
	if (*catalog == NULL) {
		if (!LF_IS_TABLES(tables)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "foes.expansion: no enemy tables");
			return FALSE;
		}
		*catalog = lf_enemy_catalog_new(tables, NULL, NULL, error);
		if (*catalog == NULL)
			return FALSE;
	}
	return apply_table(*catalog, tables, expanded, store, vfs, error);
}
