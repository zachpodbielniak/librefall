/*
 * lf-weapon-technique.h - the player's weapon techniques
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Charged swings become techniques on the classic swing
 * directions: a power attack with any weapon, a lunge (thrust) with a
 * blade, a sweep (side swing) with an axe, a stun bash (chop) with a
 * blunt weapon.  The numbers live here; #LfMelee applies them.  Behind
 * `combat.techniques`; see docs/combat/techniques.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WEAPON_TECHNIQUE_H
#define LF_WEAPON_TECHNIQUE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_WEAPON_TECHNIQUE_CHARGE_SECONDS:
 *
 * Seconds the attack must be held before the swing for it to be
 * charged (a technique).
 */
#define LF_WEAPON_TECHNIQUE_CHARGE_SECONDS (0.6f)

/**
 * LF_WEAPON_TECHNIQUE_SWEEP_ARC:
 *
 * Half the arc in degrees a sweep strikes in front of the player.
 */
#define LF_WEAPON_TECHNIQUE_SWEEP_ARC (60.0f)

/**
 * lf_weapon_technique_choose:
 * @weapon: (nullable): the weapon in the swinging hand (%NULL: bare hands)
 * @direction: the swing (%LF_SWING_DIRECTION_NONE when the swing mode
 *   picks a random one: the weapon's own technique is taken)
 * @charged: the attack was held %LF_WEAPON_TECHNIQUE_CHARGE_SECONDS
 *
 * The technique of a swing: none unless charged; a thrust (up) of a long
 * or short blade lunges, a side swing (left or right) of an axe sweeps,
 * a chop (down) of a blunt weapon stun-bashes; any other charged swing
 * (bare hands too) is a power attack.  Bows have none.
 *
 * Returns: an #LfWeaponTechnique
 */
LfWeaponTechnique
lf_weapon_technique_choose(
	LfItem           *weapon,
	LfSwingDirection  direction,
	gboolean          charged
);

/**
 * lf_weapon_technique_get_direction:
 * @weapon: (nullable): a weapon
 *
 * Returns: the swing direction of the weapon's own technique (thrust for
 *   blades, right for axes, down for blunt weapons), or
 *   %LF_SWING_DIRECTION_NONE when it only power-attacks
 */
LfSwingDirection
lf_weapon_technique_get_direction(LfItem *weapon);

/**
 * lf_weapon_technique_get_fatigue:
 * @technique: an #LfWeaponTechnique
 *
 * Returns: the fatigue (in entity fatigue units) the technique costs on
 *   top of the swing's own
 */
gint
lf_weapon_technique_get_fatigue(LfWeaponTechnique technique);

/**
 * lf_weapon_technique_get_damage_scale:
 * @technique: an #LfWeaponTechnique
 *
 * Returns: the factor on the swing's damage (each foe's for a sweep)
 */
gfloat
lf_weapon_technique_get_damage_scale(LfWeaponTechnique technique);

/**
 * lf_weapon_technique_get_poise_scale:
 * @technique: an #LfWeaponTechnique
 *
 * Returns: the factor on the swing's poise damage
 */
gfloat
lf_weapon_technique_get_poise_scale(LfWeaponTechnique technique);

/**
 * lf_weapon_technique_get_reach_bonus:
 * @technique: an #LfWeaponTechnique
 *
 * Returns: metres added to %LF_MELEE_REACH (the lunge's)
 */
gfloat
lf_weapon_technique_get_reach_bonus(LfWeaponTechnique technique);

/**
 * lf_weapon_technique_get_name:
 * @technique: an #LfWeaponTechnique
 *
 * Returns: (transfer none): its name on the HUD ("Power attack", ...),
 *   %NULL for none
 */
const gchar *
lf_weapon_technique_get_name(LfWeaponTechnique technique);

G_END_DECLS

#endif /* LF_WEAPON_TECHNIQUE_H */
