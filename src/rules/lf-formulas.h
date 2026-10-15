/*
 * lf-formulas.h - Daggerfall's gameplay formulas (combat subset)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.2 (rules).  Ported from Daggerfall
 * Unity's FormulaHelper.cs (MIT); each function names the FormulaHelper
 * method it ports.  See docs/rules/formulas.org and docs/licenses.org.
 *
 * Every function is pure apart from the #LfRandom it is given: no
 * session, no hooks.  Hooks (e.g. the damage transform) run in the
 * callers (#LfEntity, #LfMelee, #LfEnemyAi).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FORMULAS_H
#define LF_FORMULAS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_FORMULAS_MAX_STAT_VALUE:
 *
 * Highest attribute value (FormulaHelper.MaxStatValue).
 */
#define LF_FORMULAS_MAX_STAT_VALUE (100)

/**
 * LfAttackResult:
 * @hit: the attack connected
 * @damage: damage after every modifier (0 for a miss); the damage hook
 *   may still change it when it is applied
 * @body_part: the #LfBodyPart struck
 * @backstab: the hit was a backstab
 * @critical: critical strike skill multiplied the damage
 *
 * The outcome of lf_formulas_calculate_attack().
 */
typedef struct {
	gboolean   hit;
	gint       damage;
	LfBodyPart body_part;
	gboolean   backstab;
	gboolean   critical;
} LfAttackResult;

/* --- attribute modifiers --- */

/**
 * lf_formulas_damage_modifier:
 * @strength: Strength
 *
 * FormulaHelper.DamageModifier: `strength / 10 - 5`.
 *
 * Returns: the damage bonus
 */
gint
lf_formulas_damage_modifier(gint strength);

/**
 * lf_formulas_max_encumbrance:
 * @strength: Strength
 *
 * FormulaHelper.MaxEncumbrance.
 *
 * Returns: carrying capacity in kilograms
 */
gint
lf_formulas_max_encumbrance(gint strength);

/**
 * lf_formulas_spell_points:
 * @intelligence: Intelligence
 * @multiplier: the career's spell point multiplier value
 *
 * FormulaHelper.SpellPoints.
 *
 * Returns: maximum spell points
 */
gint
lf_formulas_spell_points(
	gint    intelligence,
	gdouble multiplier
);

/**
 * lf_formulas_magic_resist:
 * @willpower: Willpower
 *
 * FormulaHelper.MagicResist.
 *
 * Returns: the magic resistance bonus
 */
gint
lf_formulas_magic_resist(gint willpower);

/**
 * lf_formulas_to_hit_modifier:
 * @agility: Agility
 *
 * FormulaHelper.ToHitModifier.
 *
 * Returns: the to-hit bonus
 */
gint
lf_formulas_to_hit_modifier(gint agility);

/**
 * lf_formulas_hit_points_modifier:
 * @endurance: Endurance
 *
 * FormulaHelper.HitPointsModifier.
 *
 * Returns: hit points per level bonus
 */
gint
lf_formulas_hit_points_modifier(gint endurance);

/**
 * lf_formulas_healing_rate_modifier:
 * @endurance: Endurance
 *
 * FormulaHelper.HealingRateModifier.
 *
 * Returns: the healing rate bonus
 */
gint
lf_formulas_healing_rate_modifier(gint endurance);

/* --- health and levels --- */

/**
 * lf_formulas_roll_max_health:
 * @level: the entity's level
 * @endurance: Endurance
 * @hit_points_per_level: the career's maximum gain per level
 * @random: the random source
 *
 * FormulaHelper.RollMaxHealth: 25 at level 1, then a roll per level.
 *
 * Returns: maximum health
 */
gint
lf_formulas_roll_max_health(
	gint      level,
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
);

/**
 * lf_formulas_roll_enemy_class_max_health:
 * @level: the enemy's level
 * @hit_points_per_level: the class career's value
 * @random: the random source
 *
 * FormulaHelper.RollEnemyClassMaxHealth (humanoid enemies).
 *
 * Returns: maximum health
 */
gint
lf_formulas_roll_enemy_class_max_health(
	gint      level,
	gint      hit_points_per_level,
	LfRandom *random
);

/**
 * lf_formulas_hit_points_per_level_up:
 * @endurance: Endurance
 * @hit_points_per_level: the career's maximum gain per level
 * @random: the random source
 *
 * FormulaHelper.CalculateHitPointsPerLevelUp.
 *
 * Returns: the health gained by one level
 */
gint
lf_formulas_hit_points_per_level_up(
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
);

/**
 * lf_formulas_skill_uses_for_advancement:
 * @skill_value: the skill's current value
 * @skill_advancement_multiplier: the skill's multiplier (DFU
 *   `DaggerfallSkills.GetAdvancementMultiplier`)
 * @career_advancement_multiplier: the career's multiplier
 * @level: the player's level
 *
 * FormulaHelper.CalculateSkillUsesForAdvancement.
 *
 * Returns: uses needed for the next point
 */
gint
lf_formulas_skill_uses_for_advancement(
	gint    skill_value,
	gint    skill_advancement_multiplier,
	gdouble career_advancement_multiplier,
	gint    level
);

/**
 * lf_formulas_player_level:
 * @starting_level_up_skill_sum: the sum at character creation
 * @current_level_up_skill_sum: the current sum (two highest primary,
 *   highest major and highest minor skills, as DFU)
 *
 * FormulaHelper.CalculatePlayerLevel.
 *
 * Returns: the level the sums give
 */
gint
lf_formulas_player_level(
	gint starting_level_up_skill_sum,
	gint current_level_up_skill_sum
);

/* --- combat --- */

/**
 * lf_formulas_hand_to_hand_min_damage:
 * @hand_to_hand_skill: the Hand-to-Hand skill
 *
 * FormulaHelper.CalculateHandToHandMinDamage.
 *
 * Returns: minimum unarmed damage
 */
gint
lf_formulas_hand_to_hand_min_damage(gint hand_to_hand_skill);

/**
 * lf_formulas_hand_to_hand_max_damage:
 * @hand_to_hand_skill: the Hand-to-Hand skill
 *
 * FormulaHelper.CalculateHandToHandMaxDamage.
 *
 * Returns: maximum unarmed damage
 */
gint
lf_formulas_hand_to_hand_max_damage(gint hand_to_hand_skill);

/**
 * lf_formulas_weapon_min_damage:
 * @weapon: a weapon item
 *
 * FormulaHelper.CalculateWeaponMinDamage (by the weapon's template).
 *
 * Returns: minimum damage, 0 for a non-weapon
 */
gint
lf_formulas_weapon_min_damage(LfItem *weapon);

/**
 * lf_formulas_weapon_max_damage:
 * @weapon: a weapon item
 *
 * FormulaHelper.CalculateWeaponMaxDamage.
 *
 * Returns: maximum damage, 0 for a non-weapon
 */
gint
lf_formulas_weapon_max_damage(LfItem *weapon);

/**
 * lf_formulas_struck_body_part:
 * @random: the random source
 *
 * FormulaHelper.CalculateStruckBodyPart (the classic weighted table).
 *
 * Returns: the body part hit
 */
LfBodyPart
lf_formulas_struck_body_part(LfRandom *random);

/**
 * lf_formulas_swing_modifiers:
 * @direction: the swing's gesture
 * @out_to_hit: (out): to-hit modifier
 * @out_damage: (out): damage modifier
 *
 * FormulaHelper.CalculateSwingModifiers (player swings only).
 */
void
lf_formulas_swing_modifiers(
	LfSwingDirection  direction,
	gint             *out_to_hit,
	gint             *out_damage
);

/**
 * lf_formulas_melee_weapon_anim_time:
 * @speed: the attacker's Speed
 * @weapon_type: the first-person weapon set
 * @two_handed: a two-handed weapon
 *
 * FormulaHelper.GetMeleeWeaponAnimTime.
 *
 * Returns: seconds per weapon animation frame
 */
gfloat
lf_formulas_melee_weapon_anim_time(
	gint         speed,
	LfWeaponType weapon_type,
	gboolean     two_handed
);

/**
 * lf_formulas_calculate_successful_hit:
 * @attacker: the attacker
 * @target: the target
 * @chance_to_hit_mod: the weapon/swing to-hit modifier
 * @body_part: the struck body part
 * @random: the random source
 *
 * FormulaHelper.CalculateSuccessfulHit (stats, skills, armor, adrenaline
 * rush, adjustments).
 *
 * Returns: %TRUE when the attack connects
 */
gboolean
lf_formulas_calculate_successful_hit(
	LfEntity   *attacker,
	LfEntity   *target,
	gint        chance_to_hit_mod,
	LfBodyPart  body_part,
	LfRandom   *random
);

/**
 * lf_formulas_calculate_attack:
 * @attacker: the attacker
 * @target: the target
 * @weapon: (nullable): the weapon, %NULL for hand-to-hand or a
 *   monster's natural attack
 * @swing: the player's gesture (%LF_SWING_DIRECTION_NONE for enemies)
 * @enemy_facing_away: the target faces away from the attacker (backstab)
 * @weapon_anim_time: seconds per weapon frame (Speed-dependent)
 * @random: the random source
 * @out_result: (out caller-allocates): the outcome
 *
 * FormulaHelper.CalculateAttackDamage with its helpers: to-hit roll,
 * body part, weapon or hand-to-hand or monster damage range, strength
 * and swing modifiers, proficiency and racial modifiers, critical strike,
 * backstab, enemy-type bonus.  Applies nothing: the caller passes
 * @out_result->damage to lf_entity_damage().
 */
void
lf_formulas_calculate_attack(
	LfEntity         *attacker,
	LfEntity         *target,
	LfItem           *weapon,
	LfSwingDirection  swing,
	gboolean          enemy_facing_away,
	gfloat            weapon_anim_time,
	LfRandom         *random,
	LfAttackResult   *out_result
);

/**
 * lf_formulas_backstab_chance:
 * @backstabbing_skill: the attacker's Backstabbing
 * @enemy_facing_away: the target faces away
 *
 * FormulaHelper.CalculateBackstabChance.
 *
 * Returns: chance in percent, 0 when the target faces the attacker
 */
gint
lf_formulas_backstab_chance(
	gint     backstabbing_skill,
	gboolean enemy_facing_away
);

/**
 * lf_formulas_backstab_damage:
 * @damage: damage before the backstab
 * @backstabbing_skill: the attacker's Backstabbing
 *
 * FormulaHelper.CalculateBackstabDamage.
 *
 * Returns: the backstab damage
 */
gint
lf_formulas_backstab_damage(
	gint damage,
	gint backstabbing_skill
);

/**
 * lf_formulas_fall_damage:
 * @fall_distance: fall height in metres
 *
 * The fall damage Daggerfall Unity's AcrobatMotor applies
 * (#LfPlayerMotor computes the same number for player-landed).
 *
 * Returns: damage, 0 below the threshold
 */
gint
lf_formulas_fall_damage(gfloat fall_distance);

/* --- items --- */

/**
 * lf_formulas_random_weapon_material:
 * @player_level: the player's level
 * @random: the random source
 *
 * FormulaHelper.RandomMaterial.
 *
 * Returns: a DFU `WeaponMaterialTypes` value
 */
gint
lf_formulas_random_weapon_material(
	gint      player_level,
	LfRandom *random
);

/**
 * lf_formulas_random_armor_material:
 * @player_level: the player's level
 * @random: the random source
 *
 * FormulaHelper.RandomArmorMaterial.
 *
 * Returns: a DFU `ArmorMaterialTypes` value
 */
gint
lf_formulas_random_armor_material(
	gint      player_level,
	LfRandom *random
);

/**
 * lf_formulas_is_item_stackable:
 * @item: an item
 *
 * FormulaHelper.IsItemStackable.
 *
 * Returns: %TRUE when equal items merge into one stack
 */
gboolean
lf_formulas_is_item_stackable(LfItem *item);

G_END_DECLS

#endif /* LF_FORMULAS_H */
