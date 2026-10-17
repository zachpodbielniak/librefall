/*
 * lf-feature-list.h - the features pane's model: every enhancement on
 * or off
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  One list of everything librefall adds to the base
 * game that is switched on or off: every #LfFeature of the registry and
 * the boolean options of the M8 groups (the modern HUD pieces, quests,
 * achievements, the front end) and of the enhancements section.  A
 * toggle changes the running configuration and writes only that setting
 * to the profile's YAML file (lf_feature_list_save()).  See
 * docs/frontend/features.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FEATURE_LIST_H
#define LF_FEATURE_LIST_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LF_FEATURE_LIST_FEATURE_PREFIX:
 *
 * The key prefix of an #LfFeature's row ("feature:" + its id).
 */
#define LF_FEATURE_LIST_FEATURE_PREFIX "feature:"

/**
 * LfFeatureRow:
 * @key: the setting: an #LfConfig property name ("ui-quick-loot") or
 *   %LF_FEATURE_LIST_FEATURE_PREFIX + a feature id
 * @group: the group's title ("Modern HUD")
 * @name: the row's title
 * @description: what it does
 * @enabled: on or off now
 *
 * One row of the features pane.  Boxed; copy with lf_feature_row_copy().
 */
typedef struct {
	gchar    *key;
	gchar    *group;
	gchar    *name;
	gchar    *description;
	gboolean  enabled;
} LfFeatureRow;

GType lf_feature_row_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FEATURE_ROW (lf_feature_row_get_type())

/**
 * lf_feature_row_copy:
 * @row: a row
 *
 * Returns: (transfer full): a copy
 */
LfFeatureRow *
lf_feature_row_copy(const LfFeatureRow *row);

/**
 * lf_feature_row_free:
 * @row: (nullable): a row
 */
void
lf_feature_row_free(LfFeatureRow *row);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfFeatureRow, lf_feature_row_free)

/**
 * lf_feature_list_collect:
 * @config: the configuration
 *
 * Returns: (transfer full) (element-type LfFeatureRow): every row, by
 *   group (features, modern HUD, quests, achievements, front end,
 *   enhancements)
 */
GPtrArray *
lf_feature_list_collect(LfConfig *config);

/**
 * lf_feature_list_is_known:
 * @key: a row key
 *
 * Returns: %TRUE when @key is one of the pane's rows
 */
gboolean
lf_feature_list_is_known(const gchar *key);

/**
 * lf_feature_list_get:
 * @config: the configuration
 * @key: a row key
 *
 * Returns: whether the row is on (%FALSE for an unknown key)
 */
gboolean
lf_feature_list_get(
	LfConfig    *config,
	const gchar *key
);

/**
 * lf_feature_list_set:
 * @config: the configuration
 * @key: a row key
 * @enabled: on or off
 *
 * Sets the running configuration (not the file).
 *
 * Returns: %TRUE for a known key
 */
gboolean
lf_feature_list_set(
	LfConfig    *config,
	const gchar *key,
	gboolean     enabled
);

/**
 * lf_feature_list_save:
 * @config: the running configuration
 * @keys: (array zero-terminated=1): settings to write: #LfConfig
 *   property names or %LF_FEATURE_LIST_FEATURE_PREFIX + a feature id
 * @path: (nullable): the YAML file, %NULL for lf_config_get_user_yaml_path()
 * @error: return location for a #GError
 *
 * Writes @keys' values from @config into the user YAML file, everything
 * else of the file as it was (the file the options window saves; a run's
 * command line overrides are never saved).  A missing file starts from
 * the configuration lf_config_find_yaml() finds, else the defaults.
 *
 * Returns: %TRUE when written; %FALSE with %LF_ERROR_INVALID_DATA for an
 *   unknown key, the reading error (the file is not overwritten) or
 *   %LF_ERROR_IO
 */
gboolean
lf_feature_list_save(
	LfConfig            *config,
	const gchar * const *keys,
	const gchar         *path,
	GError             **error
);

G_END_DECLS

#endif /* LF_FEATURE_LIST_H */
