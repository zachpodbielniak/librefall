/*
 * lf-dfmod-settings.h - a .dfmod bundle's mod settings, changeable by the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A Daggerfall Unity bundle may carry a `modsettings` text asset
 * (Daggerfall Unity's ModSettings layout: Sections[] of Keys[], each key
 * typed by its `$type`: ToggleKey, SliderIntKey, SliderFloatKey,
 * MultipleChoiceKey, TextKey, ColorKey, TupleIntKey, TupleFloatKey).
 * Each key becomes an #LfModSetting named "Section.Key" of the bundle's
 * settings id ("dfmod:" and the bundle's name) in an #LfModSettings
 * store, the same store, file and window mod.yaml settings use, so the
 * player's changes persist in `mod-settings.yaml` and every reader of a
 * bundle setting (lf_dfmod_get_setting_boolean() and friends) gets the
 * player's value first, then the bundle's default.  See
 * docs/mods/dfmod.org ("Mod settings").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DFMOD_SETTINGS_H
#define LF_DFMOD_SETTINGS_H

#include <glib-object.h>

#include "lf-types.h"
#include "mod/lf-dfmod.h"
#include "mod/lf-mod-settings.h"

G_BEGIN_DECLS

/**
 * LF_DFMOD_SETTINGS_ID_PREFIX:
 *
 * What a bundle's settings id starts with (the bundle's name follows).
 */
#define LF_DFMOD_SETTINGS_ID_PREFIX "dfmod:"

/**
 * lf_dfmod_get_settings_id:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none): the id the bundle's settings are kept under
 *   in an #LfModSettings ("dfmod:" and lf_dfmod_get_name())
 */
const gchar *
lf_dfmod_get_settings_id(LfDfmod *self);

/**
 * lf_dfmod_get_settings:
 * @self: an #LfDfmod
 *
 * The bundle's settings, read once from its `modsettings` text asset.
 * A key whose type librefall does not know, or whose value does not fit
 * its type, is logged and left out; a document that does not read is
 * logged and gives none.
 *
 * Returns: (transfer none) (element-type LfModSetting): the settings in
 *   the file's order (empty for a bundle without settings)
 */
GPtrArray *
lf_dfmod_get_settings(LfDfmod *self);

/**
 * lf_dfmod_find_setting:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: the key's name
 *
 * Returns: (transfer none) (nullable): the setting, %NULL when the
 *   bundle has no such key
 */
LfModSetting *
lf_dfmod_find_setting(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
);

/**
 * lf_dfmod_get_setting:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: the key's name
 *
 * The player's value from the bundle's store (lf_dfmod_set_settings_store()),
 * else the bundle's default.  A stored value that does not fit the key
 * (a wrong type, out of range, not a choice) was logged and dropped when
 * the store read it, so it is never returned.
 *
 * Returns: (transfer none) (nullable): the value (`b`, `x`, `d` or
 *   `s`), %NULL when the bundle has no such key
 */
GVariant *
lf_dfmod_get_setting(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
);

/**
 * lf_dfmod_get_setting_boolean:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: a ToggleKey
 * @fallback: returned when the bundle has no such key or it is no toggle
 *
 * Returns: the value
 */
gboolean
lf_dfmod_get_setting_boolean(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gboolean     fallback
);

/**
 * lf_dfmod_get_setting_int:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: a SliderIntKey (a SliderFloatKey is truncated; a
 *   MultipleChoiceKey gives its choice's index, as Daggerfall Unity does)
 * @fallback: returned when the bundle has no such key or it is no number
 *
 * Returns: the value
 */
gint64
lf_dfmod_get_setting_int(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gint64       fallback
);

/**
 * lf_dfmod_get_setting_double:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: a SliderFloatKey or SliderIntKey
 * @fallback: returned when the bundle has no such key or it is no number
 *
 * Returns: the value
 */
gdouble
lf_dfmod_get_setting_double(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key,
	gdouble      fallback
);

/**
 * lf_dfmod_get_setting_string:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: any key
 *
 * Returns: (transfer full) (nullable): the value as text (a choice's
 *   name, a colour as `#RRGGBBAA`, a tuple as `first, second`), %NULL
 *   when the bundle has no such key
 */
gchar *
lf_dfmod_get_setting_string(
	LfDfmod     *self,
	const gchar *section,
	const gchar *key
);

/**
 * lf_dfmod_set_setting:
 * @self: an #LfDfmod
 * @section: (nullable): the key's section, %NULL for any
 * @key: the key's name
 * @value: the new value (converted by lf_mod_setting_check_value()); a floating reference is consumed
 * @error: return location for a #GError
 *
 * Changes the player's value in the bundle's store, which writes its
 * file and emits #LfDfmod::setting-changed.
 *
 * Returns: %FALSE with %LF_ERROR_NOT_FOUND (no such key),
 *   %LF_ERROR_UNSUPPORTED (no store) or %LF_ERROR_INVALID_DATA (a value
 *   that does not fit); nothing changes then
 */
gboolean
lf_dfmod_set_setting(
	LfDfmod      *self,
	const gchar  *section,
	const gchar  *key,
	GVariant     *value,
	GError      **error
);

/**
 * lf_dfmod_set_settings_store:
 * @self: an #LfDfmod
 * @store: (nullable): the store the player's values live in, %NULL for
 *   the bundle's defaults only
 *
 * Registers the bundle's settings in @store under
 * lf_dfmod_get_settings_id() (with the bundle's title), where the
 * values the store read from its file apply, and forwards the store's
 * changes of them as #LfDfmod::setting-changed.  Two bundles of one
 * name share one registration.  A bundle without settings registers
 * nothing.
 */
void
lf_dfmod_set_settings_store(
	LfDfmod       *self,
	LfModSettings *store
);

/**
 * lf_dfmod_get_settings_store:
 * @self: an #LfDfmod
 *
 * Returns: (transfer none) (nullable): the bundle's store
 */
LfModSettings *
lf_dfmod_get_settings_store(LfDfmod *self);

/**
 * lf_dfmod_set_default_settings_store:
 * @store: (nullable): the store every bundle with settings registers in
 *   (the mod host's, lf_mod_host_get_settings()), %NULL for none
 *
 * Attaches every open bundle and every bundle opened later to @store
 * (lf_dfmod_set_settings_store()); the reference is weak.  The mod host
 * sets its store here when none is set.
 */
void
lf_dfmod_set_default_settings_store(LfModSettings *store);

/**
 * lf_dfmod_get_default_settings_store:
 *
 * Returns: (transfer none) (nullable): the store set by
 *   lf_dfmod_set_default_settings_store()
 */
LfModSettings *
lf_dfmod_get_default_settings_store(void);

/**
 * lf_dfmod_lookup:
 * @settings_id: a settings id ("dfmod:NAME")
 *
 * An open bundle by its settings id (one that was opened from a file or
 * bytes and is still alive), for consumers that only kept the id (a
 * crop field laid long after its prefab was read).
 *
 * Returns: (transfer full) (nullable): the bundle
 */
LfDfmod *
lf_dfmod_lookup(const gchar *settings_id);

G_END_DECLS

#endif /* LF_DFMOD_SETTINGS_H */
