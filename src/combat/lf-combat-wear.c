/*
 * lf-combat-wear.c - combat wear per blow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9.  See lf-combat-wear.h and docs/combat/wear.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-c-private.h"
#include "items/lf-items-private.h"

gint
lf_combat_wear_weapon_amount(gint damage)
{
	if (damage <= 0)
		return 0;
	return MAX(1, damage / LF_COMBAT_WEAR_WEAPON_DIVISOR);
}

gint
lf_combat_wear_armor_amount(gint damage)
{
	if (damage <= 0)
		return 0;
	return MAX(1, damage / LF_COMBAT_WEAR_ARMOR_DIVISOR);
}

/*
 * wear_piece:
 * Takes @amount off @item, which @owner wears.  Returns the player line
 * when the piece broke and the owner is the player.
 */
static gchar *
wear_piece(
	LfEntity *owner,
	LfItem   *item,
	gint      amount
){
	g_autofree gchar *name = NULL;
	gboolean broke;

	if (item == NULL || amount <= 0 || lf_item_get_max_condition(item) <= 0)
		return NULL;
	name = g_strdup(lf_item_get_name(item));
	broke = lf_item_get_condition(item) - amount <= 0;
	lf_effects_c_lower_condition(item, amount, owner);
	if (broke && LF_IS_PLAYER(owner))
		return g_strdup_printf("Your %s breaks.", name);
	return NULL;
}

gchar *
lf_combat_wear_blow(
	LfEntity   *attacker,
	LfItem     *weapon,
	LfEntity   *target,
	gint        damage,
	LfBodyPart  part
){
	g_autofree gchar *weapon_line = NULL;
	g_autofree gchar *armor_line = NULL;
	LfEquipTable *table;
	LfItem *piece;

	g_return_val_if_fail(LF_IS_ENTITY(attacker), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(target), NULL);

	if (damage <= 0)
		return NULL;

	/* --- the weapon: only a real weapon the striker holds wears --- */
	if (weapon != NULL && lf_item_get_group(weapon) == LF_ITEM_GROUP_WEAPONS &&
	    lf_item_get_template_index(weapon) != LF_ITEM_TEMPLATE_ARROW &&
	    lf_item_collection_contains(lf_entity_get_items(attacker), weapon))
		weapon_line = wear_piece(attacker, weapon, lf_combat_wear_weapon_amount(damage));

	/* --- the armour piece over the struck part --- */
	table = lf_entity_get_equipment(target);
	piece = table != NULL ? lf_equip_table_get_item_for_body_part(table, part) : NULL;
	if (piece != NULL)
		armor_line = wear_piece(target, piece, lf_combat_wear_armor_amount(damage));

	/* the player hears of the one that matters to them: the armour first
	 * (a struck player), else the weapon */
	if (armor_line != NULL)
		return (gchar *)g_steal_pointer(&armor_line);
	return (gchar *)g_steal_pointer(&weapon_line);
}
