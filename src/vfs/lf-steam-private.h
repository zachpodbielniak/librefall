/*
 * lf-steam-private.h - Steam library discovery shared by the locators
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The Daggerfall install locator (lf-install-locator.c) and the
 * Morrowind locator (src/mw/lf-mw-install.c) both search Steam: the
 * native and Flatpak roots below a home directory, every extra library
 * listed in libraryfolders.vdf, and the app manifests inside each
 * library.  Not installed and not introspected.
 */

#ifndef LF_STEAM_PRIVATE_H
#define LF_STEAM_PRIVATE_H

#include <glib.h>
#include "lf-enums.h"

G_BEGIN_DECLS

/*
 * LfSteamLibrary:
 * One Steam library directory (the directory holding steamapps/) and
 * whether it was found through the native or the Flatpak client
 * (LF_INSTALL_SOURCE_STEAM or LF_INSTALL_SOURCE_STEAM_FLATPAK).
 */
typedef struct {
	gchar           *path;
	LfInstallSource  source;
} LfSteamLibrary;

/*
 * every value that follows a token equal to @key (case-insensitive) in
 * Valve KeyValues text; (transfer full) (element-type utf8)
 */
GPtrArray *
lf_steam_vdf_values_for_key(
	const gchar *text,
	const gchar *key
);

/*
 * the "installdir" of an app manifest, or NULL.  With @name_contains
 * set (lower case), only manifests whose "name" contains it count.
 */
gchar *
lf_steam_manifest_installdir(
	const gchar *manifest,
	const gchar *name_contains
);

/*
 * every distinct Steam library below @home_dir, native roots first,
 * each real directory once; (transfer full) (element-type LfSteamLibrary)
 */
GPtrArray *
lf_steam_list_libraries(const gchar *home_dir);

G_END_DECLS

#endif /* LF_STEAM_PRIVATE_H */
