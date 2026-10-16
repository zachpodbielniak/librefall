/*
 * lf-item.h - one item instance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Ports the M3 parts
 * of Daggerfall Unity's DaggerfallUnityItem and ItemBuilder (MIT):
 * materials, condition, stacks, value, weight, gold.  See
 * docs/items/items.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ITEM_H
#define LF_ITEM_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item-template-table.h"

G_BEGIN_DECLS

#define LF_TYPE_ITEM (lf_item_get_type())

G_DECLARE_FINAL_TYPE(LfItem, lf_item, LF, ITEM, GObject)

/**
 * LfItem:
 *
 * An item: its template (group and group index), material (DFU
 * `WeaponMaterialTypes` / `ArmorMaterialTypes` value, -1 none), condition,
 * stack size, dye colour and a unique id (`uid`, unique within a save;
 * equip tables and save games refer to items by it).  Gold is an item
 * of %LF_ITEM_GROUP_CURRENCY whose stack size is the number of pieces.
 * M5 adds the magic properties: classic and custom enchantments, a
 * custom name, enchantment points, an applied poison, a potion recipe,
 * the artifact index, a trapped soul, identification and the payload
 * timers (DFU `DaggerfallUnityItem`); the magic system (#LfEffectManager,
 * lf_enchant_do_payloads()) applies them.
 *
 * Name, weight and value are derived from the template and material as
 * DFU does (`DaggerfallUnityItem.LongName`, `.EffectiveWeight`, `.Value`).
 */

/**
 * lf_item_new:
 * @templates: the template table
 * @group: the item group
 * @group_index: the index inside the group
 * @error: return location for a #GError
 *
 * DFU `ItemBuilder.CreateItem`: full condition, stack of one, no
 * material.  A new uid is drawn from a process-wide counter (saves
 * restore the stored uid).
 *
 * Returns: (transfer full) (nullable): the item, or %NULL with
 *   %LF_ERROR_NOT_FOUND
 */
LfItem *
lf_item_new(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	GError              **error
);

/**
 * lf_item_new_gold:
 * @templates: the template table
 * @amount: gold pieces
 *
 * Returns: (transfer full) (nullable): a gold stack, or %NULL when the
 *   table lacks the currency template
 */
LfItem *
lf_item_new_gold(
	LfItemTemplateTable *templates,
	gint                 amount
);

/**
 * lf_item_new_weapon:
 * @templates: the template table
 * @group_index: the weapon (DFU `Weapons` order)
 * @material: a DFU `WeaponMaterialTypes` value
 * @error: return location for a #GError
 *
 * DFU `ItemBuilder.CreateWeapon`.
 *
 * Returns: (transfer full) (nullable): the weapon
 */
LfItem *
lf_item_new_weapon(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
);

/**
 * lf_item_new_armor:
 * @templates: the template table
 * @group_index: the armor piece (DFU `Armor` order)
 * @material: a DFU `ArmorMaterialTypes` value
 * @error: return location for a #GError
 *
 * DFU `ItemBuilder.CreateArmor`.
 *
 * Returns: (transfer full) (nullable): the armor
 */
LfItem *
lf_item_new_armor(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
);

/**
 * lf_item_get_templates:
 * @self: an #LfItem
 *
 * Returns: (transfer none): the template table it was made from
 */
LfItemTemplateTable *
lf_item_get_templates(LfItem *self);

/**
 * lf_item_get_uid:
 * @self: an #LfItem
 *
 * Returns: the unique id
 */
guint64
lf_item_get_uid(LfItem *self);

/**
 * lf_item_set_uid:
 * @self: an #LfItem
 * @uid: a unique id (save restore)
 */
void
lf_item_set_uid(
	LfItem  *self,
	guint64  uid
);

/**
 * lf_item_get_template_index:
 * @self: an #LfItem
 *
 * Returns: the template index
 */
gint
lf_item_get_template_index(LfItem *self);

/**
 * lf_item_get_group:
 * @self: an #LfItem
 *
 * Returns: the item group
 */
LfItemGroup
lf_item_get_group(LfItem *self);

/**
 * lf_item_get_group_index:
 * @self: an #LfItem
 *
 * Returns: the index inside the group
 */
gint
lf_item_get_group_index(LfItem *self);

/**
 * lf_item_get_name:
 * @self: an #LfItem
 *
 * Returns: (transfer full): the long name ("Iron Dagger", "5 Gold Pieces")
 */
gchar *
lf_item_get_name(LfItem *self);

/**
 * lf_item_get_material:
 * @self: an #LfItem
 *
 * Returns: the material value, -1 for none
 */
gint
lf_item_get_material(LfItem *self);

/**
 * lf_item_get_weight:
 * @self: an #LfItem
 *
 * Returns: weight in kilograms of the whole stack
 */
gdouble
lf_item_get_weight(LfItem *self);

/**
 * lf_item_get_value:
 * @self: an #LfItem
 *
 * Returns: base value in gold of one item
 */
gint
lf_item_get_value(LfItem *self);

/**
 * lf_item_get_condition:
 * @self: an #LfItem
 *
 * Returns: current condition points
 */
gint
lf_item_get_condition(LfItem *self);

/**
 * lf_item_get_max_condition:
 * @self: an #LfItem
 *
 * Returns: maximum condition points
 */
gint
lf_item_get_max_condition(LfItem *self);

/**
 * lf_item_set_condition:
 * @self: an #LfItem
 * @condition: condition points, clamped
 */
void
lf_item_set_condition(
	LfItem *self,
	gint    condition
);

/**
 * lf_item_get_stack_count:
 * @self: an #LfItem
 *
 * Returns: items in the stack (gold pieces for currency)
 */
gint
lf_item_get_stack_count(LfItem *self);

/**
 * lf_item_set_stack_count:
 * @self: an #LfItem
 * @count: stack size, at least 1
 */
void
lf_item_set_stack_count(
	LfItem *self,
	gint    count
);

/**
 * lf_item_get_equip_slot:
 * @self: an #LfItem
 *
 * Returns: the item's preferred slot, %LF_EQUIP_SLOT_NONE when it
 *   cannot be equipped
 */
LfEquipSlot
lf_item_get_equip_slot(LfItem *self);

/**
 * lf_item_get_weapon_type:
 * @self: an #LfItem
 *
 * Returns: the first-person animation set, %LF_WEAPON_TYPE_NONE for
 *   non-weapons
 */
LfWeaponType
lf_item_get_weapon_type(LfItem *self);

/**
 * lf_item_is_weapon:
 * @self: an #LfItem
 *
 * Returns: %TRUE for %LF_ITEM_GROUP_WEAPONS (bows included)
 */
gboolean
lf_item_is_weapon(LfItem *self);

/**
 * lf_item_is_two_handed:
 * @self: an #LfItem
 *
 * Returns: %TRUE for two-handed weapons
 */
gboolean
lf_item_is_two_handed(LfItem *self);

/**
 * lf_item_is_shield:
 * @self: an #LfItem
 *
 * Returns: %TRUE for shields
 */
gboolean
lf_item_is_shield(LfItem *self);

/**
 * lf_item_get_armor_value:
 * @self: an #LfItem
 *
 * Returns: armor points the piece adds (material dependent), 0 for
 *   non-armor
 */
gint
lf_item_get_armor_value(LfItem *self);

/**
 * lf_item_get_inventory_texture:
 * @self: an #LfItem
 * @out_archive: (out): image archive of the inventory icon
 * @out_record: (out): record
 *
 * The classic inventory icon (template player texture, with DFU's
 * per-material and per-gender variants).
 */
void
lf_item_get_inventory_texture(
	LfItem *self,
	gint   *out_archive,
	gint   *out_record
);

/**
 * lf_item_is_stackable_with:
 * @self: an #LfItem
 * @other: another item
 *
 * Returns: %TRUE when lf_formulas_is_item_stackable() holds for both and
 *   they are the same kind (template, material, message, potion,
 *   poison, name), neither is enchanted and neither is a quest item
 */
gboolean
lf_item_is_stackable_with(
	LfItem *self,
	LfItem *other
);

/**
 * lf_item_is_enchanted:
 * @self: an #LfItem
 *
 * Returns: %TRUE when the item carries classic or custom enchantments
 *   (enchanted items never stack)
 */
gboolean
lf_item_is_enchanted(LfItem *self);

/**
 * lf_item_get_enchantment_count:
 * @self: an #LfItem
 *
 * Returns: number of enchantments
 */
guint
lf_item_get_enchantment_count(LfItem *self);

/**
 * lf_item_get_enchantment:
 * @self: an #LfItem
 * @index: an enchantment index
 * @out_type: (out) (optional): the classic enchantment type
 *   (DFU `EnchantmentTypes`)
 * @out_param: (out) (optional): its parameter
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_item_get_enchantment(
	LfItem *self,
	guint   index,
	gint   *out_type,
	gint   *out_param
);

/**
 * lf_item_add_enchantment:
 * @self: an #LfItem
 * @type: a classic enchantment type (DFU `EnchantmentTypes`, at least 0)
 * @param: its parameter
 *
 * Records a classic enchantment (lf_enchant_do_payloads() applies it).
 */
void
lf_item_add_enchantment(
	LfItem *self,
	gint    type,
	gint    param
);

/**
 * lf_item_save_state:
 * @self: an #LfItem
 *
 * Returns: (transfer full): `a{sv}` with "uid" (`t`), "template",
 *   "group", "group-index", "material", "condition", "max-condition",
 *   "stack", "dye", "variant", "message", "value", "archive", "record"
 *   (`i`), "weight" (`d`, kilograms of one item), "enchantments"
 *   (`a(ii)`) and (M5, optional when restoring) "magic" (`a{sv}`:
 *   "custom" `a(ss)`, "name", "enchantment-points", "poison",
 *   "potion-recipe", "artifact", "trapped-soul", "identified",
 *   "time-rerolled", "time-leech")
 */
GVariant *
lf_item_save_state(LfItem *self);

/**
 * lf_item_new_from_state:
 * @templates: the template table
 * @state: a state from lf_item_save_state()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the item with its stored uid, or
 *   %NULL with %LF_ERROR_INVALID_DATA
 */
LfItem *
lf_item_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
);

/* --- M5: magic properties --- */

/**
 * lf_item_add_custom_enchantment:
 * @self: an #LfItem
 * @effect_key: the enchantment effect's key
 * @param: (nullable): its custom parameter
 *
 * Records a custom enchantment (DFU `CustomEnchantment`: effects without
 * a classic type, from the item maker or mods).
 */
void
lf_item_add_custom_enchantment(
	LfItem      *self,
	const gchar *effect_key,
	const gchar *param
);

/**
 * lf_item_get_custom_enchantment_count:
 * @self: an #LfItem
 *
 * Returns: number of custom enchantments
 */
guint
lf_item_get_custom_enchantment_count(LfItem *self);

/**
 * lf_item_get_custom_enchantment:
 * @self: an #LfItem
 * @index: an index
 * @out_key: (out) (optional) (transfer none): the effect key
 * @out_param: (out) (optional) (transfer none) (nullable): the parameter
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_item_get_custom_enchantment(
	LfItem       *self,
	guint         index,
	const gchar **out_key,
	const gchar **out_param
);

/**
 * lf_item_clear_enchantments:
 * @self: an #LfItem
 *
 * Drops every classic and custom enchantment (the item maker replaces
 * them).
 */
void
lf_item_clear_enchantments(LfItem *self);

/**
 * lf_item_get_quest_uid:
 * @self: an #LfItem
 *
 * M7: the quest run the item belongs to (Daggerfall Unity's
 * DaggerfallUnityItem.IsQuestItem / QuestUID).  Quest items never stack,
 * so a quest's item stays its own object in the inventory.  Saved with
 * the item.
 *
 * Returns: the run's uid, 0 for an ordinary item
 */
guint64
lf_item_get_quest_uid(LfItem *self);

/**
 * lf_item_set_quest_uid:
 * @self: an #LfItem
 * @uid: a quest run's uid, 0 to make it an ordinary item
 */
void
lf_item_set_quest_uid(
	LfItem  *self,
	guint64  uid
);

/**
 * lf_item_get_custom_name:
 * @self: an #LfItem
 *
 * Returns: (transfer none) (nullable): the item's own name (MAGIC.DEF
 *   items, enchanted items), which lf_item_get_name() returns when set
 */
const gchar *
lf_item_get_custom_name(LfItem *self);

/**
 * lf_item_set_custom_name:
 * @self: an #LfItem
 * @name: (nullable): the name; %NULL or "" restores the derived name
 */
void
lf_item_set_custom_name(
	LfItem      *self,
	const gchar *name
);

/**
 * lf_item_get_enchantment_points:
 * @self: an #LfItem
 *
 * Returns: the enchantment points stored with the item (DFU
 *   `enchantmentPoints`)
 */
gint
lf_item_get_enchantment_points(LfItem *self);

/**
 * lf_item_set_enchantment_points:
 * @self: an #LfItem
 * @points: the points (negative values become 0)
 */
void
lf_item_set_enchantment_points(
	LfItem *self,
	gint    points
);

/**
 * lf_item_get_poison:
 * @self: an #LfItem
 *
 * Returns: the poison applied to a weapon, %LF_POISON_NONE without one
 */
LfPoison
lf_item_get_poison(LfItem *self);

/**
 * lf_item_set_poison:
 * @self: an #LfItem
 * @poison: the poison
 */
void
lf_item_set_poison(
	LfItem   *self,
	LfPoison  poison
);

/**
 * lf_item_get_potion_recipe:
 * @self: an #LfItem
 *
 * Returns: the recipe key of a potion (lf_potion_recipe_get_key()), 0
 *   for none
 */
gint
lf_item_get_potion_recipe(LfItem *self);

/**
 * lf_item_set_potion_recipe:
 * @self: an #LfItem
 * @recipe_key: a recipe key, 0 for none
 */
void
lf_item_set_potion_recipe(
	LfItem *self,
	gint    recipe_key
);

/**
 * lf_item_get_artifact:
 * @self: an #LfItem
 *
 * Returns: the MAGIC.DEF template index of an artifact, -1 otherwise
 */
gint
lf_item_get_artifact(LfItem *self);

/**
 * lf_item_set_artifact:
 * @self: an #LfItem
 * @magic_def_index: the artifact's MAGIC.DEF index, -1 for none
 */
void
lf_item_set_artifact(
	LfItem *self,
	gint    magic_def_index
);

/**
 * lf_item_is_artifact:
 * @self: an #LfItem
 *
 * Returns: %TRUE for an artifact
 */
gboolean
lf_item_is_artifact(LfItem *self);

/**
 * lf_item_get_trapped_soul:
 * @self: an #LfItem
 *
 * Returns: the mobile id of the soul in a soul gem, -1 for none
 */
gint
lf_item_get_trapped_soul(LfItem *self);

/**
 * lf_item_set_trapped_soul:
 * @self: an #LfItem
 * @mobile_id: a mobile id, -1 for none
 */
void
lf_item_set_trapped_soul(
	LfItem *self,
	gint    mobile_id
);

/**
 * lf_item_is_identified:
 * @self: an #LfItem
 *
 * Returns: %TRUE when the item's enchantments are known (the default)
 */
gboolean
lf_item_is_identified(LfItem *self);

/**
 * lf_item_set_identified:
 * @self: an #LfItem
 * @identified: the flag
 */
void
lf_item_set_identified(
	LfItem   *self,
	gboolean  identified
);

/**
 * lf_item_get_time_effects_rerolled:
 * @self: an #LfItem
 *
 * Returns: classic minute of the last reroll of the held effects
 */
guint32
lf_item_get_time_effects_rerolled(LfItem *self);

/**
 * lf_item_set_time_effects_rerolled:
 * @self: an #LfItem
 * @classic_minute: lf_world_time_to_classic() of the reroll
 */
void
lf_item_set_time_effects_rerolled(
	LfItem  *self,
	guint32  classic_minute
);

/**
 * lf_item_get_time_health_leech:
 * @self: an #LfItem
 *
 * Returns: classic minute of the last health leech
 */
guint32
lf_item_get_time_health_leech(LfItem *self);

/**
 * lf_item_set_time_health_leech:
 * @self: an #LfItem
 * @classic_minute: the minute
 */
void
lf_item_set_time_health_leech(
	LfItem  *self,
	guint32  classic_minute
);

G_END_DECLS

#endif /* LF_ITEM_H */
