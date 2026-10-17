/*
 * lf-dump-mw-common.c - lf-dump: helpers shared by the mw-* commands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not a subcommand (see tools/lf-dump.h).  The mw-* commands accept
 * either a file on disk or, with --name, a file inside a TES3 archive,
 * and find textures in the archive given and the player's own install.
 */

#include "lf-dump.h"

GBytes *
lf_dump_mw_load(
	const LfDumpOptions  *opts,
	const gchar          *path,
	gchar               **out_label
){
	g_autoptr(GError) error = NULL;

	if (g_str_has_suffix(path, ".bsa") || g_str_has_suffix(path, ".BSA")) {
		g_autoptr(LfMwBsa) bsa = NULL;
		GBytes *bytes;

		if (opts->name == NULL) {
			g_printerr("lf-dump: %s is an archive: give the file inside it with --name\n", path);
			return NULL;
		}
		bsa = lf_mw_bsa_new_from_file(path, &error);
		if (bsa == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return NULL;
		}
		bytes = lf_mw_bsa_extract(bsa, opts->name, &error);
		if (bytes == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return NULL;
		}
		*out_label = lf_mw_bsa_normalize_name(opts->name);
		return bytes;
	}

	{
		g_autoptr(GMappedFile) mapped = NULL;

		mapped = g_mapped_file_new(path, FALSE, &error);
		if (mapped == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return NULL;
		}
		*out_label = g_path_get_basename(path);
		return g_mapped_file_get_bytes(mapped);
	}
}

LfMwVfs *
lf_dump_mw_vfs(const gchar *path)
{
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(LfMwInstall) install = NULL;
	LfMwVfs *vfs;
	const gchar * const *archives;
	guint i;

	vfs = lf_mw_vfs_new();

	/* the player's install first, so the archive given wins over it */
	locator = lf_mw_locator_new();
	install = lf_mw_locator_resolve(locator, NULL);
	if (install != NULL) {
		archives = lf_mw_install_get_archives(install);
		for (i = 0; archives[i] != NULL; i++)
			lf_mw_vfs_add_archive(vfs, archives[i], NULL);
		lf_mw_vfs_add_directory(vfs, lf_mw_install_get_data_path(install));
	}
	if (g_str_has_suffix(path, ".bsa") || g_str_has_suffix(path, ".BSA"))
		lf_mw_vfs_add_archive(vfs, path, NULL);
	return vfs;
}
