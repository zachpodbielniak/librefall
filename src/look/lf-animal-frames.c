/*
 * lf-animal-frames.c - push the player's animal frames onto the overlay
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). Re-derived. The directory is checked, then handed to the
 * existing overlay. The file bytes are not read and no art is shipped.
 * Horse, dog, pig, cow, cat, camel and seagull are the names a pack is
 * expected to use; camel and seagull are the ones that did not animate.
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

gboolean
lf_animal_frames_install(
	LfConfig *config,
	LfVfs    *vfs,
	GError  **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *expanded = NULL;
	GDir *dir;
	GError *local;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_object_get(config, "look-animal-frames", &path, NULL);
	if (path == NULL || path[0] == '\0')
		return TRUE;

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
	lf_vfs_add_overlay(vfs, expanded, "animal-frames");
	return TRUE;
}
