/*
 * lf-professions-table.h - the professions' data (data/tables/professions.yaml)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org, "The table").  The
 * professions, their ranks and specialisations, the materials, gather
 * nodes, crafting stations, recipes, the masterwork and gathering rolls
 * and the fishing catches, parsed and checked whole, with libregnum's
 * definitions (#LrgProfessionDef, #LrgRecipeDef, #LrgGatherNodeDef)
 * built from them.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PROFESSIONS_TABLE_H
#define LF_PROFESSIONS_TABLE_H

#include <glib-object.h>

G_BEGIN_DECLS

#define LF_TYPE_PROFESSIONS_TABLE (lf_professions_table_get_type())
G_DECLARE_FINAL_TYPE(LfProfessionsTable, lf_professions_table, LF, PROFESSIONS_TABLE, GObject)

/**
 * lf_professions_table_new_from_data:
 * @data: the table's `data` node (a{sv}, the YAML mapping of #LfTables)
 * @error: return location for a #GError
 *
 * Parses and checks the whole table: unknown professions, materials,
 * stations, specialisations, potion names are not checked here (the
 * potion is looked up when brewed), but every reference inside the
 * table, every number's range, every enum nick (categories, sources,
 * places, climates, building types, item groups, waters) is.  A bad
 * record fails with %LF_ERROR_INVALID_DATA naming it.
 *
 * Returns: (transfer full) (nullable): the table
 */
LfProfessionsTable *
lf_professions_table_new_from_data(
	GVariant  *data,
	GError   **error
);

/**
 * lf_professions_table_get_default:
 *
 * Returns: (transfer none) (nullable): the built-in table
 *   (data/tables/professions.yaml), parsed once
 */
LfProfessionsTable *
lf_professions_table_get_default(void);

/**
 * lf_professions_table_get_profession_ids:
 * @self: an #LfProfessionsTable
 *
 * Returns: (transfer full): the professions, in the table's order
 */
gchar **
lf_professions_table_get_profession_ids(LfProfessionsTable *self);

/**
 * lf_professions_table_get_recipe_ids:
 * @self: an #LfProfessionsTable
 * @profession: (nullable): a profession id, %NULL for all
 *
 * Returns: (transfer full): the recipes, by required skill then id
 */
gchar **
lf_professions_table_get_recipe_ids(
	LfProfessionsTable *self,
	const gchar        *profession
);

/**
 * lf_professions_table_get_material_ids:
 * @self: an #LfProfessionsTable
 *
 * Returns: (transfer full): the materials, sorted
 */
gchar **
lf_professions_table_get_material_ids(LfProfessionsTable *self);

/**
 * lf_professions_table_get_node_ids:
 * @self: an #LfProfessionsTable
 *
 * Returns: (transfer full): the gather nodes, in the table's order
 */
gchar **
lf_professions_table_get_node_ids(LfProfessionsTable *self);

/**
 * lf_professions_table_get_station_ids:
 * @self: an #LfProfessionsTable
 *
 * Returns: (transfer full): the crafting stations, in the table's order
 */
gchar **
lf_professions_table_get_station_ids(LfProfessionsTable *self);

/**
 * lf_professions_table_get_name:
 * @self: an #LfProfessionsTable
 * @id: a profession, material, recipe, station, node or
 *   "profession/specialisation" id
 *
 * Returns: (transfer none) (nullable): its display name
 */
const gchar *
lf_professions_table_get_name(
	LfProfessionsTable *self,
	const gchar        *id
);

/**
 * lf_professions_table_get_material_weight:
 * @self: an #LfProfessionsTable
 * @material: a material id
 *
 * Returns: kilograms per unit, 0 for an unknown material
 */
gdouble
lf_professions_table_get_material_weight(
	LfProfessionsTable *self,
	const gchar        *material
);

G_END_DECLS

#endif /* LF_PROFESSIONS_TABLE_H */
