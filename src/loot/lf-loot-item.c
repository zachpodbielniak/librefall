/*
 * lf-loot-item.c - what an item is, for the loot filter
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4.  Classification of items into one #LfLootKind, their
 * equipment slot class, their material nick and the built-in "usable by
 * the character" test.  Pure functions of the item (and the career for
 * the usable test); the rules in lf-loot-filter.c are built on them.
 * See docs/items/loot-filter.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

/* material nicks of weapons (index) and of plate armour (index) */
static const gchar *const metal_nicks[LF_ITEM_MATERIAL_COUNT] = {
	"iron", "steel", "silver", "elven", "dwarven", "mithril", "adamantium", "ebony", "orcish",
	"daedric"
};

LfLootKind
lf_loot_classify_item(LfItem *item)
{
	LfItemGroup group;

	g_return_val_if_fail(LF_IS_ITEM(item), LF_LOOT_KIND_MISC);

	group = lf_item_get_group(item);

	/* --- the safe kinds first: quest items and gold --- */
	if (group == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_get_quest_uid(item) != 0)
		return LF_LOOT_KIND_QUEST;
	if (group == LF_ITEM_GROUP_CURRENCY)
		return lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_GOLD
		       ? LF_LOOT_KIND_GOLD : LF_LOOT_KIND_CURRENCY;

	/* --- artifacts and potions cut across the groups --- */
	if (group == LF_ITEM_GROUP_ARTIFACTS || lf_item_is_artifact(item))
		return LF_LOOT_KIND_ARTIFACT;
	if (lf_item_get_potion_recipe(item) != 0)
		return LF_LOOT_KIND_POTION;

	switch (group) {
	case LF_ITEM_GROUP_WEAPONS:
		return LF_LOOT_KIND_WEAPON;
	case LF_ITEM_GROUP_ARMOR:
		return LF_LOOT_KIND_ARMOR;
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
		return LF_LOOT_KIND_CLOTHING;
	case LF_ITEM_GROUP_JEWELLERY:
		return LF_LOOT_KIND_JEWELLERY;
	case LF_ITEM_GROUP_MAGIC_ITEMS:
		return LF_LOOT_KIND_MAGIC_ITEM;
	case LF_ITEM_GROUP_BOOKS:
		return LF_LOOT_KIND_BOOK;
	case LF_ITEM_GROUP_DRUGS:
		return LF_LOOT_KIND_POTION;
	case LF_ITEM_GROUP_GEMS:
		return LF_LOOT_KIND_GEM;
	case LF_ITEM_GROUP_PLANT_INGREDIENTS1:
	case LF_ITEM_GROUP_PLANT_INGREDIENTS2:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS1:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS2:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS3:
	case LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1:
	case LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2:
		return LF_LOOT_KIND_INGREDIENT;
	case LF_ITEM_GROUP_METAL_INGREDIENTS:
		/* gaps (G10): the smith's metals are crafting stock of their own */
		return LF_LOOT_KIND_MATERIAL;
	case LF_ITEM_GROUP_MAPS:
		return LF_LOOT_KIND_MAP;
	case LF_ITEM_GROUP_DEEDS:
		return LF_LOOT_KIND_DEED;
	case LF_ITEM_GROUP_FURNITURE:
	case LF_ITEM_GROUP_PAINTINGS:
	case LF_ITEM_GROUP_RELIGIOUS_ITEMS:
	case LF_ITEM_GROUP_USELESS_ITEMS1:
	case LF_ITEM_GROUP_USELESS_ITEMS2:
		return LF_LOOT_KIND_DECOR;
	default:
		return LF_LOOT_KIND_MISC;
	}
}

gboolean
lf_loot_item_is_protected(LfItem *item)
{
	LfLootKind kind;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	kind = lf_loot_classify_item(item);
	return kind == LF_LOOT_KIND_QUEST || kind == LF_LOOT_KIND_GOLD;
}

gboolean
lf_loot_item_slot(
	LfItem     *item,
	LfLootSlot *out_slot
){
	LfEquipSlot slot;
	LfLootSlot found;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(out_slot != NULL, FALSE);

	/* the paired slots of the paper doll are one class */
	slot = lf_item_get_equip_slot(item);
	switch (slot) {
	case LF_EQUIP_SLOT_HEAD:
		found = LF_LOOT_SLOT_HEAD;
		break;
	case LF_EQUIP_SLOT_CHEST_CLOTHES:
	case LF_EQUIP_SLOT_CHEST_ARMOR:
		found = LF_LOOT_SLOT_CHEST;
		break;
	case LF_EQUIP_SLOT_RIGHT_ARM:
	case LF_EQUIP_SLOT_LEFT_ARM:
		found = LF_LOOT_SLOT_ARM;
		break;
	case LF_EQUIP_SLOT_GLOVES:
		found = LF_LOOT_SLOT_GLOVES;
		break;
	case LF_EQUIP_SLOT_LEGS_ARMOR:
	case LF_EQUIP_SLOT_LEGS_CLOTHES:
		found = LF_LOOT_SLOT_LEGS;
		break;
	case LF_EQUIP_SLOT_FEET:
		found = LF_LOOT_SLOT_FEET;
		break;
	case LF_EQUIP_SLOT_CLOAK1:
	case LF_EQUIP_SLOT_CLOAK2:
		found = LF_LOOT_SLOT_CLOAK;
		break;
	case LF_EQUIP_SLOT_RIGHT_HAND:
	case LF_EQUIP_SLOT_LEFT_HAND:
		found = LF_LOOT_SLOT_HAND;
		break;
	case LF_EQUIP_SLOT_AMULET0:
	case LF_EQUIP_SLOT_AMULET1:
		found = LF_LOOT_SLOT_AMULET;
		break;
	case LF_EQUIP_SLOT_RING0:
	case LF_EQUIP_SLOT_RING1:
		found = LF_LOOT_SLOT_RING;
		break;
	case LF_EQUIP_SLOT_BRACELET0:
	case LF_EQUIP_SLOT_BRACELET1:
		found = LF_LOOT_SLOT_BRACELET;
		break;
	case LF_EQUIP_SLOT_BRACER0:
	case LF_EQUIP_SLOT_BRACER1:
		found = LF_LOOT_SLOT_BRACER;
		break;
	case LF_EQUIP_SLOT_MARK0:
	case LF_EQUIP_SLOT_MARK1:
		found = LF_LOOT_SLOT_MARK;
		break;
	case LF_EQUIP_SLOT_CRYSTAL0:
	case LF_EQUIP_SLOT_CRYSTAL1:
		found = LF_LOOT_SLOT_CRYSTAL;
		break;
	default:
		return FALSE;
	}
	*out_slot = found;
	return TRUE;
}

const gchar *
lf_loot_item_material(LfItem *item)
{
	gint material;

	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	material = lf_item_get_material(item);
	if (material < 0)
		return NULL;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_ARMOR) {
		/* leather, chain, or plate in one of the ten metals */
		if (material >= LF_ITEM_ARMOR_PLATE_BASE) {
			if (material - LF_ITEM_ARMOR_PLATE_BASE < LF_ITEM_MATERIAL_COUNT)
				return metal_nicks[material - LF_ITEM_ARMOR_PLATE_BASE];
			return NULL;
		}
		return material >= LF_ITEM_ARMOR_CHAIN ? "chain" : "leather";
	}
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS) {
		/* arrows are not made of a metal in any sense that matters */
		if (lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW)
			return NULL;
		if (material < LF_ITEM_MATERIAL_COUNT)
			return metal_nicks[material];
	}
	return NULL;
}

/* the proficiency group a weapon type belongs to (DFU WeaponTypes) */
static gint
weapon_group(LfWeaponType type)
{
	switch (type) {
	case LF_WEAPON_TYPE_LONG_BLADE:
	case LF_WEAPON_TYPE_LONG_BLADE_MAGIC:
		return LF_PROFICIENCY_GROUP_LONG_BLADES;
	case LF_WEAPON_TYPE_DAGGER:
	case LF_WEAPON_TYPE_DAGGER_MAGIC:
		return LF_PROFICIENCY_GROUP_SHORT_BLADES;
	case LF_WEAPON_TYPE_STAFF:
	case LF_WEAPON_TYPE_STAFF_MAGIC:
	case LF_WEAPON_TYPE_MACE:
	case LF_WEAPON_TYPE_MACE_MAGIC:
	case LF_WEAPON_TYPE_FLAIL:
	case LF_WEAPON_TYPE_FLAIL_MAGIC:
	case LF_WEAPON_TYPE_WARHAMMER:
	case LF_WEAPON_TYPE_WARHAMMER_MAGIC:
		return LF_PROFICIENCY_GROUP_BLUNT_WEAPONS;
	case LF_WEAPON_TYPE_BATTLEAXE:
	case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
		return LF_PROFICIENCY_GROUP_AXES;
	case LF_WEAPON_TYPE_BOW:
		return LF_PROFICIENCY_GROUP_MISSILE_WEAPONS;
	case LF_WEAPON_TYPE_MELEE:
		return LF_PROFICIENCY_GROUP_HAND_TO_HAND;
	default:
		return -1;
	}
}

gboolean
lf_loot_item_default_usable(
	LfItem   *item,
	gpointer  user_data
){
	LfCareer *career;
	LfLootSlot slot;
	LfItemGroup group;
	gint material;
	gint index;
	gint weight_class;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	/* potions, books, ingredients and the like are for everyone */
	if (!lf_loot_item_slot(item, &slot))
		return TRUE;
	career = LF_IS_ENTITY(user_data) ? lf_entity_get_career(LF_ENTITY(user_data)) : NULL;
	if (career == NULL)
		return TRUE;

	group = lf_item_get_group(item);
	material = lf_item_get_material(item);
	if (group == LF_ITEM_GROUP_WEAPONS) {
		index = weapon_group(lf_item_get_weapon_type(item));
		if (index >= 0 && (career->forbidden_proficiencies & (1u << index)) != 0)
			return FALSE;
		if (material >= 0 && material < LF_ITEM_MATERIAL_COUNT &&
		    lf_item_get_template_index(item) != LF_ITEM_TEMPLATE_ARROW &&
		    (career->forbidden_materials & (1u << material)) != 0)
			return FALSE;
	} else if (group == LF_ITEM_GROUP_ARMOR) {
		/* DFU ArmorFlags: leather 1, chain 2, plate 4 */
		weight_class = (gint)lf_armor_weight_for_item(item);
		if (weight_class >= (gint)LF_ARMOR_WEIGHT_LEATHER &&
		    (career->forbidden_armors & (1u << (weight_class - 1))) != 0)
			return FALSE;
		/* plate in a forbidden metal */
		if (material >= LF_ITEM_ARMOR_PLATE_BASE &&
		    material - LF_ITEM_ARMOR_PLATE_BASE < LF_ITEM_MATERIAL_COUNT &&
		    (career->forbidden_materials & (1u << (material - LF_ITEM_ARMOR_PLATE_BASE))) != 0)
			return FALSE;
	}
	return TRUE;
}
