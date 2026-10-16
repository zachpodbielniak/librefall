/*
 * lf-magic-formulas.h - spell costs, caster level, saving throws
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's FormulaHelper.cs (spell costs, caster level, saving throws,
 * effect flags), BaseEntityEffect.MakeClassicKey and EntityEffectBroker's
 * classic target / element conversions (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/magic/formulas.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAGIC_FORMULAS_H
#define LF_MAGIC_FORMULAS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-types.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_MAGIC_FAMILY_SPELLS:
 *
 * Classic effect family of spell effects (DFU `ClassicEffectFamily.Spells`).
 */
#define LF_MAGIC_FAMILY_SPELLS (0)

/**
 * LF_MAGIC_FAMILY_POWERS:
 *
 * Classic effect family of powers and side effects (not mapped).
 */
#define LF_MAGIC_FAMILY_POWERS (1)

/**
 * LF_MAGIC_SUBGROUP_NONE:
 *
 * Subgroup of classic effects without one (DFU stores 255 for -1).
 */
#define LF_MAGIC_SUBGROUP_NONE (255)

/**
 * LF_MAGIC_CAST_SOUND_MAGIC:
 *
 * DAGGER.SND clip of a magic cast (DFU `magicCastSoundID`); poison 350,
 * shock 351, fire 352, cold 353 (lf_magic_cast_sound()).
 */
#define LF_MAGIC_CAST_SOUND_MAGIC (349)

/**
 * lf_magic_make_classic_key:
 * @group: the classic effect group (0 .. 255)
 * @subgroup: the subgroup (0 .. 255; %LF_MAGIC_SUBGROUP_NONE for none)
 * @family: %LF_MAGIC_FAMILY_SPELLS or %LF_MAGIC_FAMILY_POWERS
 *
 * DFU `MakeClassicKey`: (family << 16) + (group << 8) + subgroup.
 *
 * Returns: the key
 */
gint
lf_magic_make_classic_key(
	guint group,
	guint subgroup,
	guint family
);

/**
 * lf_magic_reverse_classic_key:
 * @key: a classic key
 * @group: (out) (optional): the group
 * @subgroup: (out) (optional): the subgroup
 * @family: (out) (optional): the family
 *
 * DFU `ReverseClasicKey`.
 */
void
lf_magic_reverse_classic_key(
	gint   key,
	guint *group,
	guint *subgroup,
	guint *family
);

/**
 * lf_effect_target_from_classic:
 * @index: a SPELLS.STD range type (0 caster, 1 touch, 2 at range,
 *   3 area around caster, 4 area at range)
 * @out_target: (out): the target
 *
 * Returns: %FALSE for any other number
 */
gboolean
lf_effect_target_from_classic(
	gint            index,
	LfEffectTarget *out_target
);

/**
 * lf_effect_element_from_classic:
 * @index: a SPELLS.STD element (0 fire, 1 cold, 2 poison, 3 shock,
 *   4 magic)
 * @out_element: (out): the element
 *
 * Returns: %FALSE for any other number
 */
gboolean
lf_effect_element_from_classic(
	gint             index,
	LfEffectElement *out_element
);

/**
 * lf_magic_caster_level:
 * @caster: (nullable): the caster
 * @effect: (nullable): the effect (kept for overrides; unused)
 *
 * DFU `CalculateCasterLevel`.
 *
 * Returns: the caster's level, 1 without a caster
 */
gint
lf_magic_caster_level(
	LfEntity *caster,
	LfEffect *effect
);

/**
 * lf_magic_component_cost:
 * @costs: the component's cost constants
 * @starting: the starting value
 * @increase: the increase per step
 * @per_level: levels per step (at least 1 is assumed)
 *
 * DFU `GetEffectComponentCosts`: trunc(offset + a x starting + b x
 * trunc(increase / per level)).
 *
 * Returns: the gold cost of the component
 */
gint
lf_magic_component_cost(
	const LfEffectCosts *costs,
	gint                 starting,
	gint                 increase,
	gint                 per_level
);

/**
 * lf_magic_effect_costs:
 * @props: the effect's properties
 * @settings: the settings to price
 * @caster: (nullable): whose school skill applies; %NULL: skill 0
 * @out_gold: (out) (optional): the gold cost
 * @out_spell_points: (out) (optional): the spell point cost
 *
 * DFU `CalculateEffectCosts`: duration, chance and magnitude (the
 * average of min and max) component costs of the supported components;
 * an effect without any (Teleport) uses the fudge cost (60, 100, 160 at
 * 1, 1, 1); spell points = gold x (110 - skill) / 400.
 */
void
lf_magic_effect_costs(
	const LfEffectProperties *props,
	const LfEffectSettings   *settings,
	LfEntity                 *caster,
	gint                     *out_gold,
	gint                     *out_spell_points
);

/**
 * lf_magic_apply_target_cost_multiplier:
 * @cost: a cost
 * @target: the target type
 *
 * DFU `ApplyTargetCostMultiplier`: x1 caster and touch, x1.5 at range,
 * x2 area around caster, x2.5 area at range (truncated).
 *
 * Returns: the cost
 */
gint
lf_magic_apply_target_cost_multiplier(
	gint           cost,
	LfEffectTarget target
);

/**
 * lf_magic_total_costs:
 * @registry: the registry the entries' keys resolve in
 * @settings: the bundle
 * @caster: (nullable): whose skills apply
 * @out_gold: (out) (optional): the gold cost
 * @out_spell_points: (out) (optional): the spell point cost
 *
 * DFU `CalculateTotalEffectCosts`: the sum of every known entry's costs,
 * the target multiplier, the minimum casting cost flag (always
 * %LF_EFFECT_MANAGER_MIN_CAST_COST), and the floor of
 * %LF_EFFECT_MANAGER_MIN_CAST_COST spell points.
 */
void
lf_magic_total_costs(
	LfEffectRegistry             *registry,
	const LfEffectBundleSettings *settings,
	LfEntity                     *caster,
	gint                         *out_gold,
	gint                         *out_spell_points
);

/**
 * lf_magic_effect_casting_cost:
 * @effect: an effect (its properties and settings)
 * @target: the bundle's target type
 * @caster: (nullable): whose skills apply
 *
 * DFU `GetEffectCastingCost` (spell absorption): the effect's spell
 * points with the target multiplier, at least 5.
 *
 * Returns: the cost
 */
gint
lf_magic_effect_casting_cost(
	LfEffect       *effect,
	LfEffectTarget  target,
	LfEntity       *caster
);

/**
 * lf_magic_effect_flags:
 * @effect: a live effect
 *
 * DFU `GetEffectFlags`: `LF_FORMULAS_EFFECT_FLAG()` bits: paralysis for
 * "Paralyze", disease for an effect of a disease bundle, plus the bundle
 * element's flag (fire, frost, poison, shock, magic).
 *
 * Returns: the flags (0 for an effect without bundle)
 */
guint
lf_magic_effect_flags(LfEffect *effect);

/**
 * lf_magic_effect_resist_element:
 * @effect: a live effect
 *
 * DFU `GetElementType`: magic for magic-only effects, otherwise the
 * bundle's element (poison: disease-or-poison).
 *
 * Returns: an #LfResistElement, or -1 for none
 */
gint
lf_magic_effect_resist_element(LfEffect *effect);

/**
 * lf_magic_resistance_modifier:
 * @effect_flags: `LF_FORMULAS_EFFECT_FLAG()` bits
 * @target: the resisting entity
 *
 * DFU `GetResistanceModifier`: the target's live resistance of the best
 * matching element (disease/poison first, then fire, frost, shock,
 * magic).
 *
 * Returns: the modifier
 */
gint
lf_magic_resistance_modifier(
	guint     effect_flags,
	LfEntity *target
);

/**
 * lf_magic_saving_throw:
 * @element: an #LfResistElement, or -1 for none
 * @effect_flags: `LF_FORMULAS_EFFECT_FLAG()` bits
 * @target: the resisting entity
 * @modifier: an extra modifier
 * @random: the random source
 *
 * DFU `SavingThrow(Elements, EffectFlags, entity, modifier)`: an active
 * resistance effect for @element first (a successful roll of its chance
 * resists fully); then 50, the player's race flags (resistance +30,
 * immunity = 100, low tolerance -25, critical weakness -50), the career
 * tolerances (lf_formulas_saving_throw_chance()), the player's biography
 * modifiers (magic, poison, disease), @modifier; >= 100 resists fully;
 * Willpower / 10, clamped to 5 .. 95, a d100 at or below it resists, and
 * within 20 of it prorates.
 *
 * Returns: the percentage of damage or duration that applies, 0 .. 100
 */
gint
lf_magic_saving_throw(
	gint      element,
	guint     effect_flags,
	LfEntity *target,
	gint      modifier,
	LfRandom *random
);

/**
 * lf_magic_effect_saving_throw:
 * @effect: a live effect
 * @target: the resisting entity
 * @random: the random source
 *
 * DFU `SavingThrow(IEntityEffect, entity)`: lf_magic_saving_throw() with
 * the effect's flags, element and lf_magic_resistance_modifier().
 *
 * Returns: the percentage that applies (100 for an effect without bundle)
 */
gint
lf_magic_effect_saving_throw(
	LfEffect *effect,
	LfEntity *target,
	LfRandom *random
);

/**
 * lf_magic_modify_effect_amount:
 * @effect: a live effect
 * @target: the resisting entity
 * @amount: the amount (magnitude or duration)
 * @random: the random source
 *
 * DFU `ModifyEffectAmount`: @amount x lf_magic_effect_saving_throw() /
 * 100, truncated.
 *
 * Returns: the amount that applies
 */
gint
lf_magic_modify_effect_amount(
	LfEffect *effect,
	LfEntity *target,
	gint      amount,
	LfRandom *random
);

/**
 * lf_magic_cast_sound:
 * @element: an element
 *
 * DFU `GetCastSoundID`.
 *
 * Returns: the DAGGER.SND clip (349 .. 353), -1 for none
 */
gint
lf_magic_cast_sound(LfEffectElement element);

G_END_DECLS

#endif /* LF_MAGIC_FORMULAS_H */
