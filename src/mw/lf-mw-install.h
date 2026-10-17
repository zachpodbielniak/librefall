/*
 * lf-mw-install.h - find the user's own Morrowind install (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_INSTALL_H
#define LF_MW_INSTALL_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LF_MW_INSTALL_ENV:
 *
 * Environment variable naming a Morrowind install (its root or its
 * "Data Files" directory).  It may hold a colon-separated list, tried in
 * order, and overrides every other source.
 */
#define LF_MW_INSTALL_ENV "LIBREFALL_MORROWIND"

/**
 * LF_MW_STEAM_APP_ID:
 *
 * Steam application id of The Elder Scrolls III: Morrowind Game of the
 * Year Edition.  Any other app manifest whose name mentions Morrowind
 * is found as well.
 */
#define LF_MW_STEAM_APP_ID "22320"

#define LF_TYPE_MW_INSTALL (lf_mw_install_get_type())

/**
 * LfMwInstall:
 *
 * One candidate Morrowind install and what was found there: the "Data
 * Files" directory, the master files (.esm) and archives (.bsa) in the
 * game's load order, and its #LfInstallStatus.  A candidate is valid
 * when Data Files holds Morrowind.esm and Morrowind.bsa.
 *
 * Which files load comes from Morrowind.ini beside Data Files when it
 * exists ([Game Files] GameFileN, [Archives] Archive N; Morrowind.bsa is
 * always loaded), otherwise Morrowind, Tribunal and Bloodmoon when
 * present.  Archives keep the ini's order after Morrowind.bsa; masters
 * load as the game loads them: .esm before .esp, the official masters
 * in release order, then by modification time and name (the launcher
 * writes GameFileN in any order).
 *
 * Reference-counted and immutable.
 */
typedef struct _LfMwInstall LfMwInstall;

GType
lf_mw_install_get_type(void) G_GNUC_CONST;

/**
 * lf_mw_install_new:
 * @source: where the path came from
 * @path: the configured directory: an install root or its Data Files
 * @detail: (nullable): human-readable origin, e.g. "Steam library ..."
 *
 * Examines @path (only directory listings and Morrowind.ini are read).
 *
 * Returns: (transfer full): the candidate, valid or not
 */
LfMwInstall *
lf_mw_install_new(
	LfInstallSource  source,
	const gchar     *path,
	const gchar     *detail
);

/**
 * lf_mw_install_ref:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer full): @self
 */
LfMwInstall *
lf_mw_install_ref(LfMwInstall *self);

/**
 * lf_mw_install_unref:
 * @self: an #LfMwInstall
 */
void
lf_mw_install_unref(LfMwInstall *self);

/**
 * lf_mw_install_get_source:
 * @self: an #LfMwInstall
 *
 * Returns: where the candidate came from
 */
LfInstallSource
lf_mw_install_get_source(LfMwInstall *self);

/**
 * lf_mw_install_get_path:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none): the path as configured or found
 */
const gchar *
lf_mw_install_get_path(LfMwInstall *self);

/**
 * lf_mw_install_get_detail:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none) (nullable): the human-readable origin
 */
const gchar *
lf_mw_install_get_detail(LfMwInstall *self);

/**
 * lf_mw_install_get_data_path:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none) (nullable): the Data Files directory, or
 *   %NULL when none was found
 */
const gchar *
lf_mw_install_get_data_path(LfMwInstall *self);

/**
 * lf_mw_install_get_status:
 * @self: an #LfMwInstall
 *
 * Returns: valid, incomplete (Data Files without the required files) or
 *   not found
 */
LfInstallStatus
lf_mw_install_get_status(LfMwInstall *self);

/**
 * lf_mw_install_is_valid:
 * @self: an #LfMwInstall
 *
 * Returns: %TRUE when the status is %LF_INSTALL_STATUS_VALID
 */
gboolean
lf_mw_install_is_valid(LfMwInstall *self);

/**
 * lf_mw_install_get_missing:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none) (array zero-terminated=1): required files
 *   that are missing (empty when valid or not found)
 */
const gchar * const *
lf_mw_install_get_missing(LfMwInstall *self);

/**
 * lf_mw_install_get_masters:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none) (array zero-terminated=1): the .esm/.esp
 *   files to load, full paths, in load order
 */
const gchar * const *
lf_mw_install_get_masters(LfMwInstall *self);

/**
 * lf_mw_install_get_archives:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer none) (array zero-terminated=1): the .bsa archives,
 *   full paths, in load order (later archives win)
 */
const gchar * const *
lf_mw_install_get_archives(LfMwInstall *self);

/**
 * lf_mw_install_describe:
 * @self: an #LfMwInstall
 *
 * Returns: (transfer full): one line for `--list-installs`: source,
 *   status, path and what is missing
 */
gchar *
lf_mw_install_describe(LfMwInstall *self);

/**
 * lf_mw_install_find_data_files:
 * @path: an install root or a Data Files directory
 *
 * Returns: (transfer full) (nullable): the Data Files directory (the
 *   directory holding Morrowind.esm or Morrowind.bsa, @path itself or
 *   its "Data Files" child, matched case-insensitively), or %NULL
 */
gchar *
lf_mw_install_find_data_files(const gchar *path);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMwInstall, lf_mw_install_unref)

#define LF_TYPE_MW_LOCATOR (lf_mw_locator_get_type())

G_DECLARE_FINAL_TYPE(LfMwLocator, lf_mw_locator, LF, MW_LOCATOR, GObject)

/**
 * LfMwLocator:
 *
 * Finds the user's own Morrowind install, the same way #LfInstallLocator
 * finds ARENA2.  Morrowind data is opt-in: nothing requires it, and
 * librefall never ships any.
 *
 * Candidates, in precedence order:
 *
 * 1. `LIBREFALL_MORROWIND` (colon-separated list allowed)
 * 2. the C configuration, then the YAML `morrowind.path`
 * 3. autodetection (`morrowind.autodetect`): native and Flatpak Steam
 *    libraries (app manifest 22320, any manifest naming Morrowind, or
 *    steamapps/common/Morrowind), native and Flatpak Heroic GOG
 *    installs, Wine/Bottles/Lutris prefixes, then well-known directories
 *
 * An explicitly given path never falls through silently: when the
 * highest-priority explicit source is set but not a valid install,
 * resolution fails naming it.  Autodetection is also disabled by
 * `LIBREFALL_NO_AUTODETECT` (the hermetic tests).
 *
 * Every path the locator consults derives from its "home-dir",
 * "config-dir" and "data-dir" properties so tests can use a fake home.
 */

/**
 * lf_mw_locator_new:
 *
 * Returns: (transfer full): a locator over the real home and XDG
 *   directories
 */
LfMwLocator *
lf_mw_locator_new(void);

/**
 * lf_mw_locator_set_explicit:
 * @self: an #LfMwLocator
 * @source: %LF_INSTALL_SOURCE_CLI, %LF_INSTALL_SOURCE_C_CONFIG or
 *   %LF_INSTALL_SOURCE_YAML_CONFIG
 * @path: (nullable): the configured path ("~/" expanded), %NULL or ""
 *   to clear it
 */
void
lf_mw_locator_set_explicit(
	LfMwLocator     *self,
	LfInstallSource  source,
	const gchar     *path
);

/**
 * lf_mw_locator_set_autodetect:
 * @self: an #LfMwLocator
 * @autodetect: whether to search launchers and standard directories
 */
void
lf_mw_locator_set_autodetect(
	LfMwLocator *self,
	gboolean     autodetect
);

/**
 * lf_mw_locator_apply_config:
 * @self: an #LfMwLocator
 * @config: the configuration
 *
 * Takes `morrowind.path` (as the YAML source) and `morrowind.autodetect`
 * from @config.
 */
void
lf_mw_locator_apply_config(
	LfMwLocator *self,
	LfConfig    *config
);

/**
 * lf_mw_locator_scan:
 * @self: an #LfMwLocator
 *
 * Every candidate for `--list-installs`: explicit sources even when
 * broken, autodetected ones only when they hold Morrowind data, each
 * Data Files directory once.
 *
 * Returns: (transfer container) (element-type LfMwInstall): the
 *   candidates in precedence order
 */
GPtrArray *
lf_mw_locator_scan(LfMwLocator *self);

/**
 * lf_mw_locator_resolve:
 * @self: an #LfMwLocator
 * @error: return location for a #GError
 *
 * Applies the precedence rules.  On failure the message lists every
 * location examined (%LF_ERROR_INSTALL_NOT_FOUND or
 * %LF_ERROR_INSTALL_INCOMPLETE).
 *
 * Returns: (transfer full) (nullable): the install to use, or %NULL
 */
LfMwInstall *
lf_mw_locator_resolve(
	LfMwLocator  *self,
	GError      **error
);

G_END_DECLS

#endif /* LF_MW_INSTALL_H */
