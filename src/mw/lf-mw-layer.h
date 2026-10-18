/*
 * lf-mw-layer.h - the opt-in Morrowind layer: the player's Morrowind
 * install opened once (archives, records, skeletons, animations, the
 * item map) and turned into dressed, animated bodies
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_LAYER_H
#define LF_MW_LAYER_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "mw/lf-mw-install.h"
#include "mw/lf-mw-vfs.h"
#include "mw/lf-mw-catalog.h"
#include "mw/lf-mw-item-map.h"
#include "mw/lf-mw-actor.h"

G_BEGIN_DECLS

/**
 * LF_MW_LAYER_SKELETON:
 * The third-person skeleton and its animations.
 */
#define LF_MW_LAYER_SKELETON "meshes/base_anim.nif"
/**
 * LF_MW_LAYER_SKELETON_FEMALE:
 * The female third-person skeleton (falls back to %LF_MW_LAYER_SKELETON).
 */
#define LF_MW_LAYER_SKELETON_FEMALE "meshes/base_anim_female.nif"
/**
 * LF_MW_LAYER_SKELETON_BEAST:
 * The beast races' skeleton (digitigrade legs, a tail).
 */
#define LF_MW_LAYER_SKELETON_BEAST "meshes/base_animkna.nif"
/**
 * LF_MW_LAYER_SKELETON_1ST:
 * The first-person arms' skeleton.
 */
#define LF_MW_LAYER_SKELETON_1ST "meshes/base_anim.1st.nif"
/**
 * LF_MW_LAYER_SKELETON_1ST_BEAST:
 * The beast races' first-person skeleton.
 */
#define LF_MW_LAYER_SKELETON_1ST_BEAST "meshes/base_animkna.1st.nif"
/**
 * LF_MW_LAYER_ANIMATION:
 * The third-person KF.
 */
#define LF_MW_LAYER_ANIMATION "meshes/xbase_anim.kf"
/**
 * LF_MW_LAYER_ANIMATION_BEAST:
 * The beast races' KF.
 */
#define LF_MW_LAYER_ANIMATION_BEAST "meshes/xbase_animkna.kf"
/**
 * LF_MW_LAYER_ANIMATION_1ST:
 * The first-person KF.
 */
#define LF_MW_LAYER_ANIMATION_1ST "meshes/xbase_anim.1st.kf"
/**
 * LF_MW_LAYER_ANIMATION_1ST_BEAST:
 * The beast races' first-person KF.
 */
#define LF_MW_LAYER_ANIMATION_1ST_BEAST "meshes/xbase_animkna.1st.kf"

#define LF_TYPE_MW_LAYER (lf_mw_layer_get_type())

G_DECLARE_FINAL_TYPE(LfMwLayer, lf_mw_layer, LF, MW_LAYER, GObject)

/**
 * LfMwLayer:
 * The Morrowind data the bodies are made of.  Building one needs the
 * player's install; without it the game stays classic
 * (lf_mw_layer_new_from_config() explains why).
 */

/**
 * lf_mw_layer_new:
 * @vfs: the archives (and loose files)
 * @catalog: the records
 * @item_map: the Daggerfall item map
 * @error: return location for a #GError
 *
 * Loads the skeletons and KFs.  Beast and female skeletons are
 * optional (the base ones stand in).
 *
 * Returns: (transfer full) (nullable): the layer, or %NULL with
 *   %LF_ERROR_NOT_FOUND when the base skeleton, the first-person
 *   skeleton or their KFs are missing
 */
LfMwLayer *
lf_mw_layer_new(
	LfMwVfs      *vfs,
	LfMwCatalog  *catalog,
	LfMwItemMap  *item_map,
	GError      **error
);

/**
 * lf_mw_layer_new_for_install:
 * @install: a valid install
 * @error: return location for a #GError
 *
 * Opens the archives, reads the masters in load order into a catalog
 * and takes the built-in item map.
 *
 * Returns: (transfer full) (nullable): the layer, or %NULL
 */
LfMwLayer *
lf_mw_layer_new_for_install(
	LfMwInstall  *install,
	GError      **error
);

/**
 * lf_mw_layer_new_from_config:
 * @config: the configuration (morrowind.path, morrowind.autodetect)
 * @error: return location for a #GError
 *
 * Finds the install as `--list-installs` does.  Without one the error
 * says so and how to point the game at it.
 *
 * Returns: (transfer full) (nullable): the layer, or %NULL
 */
LfMwLayer *
lf_mw_layer_new_from_config(
	LfConfig  *config,
	GError   **error
);

/**
 * lf_mw_layer_get_vfs:
 * @self: an #LfMwLayer
 * Returns: (transfer none): the archives
 */
LfMwVfs *
lf_mw_layer_get_vfs(LfMwLayer *self);

/**
 * lf_mw_layer_get_catalog:
 * @self: an #LfMwLayer
 * Returns: (transfer none): the records
 */
LfMwCatalog *
lf_mw_layer_get_catalog(LfMwLayer *self);

/**
 * lf_mw_layer_get_item_map:
 * @self: an #LfMwLayer
 * Returns: (transfer none): the item map
 */
LfMwItemMap *
lf_mw_layer_get_item_map(LfMwLayer *self);

/**
 * lf_mw_layer_create_actor:
 * @self: an #LfMwLayer
 * @race: a Daggerfall race (%LF_RACE_NONE dresses a Breton)
 * @female: a woman's body
 * @first_person: first-person arms instead of a whole body
 * @head: head index
 * @hair: hair index
 * @worn: (array zero-terminated=1) (nullable): ARMO and CLOT ids
 * @error: return location for a #GError
 *
 * Assembles the body (lf_mw_body_assemble()) on the race's skeleton
 * with its KF, idling.
 *
 * Returns: (transfer full) (nullable): the actor, or %NULL
 */
LfMwActor *
lf_mw_layer_create_actor(
	LfMwLayer          *self,
	LfRace              race,
	gboolean            female,
	gboolean            first_person,
	guint               head,
	guint               hair,
	const gchar *const *worn,
	GError            **error
);

/**
 * lf_mw_layer_get_weapon_model:
 * @self: an #LfMwLayer
 * @template_index: a Daggerfall weapon template
 * @material: its weapon material
 * Returns: (transfer none) (nullable): the WEAP record's mesh
 */
const gchar *
lf_mw_layer_get_weapon_model(
	LfMwLayer *self,
	gint       template_index,
	gint       material
);

G_END_DECLS

#endif /* LF_MW_LAYER_H */
