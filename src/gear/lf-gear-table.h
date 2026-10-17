/*
 * lf-gear-table.h - the gear tiers' data (data/tables/gear.yaml)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org).  The ladder's thresholds, the
 * affix pool, curses, legendary records, gems, gear sets, creature
 * themes and the services' prices, parsed and validated once.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GEAR_TABLE_H
#define LF_GEAR_TABLE_H

#include <glib-object.h>
#include "lf-types.h"
#include "items/lf-item-tier.h"

G_BEGIN_DECLS

#define LF_TYPE_GEAR_TABLE (lf_gear_table_get_type())
G_DECLARE_FINAL_TYPE(LfGearTable, lf_gear_table, LF, GEAR_TABLE, GObject)

/**
 * lf_gear_table_new_from_data:
 * @data: the `data` node of a gear table (an a{sv} as #LfTables gives)
 * @error: return location for a #GError
 *
 * Parses and checks the whole table: every tier, affix, curse,
 * legendary, gem, set and theme must be complete and name known kinds,
 * attributes, skills and groups; legendaries' affixes and themes'
 * signatures must name records of the table.
 *
 * Returns: (transfer full) (nullable): the table, %NULL with
 *   %LF_ERROR_INVALID_DATA naming the bad record
 */
LfGearTable *
lf_gear_table_new_from_data(
	GVariant  *data,
	GError   **error
);

/**
 * lf_gear_table_get_default:
 *
 * The built-in table (data/tables/gear.yaml through
 * lf_tables_get_default()), parsed once.
 *
 * Returns: (transfer none) (nullable): the table, %NULL when the built-in
 *   data does not parse (a build error, logged)
 */
LfGearTable *
lf_gear_table_get_default(void);

/**
 * lf_gear_table_get_affix_ids:
 * @self: an #LfGearTable
 *
 * Returns: (transfer full): the affix pool's ids, in table order
 */
gchar **
lf_gear_table_get_affix_ids(LfGearTable *self);

/**
 * lf_gear_table_get_legendary_ids:
 * @self: an #LfGearTable
 *
 * Returns: (transfer full): the legendary records' ids
 */
gchar **
lf_gear_table_get_legendary_ids(LfGearTable *self);

/**
 * lf_gear_table_get_legendary_name:
 * @self: an #LfGearTable
 * @id: a legendary id
 *
 * Returns: (transfer none) (nullable): its name
 */
const gchar *
lf_gear_table_get_legendary_name(
	LfGearTable *self,
	const gchar *id
);

/**
 * lf_gear_table_get_gem_id:
 * @self: an #LfGearTable
 * @group_index: an index of the gems item group
 *
 * Returns: (transfer none) (nullable): the gem's id, %NULL when that gem
 *   gives nothing in a socket
 */
const gchar *
lf_gear_table_get_gem_id(
	LfGearTable *self,
	gint         group_index
);

/**
 * lf_gear_table_get_set_ids:
 * @self: an #LfGearTable
 *
 * Returns: (transfer full): the gear sets' ids
 */
gchar **
lf_gear_table_get_set_ids(LfGearTable *self);

/**
 * lf_gear_table_get_set_name:
 * @self: an #LfGearTable
 * @id: a set id
 *
 * Returns: (transfer none) (nullable): its name
 */
const gchar *
lf_gear_table_get_set_name(
	LfGearTable *self,
	const gchar *id
);

/**
 * lf_gear_table_get_theme_id:
 * @self: an #LfGearTable
 * @mobile_id: a foe's mobile id (classes 128 and up)
 *
 * Returns: (transfer none) (nullable): the creature theme of the foe
 */
const gchar *
lf_gear_table_get_theme_id(
	LfGearTable *self,
	gint         mobile_id
);

G_END_DECLS

#endif /* LF_GEAR_TABLE_H */
