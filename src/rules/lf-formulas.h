/*
 * lf-formulas.h - Daggerfall's gameplay formulas (combat subset)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0), implemented by U3.2 (rules).  Ported from Daggerfall
 * Unity's FormulaHelper.cs (MIT) and the item, entity and weapon code it
 * calls; each function names the method it ports.  See
 * docs/rules/formulas.org and docs/licenses.org.
 *
 * Every function is pure apart from the #LfRandom it is given and the
 * built-in tables (lf_tables_get_default()): no session, no hooks.
 * Hooks (e.g. the damage transform) run in the callers (#LfEntity,
 * #LfMelee, #LfEnemyAi).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FORMULAS_H
#define LF_FORMULAS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-class-file.h"
#include "entity/lf-enemy-catalog.h"

G_BEGIN_DECLS

/**
 * LF_FORMULAS_MAX_STAT_VALUE:
 *
 * Highest attribute value (FormulaHelper.MaxStatValue).
 */
#define LF_FORMULAS_MAX_STAT_VALUE (100)

/**
 * LF_FORMULAS_FATIGUE_MULTIPLIER:
 *
 * Fatigue points per point of Strength + Endurance
 * (DaggerfallEntity.FatigueMultiplier); the HUD shows fatigue divided by it.
 */
#define LF_FORMULAS_FATIGUE_MULTIPLIER (64)

/**
 * LF_FORMULAS_FATIGUE_LOSS_DEFAULT:
 *
 * Fatigue lost per game minute while walking or standing
 * (PlayerEntity.DefaultFatigueLoss).
 */
#define LF_FORMULAS_FATIGUE_LOSS_DEFAULT (11)

/**
 * LF_FORMULAS_FATIGUE_LOSS_CLIMBING:
 *
 * Fatigue lost per game minute while climbing.
 */
#define LF_FORMULAS_FATIGUE_LOSS_CLIMBING (22)

/**
 * LF_FORMULAS_FATIGUE_LOSS_RUNNING:
 *
 * Fatigue lost per game minute while running.
 */
#define LF_FORMULAS_FATIGUE_LOSS_RUNNING (88)

/**
 * LF_FORMULAS_FATIGUE_LOSS_SWIMMING:
 *
 * Fatigue lost per game minute while swimming (after a failed Swimming
 * roll).
 */
#define LF_FORMULAS_FATIGUE_LOSS_SWIMMING (44)

/**
 * LF_FORMULAS_FATIGUE_LOSS_JUMPING:
 *
 * Fatigue lost per jump.
 */
#define LF_FORMULAS_FATIGUE_LOSS_JUMPING (11)

/**
 * LF_FORMULAS_FATIGUE_LOSS_SWING:
 *
 * Fatigue lost per weapon swing (WeaponManager.swingWeaponFatigueLoss,
 * "according to DF Chronicles and verified in classic").
 */
#define LF_FORMULAS_FATIGUE_LOSS_SWING (11)

/**
 * LF_FORMULAS_REFLEXES_AVERAGE:
 *
 * The "average" player reflexes setting (DFU `PlayerReflexes.Average`, the
 * quick-start default).  0 is very high, 4 very low.
 */
#define LF_FORMULAS_REFLEXES_AVERAGE (2)

/**
 * LF_FORMULAS_MAX_SKILL_USES:
 *
 * The ceiling of a skill's use tally (PlayerEntity.TallySkill).
 */
#define LF_FORMULAS_MAX_SKILL_USES (20000)

/**
 * LF_FORMULAS_EFFECT_FLAG:
 * @resistance: an #LfResistance
 *
 * The effect flag bit of @resistance (DFU `DFCareer.EffectFlags`).
 */
#define LF_FORMULAS_EFFECT_FLAG(resistance) (1u << (guint)(resistance))

/**
 * LfEnemyGroup:
 * @LF_ENEMY_GROUP_NONE: no group (atronachs, the player)
 * @LF_ENEMY_GROUP_UNDEAD: undead
 * @LF_ENEMY_GROUP_DAEDRA: daedra
 * @LF_ENEMY_GROUP_HUMANOID: humanoids
 * @LF_ENEMY_GROUP_ANIMALS: animals
 *
 * The group a monster belongs to (DFU `DFCareer.EnemyGroups`, same
 * values); careers hold an attack modifier towards each group.  Nicks
 * are used by data/tables/mobiles.yaml.
 */
typedef enum {
	LF_ENEMY_GROUP_NONE = -1,
	LF_ENEMY_GROUP_UNDEAD = 0,
	LF_ENEMY_GROUP_DAEDRA = 1,
	LF_ENEMY_GROUP_HUMANOID = 2,
	LF_ENEMY_GROUP_ANIMALS = 3
} LfEnemyGroup;

GType lf_enemy_group_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ENEMY_GROUP (lf_enemy_group_get_type())

/**
 * LfAttackResult:
 * @hit: the attack connected
 * @damage: damage after every modifier (0 for a miss); the damage hook
 *   may still change it when it is applied
 * @body_part: the #LfBodyPart struck
 * @backstab: the hit was a backstab
 * @critical: the critical strike roll succeeded (DFU adds its bonus to
 *   the chance to hit, not to the damage)
 * @ineffective: the weapon's material is below the target's minimum
 *   metal to hit: no roll was made and the damage is 0 (DFU shows
 *   "material ineffective" to the player)
 *
 * The outcome of lf_formulas_calculate_attack().
 */
typedef struct {
	gboolean   hit;
	gint       damage;
	LfBodyPart body_part;
	gboolean   backstab;
	gboolean   critical;
	gboolean   ineffective;
} LfAttackResult;

/* --- attribute modifiers --- */

/**
 * lf_formulas_damage_modifier:
 * @strength: Strength
 *
 * FormulaHelper.DamageModifier: `floor((strength - 50) / 5)`.
 *
 * Returns: the damage bonus
 */
gint
lf_formulas_damage_modifier(gint strength);

/**
 * lf_formulas_max_encumbrance:
 * @strength: Strength
 *
 * FormulaHelper.MaxEncumbrance: `floor(strength * 1.5)`.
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
 * FormulaHelper.SpellPoints: `floor(intelligence * multiplier)`, the
 * maximum magicka.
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
 * FormulaHelper.MagicResist: `floor(willpower / 10)`.
 *
 * Returns: the magic resistance bonus
 */
gint
lf_formulas_magic_resist(gint willpower);

/**
 * lf_formulas_to_hit_modifier:
 * @agility: Agility
 *
 * FormulaHelper.ToHitModifier: `floor(agility / 10) - 5`.
 *
 * Returns: the to-hit bonus
 */
gint
lf_formulas_to_hit_modifier(gint agility);

/**
 * lf_formulas_hit_points_modifier:
 * @endurance: Endurance
 *
 * FormulaHelper.HitPointsModifier: `floor(endurance / 10) - 5`.
 *
 * Returns: hit points per level bonus
 */
gint
lf_formulas_hit_points_modifier(gint endurance);

/**
 * lf_formulas_healing_rate_modifier:
 * @endurance: Endurance
 *
 * FormulaHelper.HealingRateModifier: `floor(endurance / 10) - 5`.
 *
 * Returns: the healing rate bonus
 */
gint
lf_formulas_healing_rate_modifier(gint endurance);

/**
 * lf_formulas_max_fatigue:
 * @strength: live Strength
 * @endurance: live Endurance
 *
 * DaggerfallEntity.MaxFatigue: `(strength + endurance) * 64`.
 *
 * Returns: maximum fatigue points
 */
gint
lf_formulas_max_fatigue(
	gint strength,
	gint endurance
);

/**
 * lf_formulas_fatigue_loss:
 * @base_loss: one of the `LF_FORMULAS_FATIGUE_LOSS_*` amounts
 * @athleticism: the career has the Athleticism talent
 * @improved_athleticism: an Improved Athleticism effect is active (M5)
 *
 * PlayerEntity's fatigue loss: Athleticism multiplies it by 0.9, the
 * improved form by 0.8, truncated.  The swing loss is never reduced
 * (WeaponManager); pass %FALSE for it.
 *
 * Returns: the fatigue to subtract
 */
gint
lf_formulas_fatigue_loss(
	gint     base_loss,
	gboolean athleticism,
	gboolean improved_athleticism
);

/**
 * lf_formulas_health_recovery_rate:
 * @medical: live Medical skill
 * @endurance: live Endurance
 * @max_health: maximum health
 * @rapid_healing: the career's rapid healing applies now (always, or in
 *   light or darkness as its flags say)
 *
 * FormulaHelper.CalculateHealthRecoveryRate, per hour of rest:
 * `max(HealingRateModifier + (medical + 60 or 100) * max_health / 1000, 1)`.
 *
 * Returns: health restored per hour
 */
gint
lf_formulas_health_recovery_rate(
	gint     medical,
	gint     endurance,
	gint     max_health,
	gboolean rapid_healing
);

/**
 * lf_formulas_fatigue_recovery_rate:
 * @max_fatigue: maximum fatigue
 *
 * FormulaHelper.CalculateFatigueRecoveryRate: `max(max_fatigue / 8, 1)`.
 *
 * Returns: fatigue restored per hour of rest
 */
gint
lf_formulas_fatigue_recovery_rate(gint max_fatigue);

/**
 * lf_formulas_spell_point_recovery_rate:
 * @max_magicka: maximum spell points
 * @no_regen: the career does not regenerate spell points
 *
 * FormulaHelper.CalculateSpellPointRecoveryRate.
 *
 * Returns: spell points restored per hour of rest
 */
gint
lf_formulas_spell_point_recovery_rate(
	gint     max_magicka,
	gboolean no_regen
);

/* --- health and levels --- */

/**
 * lf_formulas_roll_max_health:
 * @level: the entity's level
 * @endurance: permanent Endurance
 * @hit_points_per_level: the career's maximum gain per level
 * @random: the random source
 *
 * FormulaHelper.RollMaxHealth: `25 + hit_points_per_level` at level 1,
 * plus lf_formulas_hit_points_per_level_up() for every further level.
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
 * FormulaHelper.RollEnemyClassMaxHealth (humanoid enemies):
 * `10 + level * 1d(hit_points_per_level)`.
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
 * lf_formulas_roll_monster_max_health:
 * @min_health: the mobile's minimum health
 * @max_health: the mobile's maximum health
 * @random: the random source
 *
 * EnemyEntity.SetEnemyCareer for monsters: uniform in
 * [@min_health, @max_health].
 *
 * Returns: maximum health
 */
gint
lf_formulas_roll_monster_max_health(
	gint      min_health,
	gint      max_health,
	LfRandom *random
);

/**
 * lf_formulas_monster_armor_value:
 * @mobile_armor_value: the mobile's armor value (enemies.yaml)
 *
 * EnemyEntity.SetEnemyCareer: every body part of a monster gets
 * `armor_value * 5`.
 *
 * Returns: the armor value of each body part
 */
gint
lf_formulas_monster_armor_value(gint mobile_armor_value);

/**
 * lf_formulas_enemy_skill_level:
 * @level: the enemy's level
 *
 * EnemyEntity.SetEnemyCareer: every skill of an enemy is
 * `min(level * 5 + 30, 100)`.
 *
 * Returns: the skill value
 */
gint
lf_formulas_enemy_skill_level(gint level);

/**
 * lf_formulas_class_enemy_level:
 * @player_level: the player's level
 * @city_watch: the enemy is the city watch (mobile id 146)
 * @random: the random source
 *
 * EnemyEntity.SetEnemyCareer for class enemies: the player's level;
 * guards are 3 to 6 levels above.
 *
 * Returns: the enemy's level
 */
gint
lf_formulas_class_enemy_level(
	gint      player_level,
	gboolean  city_watch,
	LfRandom *random
);

/**
 * lf_formulas_hit_points_per_level_up:
 * @endurance: permanent Endurance
 * @hit_points_per_level: the career's maximum gain per level
 * @random: the random source
 *
 * FormulaHelper.CalculateHitPointsPerLevelUp: uniform in
 * [@hit_points_per_level / 2, @hit_points_per_level] plus the
 * Endurance modifier, at least 1.  DFU reseeds DFRandom with the frame
 * count for this roll; librefall draws from the gameplay stream so
 * seeded runs stay reproducible.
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
 * lf_formulas_skill_advancement_multiplier:
 * @skill: a skill
 *
 * DaggerfallSkills.GetAdvancementMultiplier, read from
 * data/tables/skills.yaml.
 *
 * Returns: the skill's multiplier, 0 for %LF_SKILL_NONE or a missing row
 */
gint
lf_formulas_skill_advancement_multiplier(LfSkill skill);

/**
 * lf_formulas_skill_uses_for_advancement:
 * @skill_value: the skill's current value
 * @skill_advancement_multiplier: the skill's multiplier
 *   (lf_formulas_skill_advancement_multiplier())
 * @career_advancement_multiplier: the career's multiplier
 * @level: the player's level
 *
 * FormulaHelper.CalculateSkillUsesForAdvancement:
 * `floor(value * skill_mult * career_mult * 1.04^level * 2 / 5) + 1`.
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
 * lf_formulas_reflexes_skill_uses:
 * @uses: the tallied uses
 * @reflexes: the reflexes setting (%LF_FORMULAS_REFLEXES_AVERAGE)
 *
 * PlayerEntity.RaiseSkills: faster reflexes count more uses (very high
 * 1.25x, very low 0.75x), `uses * (0x10000 - ((reflexes - 2) << 13)) >> 16`.
 *
 * Returns: the uses compared with
 *   lf_formulas_skill_uses_for_advancement()
 */
gint
lf_formulas_reflexes_skill_uses(
	gint uses,
	gint reflexes
);

/**
 * lf_formulas_level_up_skill_sum:
 * @entity: an entity with a career
 *
 * PlayerEntity.SetCurrentLevelUpSkillSum: the primary skills, plus the
 * major skills without the lowest of them, plus the highest minor skill.
 *
 * Returns: the sum (0 without a career)
 */
gint
lf_formulas_level_up_skill_sum(LfEntity *entity);

/**
 * lf_formulas_player_level:
 * @starting_level_up_skill_sum: the sum at character creation
 * @current_level_up_skill_sum: the current sum
 *   (lf_formulas_level_up_skill_sum())
 *
 * FormulaHelper.CalculatePlayerLevel:
 * `floor((current - starting + 28) / 15)`.
 *
 * Returns: the level the sums give
 */
gint
lf_formulas_player_level(
	gint starting_level_up_skill_sum,
	gint current_level_up_skill_sum
);

/**
 * lf_formulas_bonus_pool:
 * @random: the random source
 *
 * FormulaHelper.BonusPool: attribute points to distribute on a level up.
 *
 * Returns: 4 .. 6
 */
gint
lf_formulas_bonus_pool(LfRandom *random);

/* --- combat --- */

/**
 * lf_formulas_hand_to_hand_min_damage:
 * @hand_to_hand_skill: the Hand-to-Hand skill
 *
 * FormulaHelper.CalculateHandToHandMinDamage: `skill / 10 + 1`.
 *
 * Returns: minimum unarmed damage
 */
gint
lf_formulas_hand_to_hand_min_damage(gint hand_to_hand_skill);

/**
 * lf_formulas_hand_to_hand_max_damage:
 * @hand_to_hand_skill: the Hand-to-Hand skill
 *
 * FormulaHelper.CalculateHandToHandMaxDamage: `skill / 5 + 1`.
 *
 * Returns: maximum unarmed damage
 */
gint
lf_formulas_hand_to_hand_max_damage(gint hand_to_hand_skill);

/**
 * lf_formulas_weapon_template_min_damage:
 * @template_index: a FALL.EXE item template index (113 .. 130)
 *
 * FormulaHelper.CalculateWeaponMinDamage, from data/tables/weapons.yaml.
 *
 * Returns: minimum damage, 0 for a template that is no weapon
 */
gint
lf_formulas_weapon_template_min_damage(gint template_index);

/**
 * lf_formulas_weapon_template_max_damage:
 * @template_index: a FALL.EXE item template index
 *
 * FormulaHelper.CalculateWeaponMaxDamage, from data/tables/weapons.yaml.
 *
 * Returns: maximum damage, 0 for a template that is no weapon
 */
gint
lf_formulas_weapon_template_max_damage(gint template_index);

/**
 * lf_formulas_weapon_template_skill:
 * @template_index: a FALL.EXE item template index
 *
 * DaggerfallUnityItem.GetWeaponSkillID.
 *
 * Returns: the skill the weapon trains and attacks with,
 *   %LF_SKILL_NONE for a template that is no weapon
 */
LfSkill
lf_formulas_weapon_template_skill(gint template_index);

/**
 * lf_formulas_weapon_template_proficiency:
 * @template_index: a FALL.EXE item template index
 *
 * DaggerfallUnityItem.GetWeaponSkillUsed.
 *
 * Returns: the `1 << LfProficiencyGroup` bit of the weapon, 0 for a
 *   template that is no weapon
 */
guint
lf_formulas_weapon_template_proficiency(gint template_index);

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
 * lf_formulas_weapon_material_modifier:
 * @material: a DFU `WeaponMaterialTypes` value (-1 none)
 *
 * DaggerfallUnityItem.GetWeaponMaterialModifier (iron -1 .. daedric +6),
 * from data/tables/materials.yaml.
 *
 * Returns: the damage modifier, 0 for no or an unknown material
 */
gint
lf_formulas_weapon_material_modifier(gint material);

/**
 * lf_formulas_weapon_to_hit:
 * @material: a DFU `WeaponMaterialTypes` value
 *
 * FormulaHelper.CalculateWeaponToHit: ten times the material modifier.
 *
 * Returns: the to-hit modifier
 */
gint
lf_formulas_weapon_to_hit(gint material);

/**
 * lf_formulas_armor_material_value:
 * @material: a DFU `ArmorMaterialTypes` value
 *
 * DaggerfallUnityItem.GetMaterialArmorValue for body armor (leather 3 ..
 * daedric 21); an equipped piece lowers its body part's armor value by
 * five times this.
 *
 * Returns: the armor points, 0 for an unknown material
 */
gint
lf_formulas_armor_material_value(gint material);

/**
 * lf_formulas_shield_armor_value:
 * @template_index: a shield's template index (109 .. 112)
 *
 * DaggerfallUnityItem.GetShieldArmorValue (material does not matter).
 *
 * Returns: the armor points, 0 for a template that is no shield
 */
gint
lf_formulas_shield_armor_value(gint template_index);

/**
 * lf_formulas_shield_protects:
 * @template_index: a shield's template index
 * @body_part: a body part
 *
 * DaggerfallUnityItem.GetShieldProtectedBodyParts.
 *
 * Returns: %TRUE when the shield covers @body_part
 */
gboolean
lf_formulas_shield_protects(
	gint       template_index,
	LfBodyPart body_part
);

/**
 * lf_formulas_body_part_equip_slot:
 * @body_part: a body part
 *
 * DaggerfallUnityItem.GetEquipSlotForBodyPart: the armor slot covering
 * @body_part.
 *
 * Returns: the slot, %LF_EQUIP_SLOT_NONE for an invalid part
 */
LfEquipSlot
lf_formulas_body_part_equip_slot(LfBodyPart body_part);

/**
 * lf_formulas_condition_damage:
 * @damage: the damage of the hit
 * @random: the random source
 *
 * FormulaHelper.ApplyConditionDamageThroughPhysicalHit: the condition a
 * weapon or the struck armor loses, `(10 * damage + 50) / 100`, or 1 on
 * a 20% roll when that is 0.
 *
 * Returns: condition points to remove
 */
gint
lf_formulas_condition_damage(
	gint      damage,
	LfRandom *random
);

/**
 * lf_formulas_struck_body_part:
 * @random: the random source
 *
 * FormulaHelper.CalculateStruckBodyPart (the classic weighted table:
 * head 2, right arm 3, left arm 3, chest 4, hands 4, legs 3, feet 1 out
 * of 20).
 *
 * Returns: the body part hit
 */
LfBodyPart
lf_formulas_struck_body_part(LfRandom *random);

/**
 * lf_formulas_swing_weapon_state:
 * @direction: the swing's gesture
 *
 * FPSWeapon.OnAttackDirection: the weapon animation a gesture plays
 * (all three upward gestures strike up).
 *
 * Returns: the #LfWeaponState, %LF_WEAPON_STATE_IDLE for
 *   %LF_SWING_DIRECTION_NONE
 */
LfWeaponState
lf_formulas_swing_weapon_state(LfSwingDirection direction);

/**
 * lf_formulas_swing_modifiers:
 * @direction: the swing's gesture
 * @out_to_hit: (out): to-hit modifier
 * @out_damage: (out): damage modifier
 *
 * FormulaHelper.CalculateSwingModifiers (player swings only): strike up
 * +10 to hit / -4 damage, down-right +5/-2, down-left -5/+2, down
 * -10/+4, left and right nothing.
 */
void
lf_formulas_swing_modifiers(
	LfSwingDirection  direction,
	gint             *out_to_hit,
	gint             *out_damage
);

/**
 * lf_formulas_proficiency_modifiers:
 * @attacker: the attacker
 * @weapon_template: the weapon's template index, -1 for hand-to-hand
 * @out_to_hit: (out): to-hit modifier
 * @out_damage: (out): damage modifier
 *
 * FormulaHelper.CalculateProficiencyModifiers: an expert proficiency in
 * the weapon's group (hand-to-hand included, a DFU addition) gives
 * `level` to hit and `level / 3 + 1` damage.
 */
void
lf_formulas_proficiency_modifiers(
	LfEntity *attacker,
	gint      weapon_template,
	gint     *out_to_hit,
	gint     *out_damage
);

/**
 * lf_formulas_melee_weapon_anim_time:
 * @speed: the attacker's Speed
 * @weapon_type: the first-person weapon set
 * @two_handed: a two-handed weapon
 *
 * FormulaHelper.GetMeleeWeaponAnimTime: `3 * (115 - speed) / 980`; the
 * weapon type and hands do not change it in DFU.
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
 * lf_formulas_bow_cooldown_time:
 * @speed: the attacker's Speed
 *
 * FormulaHelper.GetBowCooldownTime: `(10 * (100 - speed) + 800) / 980`.
 *
 * Returns: seconds between arrows
 */
gfloat
lf_formulas_bow_cooldown_time(gint speed);

/**
 * lf_formulas_monster_enemy_group:
 * @mobile_id: a monster career number (0 .. 42)
 *
 * FormulaHelper.GetEnemyEntityEnemyGroup, from data/tables/mobiles.yaml.
 *
 * Returns: the group, %LF_ENEMY_GROUP_NONE for class enemies and
 *   unknown ids
 */
LfEnemyGroup
lf_formulas_monster_enemy_group(gint mobile_id);

/**
 * lf_formulas_enemy_type_bonus:
 * @attacker: the attacker (its career and level)
 * @target: the target
 * @target_mobile: (nullable): the target's mobile definition, %NULL for
 *   the player or a target without one
 *
 * FormulaHelper.GetBonusOrPenaltyByEnemyType: `+level` for a bonus and
 * `-level` for a phobia towards the target's group (humans by
 * affinity, then the monster's group; the player counts as humanoid,
 * vampirism arrives in M5).
 *
 * Returns: the damage modifier
 */
gint
lf_formulas_enemy_type_bonus(
	LfEntity            *attacker,
	LfEntity            *target,
	const LfMobileEnemy *target_mobile
);

/**
 * lf_formulas_armor_to_hit:
 * @target: the target
 * @body_part: the struck body part
 *
 * FormulaHelper.CalculateArmorToHit: the target's armor value of the
 * part (100 bare, lower when armored; spell modifiers arrive in M5).
 *
 * Returns: the to-hit contribution
 */
gint
lf_formulas_armor_to_hit(
	LfEntity   *target,
	LfBodyPart  body_part
);

/**
 * lf_formulas_adrenaline_rush_to_hit:
 * @attacker: the attacker
 * @target: the target
 *
 * FormulaHelper.CalculateAdrenalineRushToHit: +5 for an attacker with
 * Adrenaline Rush below 1/8 of its health, -5 for such a target.
 *
 * Returns: the to-hit contribution
 */
gint
lf_formulas_adrenaline_rush_to_hit(
	LfEntity *attacker,
	LfEntity *target
);

/**
 * lf_formulas_stats_to_hit:
 * @attacker: the attacker
 * @target: the target
 *
 * FormulaHelper.CalculateStatsToHit: Luck and Agility differences / 10.
 *
 * Returns: the to-hit contribution
 */
gint
lf_formulas_stats_to_hit(
	LfEntity *attacker,
	LfEntity *target
);

/**
 * lf_formulas_skills_to_hit:
 * @attacker: the attacker
 * @target: the target
 * @random: the random source (the critical strike roll)
 * @out_critical: (out) (optional): whether the critical strike roll
 *   succeeded
 *
 * FormulaHelper.CalculateSkillsToHit: minus the target's Dodging / 4,
 * plus Critical Strike / 10 when a Critical Strike roll succeeds.
 *
 * Returns: the to-hit contribution
 */
gint
lf_formulas_skills_to_hit(
	LfEntity *attacker,
	LfEntity *target,
	LfRandom *random,
	gboolean *out_critical
);

/**
 * lf_formulas_adjustments_to_hit:
 * @attacker: the attacker
 * @target: the target
 *
 * FormulaHelper.CalculateAdjustmentsToHit: +40 against monsters, -50
 * always (biography modifiers arrive with character creation).
 *
 * Returns: the to-hit contribution
 */
gint
lf_formulas_adjustments_to_hit(
	LfEntity *attacker,
	LfEntity *target
);

/**
 * lf_formulas_calculate_successful_hit:
 * @attacker: the attacker
 * @target: the target
 * @chance_to_hit_mod: the weapon/swing to-hit modifier
 * @body_part: the struck body part
 * @random: the random source
 *
 * FormulaHelper.CalculateSuccessfulHit: @chance_to_hit_mod plus armor,
 * adrenaline rush, stats, skills and adjustments, clamped to 3 .. 97,
 * then a d100 success roll.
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
 * lf_formulas_reflexes_chance:
 * @reflexes: the player's reflexes setting
 *
 * The chance that each of a monster's attacks is attempted
 * (FormulaHelper.CalculateAttackDamage): `50 - 10 * (reflexes - 2)`.
 *
 * Returns: chance in percent
 */
gint
lf_formulas_reflexes_chance(gint reflexes);

/**
 * lf_formulas_calculate_attack_full:
 * @attacker: the attacker
 * @attacker_mobile: (nullable): the attacker's mobile definition
 *   (monster damage ranges), %NULL for the player
 * @target: the target
 * @target_mobile: (nullable): the target's mobile definition (minimum
 *   metal to hit, affinity, group), %NULL for the player
 * @weapon_template: the weapon's template index, -1 for none
 * @weapon_material: the weapon's DFU `WeaponMaterialTypes` value
 * @swing: the player's gesture (%LF_SWING_DIRECTION_NONE for enemies)
 * @enemy_facing_away: the target faces away from the attacker (backstab)
 * @random: the random source
 * @out_result: (out caller-allocates): the outcome
 *
 * FormulaHelper.CalculateAttackDamage on plain values, the body of
 * lf_formulas_calculate_attack().  Monsters (kind
 * %LF_ENTITY_KIND_MONSTER) without a weapon make up to three attacks
 * from @attacker_mobile's damage ranges, each attempted with
 * lf_formulas_reflexes_chance() of the player's reflexes when @target
 * is the player (%LF_FORMULAS_REFLEXES_AVERAGE otherwise); a weapon
 * below the target's minimum metal does no damage.
 */
void
lf_formulas_calculate_attack_full(
	LfEntity            *attacker,
	const LfMobileEnemy *attacker_mobile,
	LfEntity            *target,
	const LfMobileEnemy *target_mobile,
	gint                 weapon_template,
	gint                 weapon_material,
	LfSwingDirection     swing,
	gboolean             enemy_facing_away,
	LfRandom            *random,
	LfAttackResult      *out_result
);

/**
 * lf_formulas_calculate_attack:
 * @attacker: the attacker
 * @target: the target
 * @weapon: (nullable): the weapon, %NULL for hand-to-hand or a
 *   monster's natural attack
 * @swing: the player's gesture (%LF_SWING_DIRECTION_NONE for enemies)
 * @enemy_facing_away: the target faces away from the attacker (backstab)
 * @weapon_anim_time: seconds per weapon frame (Speed-dependent); for an
 *   arrow the seconds the bow was drawn (M11 U11.3); DFU only hands it to
 *   formula overrides, the default rules ignore it (the formula hooks
 *   report it as "anim-time" in milliseconds)
 * @random: the random source
 * @out_result: (out caller-allocates): the outcome
 *
 * FormulaHelper.CalculateAttackDamage with its helpers: to-hit roll,
 * body part, weapon or hand-to-hand or monster damage range, strength
 * and swing modifiers, proficiency modifiers, critical strike,
 * backstab, enemy-type bonus.  The mobile definitions of #LfEnemy
 * attackers and targets come from lf_enemy_get_definition(); see
 * lf_formulas_calculate_attack_full().  Racial modifiers are 0 until
 * races exist (the quick-start Breton has none).  Applies nothing: the
 * caller passes @out_result->damage to lf_entity_damage(), tallies
 * skills (lf_formulas_attack_skill(), Critical Strike) and lowers
 * condition (lf_formulas_condition_damage()).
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
 * lf_formulas_attack_skill:
 * @weapon: (nullable): the weapon used, %NULL for hand-to-hand
 *
 * The skill a successful swing tallies (WeaponManager).
 *
 * Returns: %LF_SKILL_HAND_TO_HAND without a weapon, else the weapon's
 *   skill (%LF_SKILL_NONE for an item that is no weapon)
 */
LfSkill
lf_formulas_attack_skill(LfItem *weapon);

/**
 * lf_formulas_backstab_chance:
 * @backstabbing_skill: the attacker's Backstabbing
 * @enemy_facing_away: the target faces away
 *
 * FormulaHelper.CalculateBackstabChance (the caller tallies
 * Backstabbing when the target faces away).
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
 * FormulaHelper.CalculateBackstabDamage without its roll: the tripled
 * damage of a successful backstab.  lf_formulas_calculate_attack()
 * rolls `lf_random_success_roll(backstab chance)` for skills above 1.
 *
 * Returns: the backstab damage
 */
gint
lf_formulas_backstab_damage(
	gint damage,
	gint backstabbing_skill
);

/**
 * lf_formulas_monster_fatigue_damage:
 * @damage: health damage of the hit
 *
 * FormulaHelper.FatigueDamage (nymphs and lamias): two fatigue points
 * per health point, in fatigue units (times 64).
 *
 * Returns: fatigue to subtract
 */
gint
lf_formulas_monster_fatigue_damage(gint damage);

/**
 * lf_formulas_fall_damage:
 * @fall_distance: fall height in metres
 *
 * The fall damage Daggerfall Unity's PlayerHealth and EnemyMotor apply:
 * `(int)(5 * (distance - 5))` above 5 metres (#LfPlayerMotor computes
 * the same number for player-landed).
 *
 * Returns: damage, 0 below the threshold
 */
gint
lf_formulas_fall_damage(gfloat fall_distance);

/* --- resistances --- */

/**
 * lf_formulas_tolerance_flag:
 * @tolerance: a tolerance
 *
 * FormulaHelper.GetToleranceFlag: DFU `ToleranceFlags` (normal 0,
 * immune 1, resistant 2, low tolerance 4, critical weakness 8).
 *
 * Returns: the flag
 */
guint
lf_formulas_tolerance_flag(LfTolerance tolerance);

/**
 * lf_formulas_saving_throw_chance:
 * @target: the entity resisting
 * @effect_flags: `LF_FORMULAS_EFFECT_FLAG()` bits of the effect
 * @modifier: an extra modifier from the effect
 *
 * The deterministic part of FormulaHelper.SavingThrow: 50, the tolerances
 * of the career for every flag (immune +50, resistant +25, low tolerance
 * -25, critical weakness -50, each counted once), @modifier; then
 * Willpower / 10 and a clamp to 5 .. 95.  Race and biography flags and
 * magical resistances arrive with character creation and spells (M5).
 *
 * Returns: 100 for perfect immunity (the effect never lands), otherwise
 *   the saving throw 5 .. 95
 */
gint
lf_formulas_saving_throw_chance(
	LfEntity *target,
	guint     effect_flags,
	gint      modifier
);

/**
 * lf_formulas_saving_throw:
 * @target: the entity resisting
 * @effect_flags: `LF_FORMULAS_EFFECT_FLAG()` bits of the effect
 * @modifier: an extra modifier from the effect
 * @random: the random source
 *
 * FormulaHelper.SavingThrow: a d100 at or below the saving throw resists;
 * within 20 of it the effect is prorated (`100 - 5 * (throw - roll)`).
 *
 * Returns: the percentage of the effect's damage or duration that
 *   applies, 0 .. 100
 */
gint
lf_formulas_saving_throw(
	LfEntity *target,
	guint     effect_flags,
	gint      modifier,
	LfRandom *random
);

/**
 * lf_formulas_modify_effect_amount:
 * @target: the entity resisting
 * @effect_flags: `LF_FORMULAS_EFFECT_FLAG()` bits of the effect
 * @amount: the effect's magnitude
 * @random: the random source
 *
 * FormulaHelper.ModifyEffectAmount: @amount scaled by
 * lf_formulas_saving_throw(), truncated.
 *
 * Returns: the amount that applies
 */
gint
lf_formulas_modify_effect_amount(
	LfEntity *target,
	guint     effect_flags,
	gint      amount,
	LfRandom *random
);

/* --- items --- */

/**
 * lf_formulas_random_weapon_material:
 * @player_level: the player's level
 * @random: the random source
 *
 * FormulaHelper.RandomMaterial: a 0 .. 255 roll plus `(level - 10)`
 * times 2 (or 4 below level 10), walked through the
 * `random-material-weights` of data/tables/materials.yaml.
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
 * FormulaHelper.RandomArmorMaterial: leather below a d100 of 70, chain
 * below 90, else plate of lf_formulas_random_weapon_material().
 *
 * Returns: a DFU `ArmorMaterialTypes` value
 */
gint
lf_formulas_random_armor_material(
	gint      player_level,
	LfRandom *random
);

/**
 * lf_formulas_is_template_stackable:
 * @group: the item group
 * @template_index: the template index
 * @is_ingredient: the template is an ingredient
 *
 * FormulaHelper.IsItemStackable on plain values: ingredients, potions
 * (glass bottles, template 83), books, gold pieces (276), arrows (131)
 * and oil (252).
 *
 * Returns: %TRUE when equal items merge into one stack
 */
gboolean
lf_formulas_is_template_stackable(
	LfItemGroup group,
	gint        template_index,
	gboolean    is_ingredient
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

/**
 * lf_formulas_set_stackable_bandages:
 * @stackable: whether bandages stack
 *
 * Roleplay and Realism: Items' stackable bandages (the option
 * supply.stackable-bandages): lf_formulas_is_item_stackable() answers
 * %TRUE for the bandage too.  Process wide; the combat feel of a
 * session sets it from the option.  Pieces already carried as separate
 * items merge as they are next added.
 */
void
lf_formulas_set_stackable_bandages(gboolean stackable);

/**
 * lf_formulas_get_stackable_bandages:
 *
 * Returns: whether bandages stack (lf_formulas_set_stackable_bandages())
 */
gboolean
lf_formulas_get_stackable_bandages(void);

G_END_DECLS

#endif /* LF_FORMULAS_H */
