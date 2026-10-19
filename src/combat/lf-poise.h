/*
 * lf-poise.h - poise and the stagger
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Re-derived from Daggerfall Online's poise and stagger
 * (src/ai/tells.js, MIT): every landed blow wears an entity's poise by
 * its damage and its weapon's weight; at zero the entity staggers for a
 * moment (it cannot act and takes more damage), then its poise is
 * whole again and it cannot be staggered for a while.  Behind
 * `combat.poise`; see docs/combat/poise.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_POISE_H
#define LF_POISE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_POISE_REGEN_DELAY:
 *
 * Seconds without a blow before poise starts to come back.
 */
#define LF_POISE_REGEN_DELAY (3.0f)

/**
 * LF_POISE_REGEN_RATE:
 *
 * Share of the maximum poise regained per second after the delay.
 */
#define LF_POISE_REGEN_RATE (0.25f)

/**
 * LF_POISE_STAGGER_TAKEN:
 *
 * Damage a staggered entity takes from every blow, as a factor
 * (Daggerfall Online's `STAGGER_TAKEN`).
 */
#define LF_POISE_STAGGER_TAKEN (1.25f)

/**
 * LF_POISE_STAGGER_IMMUNE:
 *
 * Seconds after a stagger ends during which no new one starts
 * (Daggerfall Online's `STAGGER_IMMUNE`).
 */
#define LF_POISE_STAGGER_IMMUNE (3.0f)

/**
 * LF_POISE_PLAYER_STAGGER:
 *
 * Seconds the player staggers for.
 */
#define LF_POISE_PLAYER_STAGGER (0.6f)

#define LF_TYPE_POISE (lf_poise_get_type())

G_DECLARE_FINAL_TYPE(LfPoise, lf_poise, LF, POISE, GObject)

/**
 * LfPoise:
 *
 * The poise meter of one #LfEntity, attached to it on first use
 * (lf_poise_get_for()).  Its maximum depends on what the entity is:
 *
 * - an enemy: a share of its maximum health by its classic weight
 *   class (light below 200 classic units, medium below 700, heavy
 *   below 1500, massive above: 35, 50, 65 and 80 percent), never below
 *   that class's floor (6, 10, 16, 60): a dagger rarely breaks a giant;
 * - the player: 15 + a quarter of its Endurance + 15 percent of its
 *   Strength.
 *
 * lf_poise_wear() takes poise away; at zero the entity staggers for its
 * class's time (light 1.2 s, medium 1.0, heavy 0.8, massive 0.6, the
 * player %LF_POISE_PLAYER_STAGGER), the meter refills and for
 * %LF_POISE_STAGGER_IMMUNE seconds after the stagger nothing staggers
 * it again.  After %LF_POISE_REGEN_DELAY seconds without a blow the
 * meter comes back at %LF_POISE_REGEN_RATE of its maximum a second.
 * lf_poise_update() advances it: the enemy AI steps its enemy's, the
 * player's melee the player's.
 *
 * Runtime state only: poise and staggers are not saved (a loaded game
 * starts with whole poise).
 *
 * Signals: #LfPoise::staggered (seconds float) when a stagger starts.
 */

/**
 * lf_poise_get_for:
 * @entity: an #LfEntity
 *
 * The entity's poise, created and attached (as object data) on the
 * first call.
 *
 * Returns: (transfer none): its poise
 */
LfPoise *
lf_poise_get_for(LfEntity *entity);

/**
 * lf_poise_peek:
 * @entity: an #LfEntity
 *
 * Returns: (transfer none) (nullable): its poise when one was attached
 */
LfPoise *
lf_poise_peek(LfEntity *entity);

/**
 * lf_poise_get_max:
 * @self: an #LfPoise
 *
 * Returns: the full meter (see #LfPoise), at least 1
 */
gfloat
lf_poise_get_max(LfPoise *self);

/**
 * lf_poise_get_value:
 * @self: an #LfPoise
 *
 * Returns: what is left of the meter, 0 .. lf_poise_get_max()
 */
gfloat
lf_poise_get_value(LfPoise *self);

/**
 * lf_poise_get_stagger_seconds:
 * @self: an #LfPoise
 *
 * Returns: how long a stagger of this entity lasts (its weight class)
 */
gfloat
lf_poise_get_stagger_seconds(LfPoise *self);

/**
 * lf_poise_wear:
 * @self: an #LfPoise
 * @amount: poise damage (lf_poise_blow_weight() times the damage)
 *
 * Takes @amount off the meter (and restarts the regeneration delay).
 * A meter that reaches zero staggers the entity unless it is staggered
 * already or still immune; the meter is whole again either way.
 * Negative or non-finite amounts do nothing.
 *
 * Returns: %TRUE when this blow started a stagger
 */
gboolean
lf_poise_wear(
	LfPoise *self,
	gfloat   amount
);

/**
 * lf_poise_stagger:
 * @self: an #LfPoise
 * @seconds: how long; 0 or less for the entity's own time
 *
 * Staggers the entity now (a stun bash) unless it is already staggered
 * or immune.
 *
 * Returns: %TRUE when a stagger started
 */
gboolean
lf_poise_stagger(
	LfPoise *self,
	gfloat   seconds
);

/**
 * lf_poise_is_staggered:
 * @self: an #LfPoise
 *
 * Returns: %TRUE while the entity staggers
 */
gboolean
lf_poise_is_staggered(LfPoise *self);

/**
 * lf_poise_get_stagger_remaining:
 * @self: an #LfPoise
 *
 * Returns: seconds of stagger left, 0 when not staggered
 */
gfloat
lf_poise_get_stagger_remaining(LfPoise *self);

/**
 * lf_poise_is_immune:
 * @self: an #LfPoise
 *
 * Returns: %TRUE while a stagger or its immunity lasts
 */
gboolean
lf_poise_is_immune(LfPoise *self);

/**
 * lf_poise_update:
 * @self: an #LfPoise
 * @delta: seconds
 *
 * Runs the stagger, the immunity and the regeneration.
 */
void
lf_poise_update(
	LfPoise *self,
	gfloat   delta
);

/**
 * lf_poise_reset:
 * @self: an #LfPoise
 *
 * A whole meter, no stagger, no immunity (a new space, a load).
 */
void
lf_poise_reset(LfPoise *self);

/**
 * lf_poise_blow_weight:
 * @attacker: (nullable): who strikes
 * @weapon: (nullable): with what (%NULL: hands or claws)
 * @ranged: an arrow
 *
 * The weight of one point of a blow's damage on the poise meter
 * (Daggerfall Online's blow classes): blunt weapons 1.5, axes 1.25, long
 * blades 1, short blades 0.7, bare hands 0.6, a monster's own attack 1
 * (1.25 for a heavy monster, 1.5 for a massive one), arrows 0.5; a
 * two-handed weapon weighs 15 percent more.
 *
 * Returns: the factor on the damage
 */
gfloat
lf_poise_blow_weight(
	LfEntity *attacker,
	LfItem   *weapon,
	gboolean  ranged
);

/**
 * LF_POISE_SPELL_WEIGHT:
 *
 * The weight of one point of a spell's damage on the poise meter (G9):
 * a bolt jars less than a blade, as an arrow does.
 */
#define LF_POISE_SPELL_WEIGHT (0.4f)

/**
 * lf_poise_apply_spell:
 * @target: who was hit
 * @damage: the damage the spell dealt
 *
 * Wears @target's poise by @damage x %LF_POISE_SPELL_WEIGHT (the caller
 * checks `combat.poise`).  The dead and 0 damage do nothing.
 *
 * Returns: %TRUE when the spell staggered @target
 */
gboolean
lf_poise_apply_spell(
	LfEntity *target,
	gint      damage
);

/**
 * lf_poise_apply_blow:
 * @target: who was hit
 * @attacker: (nullable): who struck
 * @weapon: (nullable): the weapon
 * @damage: the damage dealt
 * @ranged: an arrow
 * @scale: a technique's poise factor (1 for a plain blow)
 *
 * Wears @target's poise by @damage x lf_poise_blow_weight() x @scale
 * (the caller checks `combat.poise`).  The dead and 0 damage do nothing.
 *
 * Returns: %TRUE when the blow staggered @target
 */
gboolean
lf_poise_apply_blow(
	LfEntity *target,
	LfEntity *attacker,
	LfItem   *weapon,
	gint      damage,
	gboolean  ranged,
	gfloat    scale
);

/**
 * lf_poise_damage_scale:
 * @entity: an #LfEntity
 *
 * Returns: %LF_POISE_STAGGER_TAKEN while @entity staggers, else 1
 */
gfloat
lf_poise_damage_scale(LfEntity *entity);

/**
 * lf_poise_entity_is_staggered:
 * @entity: an #LfEntity
 *
 * Returns: %TRUE when @entity has a poise and staggers (never creates one)
 */
gboolean
lf_poise_entity_is_staggered(LfEntity *entity);

G_END_DECLS

#endif /* LF_POISE_H */
