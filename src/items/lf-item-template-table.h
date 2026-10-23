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

/* --- M11 (U11.3): custom item templates --- */

/**
 * lf_item_template_table_add_custom_items:
 * @self: an #LfItemTemplateTable
 * @tables: tables holding "custom-items" (data/tables/custom-items.yaml)
 * @error: return location for a #GError
 *
 * Adds librefall's own item templates (M11 U11.3: the pieces Roleplay
 * & Realism's rules hand out, under our own names) past the FALL.EXE
 * ones, at the fixed indices of the table (513 ..; the indices between
 * stay blank templates of no group).  Each one copies its base
 * template (the group, group index, equip slot, hands, weapon type,
 * skill and pictures) and sets its own name, weight, price, hit points
 * and enchantment points, so it is equipped, drawn and fought with as
 * its base but never rolled by the classic loot or shop code (the group
 * layout keeps the base at its group index): only a mod hands one out
 * (lf.rules.give / add_item).  They are always registered, so a saved
 * piece loads whether the mod is on or not.  lf_item_template_table_new()
 * calls this with its tables; a row whose base is missing (a synthetic
 * template set) is skipped.  Calling it twice is a no-op.
 *
 * Returns: the number of custom templates now registered; -1 with
 *   %LF_ERROR_INVALID_DATA when the table is malformed (nothing added)
 */
gint
lf_item_template_table_add_custom_items(
	LfItemTemplateTable  *self,
	LfTables             *tables,
	GError              **error
);

/**
 * lf_item_template_table_add_mod_item:
 * @self: an #LfItemTemplateTable
 * @id: the template's id ("det harvestable crops:759": the bundle and its
 *   index), what lf_item_template_table_find_custom() finds it by
 * @base: the classic template it is used as (its group, group index,
 *   equip rules and, for ingredients, its alchemy)
 * @numbers: the mod's template: its index (a free one past FALL.EXE's),
 *   name, weight, price, hit points, enchantment points, rarity, the
 *   ingredient flag and its world and inventory pictures (the pack's own
 *   archive, e.g. 10021); the other fields are ignored
 * @error: return location for a #GError
 *
 * pack-close: a template a mounted mod's ItemTemplates.json defines (DET
 * Harvestable Crops' Cherries .. Tomato), registered as a custom template
 * of @base while the pack is installed (lf_item_template_table_is_custom(),
 * lf_item_template_table_get_base()).  A save holding such an item
 * without the pack loads it as @base (lf_item_new_from_state()).  The
 * same id and index again is a no-op.
 *
 * Returns: %TRUE when registered; %FALSE with %LF_ERROR_INVALID_DATA for
 *   an index taken or bad numbers, %LF_ERROR_NOT_FOUND for a missing base
 */
gboolean
lf_item_template_table_add_mod_item(
	LfItemTemplateTable   *self,
	const gchar           *id,
	gint                   base,
	const LfItemTemplate  *numbers,
	GError               **error
);

/**
 * lf_item_template_table_is_custom:
 * @self: an #LfItemTemplateTable
 * @template_index: a template index
 *
 * Returns: %TRUE for a template added by
 *   lf_item_template_table_add_custom_items()
 */
gboolean
lf_item_template_table_is_custom(
	LfItemTemplateTable *self,
	gint                 template_index
);

/**
 * lf_item_template_table_get_base:
 * @self: an #LfItemTemplateTable
 * @template_index: a template index
 *
 * Returns: the classic template a custom one copies, @template_index
 *   itself for a classic one, -1 for an unknown index
 */
gint
lf_item_template_table_get_base(
	LfItemTemplateTable *self,
	gint                 template_index
);

/**
 * lf_item_template_table_find_custom:
 * @self: an #LfItemTemplateTable
 * @id: a custom template's id ("woodsmans-axe")
 * @out_cover: (out) (optional) (transfer none): the armour it is made of
 *   ("chain", "leather"; "" for weapons)
 *
 * Returns: the template index, -1 when @id is unknown
 */
gint
lf_item_template_table_find_custom(
	LfItemTemplateTable  *self,
	const gchar          *id,
	const gchar         **out_cover
);

/**
 * lf_item_template_table_list_custom:
 * @self: an #LfItemTemplateTable
 *
 * Returns: (transfer full) (array zero-terminated=1): the ids of the
 *   custom templates, in index order
 */
gchar **
lf_item_template_table_list_custom(LfItemTemplateTable *self);

/**
 * lf_item_template_table_set_stackable_bandages:
 * @self: an #LfItemTemplateTable
 * @stackable: whether bandages stack
 *
 * Roleplay and Realism: Items' stackable bandages (the option
 * supply.stackable-bandages): lf_formulas_is_item_stackable() answers
 * %TRUE for a bandage made from this table.  The flag belongs to the
 * table, so to one session (lf_session_get_item_templates()); the combat
 * feel of the session sets it from the option as it changes.  Pieces
 * already carried as separate items merge as they are next added.
 */
void
lf_item_template_table_set_stackable_bandages(
	LfItemTemplateTable *self,
	gboolean             stackable
);

/**
 * lf_item_template_table_get_stackable_bandages:
 * @self: an #LfItemTemplateTable
 *
 * Returns: whether bandages from this table stack (%FALSE, the classic
 *   rule, unless set)
 */
gboolean
lf_item_template_table_get_stackable_bandages(LfItemTemplateTable *self);

G_END_DECLS

#endif /* LF_ITEM_TEMPLATE_TABLE_H */
