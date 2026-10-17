/*
 * lf-steam.c - Steam library discovery shared by the locators
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moved out of lf-install-locator.c (M9 U9.4) so the Morrowind locator
 * searches the same libraries without a copy.  Only small metadata files
 * are read: libraryfolders.vdf and app manifests.
 */

#include "librefall.h"
#include "vfs/lf-steam-private.h"

#include <stdlib.h>
#include <string.h>

/*
 * vdf_tokenize:
 * Splits Valve KeyValues text into its quoted strings, dropping braces
 * and whitespace.  Backslash escapes inside strings are honoured.
 */
static GPtrArray *
vdf_tokenize(const gchar *text)
{
	GPtrArray *tokens;
	const gchar *p;

	tokens = g_ptr_array_new_with_free_func(g_free);
	p = text;
	while (*p != '\0') {
		GString *token;

		if (*p != '"') {
			p++;
			continue;
		}

		token = g_string_new(NULL);
		p++;
		while (*p != '\0' && *p != '"') {
			if (*p == '\\' && p[1] != '\0') {
				p++;
			}
			g_string_append_c(token, *p);
			p++;
		}
		if (*p == '"')
			p++;
		g_ptr_array_add(tokens, g_string_free(token, FALSE));
	}
	return tokens;
}

GPtrArray *
lf_steam_vdf_values_for_key(
	const gchar *text,
	const gchar *key
){
	g_autoptr(GPtrArray) tokens = NULL;
	GPtrArray *values;
	guint i;

	tokens = vdf_tokenize(text);
	values = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i + 1 < tokens->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(tokens, i), key) == 0) {
			g_ptr_array_add(values, g_strdup((const gchar *)g_ptr_array_index(tokens, i + 1)));
			i++;
		}
	}
	return values;
}

gchar *
lf_steam_manifest_installdir(
	const gchar *manifest,
	const gchar *name_contains
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GPtrArray) dirs = NULL;

	if (!g_file_get_contents(manifest, &contents, NULL, NULL))
		return NULL;

	if (name_contains != NULL) {
		g_autoptr(GPtrArray) names = NULL;
		g_autofree gchar *lower = NULL;

		names = lf_steam_vdf_values_for_key(contents, "name");
		if (names->len == 0)
			return NULL;
		lower = g_ascii_strdown((const gchar *)g_ptr_array_index(names, 0), -1);
		if (strstr(lower, name_contains) == NULL)
			return NULL;
	}

	dirs = lf_steam_vdf_values_for_key(contents, "installdir");
	if (dirs->len == 0)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(dirs, 0));
}

static void
library_free(gpointer data)
{
	LfSteamLibrary *library;

	library = (LfSteamLibrary *)data;
	g_free(library->path);
	g_free(library);
}

/*
 * gather_root:
 * Adds @root itself and every library its libraryfolders.vdf lists
 * (other drives).  ~/.steam/steam is usually a symlink to
 * ~/.local/share/Steam, so @seen keeps each real directory once.
 */
static void
gather_root(
	GPtrArray       *out,
	GHashTable      *seen,
	LfInstallSource  source,
	const gchar     *root
){
	static const gchar * const vdf_locations[] = {
		"steamapps/libraryfolders.vdf",
		"config/libraryfolders.vdf",
		NULL
	};
	g_autoptr(GPtrArray) libraries = NULL;
	guint i;

	if (!g_file_test(root, G_FILE_TEST_IS_DIR))
		return;

	libraries = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(libraries, g_strdup(root));

	for (i = 0; vdf_locations[i] != NULL; i++) {
		g_autofree gchar *vdf = NULL;
		g_autofree gchar *contents = NULL;
		g_autoptr(GPtrArray) paths = NULL;
		guint j;

		vdf = lf_fs_resolve_ci(root, vdf_locations[i]);
		if (vdf == NULL || !g_file_get_contents(vdf, &contents, NULL, NULL))
			continue;

		paths = lf_steam_vdf_values_for_key(contents, "path");
		for (j = 0; j < paths->len; j++)
			g_ptr_array_add(libraries, g_strdup((const gchar *)g_ptr_array_index(paths, j)));
	}

	for (i = 0; i < libraries->len; i++) {
		const gchar *library;
		g_autofree gchar *canonical = NULL;
		LfSteamLibrary *entry;

		library = (const gchar *)g_ptr_array_index(libraries, i);
		canonical = realpath(library, NULL);
		if (canonical == NULL)
			continue;
		if (g_hash_table_contains(seen, canonical))
			continue;
		g_hash_table_add(seen, g_strdup(canonical));

		entry = g_new0(LfSteamLibrary, 1);
		entry->path = g_strdup(library);
		entry->source = source;
		g_ptr_array_add(out, entry);
	}
}

GPtrArray *
lf_steam_list_libraries(const gchar *home_dir)
{
	static const gchar * const native_roots[] = {
		".local/share/Steam", ".steam/steam", ".steam/root", NULL
	};
	static const gchar * const flatpak_roots[] = {
		".var/app/com.valvesoftware.Steam/.local/share/Steam",
		".var/app/com.valvesoftware.Steam/.steam/steam",
		NULL
	};
	g_autoptr(GHashTable) seen = NULL;
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new_with_free_func(library_free);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	for (i = 0; native_roots[i] != NULL; i++) {
		g_autofree gchar *root = NULL;

		root = g_build_filename(home_dir, native_roots[i], NULL);
		gather_root(out, seen, LF_INSTALL_SOURCE_STEAM, root);
	}
	for (i = 0; flatpak_roots[i] != NULL; i++) {
		g_autofree gchar *root = NULL;

		root = g_build_filename(home_dir, flatpak_roots[i], NULL);
		gather_root(out, seen, LF_INSTALL_SOURCE_STEAM_FLATPAK, root);
	}
	return out;
}
