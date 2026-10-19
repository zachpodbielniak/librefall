/*
 * lf-combat-wear.h - combat wear per blow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9 (U11.3 / U11.6).  Roleplay & Realism's equipDamage (Hazelnut,
 * MIT) makes every landed blow wear the gear that took part: the
 * striker's weapon and the armour piece the blow struck.  librefall's
 * numbers are its own: a weapon loses a point of condition per twelve
 * points of damage it dealt (at least one), the struck armour piece a
 * point per six (at least one); a piece at zero breaks as Daggerfall's
 * items do.  Behind `combat.wear` (off); see docs/combat/wear.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COMBAT_WEAR_H
#define LF_COMBAT_WEAR_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_COMBAT_WEAR_WEAPON_DIVISOR:
 *
 * Damage dealt per point of condition a striking weapon loses.
 */
#define LF_COMBAT_WEAR_WEAPON_DIVISOR (12)

/**
 * LF_COMBAT_WEAR_ARMOR_DIVISOR:
 *
 * Damage taken per point of condition the struck armour piece loses.
 */
#define LF_COMBAT_WEAR_ARMOR_DIVISOR (6)

/**
 * lf_combat_wear_weapon_amount:
 * @damage: the damage a blow dealt
 *
 * Returns: the condition the weapon loses (0 for no damage, else at least 1)
 */
gint
lf_combat_wear_weapon_amount(gint damage);

/**
 * lf_combat_wear_armor_amount:
 * @damage: the damage a blow dealt
 *
 * Returns: the condition the struck armour piece loses (0 for no damage,
 *   else at least 1)
 */
gint
lf_combat_wear_armor_amount(gint damage);

/**
 * lf_combat_wear_blow:
 * @attacker: the striker
 * @weapon: (nullable): the weapon it struck with (%NULL: fists and
 *   natural attacks wear nothing; bows and arrows are not worn here)
 * @target: the struck entity
 * @damage: the damage the blow dealt (zero or less: nothing wears)
 * @part: the #LfBodyPart struck
 *
 * Wears the weapon and the armour piece covering @part.  A piece that
 * reaches zero condition breaks (lf_effects: the "breaks" payloads run
 * and it leaves the inventory).
 *
 * Returns: (transfer full) (nullable): a line for the player when one of
 *   the player's pieces broke ("Your steel longsword breaks."), else
 *   %NULL
 */
gchar *
lf_combat_wear_blow(
	LfEntity   *attacker,
	LfItem     *weapon,
	LfEntity   *target,
	gint        damage,
	LfBodyPart  part
);

G_END_DECLS

#endif /* LF_COMBAT_WEAR_H */
