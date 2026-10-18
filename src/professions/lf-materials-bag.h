/*
 * lf-materials-bag.h - the materials bag: gathered and salvaged materials
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org, "The materials
 * bag").  A separate store for profession materials (ore, herbs, hides,
 * fish, ingots, the scrap that U11.1's salvage yields), kept apart from
 * the inventory: counts per material and tier, no item objects, and no
 * weight unless professions.bag-weight says so.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MATERIALS_BAG_H
#define LF_MATERIALS_BAG_H

#include <glib-object.h>
#include "items/lf-item-tier.h"

G_BEGIN_DECLS

/**
 * LF_MATERIALS_BAG_MAX_COUNT:
 *
 * The most units one stack (a material at a tier) holds.
 */
#define LF_MATERIALS_BAG_MAX_COUNT (1000000)

#define LF_TYPE_MATERIALS_BAG (lf_materials_bag_get_type())
G_DECLARE_FINAL_TYPE(LfMaterialsBag, lf_materials_bag, LF, MATERIALS_BAG, GObject)

/**
 * LfMaterialsBag:
 *
 * Stacks of materials keyed by material id and #LfItemTier
 * (%LF_ITEM_TIER_NONE is stored as %LF_ITEM_TIER_COMMON).  Material ids
 * are free-form here (the professions table names them); counts never
 * go below 0 or above %LF_MATERIALS_BAG_MAX_COUNT.
 *
 * #LfMaterialsBag::changed fires after every change with the material's
 * id.  Single-threaded.
 */

/**
 * LfMaterialsBag::changed:
 * @bag: the bag
 * @material: the material id whose count changed ("" after a clear or a
 *   restore)
 */

/**
 * lf_materials_bag_new:
 *
 * Returns: (transfer full): an empty bag
 */
LfMaterialsBag *
lf_materials_bag_new(void);

/**
 * lf_materials_bag_add:
 * @self: an #LfMaterialsBag
 * @material: a material id
 * @tier: its tier (%LF_ITEM_TIER_NONE counts as common)
 * @delta: units to add (negative removes; the count never goes below 0)
 *
 * Returns: the stack's new count
 */
gint
lf_materials_bag_add(
	LfMaterialsBag *self,
	const gchar    *material,
	LfItemTier      tier,
	gint            delta
);

/**
 * lf_materials_bag_get_count:
 * @self: an #LfMaterialsBag
 * @material: a material id
 * @tier: a tier (%LF_ITEM_TIER_NONE counts as common)
 *
 * Returns: the units of @material at exactly @tier
 */
gint
lf_materials_bag_get_count(
	LfMaterialsBag *self,
	const gchar    *material,
	LfItemTier      tier
);

/**
 * lf_materials_bag_get_total:
 * @self: an #LfMaterialsBag
 * @material: a material id
 *
 * Returns: the units of @material at every tier
 */
gint
lf_materials_bag_get_total(
	LfMaterialsBag *self,
	const gchar    *material
);

/**
 * lf_materials_bag_take:
 * @self: an #LfMaterialsBag
 * @material: a material id
 * @count: units to take, at least 1
 * @out_tier_sum: (out) (optional): the sum of the tiers of the units
 *   taken (crafts average it)
 *
 * Takes @count units, the highest tiers first, or nothing when the bag
 * holds fewer.
 *
 * Returns: %TRUE when taken
 */
gboolean
lf_materials_bag_take(
	LfMaterialsBag *self,
	const gchar    *material,
	gint            count,
	gint           *out_tier_sum
);

/**
 * lf_materials_bag_get_materials:
 * @self: an #LfMaterialsBag
 *
 * Returns: (transfer full): the ids of the materials held, sorted
 */
gchar **
lf_materials_bag_get_materials(LfMaterialsBag *self);

/**
 * lf_materials_bag_get_stack_count:
 * @self: an #LfMaterialsBag
 *
 * Returns: the number of stacks (a material at a tier)
 */
guint
lf_materials_bag_get_stack_count(LfMaterialsBag *self);

/**
 * lf_materials_bag_get_stack:
 * @self: an #LfMaterialsBag
 * @index: 0 .. lf_materials_bag_get_stack_count() - 1, in material then
 *   tier order
 * @out_material: (out) (optional) (transfer none): the material id
 * @out_tier: (out) (optional): the tier
 * @out_count: (out) (optional): the units
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_materials_bag_get_stack(
	LfMaterialsBag  *self,
	guint            index,
	const gchar    **out_material,
	LfItemTier      *out_tier,
	gint            *out_count
);

/**
 * lf_materials_bag_clear:
 * @self: an #LfMaterialsBag
 *
 * Empties the bag.
 */
void
lf_materials_bag_clear(LfMaterialsBag *self);

/**
 * lf_materials_bag_save_state:
 * @self: an #LfMaterialsBag
 *
 * Returns: (transfer floating): the stacks as `a(ssi)`: material id,
 *   tier nick, count
 */
GVariant *
lf_materials_bag_save_state(LfMaterialsBag *self);

/**
 * lf_materials_bag_restore_state:
 * @self: an #LfMaterialsBag
 * @state: an `a(ssi)` from lf_materials_bag_save_state()
 * @error: return location for a #GError
 *
 * Replaces the bag's stacks.  Everything is checked first (the type,
 * empty ids, unknown tiers, counts out of range): bad data changes
 * nothing and fails with %LF_ERROR_INVALID_DATA.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_materials_bag_restore_state(
	LfMaterialsBag  *self,
	GVariant        *state,
	GError         **error
);

G_END_DECLS

#endif /* LF_MATERIALS_BAG_H */
