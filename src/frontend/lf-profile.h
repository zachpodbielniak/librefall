/*
 * lf-profile.h - player profiles: separate configuration, saves, key
 * bindings and account files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  A profile is a name that selects where everything of
 * one player lives: the YAML and C configuration (with the key
 * bindings in its `input:` section), the saves, the account files of
 * the M8 units (macros.yaml, hud-layout.yaml, achievements.yaml), the
 * console history, the tutorials seen and the screenshots.  The default
 * profile keeps the paths librefall always used, so existing files stay
 * where they are; another profile lives under `profiles/<name>/` of the
 * XDG configuration and data directories.  `--profile NAME` selects the
 * process's active profile before the configuration loads, so several
 * characters run side by side (the base for multiboxing in M16).  See
 * docs/frontend/profiles.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PROFILE_H
#define LF_PROFILE_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_PROFILE_DEFAULT:
 *
 * The name of the default profile, whose files are librefall's usual
 * XDG paths ($XDG_CONFIG_HOME/librefall, $XDG_DATA_HOME/librefall).
 */
#define LF_PROFILE_DEFAULT "default"

/**
 * LF_PROFILE_NAME_MAX:
 *
 * The longest profile name, in bytes.
 */
#define LF_PROFILE_NAME_MAX (32)

/**
 * LF_PROFILE_SCREENSHOTS_DIR:
 *
 * The screenshots directory's name inside a profile's data directory.
 */
#define LF_PROFILE_SCREENSHOTS_DIR "screenshots"

#define LF_TYPE_PROFILE (lf_profile_get_type())
G_DECLARE_FINAL_TYPE(LfProfile, lf_profile, LF, PROFILE, GObject)

/**
 * lf_profile_name_is_valid:
 * @name: (nullable): a candidate name
 * @error: return location for a #GError
 *
 * A profile name is 1 .. %LF_PROFILE_NAME_MAX ASCII letters, digits,
 * `-` and `_`, starting with a letter or a digit (so it is a safe
 * directory name everywhere and cannot look like an option).
 * %LF_PROFILE_DEFAULT is valid and names the default profile; any other
 * spelling of it ("Default") is refused, so two names never share files.
 *
 * Returns: %TRUE when @name is valid; %FALSE with %LF_ERROR_INVALID_DATA
 *   naming the reason
 */
gboolean
lf_profile_name_is_valid(
	const gchar  *name,
	GError      **error
);

/**
 * lf_profile_new:
 * @name: (nullable): a profile name, %NULL for %LF_PROFILE_DEFAULT
 * @error: return location for a #GError
 *
 * The profile's paths, computed from the XDG directories now (nothing
 * is created).
 *
 * Returns: (transfer full) (nullable): the profile, %NULL with the error
 *   of lf_profile_name_is_valid()
 */
LfProfile *
lf_profile_new(
	const gchar  *name,
	GError      **error
);

/**
 * lf_profile_get_name:
 * @self: an #LfProfile
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_profile_get_name(LfProfile *self);

/**
 * lf_profile_is_default:
 * @self: an #LfProfile
 *
 * Returns: %TRUE for %LF_PROFILE_DEFAULT
 */
gboolean
lf_profile_is_default(LfProfile *self);

/**
 * lf_profile_get_config_dir:
 * @self: an #LfProfile
 *
 * Returns: (transfer none): $XDG_CONFIG_HOME/librefall for the default
 *   profile, $XDG_CONFIG_HOME/librefall/profiles/NAME for another
 */
const gchar *
lf_profile_get_config_dir(LfProfile *self);

/**
 * lf_profile_get_data_dir:
 * @self: an #LfProfile
 *
 * Returns: (transfer none): $XDG_DATA_HOME/librefall for the default
 *   profile, $XDG_DATA_HOME/librefall/profiles/NAME for another
 */
const gchar *
lf_profile_get_data_dir(LfProfile *self);

/**
 * lf_profile_build_config_path:
 * @self: an #LfProfile
 * @file: a file name ("config.yaml", "macros.yaml")
 *
 * Returns: (transfer full): @file in the profile's configuration
 *   directory
 */
gchar *
lf_profile_build_config_path(
	LfProfile   *self,
	const gchar *file
);

/**
 * lf_profile_build_data_path:
 * @self: an #LfProfile
 * @file: a file or directory name ("saves", "achievements.yaml")
 *
 * Returns: (transfer full): @file in the profile's data directory
 */
gchar *
lf_profile_build_data_path(
	LfProfile   *self,
	const gchar *file
);

/**
 * lf_profile_get_saves_dir:
 * @self: an #LfProfile
 *
 * Returns: (transfer full): the default save directory (`saves` in the
 *   data directory); `saves.dir` and `--saves-dir` override it
 */
gchar *
lf_profile_get_saves_dir(LfProfile *self);

/**
 * lf_profile_get_screenshots_dir:
 * @self: an #LfProfile
 *
 * Returns: (transfer full): where the screenshot action writes
 *   (%LF_PROFILE_SCREENSHOTS_DIR in the data directory)
 */
gchar *
lf_profile_get_screenshots_dir(LfProfile *self);

/**
 * lf_profile_exists:
 * @self: an #LfProfile
 *
 * Returns: %TRUE for the default profile (always there) and for another
 *   whose configuration or data directory exists
 */
gboolean
lf_profile_exists(LfProfile *self);

/**
 * lf_profile_ensure:
 * @self: an #LfProfile
 * @error: return location for a #GError
 *
 * Creates the configuration and data directories (with the parents).
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_IO
 */
gboolean
lf_profile_ensure(
	LfProfile  *self,
	GError    **error
);

/**
 * lf_profile_get_active:
 *
 * The process's profile: every path of the configuration, the saves and
 * the account files is resolved through it.  The default profile until
 * lf_profile_set_active().
 *
 * Returns: (transfer none): the active profile
 */
LfProfile *
lf_profile_get_active(void);

/**
 * lf_profile_set_active:
 * @profile: (nullable): the new active profile, %NULL for a fresh default
 *   one (the XDG directories are read again)
 *
 * Selects the process's profile.  Objects that resolved their paths
 * already keep them: `--profile` sets it before the configuration loads,
 * a switch from the profiles page restarts into the profile.
 */
void
lf_profile_set_active(LfProfile *profile);

/**
 * lf_profile_list:
 *
 * The profiles there are: %LF_PROFILE_DEFAULT first, then every valid
 * name with a directory under either `profiles/` directory, sorted.
 *
 * Returns: (transfer full): the names
 */
gchar **
lf_profile_list(void);

/**
 * lf_profile_create:
 * @name: a new profile name
 * @error: return location for a #GError
 *
 * Creates a profile's directories.
 *
 * Returns: (transfer full) (nullable): the profile; %NULL with
 *   %LF_ERROR_INVALID_DATA for a bad name, %LF_ERROR_NOT_ALLOWED when it
 *   exists, %LF_ERROR_IO when a directory cannot be made
 */
LfProfile *
lf_profile_create(
	const gchar  *name,
	GError      **error
);

/**
 * lf_profile_delete:
 * @name: a profile name
 * @error: return location for a #GError
 *
 * Deletes a profile without losing anything: its two directories move
 * into `deleted-profiles/NAME-<UTC time>/` (`config` and `data`) of the
 * XDG data directory, from where they can be moved back by hand.
 *
 * Returns: %TRUE on success; %FALSE with %LF_ERROR_INVALID_DATA for a bad
 *   name, %LF_ERROR_NOT_ALLOWED for the default or the active profile,
 *   %LF_ERROR_NOT_FOUND when it does not exist, %LF_ERROR_IO when a move
 *   fails (what moved already stays moved; nothing is removed)
 */
gboolean
lf_profile_delete(
	const gchar  *name,
	GError      **error
);

/**
 * lf_profile_request_switch:
 * @name: (nullable): the profile to restart into, %NULL to cancel a
 *   request
 * @error: return location for a #GError
 *
 * The profiles page's "Use": every path of a running process is resolved
 * already, so the switch is a restart.  The request is recorded; the
 * `librefall` executable, once its loop ended, starts itself again with
 * `--profile NAME` and the rest of its command line.  The caller then
 * asks the session to quit.
 *
 * Returns: %TRUE when recorded; %FALSE with the error of
 *   lf_profile_name_is_valid() or %LF_ERROR_NOT_FOUND for a profile that
 *   does not exist
 */
gboolean
lf_profile_request_switch(
	const gchar  *name,
	GError      **error
);

/**
 * lf_profile_get_requested_switch:
 *
 * Returns: (transfer none) (nullable): the profile
 *   lf_profile_request_switch() asked for
 */
const gchar *
lf_profile_get_requested_switch(void);

G_END_DECLS

#endif /* LF_PROFILE_H */
