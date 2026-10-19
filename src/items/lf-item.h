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
#include "items/lf-item-tier.h"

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

/* --- M11 (U11.1): gear tiers, affixes, sockets, services' marks --- */

/**
 * LF_ITEM_STATE_VERSION:
 *
 * The layout version of lf_item_save_state() (its "version" key).  1 is
 * the layout of v0.1.0 .. v0.4 (no key); 2 adds the "gear" dictionary
 * (M11); 3 adds the optional "look" text, the appearance id a transmogrified
 * item is drawn as (M21).  lf_item_new_from_state() reads all three; save
 * sections that hold items convert older states on load
 * (docs/save/conversion.org).
 */
#define LF_ITEM_STATE_VERSION (3)

/* --- M21 (U21.2): transmog --- */

/**
 * lf_item_get_look:
 * @self: an #LfItem
 *
 * The appearance id the item is drawn as (docs/items/transmog.org): a
 * collected look of the same slot, or one of the hidden looks.  Stats
 * never follow it.
 *
 * Returns: (transfer none) (nullable): the id, %NULL when the item
 *   shows its own appearance
 */
const gchar *
lf_item_get_look(LfItem *self);

/**
 * lf_item_set_look:
 * @self: an #LfItem
 * @look: (nullable): an appearance id, %NULL or "" to show the item's own
 *
 * Stores the look only; the rules (collected, same slot, the cost) are
 * lf_transmog_apply()'s.
 */
void
lf_item_set_look(
	LfItem      *self,
	const gchar *look
);

/**
 * lf_item_get_tier:
 * @self: an #LfItem
 *
 * The item's gear tier.  An artifact always answers
 * %LF_ITEM_TIER_ARTIFACT; an item never rolled answers
 * %LF_ITEM_TIER_NONE.
 *
 * Returns: the tier
 */
LfItemTier
lf_item_get_tier(LfItem *self);

/**
 * lf_item_set_tier:
 * @self: an #LfItem
 * @tier: the tier
 */
void
lf_item_set_tier(
	LfItem     *self,
	LfItemTier  tier
);

/**
 * lf_item_get_item_level:
 * @self: an #LfItem
 *
 * Returns: the item level the piece was rolled at (0: never rolled)
 */
gint
lf_item_get_item_level(LfItem *self);

/**
 * lf_item_set_item_level:
 * @self: an #LfItem
 * @level: the item level, 0 .. 100
 */
void
lf_item_set_item_level(
	LfItem *self,
	gint    level
);

/**
 * lf_item_get_affix_count:
 * @self: an #LfItem
 *
 * Returns: the number of affixes (rolled, a curse's, a gem's, a set's)
 */
guint
lf_item_get_affix_count(LfItem *self);

/**
 * lf_item_get_affix:
 * @self: an #LfItem
 * @index: the affix, below lf_item_get_affix_count()
 * @out_kind: (out) (optional): what it changes
 * @out_id: (out) (optional) (transfer none): its id in the gear table
 * @out_param: (out) (optional): the attribute or skill it names, -1 none
 * @out_value: (out) (optional): its value (negative for a curse)
 * @out_source: (out) (optional) (transfer none): "roll", "curse",
 *   "gem:<gem id>", "legendary"
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_item_get_affix(
	LfItem        *self,
	guint          index,
	LfAffixKind   *out_kind,
	const gchar  **out_id,
	gint          *out_param,
	gint          *out_value,
	const gchar  **out_source
);

/**
 * lf_item_add_affix:
 * @self: an #LfItem
 * @kind: what it changes
 * @id: its id in the gear table
 * @param: the attribute or skill (-1 for the other kinds)
 * @value: its value
 * @source: (nullable): where it came from ("roll" when %NULL)
 *
 * Adds an affix and refreshes the values affixes set on the item
 * (lf_item_refresh_gear()).
 */
void
lf_item_add_affix(
	LfItem      *self,
	LfAffixKind  kind,
	const gchar *id,
	gint         param,
	gint         value,
	const gchar *source
);

/**
 * lf_item_remove_affixes:
 * @self: an #LfItem
 * @source: (nullable): the source whose affixes go, %NULL for all
 *
 * Returns: the number removed
 */
guint
lf_item_remove_affixes(
	LfItem      *self,
	const gchar *source
);

/**
 * lf_item_get_affix_total:
 * @self: an #LfItem
 * @kind: a kind
 * @param: the attribute or skill, -1 for any
 *
 * Returns: the sum of the item's affixes of @kind (and @param)
 */
gint
lf_item_get_affix_total(
	LfItem      *self,
	LfAffixKind  kind,
	gint         param
);

/**
 * lf_item_refresh_gear:
 * @self: an #LfItem
 *
 * Recomputes what affixes set on the item itself from the values it had
 * before its first affix: value (worth), weight (lightness) and maximum
 * condition (durability; the condition keeps its share).
 */
void
lf_item_refresh_gear(LfItem *self);

/**
 * lf_item_get_base_value:
 * @self: an #LfItem
 *
 * Returns: the value before affixes (the value when there are none)
 */
gint
lf_item_get_base_value(LfItem *self);

/**
 * lf_item_get_socket_count:
 * @self: an #LfItem
 *
 * Returns: the number of gem sockets
 */
guint
lf_item_get_socket_count(LfItem *self);

/**
 * lf_item_set_socket_count:
 * @self: an #LfItem
 * @count: the sockets, 0 .. 3 (new ones are empty; removed ones lose
 *   their gem and its affixes)
 */
void
lf_item_set_socket_count(
	LfItem *self,
	guint   count
);

/**
 * lf_item_get_socket:
 * @self: an #LfItem
 * @index: a socket
 *
 * Returns: (nullable) (transfer none): the gem id set in it, %NULL when
 *   empty or out of range
 */
const gchar *
lf_item_get_socket(
	LfItem *self,
	guint   index
);

/**
 * lf_item_set_socket:
 * @self: an #LfItem
 * @index: a socket below lf_item_get_socket_count()
 * @gem: (nullable): the gem id, %NULL to empty it
 *
 * Only records the gem; #LfGear adds its affixes.
 */
void
lf_item_set_socket(
	LfItem      *self,
	guint        index,
	const gchar *gem
);

/**
 * lf_item_get_legendary:
 * @self: an #LfItem
 *
 * Returns: (nullable) (transfer none): the legendary record's id
 */
const gchar *
lf_item_get_legendary(LfItem *self);

/**
 * lf_item_set_legendary:
 * @self: an #LfItem
 * @id: (nullable): a legendary record's id
 */
void
lf_item_set_legendary(
	LfItem      *self,
	const gchar *id
);

/**
 * lf_item_get_set_id:
 * @self: an #LfItem
 *
 * Returns: (nullable) (transfer none): the gear set the piece belongs to
 */
const gchar *
lf_item_get_set_id(LfItem *self);

/**
 * lf_item_set_set_id:
 * @self: an #LfItem
 * @id: (nullable): a gear set's id
 */
void
lf_item_set_set_id(
	LfItem      *self,
	const gchar *id
);

/**
 * lf_item_get_hone:
 * @self: an #LfItem
 *
 * Returns: how many times the weapon was honed (each adds a point of
 *   damage)
 */
gint
lf_item_get_hone(LfItem *self);

/**
 * lf_item_set_hone:
 * @self: an #LfItem
 * @hone: the hones, 0 .. 10
 */
void
lf_item_set_hone(
	LfItem *self,
	gint    hone
);

/**
 * lf_item_is_locked:
 * @self: an #LfItem
 *
 * Returns: %TRUE when the player locked the item: it is never sold,
 *   dropped, salvaged or disenchanted until unlocked
 */
gboolean
lf_item_is_locked(LfItem *self);

/**
 * lf_item_set_locked:
 * @self: an #LfItem
 * @locked: the lock
 */
void
lf_item_set_locked(
	LfItem   *self,
	gboolean  locked
);

/**
 * lf_item_is_junk:
 * @self: an #LfItem
 *
 * Returns: %TRUE for a poor tier item or one the player marked as junk
 *   (and not locked): what "sell all junk" sells
 */
gboolean
lf_item_is_junk(LfItem *self);

/**
 * lf_item_set_junk:
 * @self: an #LfItem
 * @junk: the player's junk mark
 */
void
lf_item_set_junk(
	LfItem   *self,
	gboolean  junk
);

/**
 * lf_item_is_cursed:
 * @self: an #LfItem
 *
 * Returns: %TRUE while a curse holds (its "curse" affixes work, merchants
 *   refuse it; a temple lifts it)
 */
gboolean
lf_item_is_cursed(LfItem *self);

/**
 * lf_item_set_cursed:
 * @self: an #LfItem
 * @cursed: the curse
 */
void
lf_item_set_cursed(
	LfItem   *self,
	gboolean  cursed
);

/**
 * lf_item_apply_damage_bonus:
 * @self: a weapon
 * @damage: the damage of a hit before the weapon's own bonus
 *
 * The weapon's damage affixes (per cent) and its hones (a point each)
 * on a hit that did damage; 0 stays 0.
 *
 * Returns: the damage
 */
gint
lf_item_apply_damage_bonus(
	LfItem *self,
	gint    damage
);

/* --- M18 (U18.1): items arriving from the realm market --- */

/**
 * lf_item_renew_uid:
 * @self: an #LfItem
 *
 * Gives the item a fresh uid from the process-wide counter: an item
 * received from another player keeps every property but not the uid it
 * had in the other player's game.
 */
void
lf_item_renew_uid(LfItem *self);

G_END_DECLS

#endif /* LF_ITEM_H */
