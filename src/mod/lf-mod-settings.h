/*
 * lf-mod-settings.h - per-mod settings: schemas from mod.yaml, values per profile
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  A mod declares its settings in its manifest:
 *
 *   settings:
 *     - name: multiplier
 *       type: float            # bool, int, float, string, enum
 *       default: 2
 *       min: 1                 # int and float only, both optional
 *       max: 10
 *       label: "Gold found"    # shown by the settings window
 *       description: "How much more gold piles and bodies carry"
 *     - name: mode
 *       type: enum
 *       choices: [piles, bodies, both]
 *       default: both
 *
 * #LfModSettings validates every schema when the mod host discovers the
 * mods (a bad schema fails that mod with a #GError), keeps the player's
 * values in one YAML file of the account's (later the profile's) config
 * directory, and tells scripts about changes (the "changed" signal and
 * %LF_HOOK_MOD_SETTING_CHANGED).  See docs/mods/settings.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MOD_SETTINGS_H
#define LF_MOD_SETTINGS_H

#include <glib-object.h>

#include "lf-types.h"
#include "hooks/lf-hook-bus.h"

G_BEGIN_DECLS

/**
 * LF_MOD_SETTINGS_FILE_NAME:
 *
 * The values file's name inside the account's config directory.
 */
#define LF_MOD_SETTINGS_FILE_NAME "mod-settings.yaml"

/**
 * LF_MOD_SETTINGS_FILE_VERSION:
 *
 * The layout version written into the values file.
 */
#define LF_MOD_SETTINGS_FILE_VERSION (1)

/**
 * LfModSettingKind:
 * @LF_MOD_SETTING_KIND_BOOL: true or false
 * @LF_MOD_SETTING_KIND_INT: a whole number, optionally within min .. max
 * @LF_MOD_SETTING_KIND_FLOAT: a number, optionally within min .. max
 * @LF_MOD_SETTING_KIND_STRING: free text
 * @LF_MOD_SETTING_KIND_ENUM: one of the setting's choices
 *
 * The type of a mod setting; the nicks (`bool`, `int`, `float`,
 * `string`, `enum`) are the `type:` values of mod.yaml.
 */
typedef enum {
	LF_MOD_SETTING_KIND_BOOL,
	LF_MOD_SETTING_KIND_INT,
	LF_MOD_SETTING_KIND_FLOAT,
	LF_MOD_SETTING_KIND_STRING,
	LF_MOD_SETTING_KIND_ENUM
} LfModSettingKind;

GType lf_mod_setting_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOD_SETTING_KIND (lf_mod_setting_kind_get_type())

/**
 * LfModSetting:
 *
 * One declared setting of a mod (reference-counted boxed type,
 * immutable once parsed).
 */
typedef struct _LfModSetting LfModSetting;

GType lf_mod_setting_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOD_SETTING (lf_mod_setting_get_type())

/**
 * lf_mod_setting_ref:
 * @self: a setting
 *
 * Returns: (transfer full): @self
 */
LfModSetting *
lf_mod_setting_ref(LfModSetting *self);

/**
 * lf_mod_setting_unref:
 * @self: (transfer full): a setting
 */
void
lf_mod_setting_unref(LfModSetting *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfModSetting, lf_mod_setting_unref)

/**
 * lf_mod_setting_get_name:
 * @self: a setting
 *
 * Returns: (transfer none): its name (`[a-z0-9_-]+`)
 */
const gchar *
lf_mod_setting_get_name(LfModSetting *self);

/**
 * lf_mod_setting_get_kind:
 * @self: a setting
 *
 * Returns: its type
 */
LfModSettingKind
lf_mod_setting_get_kind(LfModSetting *self);

/**
 * lf_mod_setting_get_label:
 * @self: a setting
 *
 * Returns: (transfer none): the label shown to the player (the name
 *   when the manifest gives none)
 */
const gchar *
lf_mod_setting_get_label(LfModSetting *self);

/**
 * lf_mod_setting_get_description:
 * @self: a setting
 *
 * Returns: (transfer none) (nullable): its description
 */
const gchar *
lf_mod_setting_get_description(LfModSetting *self);

/**
 * lf_mod_setting_get_default:
 * @self: a setting
 *
 * Returns: (transfer none): the default value: `b`, `x`, `d` or `s`
 *   (strings and enums)
 */
GVariant *
lf_mod_setting_get_default(LfModSetting *self);

/**
 * lf_mod_setting_get_range:
 * @self: a setting
 * @out_min: (out) (optional): the lowest value, -G_MAXDOUBLE without one
 * @out_max: (out) (optional): the highest value, G_MAXDOUBLE without one
 *
 * Returns: %TRUE when the manifest gave a min or a max
 */
gboolean
lf_mod_setting_get_range(
	LfModSetting *self,
	gdouble      *out_min,
	gdouble      *out_max
);

/**
 * lf_mod_setting_get_choices:
 * @self: a setting
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): an
 *   enum setting's choices, %NULL for other kinds
 */
const gchar * const *
lf_mod_setting_get_choices(LfModSetting *self);

/**
 * lf_mod_setting_parse_value:
 * @self: a setting
 * @text: a value as text (`true`, `3`, `2.5`, a choice)
 * @error: return location for a #GError
 *
 * Reads @text as a value of the setting, checked as
 * lf_mod_setting_check_value() does.
 *
 * Returns: (transfer full) (nullable): the value, %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GVariant *
lf_mod_setting_parse_value(
	LfModSetting  *self,
	const gchar   *text,
	GError       **error
);

/**
 * lf_mod_setting_check_value:
 * @self: a setting
 * @value: a value
 * @error: return location for a #GError
 *
 * Converts @value to the setting's type (an integer is a fine float, a
 * whole float a fine int, a string is parsed) and checks the range and
 * the choices.
 *
 * Returns: (transfer full) (nullable): the value in the setting's own
 *   variant type, %NULL with %LF_ERROR_INVALID_DATA
 */
GVariant *
lf_mod_setting_check_value(
	LfModSetting  *self,
	GVariant      *value,
	GError       **error
);

/**
 * lf_mod_setting_format_value:
 * @self: a setting
 * @value: a value of the setting
 *
 * Returns: (transfer full): @value as text, as lf_mod_setting_parse_value()
 *   reads it back
 */
gchar *
lf_mod_setting_format_value(
	LfModSetting *self,
	GVariant     *value
);

/**
 * lf_mod_setting_new:
 * @name: the setting's name: printable text of 1 .. 128 bytes (looser
 *   than mod.yaml's `[a-z0-9_-]+`: a .dfmod's "Section.Key")
 * @kind: its type
 * @label: (nullable): the label shown to the player, @name without one
 * @description: (nullable): its description
 * @default_value: the default (converted as lf_mod_setting_check_value()); a floating reference is consumed
 * @minimum: the lowest value of an int or float, -G_MAXDOUBLE for none
 * @maximum: the highest value of an int or float, G_MAXDOUBLE for none
 * @choices: (array zero-terminated=1) (nullable): an enum's choices
 * @error: return location for a #GError
 *
 * Builds a setting outside a manifest (the settings of a Daggerfall
 * Unity bundle, lf_dfmod_get_settings()).  The default must fit the
 * kind, the range and the choices.
 *
 * Returns: (transfer full) (nullable): the setting, %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfModSetting *
lf_mod_setting_new(
	const gchar         *name,
	LfModSettingKind     kind,
	const gchar         *label,
	const gchar         *description,
	GVariant            *default_value,
	gdouble              minimum,
	gdouble              maximum,
	const gchar * const *choices,
	GError             **error
);

#define LF_TYPE_MOD_SETTINGS (lf_mod_settings_get_type())

G_DECLARE_FINAL_TYPE(LfModSettings, lf_mod_settings, LF, MOD_SETTINGS, GObject)

/**
 * lf_mod_settings_new:
 *
 * Returns: (transfer full): an empty store without a file
 */
LfModSettings *
lf_mod_settings_new(void);

/**
 * lf_mod_settings_parse_schema:
 * @schema: the manifest's `settings` value (from
 *   lrg_mod_manifest_get_extra(): a sequence `av` of mappings `a{sv}`
 *   of strings)
 * @error: return location for a #GError
 *
 * Validates a whole schema: every entry needs a unique `name`
 * (`[a-z0-9_-]+`) and a known `type`; defaults must fit their type,
 * range and choices; `min` must not exceed `max`; enums need at least
 * one choice; unknown keys are refused (they are typos).  Nothing is
 * registered.
 *
 * Returns: (transfer container) (element-type LfModSetting) (nullable):
 *   the settings in manifest order, %NULL with %LF_ERROR_INVALID_DATA
 */
GPtrArray *
lf_mod_settings_parse_schema(
	GVariant  *schema,
	GError   **error
);

/**
 * lf_mod_settings_register_mod:
 * @self: an #LfModSettings
 * @mod_id: the mod
 * @schema: (element-type LfModSetting): its settings
 *
 * Declares (or replaces) the settings of @mod_id.  Values stored in the
 * file for it are applied when they still fit the schema; the others
 * start at their defaults.
 */
void
lf_mod_settings_register_mod(
	LfModSettings *self,
	const gchar   *mod_id,
	GPtrArray     *schema
);

/**
 * lf_mod_settings_register_from_manifest:
 * @self: an #LfModSettings
 * @mod_id: the mod
 * @extra: (nullable): the manifest's fields (lrg_mod_manifest_get_extra())
 * @error: return location for a #GError
 *
 * Parses the `settings` field of @extra (lf_mod_settings_parse_schema())
 * and registers it; a manifest without one registers nothing.
 *
 * Returns: %FALSE with @error when the schema is invalid
 */
gboolean
lf_mod_settings_register_from_manifest(
	LfModSettings  *self,
	const gchar    *mod_id,
	GVariant       *extra,
	GError        **error
);

/**
 * lf_mod_settings_unregister_mod:
 * @self: an #LfModSettings
 * @mod_id: the mod
 *
 * Forgets @mod_id's schema; its values stay in the file.
 */
void
lf_mod_settings_unregister_mod(
	LfModSettings *self,
	const gchar   *mod_id
);

/**
 * lf_mod_settings_has_mod:
 * @self: an #LfModSettings
 * @mod_id: a mod
 *
 * Returns: %TRUE when @mod_id declared settings
 */
gboolean
lf_mod_settings_has_mod(
	LfModSettings *self,
	const gchar   *mod_id
);

/**
 * lf_mod_settings_list_mods:
 * @self: an #LfModSettings
 *
 * Returns: (transfer full): the mods with settings, sorted
 */
gchar **
lf_mod_settings_list_mods(LfModSettings *self);

/**
 * lf_mod_settings_get_schema:
 * @self: an #LfModSettings
 * @mod_id: a mod
 *
 * Returns: (transfer none) (element-type LfModSetting) (nullable): its
 *   settings in manifest order
 */
GPtrArray *
lf_mod_settings_get_schema(
	LfModSettings *self,
	const gchar   *mod_id
);

/**
 * lf_mod_settings_find:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a setting
 *
 * Returns: (transfer none) (nullable): the setting
 */
LfModSetting *
lf_mod_settings_find(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
);

/**
 * lf_mod_settings_get_value:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a setting
 *
 * Returns: (transfer none) (nullable): the current value, %NULL for an
 *   unknown setting
 */
GVariant *
lf_mod_settings_get_value(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
);

/**
 * lf_mod_settings_get_boolean:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a bool setting
 * @fallback: returned for an unknown setting or another kind
 *
 * Returns: the value
 */
gboolean
lf_mod_settings_get_boolean(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gboolean       fallback
);

/**
 * lf_mod_settings_get_int:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: an int setting (a float is truncated)
 * @fallback: returned for an unknown setting or another kind
 *
 * Returns: the value
 */
gint64
lf_mod_settings_get_int(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gint64         fallback
);

/**
 * lf_mod_settings_get_double:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a float or int setting
 * @fallback: returned for an unknown setting or another kind
 *
 * Returns: the value
 */
gdouble
lf_mod_settings_get_double(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name,
	gdouble        fallback
);

/**
 * lf_mod_settings_get_text:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a setting
 *
 * Returns: (transfer full) (nullable): the value as text, %NULL for an
 *   unknown setting
 */
gchar *
lf_mod_settings_get_text(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
);

/**
 * lf_mod_settings_set_value:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a setting
 * @value: the new value (converted by lf_mod_setting_check_value())
 * @error: return location for a #GError
 *
 * Changes a setting: on success the "changed" signal and
 * %LF_HOOK_MOD_SETTING_CHANGED fire (only when the value differs) and
 * the file is written when the store has one.
 *
 * Returns: %FALSE with %LF_ERROR_NOT_FOUND (unknown setting) or
 *   %LF_ERROR_INVALID_DATA (wrong type, out of range, not a choice);
 *   nothing changes then
 */
gboolean
lf_mod_settings_set_value(
	LfModSettings  *self,
	const gchar    *mod_id,
	const gchar    *name,
	GVariant       *value,
	GError        **error
);

/**
 * lf_mod_settings_set_text:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: a setting
 * @text: the new value as text
 * @error: return location for a #GError
 *
 * lf_mod_settings_set_value() from text (the settings window, YAML).
 *
 * Returns: %FALSE with @error; nothing changes then
 */
gboolean
lf_mod_settings_set_text(
	LfModSettings  *self,
	const gchar    *mod_id,
	const gchar    *name,
	const gchar    *text,
	GError        **error
);

/**
 * lf_mod_settings_reset:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @name: (nullable): a setting, %NULL for all of the mod's
 *
 * Puts settings back to their defaults (with notifications as
 * lf_mod_settings_set_value()).
 */
void
lf_mod_settings_reset(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *name
);

/**
 * lf_mod_settings_set_title:
 * @self: an #LfModSettings
 * @mod_id: a mod
 * @title: (nullable): the name the settings window and the mods page
 *   show for it (a .dfmod's title), %NULL for the id
 */
void
lf_mod_settings_set_title(
	LfModSettings *self,
	const gchar   *mod_id,
	const gchar   *title
);

/**
 * lf_mod_settings_get_title:
 * @self: an #LfModSettings
 * @mod_id: a mod
 *
 * Returns: (transfer none) (nullable): the title set for @mod_id
 */
const gchar *
lf_mod_settings_get_title(
	LfModSettings *self,
	const gchar   *mod_id
);

/**
 * lf_mod_settings_set_hooks:
 * @self: an #LfModSettings
 * @hooks: (nullable): the bus %LF_HOOK_MOD_SETTING_CHANGED goes to
 */
void
lf_mod_settings_set_hooks(
	LfModSettings *self,
	LfHookBus     *hooks
);

/**
 * lf_mod_settings_set_path:
 * @self: an #LfModSettings
 * @path: (nullable): the values file, %NULL to keep values in memory
 *
 * Sets the file changes are written to.  It does not read it: call
 * lf_mod_settings_load().
 */
void
lf_mod_settings_set_path(
	LfModSettings *self,
	const gchar   *path
);

/**
 * lf_mod_settings_get_path:
 * @self: an #LfModSettings
 *
 * Returns: (transfer none) (nullable): the values file
 */
const gchar *
lf_mod_settings_get_path(LfModSettings *self);

/**
 * lf_mod_settings_get_default_path:
 *
 * Returns: (transfer full): `mod-settings.yaml` in
 *   lf_fs_get_account_config_dir()
 */
gchar *
lf_mod_settings_get_default_path(void);

/**
 * lf_mod_settings_load:
 * @self: an #LfModSettings
 * @error: return location for a #GError
 *
 * Reads the file (a missing one is empty).  The whole file is checked
 * before anything is applied; values of registered settings that do not
 * fit their schema fall back to the defaults, values of mods not
 * registered (yet) wait for them and are written back.
 *
 * Returns: %FALSE with %LF_ERROR_INVALID_DATA (malformed file) or
 *   %LF_ERROR_IO; the values do not change then
 */
gboolean
lf_mod_settings_load(
	LfModSettings  *self,
	GError        **error
);

/**
 * lf_mod_settings_save:
 * @self: an #LfModSettings
 * @error: return location for a #GError
 *
 * Writes every value that differs from its default (and the waiting
 * values of unregistered mods) to the file.  Without a path it does
 * nothing.
 *
 * Returns: %FALSE with @error when the file cannot be written
 */
gboolean
lf_mod_settings_save(
	LfModSettings  *self,
	GError        **error
);

G_END_DECLS

#endif /* LF_MOD_SETTINGS_H */
