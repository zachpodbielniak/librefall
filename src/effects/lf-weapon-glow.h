/*
 * lf-weapon-glow.h - the glow of an enchanted weapon in first person
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5, `video.weapon-glow`): which magic school an item's
 * enchantments belong to, the glow colour of each school and the glow's
 * pulse.  #LfWeaponView draws the glow.  See docs/combat/weapon-view.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WEAPON_GLOW_H
#define LF_WEAPON_GLOW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-registry.h"

G_BEGIN_DECLS

/**
 * LF_WEAPON_GLOW_PERIOD:
 *
 * Seconds of one pulse of the glow.
 */
#define LF_WEAPON_GLOW_PERIOD (2.4f)

/**
 * LF_WEAPON_GLOW_MIN_ALPHA:
 *
 * The glow's opacity at the bottom of a pulse.
 */
#define LF_WEAPON_GLOW_MIN_ALPHA (0.35f)

/**
 * LF_WEAPON_GLOW_MAX_ALPHA:
 *
 * The glow's opacity at the top of a pulse.
 */
#define LF_WEAPON_GLOW_MAX_ALPHA (0.75f)

/**
 * lf_weapon_glow_get_school:
 * @item: an item
 * @registry: (nullable): the effect registry whose standard spells and
 *   effects name schools, %NULL for lf_effect_registry_get_default()
 *
 * The school an item glows in: its first enchantment that names one.
 * A cast-when enchantment takes the school of its spell's first effect
 * that has one (the user's SPELLS.STD through @registry); a custom
 * enchantment the school of its effect; the other classic enchantments
 * have a fixed school (potent versus and health leech: Destruction,
 * regenerates health and repairs: Restoration, feather weight, increased
 * weight allowance and strengthened armour: Alteration, good reputation:
 * Illusion, vampiric, absorbs spells, extra spell points and soul bound:
 * Mysticism, enhances skill and improves talents: Thaumaturgy).
 * Drawbacks (deteriorates, takes damage, problems, bad reactions,
 * weakens armour, bad reputation, extra weight, low damage versus) do
 * not glow.
 *
 * Returns: the school (%LF_SKILL_DESTRUCTION .. %LF_SKILL_MYSTICISM), or
 *   %LF_SKILL_NONE for an item that does not glow
 */
LfSkill
lf_weapon_glow_get_school(
	LfItem           *item,
	LfEffectRegistry *registry
);

/**
 * lf_weapon_glow_get_color:
 * @school: a school skill
 * @rgb: (out caller-allocates) (array fixed-size=3): the glow colour,
 *   0 .. 1 (black for a skill that is not a school)
 *
 * The colours: Destruction ember red, Restoration green, Illusion
 * violet, Alteration blue, Thaumaturgy gold, Mysticism cyan.
 *
 * Returns: %TRUE for the six schools
 */
gboolean
lf_weapon_glow_get_color(
	LfSkill  school,
	gfloat  *rgb
);

/**
 * lf_weapon_glow_pulse:
 * @time: seconds
 *
 * Returns: the glow's opacity at @time: a sine between
 *   %LF_WEAPON_GLOW_MIN_ALPHA and %LF_WEAPON_GLOW_MAX_ALPHA with period
 *   %LF_WEAPON_GLOW_PERIOD
 */
gfloat
lf_weapon_glow_pulse(gdouble time);

G_END_DECLS

#endif /* LF_WEAPON_GLOW_H */
