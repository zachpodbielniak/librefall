/*
 * lf-item-template-table.h - item templates by group and group index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  The group layout
 * (data/tables/item-groups.yaml) follows Daggerfall Unity's ItemHelper
 * and ItemEnums (MIT); the templates themselves come from the user's
 * FALL.EXE.  See docs/items/templates.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_TEMPLATE_TABLE_H
#define LF_ITEM_TEMPLATE_TABLE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-items-file.h"
#include "rules/lf-tables.h"

G_BEGIN_DECLS

#define LF_TYPE_ITEM_TEMPLATE_TABLE (lf_item_template_table_get_type())

G_DECLARE_FINAL_TYPE(LfItemTemplateTable, lf_item_template_table, LF, ITEM_TEMPLATE_TABLE, GObject)

/**
 * LfItemTemplateTable:
 *
 * The FALL.EXE templates (#LfItemsFile) joined with the group layout:
 * every template index belongs to one #LfItemGroup at a group index
 * (DFU `ItemHelper.GetGroupIndex`, e.g. weapons group index 0 is the
 * dagger).  Also knows each group's equip slot and the weapon/armor
 * classification the equip table and formulas need.  The session
 * builds one when FALL.EXE is readable (lf_session_get_item_templates()).
 */

/**
 * lf_item_template_table_new:
 * @items: the FALL.EXE templates
 * @tables: tables holding "item-groups"
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the table, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the group layout does not fit the
 *   templates
 */
LfItemTemplateTable *
lf_item_template_table_new(
	LfItemsFile  *items,
	LfTables     *tables,
	GError      **error
);

/**
 * lf_item_template_table_get_items_file:
 * @self: an #LfItemTemplateTable
 *
 * Returns: (transfer none): the templates
 */
LfItemsFile *
lf_item_template_table_get_items_file(LfItemTemplateTable *self);

/**
 * lf_item_template_table_get_template:
 * @self: an #LfItemTemplateTable
 * @template_index: a template index
 *
 * Returns: (transfer none) (nullable): the template
 */
const LfItemTemplate *
lf_item_template_table_get_template(
	LfItemTemplateTable *self,
	gint                 template_index
);

/**
 * lf_item_template_table_lookup:
 * @self: an #LfItemTemplateTable
 * @group: a group
 * @group_index: an index inside the group
 *
 * Returns: the template index, or -1
 */
gint
lf_item_template_table_lookup(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 group_index
);

/**
 * lf_item_template_table_get_group:
 * @self: an #LfItemTemplateTable
 * @template_index: a template index
 * @out_group_index: (out) (optional): the index inside the group
 *
 * Returns: the template's group, %LF_ITEM_GROUP_NONE when unknown
 */
LfItemGroup
lf_item_template_table_get_group(
	LfItemTemplateTable *self,
	gint                 template_index,
	gint                *out_group_index
);

/**
 * lf_item_template_table_get_group_count:
 * @self: an #LfItemTemplateTable
 * @group: a group
 *
 * Returns: items in @group
 */
guint
lf_item_template_table_get_group_count(
	LfItemTemplateTable *self,
	LfItemGroup          group
);

/**
 * lf_item_template_table_get_equip_slot:
 * @self: an #LfItemTemplateTable
 * @template_index: a template index
 *
 * Returns: the slot the item goes to first (DFU
 *   `ItemEquipTable.GetEquipSlot`), %LF_EQUIP_SLOT_NONE when it cannot
 *   be equipped
 */
LfEquipSlot
lf_item_template_table_get_equip_slot(
	LfItemTemplateTable *self,
	gint                 template_index
);

/**
 * lf_item_template_table_get_weapon_type:
 * @self: an #LfItemTemplateTable
 * @template_index: a weapon template index
 *
 * Returns: its first-person animation set (DFU
 *   `DaggerfallUnity.Instance.ItemHelper.ConvertItemToAPIWeaponType`),
 *   %LF_WEAPON_TYPE_NONE for a non-weapon
 */
LfWeaponType
lf_item_template_table_get_weapon_type(
	LfItemTemplateTable *self,
	gint                 template_index
);

/**
 * lf_item_template_table_get_skill:
 * @self: an #LfItemTemplateTable
 * @template_index: a weapon template index
 *
 * Returns: the weapon skill it trains (short blade, axe, ...),
 *   %LF_SKILL_NONE for a non-weapon
 */
LfSkill
lf_item_template_table_get_skill(
	LfItemTemplateTable *self,
	gint                 template_index
);

G_END_DECLS

#endif /* LF_ITEM_TEMPLATE_TABLE_H */
