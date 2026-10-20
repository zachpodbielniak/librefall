/*
 * lf-fs.h - filesystem helpers (case-insensitive lookup)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall shipped on DOS, so its data files are referred to in
 * upper case, while Steam, GOG and hand-copied installs on Linux use
 * whatever case the copy produced.  These helpers resolve names the
 * way DOS did: exact match first, then a case-insensitive directory
 * scan.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FS_H
#define LF_FS_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * lf_fs_find_child_ci:
 * @dir: an existing directory
 * @name: a single path component, matched without regard to ASCII case
 *
 * Finds the entry @name inside @dir.  An exact match is preferred; when
 * several entries differ only in case the first one in directory order
 * wins.
 *
 * Returns: (transfer full) (nullable): the full path of the entry, or
 *   %NULL when nothing matches.  Free with g_free().
 */
gchar *
lf_fs_find_child_ci(
	const gchar *dir,
	const gchar *name
);

/**
 * lf_fs_resolve_ci:
 * @base: an existing directory
 * @relative: a relative path using '/' separators, e.g. "DF/DAGGER/ARENA2"
 *
 * Resolves each component of @relative below @base with
 * lf_fs_find_child_ci().
 *
 * Returns: (transfer full) (nullable): the resolved full path, or %NULL
 *   when any component is missing.  Free with g_free().
 */
gchar *
lf_fs_resolve_ci(
	const gchar *base,
	const gchar *relative
);

/**
 * lf_fs_count_matching_ci:
 * @dir: an existing directory
 * @pattern: a glob pattern in upper case, e.g. "TEXTURE.???"
 *
 * Counts regular files in @dir whose upper-cased name matches @pattern.
 *
 * Returns: the number of matching files; 0 when @dir cannot be read
 */
guint
lf_fs_count_matching_ci(
	const gchar *dir,
	const gchar *pattern
);

/**
 * lf_fs_expand_home:
 * @path: a path that may be "~" or start with "~/"
 * @home_dir: the home directory to substitute
 *
 * Only a bare "~" or a "~/" prefix is expanded.  "~user" is left as
 * written.
 *
 * Returns: (transfer full): @path with that prefix replaced by
 *   @home_dir.  Free with g_free().
 */
gchar *
lf_fs_expand_home(
	const gchar *path,
	const gchar *home_dir
);

/**
 * lf_fs_expand_user_path:
 * @path: (nullable): a path that may be "~" or start with "~/"
 *
 * lf_fs_expand_home() against the account's home directory.  Callers
 * expand when they open a path; the value stored in the configuration
 * stays as written.  A %NULL @path returns %NULL.  When the home
 * directory is unknown, @path is copied unchanged so a leading "~/" is
 * not dropped.
 *
 * Returns: (transfer full) (nullable): the path to open.  Free with
 *   g_free().
 */
gchar *
lf_fs_expand_user_path(const gchar *path);

/**
 * lf_fs_get_account_config_dir:
 *
 * The directory the player's own settings files live in (mod settings,
 * U8.7): the active profile's config directory (U8.6),
 * `$XDG_CONFIG_HOME/librefall` for the default profile and
 * `$XDG_CONFIG_HOME/librefall/profiles/NAME` for the others, so callers
 * never build the path themselves.
 *
 * Returns: (transfer full): the directory (it may not exist yet)
 */
gchar *
lf_fs_get_account_config_dir(void);

/**
 * LF_DATADIR_ENV:
 *
 * The environment variable that relocates the installed data directory
 * (an AppImage's AppRun sets it to `$APPDIR/usr/share`).
 */
#define LF_DATADIR_ENV "LIBREFALL_DATADIR"

/**
 * lf_fs_get_install_data_dir:
 *
 * The installed data directory (`$(DATADIR)`, e.g. `/usr/share`) whose
 * `librefall/` holds the bundled mods, the default configuration and the
 * desktop files.  `$LIBREFALL_DATADIR`, when set to an absolute path,
 * replaces the compiled-in one, so a relocated install (the AppImage)
 * finds its own data (tooling lane).
 *
 * Returns: (transfer none): the directory
 */
const gchar *
lf_fs_get_install_data_dir(void);

G_END_DECLS

#endif /* LF_FS_H */
