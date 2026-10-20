/*
 * lf-install-locator.h - find the Daggerfall data directory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INSTALL_LOCATOR_H
#define LF_INSTALL_LOCATOR_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "vfs/lf-install.h"

G_BEGIN_DECLS

/**
 * LF_INSTALL_ENV:
 *
 * Environment variable naming the Daggerfall data directory.  It may
 * hold a colon-separated list, tried in order, and overrides every other
 * source.
 */
#define LF_INSTALL_ENV "LIBREFALL_ARENA2"

/**
 * LF_INSTALL_NO_AUTODETECT_ENV:
 *
 * When set to a non-empty value other than "0", autodetection is
 * disabled (used by the hermetic test suite).
 */
#define LF_INSTALL_NO_AUTODETECT_ENV "LIBREFALL_NO_AUTODETECT"

/**
 * LF_INSTALL_STEAM_APP_ID:
 *
 * Steam application id of The Elder Scrolls II: Daggerfall (Bethesda's
 * free release; it installs to "The Elder Scrolls Daggerfall").
 */
#define LF_INSTALL_STEAM_APP_ID "1812390"

/**
 * LF_INSTALL_STEAM_LEGACY_APP_ID:
 *
 * Older Steam application id also checked for Daggerfall.  Any other
 * app manifest whose name mentions Daggerfall is found as well.
 */
#define LF_INSTALL_STEAM_LEGACY_APP_ID "275170"

#define LF_TYPE_INSTALL_LOCATOR (lf_install_locator_get_type())

G_DECLARE_FINAL_TYPE(LfInstallLocator, lf_install_locator, LF, INSTALL_LOCATOR, GObject)

/**
 * LfInstallLocator:
 *
 * Finds the Daggerfall ARENA2 directory.
 *
 * Candidates are considered in #LfInstallSource order:
 *
 * 1. `LIBREFALL_ARENA2` (colon-separated list allowed)
 * 2. `--arena2` on the command line
 * 3. the C configuration, then the YAML `arena2.path`
 * 4. autodetection: native and Flatpak Steam libraries (parsing
 *    `libraryfolders.vdf` and the Daggerfall app manifest), native and
 *    Flatpak Heroic GOG installs, Wine/Bottles/Lutris prefixes, the
 *    path configured in Daggerfall Unity, `arena2.search-paths`, then
 *    well-known directories
 *
 * Explicitly given paths (1–3) never fall through silently: when the
 * highest-priority explicit source is set but invalid, resolution fails
 * with an error naming it.  Autodetected candidates are tried until one
 * is valid.
 *
 * Every path the locator consults is derived from its "home-dir",
 * "config-dir", "data-dir" and "system-dirs" properties so tests can
 * point it at a fake home directory.
 */

/**
 * lf_install_locator_new:
 *
 * Returns: (transfer full): a locator using the real home and XDG
 *   directories
 */
LfInstallLocator *
lf_install_locator_new(void);

/**
 * lf_install_locator_set_explicit:
 * @self: an #LfInstallLocator
 * @source: %LF_INSTALL_SOURCE_CLI, %LF_INSTALL_SOURCE_C_CONFIG or
 *   %LF_INSTALL_SOURCE_YAML_CONFIG
 * @path: (nullable): the configured path, or %NULL to clear it
 *
 * Records a path given by the user through one of the explicit sources.
 */
void
lf_install_locator_set_explicit(
	LfInstallLocator *self,
	LfInstallSource   source,
	const gchar      *path
);

/**
 * lf_install_locator_set_autodetect:
 * @self: an #LfInstallLocator
 * @autodetect: whether to search launchers and standard directories
 */
void
lf_install_locator_set_autodetect(
	LfInstallLocator *self,
	gboolean          autodetect
);

/**
 * lf_install_locator_set_search_paths:
 * @self: an #LfInstallLocator
 * @paths: (nullable) (array zero-terminated=1): extra directories to
 *   search after the launchers
 */
void
lf_install_locator_set_search_paths(
	LfInstallLocator    *self,
	const gchar * const *paths
);

/**
 * lf_install_locator_scan:
 * @self: an #LfInstallLocator
 *
 * Examines every candidate, valid or not, for `--list-installs`.
 * Explicit sources are included even when their path does not exist so
 * a typo is visible.  Duplicate ARENA2 directories are reported once,
 * under their highest-priority source.
 *
 * Returns: (transfer container) (element-type LfInstall): the
 *   candidates in precedence order
 */
GPtrArray *
lf_install_locator_scan(LfInstallLocator *self);

/**
 * lf_install_locator_resolve:
 * @self: an #LfInstallLocator
 * @error: return location for a #GError
 *
 * Applies the precedence rules and returns the install to use.  An
 * install whose only missing file is FALL.EXE is still returned (its
 * status stays incomplete; the session says the templates are
 * missing).  On failure the error message lists every location
 * examined and how to set the path manually
 * (%LF_ERROR_INSTALL_NOT_FOUND or %LF_ERROR_INSTALL_INCOMPLETE).
 *
 * Returns: (transfer full) (nullable): the chosen install, or %NULL
 */
LfInstall *
lf_install_locator_resolve(
	LfInstallLocator  *self,
	GError           **error
);

G_END_DECLS

#endif /* LF_INSTALL_LOCATOR_H */
