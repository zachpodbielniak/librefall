/*
 * lf-animal-frames.c - push the player's animal frames onto the overlay
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). Re-derived. The directory is checked, then handed to the
 * existing overlay. The file bytes are not read and no art is shipped.
 * The frames themselves are Daggerfall Unity's
 * Textures/201_<record>-<frame>.png; how many a record animates through
 * is lf_assets_get_flat_frame_count()'s business.  A pack published as a
 * .dfmod bundle is mounted by the bundle loader and needs no overlay.
 *
 * See docs/look/animal-frames.org.
 */

#include "librefall.h"

#include <string.h>

gboolean
lf_animal_frames_names_animal(
	const gchar *filename,
	const gchar *animal
){
	gsize length;

	if (filename == NULL || animal == NULL || animal[0] == '\0')
		return FALSE;
	length = strlen(animal);
	if (g_ascii_strncasecmp(filename, animal, length) != 0)
		return FALSE;
	return filename[length] == '\0' || filename[length] == '.';
}

/* whether @dir holds a regular file named for one of the animals */
static gboolean
holds_animal_frame(const gchar *dir)
{
	static const gchar * const animals[] = {
		"horse", "dog", "pig", "cow", "cat", "camel", "seagull", NULL
	};
	GDir *handle;
	const gchar *entry;
	gboolean found;

	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return FALSE;
	found = FALSE;
	while (!found && (entry = g_dir_read_name(handle)) != NULL) {
		guint i;

		for (i = 0; animals[i] != NULL; i++) {
			if (lf_animal_frames_names_animal(entry, animals[i])) {
				found = TRUE;
				break;
			}
		}
	}
	g_dir_close(handle);
	return found;
}

gchar *
lf_animal_frames_find_in_pack(LfAssetStore *store)
{
	/* image extensions, matched as name endings (no art file is named here) */
	static const gchar * const suffixes[] = { "png", "tga", "bmp", "img", NULL };
	g_auto(GStrv) textures = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_STORE(store), NULL);

	/* the Daggerfall Unity layout: <root>/Textures/<archive>_<record>-<frame> images */
	textures = lf_asset_store_find_dirs_named(store, LF_ANIMAL_FRAMES_ASSET_PACK, "Textures");
	if (textures[0] != NULL)
		return g_path_get_dirname(textures[0]);

	/* otherwise image files named for the animals (horse, cat.0 and an extension) */
	for (i = 0; suffixes[i] != NULL; i++) {
		g_auto(GStrv) dirs = NULL;
		guint j;

		dirs = lf_asset_store_find_dirs_with_suffix(store, LF_ANIMAL_FRAMES_ASSET_PACK, suffixes[i]);
		for (j = 0; dirs[j] != NULL; j++) {
			if (holds_animal_frame(dirs[j]))
				return g_strdup(dirs[j]);
		}
	}
	return NULL;
}

/*
 * overlay_root:
 * The directory to push for a set path: the path itself, or its parent
 * when the player named the Textures directory of a Daggerfall Unity
 * layout (the frames are looked up as Textures/201_<record>-<frame>.png).
 */
static gchar *
overlay_root(const gchar *expanded)
{
	g_autofree gchar *base = NULL;
	g_autofree gchar *inner = NULL;

	base = g_path_get_basename(expanded);
	inner = g_build_filename(expanded, "Textures", NULL);
	if (g_ascii_strcasecmp(base, "Textures") == 0 && !g_file_test(inner, G_FILE_TEST_IS_DIR))
		return g_path_get_dirname(expanded);
	return g_strdup(expanded);
}

gboolean
lf_animal_frames_install(
	LfConfig *config,
	LfVfs    *vfs,
	GError  **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *expanded = NULL;
	g_autofree gchar *root = NULL;
	GDir *dir;
	GError *local;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_object_get(config, "look-animal-frames", &path, NULL);
	if (path == NULL || path[0] == '\0') {
		g_autoptr(LfAssetStore) store = NULL;
		g_autoptr(LfAssetManifest) manifest = NULL;
		g_auto(GStrv) bundles = NULL;
		g_autofree gchar *found = NULL;

		/* empty: the game's sprites, or the downloaded pack's frames */
		store = lf_asset_store_new_for_config(config);
		manifest = lf_asset_store_get_manifest(store, LF_ANIMAL_FRAMES_ASSET_PACK);
		if (manifest == NULL)
			return TRUE;

		/* a .dfmod is mounted with every installed pack's bundles
		 * (lf_dfmod_library_configure()); its Textures/201_* frames
		 * replace the animals there, nothing to overlay here */
		bundles = lf_asset_store_find_dirs_with_suffix(store, LF_ANIMAL_FRAMES_ASSET_PACK, ".dfmod");
		if (bundles[0] != NULL) {
			g_debug("look.animal-frames: the %s pack is a Daggerfall Unity bundle in %s; "
			        "its frames apply through the mounted bundles", LF_ANIMAL_FRAMES_ASSET_PACK,
			        bundles[0]);
			return TRUE;
		}
		found = lf_animal_frames_find_in_pack(store);
		if (found == NULL) {
			g_message("look.animal-frames: the %s pack in %s holds no .dfmod bundle, no "
			          "Textures directory and no frame named for an animal; the animals keep "
			          "the game's sprites", LF_ANIMAL_FRAMES_ASSET_PACK, manifest->path);
			return TRUE;
		}
		lf_vfs_add_overlay(vfs, found, "animal-frames");
		return TRUE;
	}

	expanded = lf_fs_expand_user_path(path);
	local = NULL;
	dir = g_dir_open(expanded, 0, &local);
	if (dir == NULL) {
		if (!g_file_test(expanded, G_FILE_TEST_EXISTS))
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "look.animal-frames: %s does not exist", expanded);
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "look.animal-frames: %s is not a directory", expanded);
		g_clear_error(&local);
		return FALSE;
	}
	g_dir_close(dir);
	/* pushed last, above the mounted bundles: a loose frame wins */
	root = overlay_root(expanded);
	lf_vfs_add_overlay(vfs, root, "animal-frames");
	return TRUE;
}
