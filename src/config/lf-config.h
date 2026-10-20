/*
 * lf-config.h - librefall configuration (YAML schema + values)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONFIG_H
#define LF_CONFIG_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_CONFIG (lf_config_get_type())

G_DECLARE_FINAL_TYPE(LfConfig, lf_config, LF, CONFIG, GObject)

/**
 * LfConfig:
 *
 * Every configurable option of librefall.
 *
 * The GObject properties of #LfConfig are the configuration schema:
 * each property's type, default, range and blurb drive YAML parsing,
 * validation, `--generate-yaml-config` and the reference documentation.
 * A property named "section-key" maps to the YAML path "section.key"
 * (the first dash separates the section), e.g. "camera-mode" is
 * `camera: { mode: ... }`.
 *
 * Two sections are not properties: `input:` (action → key bindings)
 * and `features:` (per-feature mappings owned by each feature).
 *
 * Precedence, lowest to highest: built-in defaults, YAML file, C
 * configuration, command line overrides.  The Daggerfall data path has
 * its own order with the `LIBREFALL_ARENA2` environment variable on top;
 * see #LfInstallLocator.
 */

/**
 * lf_config_new:
 *
 * Returns: (transfer full): a configuration holding built-in defaults
 */
LfConfig *
lf_config_new(void);

/**
 * lf_config_get_default:
 *
 * The process-wide configuration used by the engine and handed to the
 * C configuration's `lf_config_init()`.
 *
 * Returns: (transfer none): the default #LfConfig
 */
LfConfig *
lf_config_get_default(void);

/**
 * lf_config_copy:
 * @self: an #LfConfig
 *
 * Returns: (transfer full): an independent copy of every option,
 *   binding and feature setting
 */
LfConfig *
lf_config_copy(LfConfig *self);

/**
 * lf_config_assign:
 * @self: an #LfConfig to overwrite
 * @source: the configuration to copy from
 *
 * Replaces every option, binding and feature setting of @self with
 * those of @source, emitting notify for changed options.  Used to roll
 * back a failed C configuration.
 */
void
lf_config_assign(
	LfConfig *self,
	LfConfig *source
);

/**
 * lf_config_get_default_c_source:
 *
 * Returns: (transfer none): the commented C configuration template
 *   shipped as data/default-config.c
 */
const gchar *
lf_config_get_default_c_source(void);

/**
 * lf_config_find_yaml:
 * @explicit_path: (nullable): a path given with `--config`
 *
 * Search order: @explicit_path (a leading ~/ is the home directory),
 * the active profile's `config.yaml`
 * (`$XDG_CONFIG_HOME/librefall/config.yaml` for the default profile; for
 * another profile without one yet, the default profile's next),
 * `SYSCONFDIR/librefall/config.yaml`, `DATADIR/librefall/config.yaml`,
 * then `data/config.yaml` in the source tree (development builds).
 *
 * Returns: (transfer full) (nullable): the first existing file, or %NULL
 */
gchar *
lf_config_find_yaml(const gchar *explicit_path);

/**
 * lf_config_load_yaml_file:
 * @self: an #LfConfig
 * @path: a YAML file
 * @error: return location for a #GError
 *
 * Parses and validates the whole file before applying anything: on
 * error the configuration is unchanged.  Keys absent from the file keep
 * their current value.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_config_load_yaml_file(
	LfConfig     *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_config_load_yaml_data:
 * @self: an #LfConfig
 * @data: YAML text
 * @length: length of @data, or -1 when NUL-terminated
 * @error: return location for a #GError
 *
 * As lf_config_load_yaml_file() for an in-memory document.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_config_load_yaml_data(
	LfConfig     *self,
	const gchar  *data,
	gssize        length,
	GError      **error
);

/**
 * lf_config_set_from_string:
 * @self: an #LfConfig
 * @key: a dotted YAML path such as "camera.mode"
 * @value: the value in YAML scalar syntax, e.g. "third-person" or "true"
 * @error: return location for a #GError
 *
 * Sets one option from text, as used by `--set key=value`.  List
 * options take a comma-separated value.  `features.ID` (or
 * `features.ID.enabled`) switches the feature ID with true or false.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_config_set_from_string(
	LfConfig     *self,
	const gchar  *key,
	const gchar  *value,
	GError      **error
);

/**
 * lf_config_get_value_string:
 * @self: an #LfConfig
 * @key: a dotted YAML path
 *
 * Returns: (transfer full) (nullable): the current value rendered as a
 *   YAML scalar, or %NULL when @key is not an option
 */
gchar *
lf_config_get_value_string(
	LfConfig    *self,
	const gchar *key
);

/**
 * lf_config_list_keys:
 *
 * Returns: (transfer full) (array zero-terminated=1): every option's
 *   dotted YAML path in schema order.  Free with g_strfreev().
 */
gchar **
lf_config_list_keys(void);

/**
 * lf_config_to_yaml:
 * @self: an #LfConfig
 *
 * Renders the configuration as a commented YAML document that
 * lf_config_load_yaml_data() accepts.
 *
 * Returns: (transfer full): YAML text
 */
gchar *
lf_config_to_yaml(LfConfig *self);

/**
 * lf_config_get_user_yaml_path:
 *
 * The per-user YAML configuration the options window saves to and
 * lf_config_find_yaml() searches first:
 * `config.yaml` in the active profile's configuration directory
 * (lf_profile_build_config_path(): `$XDG_CONFIG_HOME/librefall/config.yaml`
 * for the default profile).  The file need not exist.
 *
 * Returns: (transfer full): the path
 */
gchar *
lf_config_get_user_yaml_path(void);

/**
 * lf_config_save_yaml_file:
 * @self: an #LfConfig
 * @path: (nullable): where to write; %NULL is
 *   lf_config_get_user_yaml_path()
 * @error: return location for a #GError
 *
 * Writes lf_config_to_yaml() to @path, creating its directory, through
 * a temporary file renamed over the old one (a failed write leaves the
 * old file intact).  Every option is written, including values a
 * command line override (`--set`, `--seed`, ...) set for this run:
 * callers that save from a running game (the options window) save a
 * copy holding only the options they edit (lf_config_copy() of a
 * configuration loaded from the user file).
 *
 * Returns: %TRUE when the file was written; %FALSE with
 *   %LF_ERROR_IO otherwise
 */
gboolean
lf_config_save_yaml_file(
	LfConfig     *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_config_to_org_reference:
 *
 * Renders the schema (key, type, default, range, description) as an
 * org-mode table for docs/configuration/reference.org.
 *
 * Returns: (transfer full): org text
 */
gchar *
lf_config_to_org_reference(void);

/* --- typed convenience accessors (C configuration friendly) --- */

/**
 * lf_config_get_arena2_path:
 * @self: an #LfConfig
 *
 * Returns: (transfer none) (nullable): the configured ARENA2 path
 */
const gchar *
lf_config_get_arena2_path(LfConfig *self);

/**
 * lf_config_set_arena2_path:
 * @self: an #LfConfig
 * @path: (nullable): an install root, DAGGER directory or ARENA2 directory
 */
void
lf_config_set_arena2_path(
	LfConfig    *self,
	const gchar *path
);

/**
 * lf_config_get_camera_mode:
 * @self: an #LfConfig
 *
 * Returns: the configured start camera mode
 */
LfCameraMode
lf_config_get_camera_mode(LfConfig *self);

/**
 * lf_config_get_hud_piece:
 * @self: an #LfConfig
 * @key: a HUD piece's boolean property, e.g. "ui-quick-loot"
 *
 * Whether a HUD piece shows: its own option, or `ui.modern-hud` for the
 * pieces of the modern preset (lf_config_get_modern_hud_pieces()).
 *
 * Returns: %TRUE when the piece is on; %FALSE for an unknown or
 *   non-boolean key
 */
gboolean
lf_config_get_hud_piece(
	LfConfig    *self,
	const gchar *key
);

/**
 * lf_config_get_modern_hud_pieces:
 *
 * Returns: (transfer none) (array zero-terminated=1): the boolean
 *   options `ui.modern-hud` turns on
 */
const gchar * const *
lf_config_get_modern_hud_pieces(void);

/**
 * lf_config_get_modern_ui_settings:
 *
 * The option set of "the modern UI" (`--modern-ui` and the options
 * window's Modern UI button): the plus skin, every modern HUD piece
 * (`ui.modern-hud`), the modern talk style, the item tooltips, the
 * enhanced item lists, the unified map window and the shop quality on
 * the HUD, as `section.key=value` strings.
 *
 * Returns: (transfer none) (array zero-terminated=1): the settings, in
 *   the order they are applied
 */
const gchar * const *
lf_config_get_modern_ui_settings(void);

/**
 * lf_config_apply_modern_ui:
 * @self: an #LfConfig
 * @error: return location for a #GError, or %NULL
 *
 * Sets every option of lf_config_get_modern_ui_settings() on @self
 * (in memory only: nothing is written to a file).  Options set
 * afterwards (`-s`, the options window) still override them.
 *
 * Returns: %TRUE when every option was set
 */
gboolean
lf_config_apply_modern_ui(
	LfConfig  *self,
	GError   **error
);

/**
 * lf_config_is_modern_ui:
 * @self: an #LfConfig
 *
 * Returns: %TRUE when every option of lf_config_get_modern_ui_settings()
 *   has the preset's value
 */
gboolean
lf_config_is_modern_ui(LfConfig *self);

/**
 * lf_config_clear_modern_ui:
 * @self: an #LfConfig
 *
 * Puts every option of lf_config_get_modern_ui_settings() back to its
 * built-in default (the classic UI).
 */
void
lf_config_clear_modern_ui(LfConfig *self);

/**
 * lf_config_set_camera_mode:
 * @self: an #LfConfig
 * @mode: the start camera mode
 */
void
lf_config_set_camera_mode(
	LfConfig     *self,
	LfCameraMode  mode
);

/**
 * lf_config_get_start_location:
 * @self: an #LfConfig
 *
 * Returns: (transfer none) (nullable): the location name to start at
 */
const gchar *
lf_config_get_start_location(LfConfig *self);

/**
 * lf_config_set_start_location:
 * @self: an #LfConfig
 * @name: (nullable): a location name such as "Daggerfall"
 */
void
lf_config_set_start_location(
	LfConfig    *self,
	const gchar *name
);

/* --- input bindings --- */

/**
 * lf_config_get_binding:
 * @self: an #LfConfig
 * @action: an action name such as "move-forward"
 *
 * Returns: (transfer none) (nullable) (array zero-terminated=1): the
 *   keys bound to @action (e.g. "W", "Up"), or %NULL when unbound
 */
const gchar * const *
lf_config_get_binding(
	LfConfig    *self,
	const gchar *action
);

/**
 * lf_config_set_binding:
 * @self: an #LfConfig
 * @action: an action name
 * @keys: (nullable) (array zero-terminated=1): key names; %NULL unbinds
 *
 * Emits #LfConfig::binding-changed.
 */
void
lf_config_set_binding(
	LfConfig            *self,
	const gchar         *action,
	const gchar * const *keys
);

/**
 * lf_config_list_actions:
 * @self: an #LfConfig
 *
 * Returns: (transfer full) (array zero-terminated=1): bound action
 *   names, sorted.  Free with g_strfreev().
 */
gchar **
lf_config_list_actions(LfConfig *self);

/* --- features --- */

/**
 * lf_config_feature_is_enabled:
 * @self: an #LfConfig
 * @feature: a feature id such as "quick-loot"
 * @default_enabled: result when the YAML does not mention @feature
 *
 * Returns: whether @feature is enabled
 */
gboolean
lf_config_feature_is_enabled(
	LfConfig    *self,
	const gchar *feature,
	gboolean     default_enabled
);

/**
 * lf_config_set_feature_enabled:
 * @self: an #LfConfig
 * @feature: a feature id
 * @enabled: whether to enable it
 */
void
lf_config_set_feature_enabled(
	LfConfig    *self,
	const gchar *feature,
	gboolean     enabled
);

/**
 * lf_config_get_feature_option:
 * @self: an #LfConfig
 * @feature: a feature id
 * @option: an option key inside the feature's mapping
 *
 * Feature options are interpreted by the feature that owns them, so
 * they are kept as text.
 *
 * Returns: (transfer none) (nullable): the raw scalar, or %NULL
 */
const gchar *
lf_config_get_feature_option(
	LfConfig    *self,
	const gchar *feature,
	const gchar *option
);

/**
 * lf_config_list_features:
 * @self: an #LfConfig
 *
 * Returns: (transfer full) (array zero-terminated=1): feature ids
 *   mentioned by the configuration, sorted.  Free with g_strfreev().
 */
gchar **
lf_config_list_features(LfConfig *self);

/**
 * LfConfig::binding-changed:
 * @config: the #LfConfig
 * @action: the action whose keys lf_config_set_binding() replaced
 *
 * A running game re-resolves its input map (lf_input_reload_bindings()),
 * so a key rebound in the options window works at once.
 */

G_END_DECLS

#endif /* LF_CONFIG_H */
