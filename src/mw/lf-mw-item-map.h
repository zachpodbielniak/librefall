/*
 * lf-mw-item-map.h - Daggerfall items to Morrowind armour, clothing and
 * weapon records (data/tables/mw-item-map.yaml)
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MW_ITEM_MAP_H
#define LF_MW_ITEM_MAP_H

#include <glib-object.h>
#include "lf-types.h"
#include "rules/lf-tables.h"

G_BEGIN_DECLS

/**
 * LF_MW_ITEM_MAP_TABLE:
 * The table's name in #LfTables.
 */
#define LF_MW_ITEM_MAP_TABLE "mw-item-map"

#define LF_TYPE_MW_ITEM_MAP (lf_mw_item_map_get_type())

G_DECLARE_FINAL_TYPE(LfMwItemMap, lf_mw_item_map, LF, MW_ITEM_MAP, GObject)

/**
 * LfMwItemMap:
 * Which Morrowind ARMO, CLOT or WEAP ids dress the Morrowind body for a
 * Daggerfall item: armour by template and material (with per-material
 * fallbacks for pieces a material lacks), weapons by template and
 * weapon material, clothing by template.
 */

/**
 * lf_mw_item_map_new:
 * @tables: tables holding %LF_MW_ITEM_MAP_TABLE
 * @error: return location for a #GError
 *
 * Validates the whole table first.
 *
 * Returns: (transfer full) (nullable): the map, or %NULL with
 *   %LF_ERROR_NOT_FOUND (no table) or %LF_ERROR_INVALID_DATA (a bad
 *   entry, a fallback naming a missing material, a fallback cycle)
 */
LfMwItemMap *
lf_mw_item_map_new(
	LfTables  *tables,
	GError   **error
);

/**
 * lf_mw_item_map_get_armor:
 * @self: an #LfMwItemMap
 * @template_index: a Daggerfall armour template (102 .. 112)
 * @material: the armour material (leather 0, chain 256, plate 512 + n)
 *
 * Returns: (transfer full) (array zero-terminated=1): the ARMO ids, in
 *   piece order (empty for an unknown template)
 */
GStrv
lf_mw_item_map_get_armor(
	LfMwItemMap *self,
	gint         template_index,
	gint         material
);

/**
 * lf_mw_item_map_get_weapon:
 * @self: an #LfMwItemMap
 * @template_index: a Daggerfall weapon template (113 .. 130)
 * @material: the weapon material (iron 0 .. daedric 9)
 *
 * Returns: (transfer none) (nullable): the WEAP id
 */
const gchar *
lf_mw_item_map_get_weapon(
	LfMwItemMap *self,
	gint         template_index,
	gint         material
);

/**
 * lf_mw_item_map_get_weapon_kind:
 * @self: an #LfMwItemMap
 * @template_index: a Daggerfall weapon template
 *
 * Returns: (transfer none) (nullable): the Morrowind weapon kind
 *   ("longsword", "war-axe", ...)
 */
const gchar *
lf_mw_item_map_get_weapon_kind(
	LfMwItemMap *self,
	gint         template_index
);

/**
 * lf_mw_item_map_get_clothing:
 * @self: an #LfMwItemMap
 * @template_index: a Daggerfall clothing template (141 .. 216)
 *
 * Returns: (transfer full) (array zero-terminated=1): the CLOT ids
 *   (empty when the piece has no counterpart)
 */
GStrv
lf_mw_item_map_get_clothing(
	LfMwItemMap *self,
	gint         template_index
);

/**
 * lf_mw_item_map_get_worn:
 * @self: an #LfMwItemMap
 * @items: (array length=n_items): worn Daggerfall items (#LfItem)
 * @n_items: number of @items
 *
 * The ARMO and CLOT ids for a set of worn items (weapons are skipped).
 *
 * Returns: (transfer full) (array zero-terminated=1): the ids
 */
GStrv
lf_mw_item_map_get_worn(
	LfMwItemMap   *self,
	LfItem *const *items,
	guint          n_items
);

G_END_DECLS

#endif /* LF_MW_ITEM_MAP_H */
