/*
 * lf-world-packs.c - switches for the player's world packs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The check is a name scan.  Location files are named for the place
 * (locationnew-Northwatch-16.json), not for the mod, so the signal is
 * the pack's published file or directory name, a mounted .dfmod owner,
 * or a world-data key that carries that name.  Matching drops every
 * character that is not a letter or a digit and compares the rest, so
 * "World of Daggerfall.dfmod" and "WorldOfDaggerfall" are the same pack.
 * "windmills" does not match a block named WINDMILL.
 */

#include "librefall.h"

#include <string.h>

/* one pack the switches know */
typedef struct {
	const gchar *property; /* NULL when this row is not itself a switch */
	const gchar *title;
	const gchar *needle;
	const gchar *needle_also; /* a second accepted spelling, or NULL */
	const gchar *asset_id;    /* the asset-packs catalogue id, or NULL */
	gboolean     when_present; /* on, and a missing pack does not fail the session */
} PackName;

/* the switches, in the order a missing pack is reported */
static const PackName switch_packs[] = {
	{ "world-pack-world-of-daggerfall", "World of Daggerfall", "worldofdaggerfall", NULL, "world-of-daggerfall", FALSE },
	{ "world-pack-beautiful-cities", "Beautiful Cities", "beautifulcities", NULL, "beautiful-cities", FALSE },
	{ "world-pack-beautiful-villages", "Beautiful Villages", "beautifulvillages", NULL, "beautiful-villages", FALSE },
	{ "world-pack-windmills", "Windmills", "windmills", NULL, "windmills", FALSE },
	{ "world-pack-fishguard", "Fishguard", "fishguard", NULL, "fishguard", FALSE },
	{ "world-pack-dream", "DREAM", "dream", NULL, "dream", TRUE }
};

/*
 * What Beautiful Cities is built on.  Daggerfall Expanded Textures is
 * the texture pack (expandedtextures), not the letters DET on their
 * own: a file named only DET does not satisfy it.  Rosy's Resources is
 * accepted under either spelling of the apostrophe.
 */
static const PackName city_requires[] = {
	{ NULL, "RMB Resource Pack", "rmbresource", NULL, "rmb-resource-pack", FALSE },
	{ NULL, "Fixed Desert Architecture", "fixeddesert", NULL, "fixed-desert-architecture", FALSE },
	{ NULL, "Daggerfall Expanded Textures", "expandedtextures", NULL, "expanded-textures", FALSE },
	{ NULL, "DET Harvestable Crops", "harvestablecrops", NULL, "det-harvestable-crops", FALSE },
	{ NULL, "Rosy's Resources", "rosysresources", "rosyresources", "rosys-resources", FALSE },
	{ NULL, "New Paintings", "newpaintings", NULL, "new-paintings", FALSE }
};

/* refused over the city layouts: a message, not a mount on top */
static const PackName city_refuses[] = {
	{ NULL, "Visitable Crypts", "visitablecrypts", NULL, NULL, FALSE },
	{ NULL, "Town Graveyard Dungeons", "towngraveyard", NULL, NULL, FALSE }
};

/* letters and digits only, folded to lower case; the caller frees it */
static gchar *
fold_name(const gchar *name)
{
	gchar *out;
	gsize n;
	gsize i;
	gsize o;

	n = name != NULL ? strlen(name) : 0;
	out = g_new(gchar, n + 1);
	o = 0;
	for (i = 0; i < n; i++) {
		if (g_ascii_isalnum(name[i]))
			out[o++] = g_ascii_tolower(name[i]);
	}
	out[o] = '\0';
	return out;
}

static void
add_folded(
	GPtrArray   *names,
	const gchar *text
){
	gchar *folded;

	if (text == NULL || text[0] == '\0')
		return;
	folded = fold_name(text);
	if (folded[0] == '\0') {
		g_free(folded);
		return;
	}
	g_ptr_array_add(names, folded);
}

/* @children: also the files of each immediate subdirectory */
static void
scan_directory(
	const gchar *dir,
	gboolean     children,
	GPtrArray   *names,
	gboolean    *unreadable
){
	GDir *handle;
	const gchar *entry;
	GError *error = NULL;

	if (dir == NULL || dir[0] == '\0')
		return;
	if (!g_file_test(dir, G_FILE_TEST_EXISTS))
		return;
	if (!g_file_test(dir, G_FILE_TEST_IS_DIR)) {
		*unreadable = TRUE;
		return;
	}
	handle = g_dir_open(dir, 0, &error);
	if (handle == NULL) {
		*unreadable = TRUE;
		g_clear_error(&error);
		return;
	}
	add_folded(names, dir);
	while ((entry = g_dir_read_name(handle)) != NULL) {
		gchar *child;

		add_folded(names, entry);
		if (!children)
			continue;
		child = g_build_filename(dir, entry, NULL);
		if (g_file_test(child, G_FILE_TEST_IS_DIR))
			scan_directory(child, FALSE, names, unreadable);
		g_free(child);
	}
	g_dir_close(handle);
}

static void
scan_world_data(
	LfWorldData *world_data,
	GPtrArray   *names
){
	static const LfWorldDataKind kinds[] = {
		LF_WORLD_DATA_KIND_BLOCK,
		LF_WORLD_DATA_KIND_LOCATION,
		LF_WORLD_DATA_KIND_NEW_LOCATION,
		LF_WORLD_DATA_KIND_BUILDING,
		LF_WORLD_DATA_KIND_STATIONS
	};
	guint k;

	if (world_data == NULL)
		return;
	for (k = 0; k < G_N_ELEMENTS(kinds); k++) {
		gchar **keys;
		guint i;

		keys = lf_world_data_list(world_data, kinds[k]);
		if (keys == NULL)
			continue;
		for (i = 0; keys[i] != NULL; i++) {
			gchar *owner;

			add_folded(names, keys[i]);
			owner = lf_world_data_get_owner(world_data, kinds[k], keys[i]);
			add_folded(names, owner);
			g_free(owner);
		}
		g_strfreev(keys);
	}
}

static gboolean
names_have(
	GPtrArray   *names,
	const gchar *needle
){
	guint i;

	if (needle == NULL)
		return FALSE;
	for (i = 0; i < names->len; i++) {
		if (strstr((const gchar *)g_ptr_array_index(names, i), needle) != NULL)
			return TRUE;
	}
	return FALSE;
}

static gboolean
pack_present(
	GPtrArray       *names,
	const PackName  *pack
){
	if (names_have(names, pack->needle))
		return TRUE;
	return pack->needle_also != NULL && names_have(names, pack->needle_also);
}

/* the directories the error names, whether or not they exist */
static gchar *
looked_in(
	GPtrArray *dirs
){
	GString *out;
	guint i;

	if (dirs->len == 0)
		return g_strdup("(no directory configured)");
	/* pdata is not NULL-terminated, so join it by hand */
	out = g_string_new((const gchar *)g_ptr_array_index(dirs, 0));
	for (i = 1; i < dirs->len; i++) {
		g_string_append(out, ", ");
		g_string_append(out, (const gchar *)g_ptr_array_index(dirs, i));
	}
	return g_string_free(out, FALSE);
}

static void
remember_dir(
	GPtrArray   *dirs,
	const gchar *path
){
	guint i;

	if (path == NULL || path[0] == '\0')
		return;
	for (i = 0; i < dirs->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(dirs, i), path) == 0)
			return;
	}
	g_ptr_array_add(dirs, g_strdup(path));
}

/* ~/ and a relative StreamingAssets/Mods under a Daggerfall Unity tree */
static gchar *
expand_path(const gchar *path)
{
	if (path == NULL || path[0] == '\0')
		return NULL;
	return lf_fs_expand_user_path(path);
}

static void
add_dfu_mod_dirs(
	GPtrArray   *dirs,
	const gchar *dfu
){
	gchar *mods;
	gchar *nested;

	if (dfu == NULL)
		return;
	remember_dir(dirs, dfu);
	mods = g_build_filename(dfu, "DaggerfallUnity_Data", "StreamingAssets", "Mods", NULL);
	remember_dir(dirs, mods);
	g_free(mods);
	/* a path that already ends at StreamingAssets still has a Mods child */
	if (g_str_has_suffix(dfu, "StreamingAssets") || g_str_has_suffix(dfu, "StreamingAssets/")) {
		nested = g_build_filename(dfu, "Mods", NULL);
		remember_dir(dirs, nested);
		g_free(nested);
	}
}

/*
 * scan_asset_packs:
 * The packs installed under assets.dir count by their catalogue id and
 * published name (folded like every other name).  Only installed packs,
 * those with a manifest: a .staging- or .download- directory left by an
 * interrupted fetch never counts.  The assets directory is named in the
 * error after the scan.
 */
static void
scan_asset_packs(
	LfConfig    *config,
	GPtrArray   *names,
	GPtrArray   *dirs
){
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(GPtrArray) installed = NULL;
	LfAssetCatalog *catalog;
	guint i;

	store = lf_asset_store_new_for_config(config);
	catalog = lf_asset_catalog_get_default();
	installed = lf_asset_store_list_installed(store, catalog);
	for (i = 0; i < installed->len; i++) {
		LfAssetManifest *manifest;
		LfAssetPack *pack;

		manifest = (LfAssetManifest *)g_ptr_array_index(installed, i);
		add_folded(names, manifest->id);
		pack = catalog != NULL ? lf_asset_catalog_lookup(catalog, manifest->id) : NULL;
		if (pack != NULL)
			add_folded(names, lf_asset_pack_get_name(pack));
	}
	remember_dir(dirs, lf_asset_store_get_dir(store));
}

static gboolean
missing_pack(
	const PackName  *pack,
	GPtrArray       *dirs,
	GError         **error
){
	gchar *where;

	where = looked_in(dirs);
	if (pack->asset_id != NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s was not found in %s; run librefall --fetch-assets %s",
		            pack->title, where, pack->asset_id);
	else
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s was not found in %s", pack->title, where);
	g_free(where);
	return FALSE;
}

static gboolean
refused_pack(
	const PackName  *pack,
	GPtrArray       *dirs,
	GError         **error
){
	gchar *where;

	where = looked_in(dirs);
	g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
	            "%s cannot be used with Beautiful Cities (found in %s)",
	            pack->title, where);
	g_free(where);
	return FALSE;
}

gboolean
lf_world_packs_check(
	LfConfig     *config,
	const gchar  *loose_dir,
	LfWorldData  *world_data,
	GError      **error
){
	gboolean enabled[G_N_ELEMENTS(switch_packs)];
	gboolean any;
	gboolean cities;
	gboolean unreadable;
	GPtrArray *names;
	GPtrArray *dirs;
	gchar *mods_dir;
	gchar *dfu_path;
	gchar *mods_expanded;
	gchar *dfu_expanded;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	any = FALSE;
	cities = FALSE;
	for (i = 0; i < G_N_ELEMENTS(switch_packs); i++) {
		enabled[i] = FALSE;
		g_object_get(config, switch_packs[i].property, &enabled[i], NULL);
		if (enabled[i])
			any = TRUE;
		if (g_strcmp0(switch_packs[i].property, "world-pack-beautiful-cities") == 0)
			cities = enabled[i];
	}
	/* the cities pack places windmills, so that switch is on too */
	if (cities) {
		g_object_set(config, "world-pack-windmills", TRUE, NULL);
		for (i = 0; i < G_N_ELEMENTS(switch_packs); i++) {
			if (g_strcmp0(switch_packs[i].property, "world-pack-windmills") == 0)
				enabled[i] = TRUE;
		}
		any = TRUE;
	}
	if (!any)
		return TRUE;

	mods_dir = NULL;
	dfu_path = NULL;
	g_object_get(config, "dfmod-mods-dir", &mods_dir, "dfmod-dfu-path", &dfu_path, NULL);
	mods_expanded = expand_path(mods_dir);
	dfu_expanded = expand_path(dfu_path);
	g_free(mods_dir);
	g_free(dfu_path);

	dirs = g_ptr_array_new_with_free_func(g_free);
	remember_dir(dirs, loose_dir);
	remember_dir(dirs, mods_expanded);
	add_dfu_mod_dirs(dirs, dfu_expanded);

	/*
	 * An explicit path that exists and is not a directory (or cannot be
	 * listed) is broken.  A path that is simply absent is the pack
	 * missing, named below with the directory that was looked in.
	 */
	unreadable = FALSE;
	names = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < dirs->len; i++)
		scan_directory((const gchar *)g_ptr_array_index(dirs, i), TRUE, names, &unreadable);
	scan_world_data(world_data, names);
	scan_asset_packs(config, names, dirs);
	if (unreadable) {
		gchar *where;

		where = looked_in(dirs);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "a world pack directory could not be read: %s", where);
		g_free(where);
		g_ptr_array_unref(names);
		g_ptr_array_unref(dirs);
		g_free(mods_expanded);
		g_free(dfu_expanded);
		return FALSE;
	}

	if (cities) {
		for (i = 0; i < G_N_ELEMENTS(city_refuses); i++) {
			if (pack_present(names, &city_refuses[i])) {
				refused_pack(&city_refuses[i], dirs, error);
				g_ptr_array_unref(names);
				g_ptr_array_unref(dirs);
				g_free(mods_expanded);
				g_free(dfu_expanded);
				return FALSE;
			}
		}
		for (i = 0; i < G_N_ELEMENTS(city_requires); i++) {
			if (!pack_present(names, &city_requires[i])) {
				missing_pack(&city_requires[i], dirs, error);
				g_ptr_array_unref(names);
				g_ptr_array_unref(dirs);
				g_free(mods_expanded);
				g_free(dfu_expanded);
				return FALSE;
			}
		}
	}

	for (i = 0; i < G_N_ELEMENTS(switch_packs); i++) {
		if (!enabled[i])
			continue;
		if (!pack_present(names, &switch_packs[i])) {
			/* DREAM is on unless the player turned it off.  No files yet
			 * is the usual case: keep the switch and start anyway. */
			if (switch_packs[i].when_present) {
				g_debug("world pack: %s is not installed; the session continues without it",
				        switch_packs[i].title);
				continue;
			}
			missing_pack(&switch_packs[i], dirs, error);
			g_ptr_array_unref(names);
			g_ptr_array_unref(dirs);
			g_free(mods_expanded);
			g_free(dfu_expanded);
			return FALSE;
		}
	}

	g_ptr_array_unref(names);
	g_ptr_array_unref(dirs);
	g_free(mods_expanded);
	g_free(dfu_expanded);
	return TRUE;
}
