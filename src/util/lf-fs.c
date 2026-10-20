/*
 * lf-fs.c - filesystem helpers (case-insensitive lookup)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <string.h>

/*
 * lf_fs_find_child_ci:
 * @dir: an existing directory
 * @name: a single path component
 *
 * Exact match first (one stat), then a case-insensitive scan of the
 * directory.  ASCII case folding is deliberate: Daggerfall names are
 * plain ASCII and locale-dependent folding would be wrong here.
 *
 * Returns: (transfer full) (nullable): the full path, or %NULL
 */
gchar *
lf_fs_find_child_ci(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *exact = NULL;
	g_autoptr(GDir) handle = NULL;
	const gchar *entry;

	g_return_val_if_fail(dir != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	/* the cheap path: the name already has the right case */
	exact = g_build_filename(dir, name, NULL);
	if (g_file_test(exact, G_FILE_TEST_EXISTS))
		return g_steal_pointer(&exact);

	/* scan the directory comparing case-insensitively */
	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return NULL;

	while ((entry = g_dir_read_name(handle)) != NULL) {
		if (g_ascii_strcasecmp(entry, name) == 0)
			return g_build_filename(dir, entry, NULL);
	}

	return NULL;
}

/*
 * lf_fs_resolve_ci:
 * @base: an existing directory
 * @relative: a relative '/'-separated path
 *
 * Walks @relative one component at a time.  Empty components (from
 * doubled or trailing slashes) and "." are skipped.
 *
 * Returns: (transfer full) (nullable): the resolved path, or %NULL
 */
gchar *
lf_fs_resolve_ci(
	const gchar *base,
	const gchar *relative
){
	g_auto(GStrv) parts = NULL;
	g_autofree gchar *current = NULL;
	guint i;

	g_return_val_if_fail(base != NULL, NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	current = g_strdup(base);
	parts = g_strsplit(relative, "/", -1);

	for (i = 0; parts[i] != NULL; i++) {
		gchar *next;

		if (parts[i][0] == '\0' || strcmp(parts[i], ".") == 0)
			continue;

		next = lf_fs_find_child_ci(current, parts[i]);
		if (next == NULL)
			return NULL;

		g_free(current);
		current = next;
	}

	return g_steal_pointer(&current);
}

/*
 * lf_fs_count_matching_ci:
 * @dir: an existing directory
 * @pattern: an upper-case glob pattern
 *
 * Returns: the number of regular files whose upper-cased name matches
 */
guint
lf_fs_count_matching_ci(
	const gchar *dir,
	const gchar *pattern
){
	g_autoptr(GDir) handle = NULL;
	g_autoptr(GPatternSpec) spec = NULL;
	const gchar *entry;
	guint count;

	g_return_val_if_fail(dir != NULL, 0);
	g_return_val_if_fail(pattern != NULL, 0);

	handle = g_dir_open(dir, 0, NULL);
	if (handle == NULL)
		return 0;

	spec = g_pattern_spec_new(pattern);
	count = 0;

	while ((entry = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *upper = NULL;
		g_autofree gchar *full = NULL;

		upper = g_ascii_strup(entry, -1);
		if (!g_pattern_spec_match_string(spec, upper))
			continue;

		full = g_build_filename(dir, entry, NULL);
		if (g_file_test(full, G_FILE_TEST_IS_REGULAR))
			count++;
	}

	return count;
}

/*
 * lf_fs_expand_home:
 * @path: a path that may start with "~"
 * @home_dir: the home directory to substitute
 *
 * Only a bare "~" or a "~/" prefix is expanded; "~user" forms are left
 * untouched because librefall never needs another user's home.
 *
 * Returns: (transfer full): the expanded path
 */
gchar *
lf_fs_expand_home(
	const gchar *path,
	const gchar *home_dir
){
	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(home_dir != NULL, NULL);

	if (strcmp(path, "~") == 0)
		return g_strdup(home_dir);

	if (g_str_has_prefix(path, "~/"))
		return g_build_filename(home_dir, path + 2, NULL);

	return g_strdup(path);
}

/*
 * lf_fs_expand_user_path:
 * lf_fs_expand_home() against g_get_home_dir().  NULL stays NULL.  An
 * unknown home copies @path so "~/x" is not collapsed to "x".
 */
gchar *
lf_fs_expand_user_path(const gchar *path)
{
	const gchar *home;

	if (path == NULL)
		return NULL;
	home = g_get_home_dir();
	if (home == NULL || home[0] == '\0')
		return g_strdup(path);
	return lf_fs_expand_home(path, home);
}

/*
 * lf_fs_get_account_config_dir:
 * One place for the account's config directory (U8.7): the active
 * profile's (U8.6), which is `$XDG_CONFIG_HOME/librefall` for the
 * default profile and `.../librefall/profiles/NAME` otherwise.
 */
gchar *
lf_fs_get_account_config_dir(void)
{
	return g_strdup(lf_profile_get_config_dir(lf_profile_get_active()));
}

/*
 * lf_fs_get_install_data_dir:
 * $LIBREFALL_DATADIR (absolute) over the compiled-in LF_DATADIR, read on
 * every call so tests and AppRun can set it at any time.
 */
const gchar *
lf_fs_get_install_data_dir(void)
{
	const gchar *env;

	env = g_getenv(LF_DATADIR_ENV);
	if (env != NULL && g_path_is_absolute(env))
		return env;
	return LF_DATADIR;
}
