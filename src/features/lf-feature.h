/*
 * lf-feature.h - optional gameplay features and their registry
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FEATURE_H
#define LF_FEATURE_H

#include <glib-object.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "game/lf-game.h"

G_BEGIN_DECLS

#define LF_TYPE_FEATURE (lf_feature_get_type())

G_DECLARE_DERIVABLE_TYPE(LfFeature, lf_feature, LF, FEATURE, GObject)

/**
 * LfFeatureClass:
 * @parent_class: the parent class
 * @id: stable identifier used as the `features:` key, e.g. "quick-loot"
 * @description: one line for `--list-features`
 * @default_enabled: state when the configuration does not mention @id
 * @activate: connect hooks and set up state; return %FALSE with @error
 *   to refuse (the feature stays inactive)
 * @deactivate: undo @activate; hooks owned by "feature:<id>" are
 *   removed by the registry afterwards
 *
 * A self-contained optional system (third-person body, quick-loot,
 * travel options...).  Built-in features register their GType with
 * lf_feature_registry_register(); mods can register more.
 */
struct _LfFeatureClass {
	GObjectClass parent_class;

	const gchar *id;
	const gchar *description;
	gboolean     default_enabled;

	gboolean (*activate)   (LfFeature  *self,
	                        LfGame     *game,
	                        GError    **error);
	void     (*deactivate) (LfFeature  *self,
	                        LfGame     *game);

	gpointer _reserved[8];
};

/**
 * lf_feature_get_id:
 * @self: an #LfFeature
 *
 * Returns: (transfer none): the class id
 */
const gchar *
lf_feature_get_id(LfFeature *self);

/**
 * lf_feature_is_active:
 * @self: an #LfFeature
 *
 * Returns: %TRUE between a successful activation and deactivation
 */
gboolean
lf_feature_is_active(LfFeature *self);

/**
 * lf_feature_get_option:
 * @self: an #LfFeature
 * @config: the configuration
 * @option: an option key under `features.<id>`
 * @default_value: (nullable): returned when unset
 *
 * Returns: (transfer none) (nullable): the raw option text
 */
const gchar *
lf_feature_get_option(
	LfFeature   *self,
	LfConfig    *config,
	const gchar *option,
	const gchar *default_value
);

/* --- registry --- */

/**
 * lf_feature_registry_register:
 * @type: a concrete #LfFeature subclass
 *
 * Registers a feature type (idempotent).  Its class id must be unique.
 *
 * Returns: %TRUE when registered or already present
 */
gboolean
lf_feature_registry_register(GType type);

/**
 * lf_feature_registry_list:
 *
 * Returns: (transfer container) (element-type GType): registered
 *   feature types, in registration order
 */
GArray *
lf_feature_registry_list(void);

/**
 * lf_feature_registry_ensure_builtin:
 *
 * Registers librefall's built-in features.
 */
void
lf_feature_registry_ensure_builtin(void);

/**
 * lf_feature_registry_describe:
 *
 * Returns: (transfer full): "id  [on|off by default]  description"
 *   lines for every registered feature
 */
gchar *
lf_feature_registry_describe(void);

/**
 * lf_feature_activate_all:
 * @game: the running game
 * @config: decides which features are enabled
 *
 * Instantiates and activates every enabled feature.  Failures are
 * reported with g_warning() and skip that feature only.
 *
 * Returns: (transfer container) (element-type LfFeature): the active
 *   features
 */
GPtrArray *
lf_feature_activate_all(
	LfGame   *game,
	LfConfig *config
);

/**
 * lf_feature_deactivate_all:
 * @game: the running game
 * @features: (element-type LfFeature): from lf_feature_activate_all()
 *
 * Deactivates in reverse order and removes their hooks.
 */
void
lf_feature_deactivate_all(
	LfGame    *game,
	GPtrArray *features
);

G_END_DECLS

#endif /* LF_FEATURE_H */
