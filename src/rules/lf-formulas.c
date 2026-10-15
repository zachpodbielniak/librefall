/*
 * lf-formulas.c - Daggerfall's gameplay formulas (combat subset)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.2's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_damage_modifier(gint strength)
{
	(void)strength;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_max_encumbrance(gint strength)
{
	(void)strength;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_spell_points(
	gint    intelligence,
	gdouble multiplier
){
	(void)intelligence;
	(void)multiplier;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_magic_resist(gint willpower)
{
	(void)willpower;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_to_hit_modifier(gint agility)
{
	(void)agility;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_hit_points_modifier(gint endurance)
{
	(void)endurance;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_healing_rate_modifier(gint endurance)
{
	(void)endurance;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_roll_max_health(
	gint      level,
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
){
	(void)level;
	(void)endurance;
	(void)hit_points_per_level;
	(void)random;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_roll_enemy_class_max_health(
	gint      level,
	gint      hit_points_per_level,
	LfRandom *random
){
	(void)level;
	(void)hit_points_per_level;
	(void)random;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_hit_points_per_level_up(
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
){
	(void)endurance;
	(void)hit_points_per_level;
	(void)random;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_skill_uses_for_advancement(
	gint    skill_value,
	gint    skill_advancement_multiplier,
	gdouble career_advancement_multiplier,
	gint    level
){
	(void)skill_value;
	(void)skill_advancement_multiplier;
	(void)career_advancement_multiplier;
	(void)level;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_player_level(
	gint starting_level_up_skill_sum,
	gint current_level_up_skill_sum
){
	(void)starting_level_up_skill_sum;
	(void)current_level_up_skill_sum;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_hand_to_hand_min_damage(gint hand_to_hand_skill)
{
	(void)hand_to_hand_skill;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_hand_to_hand_max_damage(gint hand_to_hand_skill)
{
	(void)hand_to_hand_skill;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_weapon_min_damage(LfItem *weapon)
{
	g_return_val_if_fail(LF_IS_ITEM(weapon), 0);
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_weapon_max_damage(LfItem *weapon)
{
	g_return_val_if_fail(LF_IS_ITEM(weapon), 0);
	return 0;
}

/* M3 contract stub: U3.2 implements it */
LfBodyPart
lf_formulas_struck_body_part(LfRandom *random)
{
	g_return_val_if_fail(LF_IS_RANDOM(random), LF_BODY_PART_CHEST);
	return LF_BODY_PART_CHEST;
}

/* M3 contract stub: U3.2 implements it */
void
lf_formulas_swing_modifiers(
	LfSwingDirection  direction,
	gint             *out_to_hit,
	gint             *out_damage
){
	(void)direction;
	(void)out_to_hit;
	(void)out_damage;
}

/* M3 contract stub: U3.2 implements it */
gfloat
lf_formulas_melee_weapon_anim_time(
	gint         speed,
	LfWeaponType weapon_type,
	gboolean     two_handed
){
	(void)speed;
	(void)weapon_type;
	(void)two_handed;
	return 0.0f;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_formulas_calculate_successful_hit(
	LfEntity   *attacker,
	LfEntity   *target,
	gint        chance_to_hit_mod,
	LfBodyPart  body_part,
	LfRandom   *random
){
	g_return_val_if_fail(LF_IS_ENTITY(attacker), FALSE);
	(void)target;
	(void)chance_to_hit_mod;
	(void)body_part;
	(void)random;
	return FALSE;
}

/* M3 contract stub: U3.2 implements it */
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
){
	g_return_if_fail(LF_IS_ENTITY(attacker));
	(void)target;
	(void)weapon;
	(void)swing;
	(void)enemy_facing_away;
	(void)weapon_anim_time;
	(void)random;
	g_return_if_fail(out_result != NULL);

	/* a stub attack always misses */
	out_result->hit = FALSE;
	out_result->damage = 0;
	out_result->body_part = LF_BODY_PART_CHEST;
	out_result->backstab = FALSE;
	out_result->critical = FALSE;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_backstab_chance(
	gint     backstabbing_skill,
	gboolean enemy_facing_away
){
	(void)backstabbing_skill;
	(void)enemy_facing_away;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_backstab_damage(
	gint damage,
	gint backstabbing_skill
){
	(void)damage;
	(void)backstabbing_skill;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_fall_damage(gfloat fall_distance)
{
	(void)fall_distance;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_random_weapon_material(
	gint      player_level,
	LfRandom *random
){
	(void)player_level;
	(void)random;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gint
lf_formulas_random_armor_material(
	gint      player_level,
	LfRandom *random
){
	(void)player_level;
	(void)random;
	return 0;
}

/* M3 contract stub: U3.2 implements it */
gboolean
lf_formulas_is_item_stackable(LfItem *item)
{
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	return FALSE;
}
