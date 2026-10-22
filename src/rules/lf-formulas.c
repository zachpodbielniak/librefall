/*
 * lf-formulas.c - Daggerfall's gameplay formulas (combat subset)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.2 (rules).  Ported from Daggerfall Unity (Copyright (c) 2009-2023
 * Daggerfall Workshop, MIT License):
 *
 * - Game/Formulas/FormulaHelper.cs: the basic formulas, health and
 *   level rolls, skill advancement, combat (CalculateAttackDamage and
 *   its component sub-formulas), saving throws, random materials,
 *   stackability;
 * - Game/Items/DaggerfallUnityItem.cs: weapon skill, material and
 *   shield values, body part slots (numbers in data/tables/);
 * - Game/Entities/DaggerfallEntity.cs, PlayerEntity.cs, EnemyEntity.cs,
 *   DaggerfallSkills.cs: fatigue, level-up skill sum, enemy health,
 *   armor and skill levels;
 * - Game/WeaponManager.cs, Game/FPSWeapon.cs: swing fatigue, gesture
 *   to weapon state;
 * - Game/PlayerHealth.cs, Game/EnemyMotor.cs: fall damage.
 *
 * C# integer division truncates like C's, Mathf.Floor on a float
 * quotient is floor_div() here; float intermediates are kept as gfloat
 * where DFU computes in single precision.  Deviations from DFU are
 * listed in docs/rules/formulas.org.
 */

#include "librefall.h"

#include <math.h>
#include <stdarg.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfEnemyGroup, lf_enemy_group,
	G_DEFINE_ENUM_VALUE(LF_ENEMY_GROUP_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ENEMY_GROUP_UNDEAD, "undead"),
	G_DEFINE_ENUM_VALUE(LF_ENEMY_GROUP_DAEDRA, "daedra"),
	G_DEFINE_ENUM_VALUE(LF_ENEMY_GROUP_HUMANOID, "humanoid"),
	G_DEFINE_ENUM_VALUE(LF_ENEMY_GROUP_ANIMALS, "animals"))

/* DFU template indices the item rules name */
#define TEMPLATE_GLASS_BOTTLE (83)
#define TEMPLATE_ARROW        (131)
#define TEMPLATE_OIL          (252)
#define TEMPLATE_GOLD_PIECES  (276)

/* DFU WeaponMaterialTypes.Silver */
#define MATERIAL_SILVER (2)

/* DFU ArmorMaterialTypes.Chain and the plate base */
#define ARMOR_MATERIAL_CHAIN (0x0100)
#define ARMOR_MATERIAL_PLATE (0x0200)

/* DFU WeaponMaterialTypes: Iron .. Daedric */
#define WEAPON_MATERIAL_COUNT (10)

/* DFU ToleranceFlags */
#define TOLERANCE_FLAG_IMMUNE            (1u)
#define TOLERANCE_FLAG_RESISTANT         (2u)
#define TOLERANCE_FLAG_LOW_TOLERANCE     (4u)
#define TOLERANCE_FLAG_CRITICAL_WEAKNESS (8u)

/* FormulaHelper.classicFrameUpdate: classic frame updates per second */
#define CLASSIC_FRAME_UPDATE (980.0f)

/*
 * M11 (U11.3): the attack being rolled, for the formula reports of
 * formula-to-hit and formula-attack-damage (the rule mods read the
 * weapon, its draw and the struck armour).  The formulas run on the
 * main thread only (lf-formula-hooks.c), so one static is enough; it
 * is set by lf_formulas_calculate_attack() and lf_formulas_calculate_
 * attack_full() and cleared when the roll ends.
 */
typedef struct {
	gint     weapon_template;   /* -1: none (fists, natural attacks) */
	gint     weapon_material;   /* -1: none */
	gint     anim_ms;           /* weapon_anim_time in ms; a bow's draw */
	gboolean two_handed;
	gint     material_to_hit;   /* the material's part of the chance */
} AttackContext;

static AttackContext attack_context = { -1, -1, 0, FALSE, 0 };

/* --- helpers --- */

/* Mathf.Floor((float)a / b) for b > 0, exact on integers */
static gint
floor_div(
	gint a,
	gint b
){
	if (a >= 0)
		return a / b;
	return -((-a + b - 1) / b);
}

/* an integer of the built-in tables at a printf-formatted path */
static gint64
table_int(
	gint64       fallback,
	const gchar *table,
	const gchar *format,
	...
) G_GNUC_PRINTF(3, 4);

static gint64
table_int(
	gint64       fallback,
	const gchar *table,
	const gchar *format,
	...
){
	g_autofree gchar *path = NULL;
	va_list args;
	gint64 value;

	va_start(args, format);
	path = g_strdup_vprintf(format, args);
	va_end(args);
	if (!lf_tables_lookup_int(lf_tables_get_default(), table, path, &value))
		return fallback;
	return value;
}

/* a boolean of the built-in tables at a printf-formatted path */
static gboolean
table_bool(
	const gchar *table,
	const gchar *format,
	...
) G_GNUC_PRINTF(2, 3);

static gboolean
table_bool(
	const gchar *table,
	const gchar *format,
	...
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) node = NULL;
	va_list args;

	va_start(args, format);
	path = g_strdup_vprintf(format, args);
	va_end(args);
	node = lf_tables_lookup(lf_tables_get_default(), table, path);
	return node != NULL && g_variant_is_of_type(node, G_VARIANT_TYPE_BOOLEAN) &&
	       g_variant_get_boolean(node);
}

/* an enum value of the built-in tables given by its nick */
static gboolean
table_enum(
	GType        enum_type,
	gint        *out_value,
	const gchar *table,
	const gchar *format,
	...
) G_GNUC_PRINTF(4, 5);

static gboolean
table_enum(
	GType        enum_type,
	gint        *out_value,
	const gchar *table,
	const gchar *format,
	...
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *nick = NULL;
	va_list args;

	va_start(args, format);
	path = g_strdup_vprintf(format, args);
	va_end(args);
	nick = lf_tables_lookup_string(lf_tables_get_default(), table, path);
	return nick != NULL && lf_enum_from_nick(enum_type, nick, out_value);
}

/* live attribute, 0 for a NULL entity */
static gint
attr(
	LfEntity    *entity,
	LfAttribute  attribute
){
	return lf_entity_get_attribute(entity, attribute);
}

/* the career's attack modifier towards @group as +level / -level / 0 */
static gint
attack_modifier_damage(
	LfEntity         *attacker,
	LfAttackModifier  modifier
){
	if (modifier == LF_ATTACK_MODIFIER_BONUS)
		return lf_entity_get_level(attacker);
	if (modifier == LF_ATTACK_MODIFIER_PHOBIA)
		return -lf_entity_get_level(attacker);
	return 0;
}

/* --- attribute modifiers --- */

gint
lf_formulas_damage_modifier(gint strength)
{
	return floor_div(strength - 50, 5);
}

gint
lf_formulas_max_encumbrance(gint strength)
{
	LfHookEvent *event;
	gint value;

	value = (gint)floorf((gfloat)strength * 1.5f);

	/* U8.7: what a looser (or stricter) encumbrance mod makes of it */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_ENCUMBRANCE);
	if (event != NULL) {
		lf_hook_event_set_int(event, "strength", strength);
		value = lf_formula_hooks_finish_int(event, value);
		value = MAX(0, value);
	}
	return value;
}

/* (float)intelligence * multiplier in single precision, as DFU */
gint
lf_formulas_spell_points(
	gint    intelligence,
	gdouble multiplier
){
	gfloat product;

	product = (gfloat)intelligence * (gfloat)multiplier;
	return (gint)floorf(product);
}

gint
lf_formulas_magic_resist(gint willpower)
{
	return floor_div(willpower, 10);
}

gint
lf_formulas_to_hit_modifier(gint agility)
{
	return floor_div(agility, 10) - 5;
}

gint
lf_formulas_hit_points_modifier(gint endurance)
{
	return floor_div(endurance, 10) - 5;
}

/*
 * DFU notes classic applies negative modifiers as modifier + 1 here
 * and deliberately does not recreate that bug; neither does librefall.
 */
gint
lf_formulas_healing_rate_modifier(gint endurance)
{
	return floor_div(endurance, 10) - 5;
}

gint
lf_formulas_max_fatigue(
	gint strength,
	gint endurance
){
	return (strength + endurance) * LF_FORMULAS_FATIGUE_MULTIPLIER;
}

/* (int)(loss * multiplier) with the float multipliers of PlayerEntity */
gint
lf_formulas_fatigue_loss(
	gint     base_loss,
	gboolean athleticism,
	gboolean improved_athleticism
){
	gfloat multiplier;
	gfloat amount;

	multiplier = 1.0f;
	if (athleticism)
		multiplier = improved_athleticism ? 0.8f : 0.9f;
	amount = (gfloat)base_loss * multiplier;
	return (gint)amount;
}

/* medical + 60 (or + 100 with rapid healing), integer arithmetic as DFU */
gint
lf_formulas_health_recovery_rate(
	gint     medical,
	gint     endurance,
	gint     max_health,
	gboolean rapid_healing
){
	gint rate;

	medical += rapid_healing ? 100 : 60;
	rate = lf_formulas_healing_rate_modifier(endurance) + medical * max_health / 1000;
	return MAX(rate, 1);
}

gint
lf_formulas_fatigue_recovery_rate(gint max_fatigue)
{
	return MAX(max_fatigue / 8, 1);
}

gint
lf_formulas_spell_point_recovery_rate(
	gint     max_magicka,
	gboolean no_regen
){
	if (no_regen)
		return 0;
	return MAX(max_magicka / 8, 1);
}

/* --- health and levels --- */

gint
lf_formulas_roll_max_health(
	gint      level,
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
){
	gint max_health;
	gint i;

	g_return_val_if_fail(LF_IS_RANDOM(random), 25);

	max_health = 25 + hit_points_per_level;
	for (i = 1; i < level; i++)
		max_health += lf_formulas_hit_points_per_level_up(endurance, hit_points_per_level, random);
	return max_health;
}

gint
lf_formulas_roll_enemy_class_max_health(
	gint      level,
	gint      hit_points_per_level,
	LfRandom *random
){
	gint max_health;
	gint i;

	g_return_val_if_fail(LF_IS_RANDOM(random), 10);

	max_health = 10;
	for (i = 0; i < level; i++)
		max_health += lf_random_range(random, 1, hit_points_per_level + 1);
	return max_health;
}

gint
lf_formulas_roll_monster_max_health(
	gint      min_health,
	gint      max_health,
	LfRandom *random
){
	g_return_val_if_fail(LF_IS_RANDOM(random), min_health);

	return lf_random_range(random, min_health, max_health + 1);
}

gint
lf_formulas_monster_armor_value(gint mobile_armor_value)
{
	return mobile_armor_value * 5;
}

gint
lf_formulas_enemy_skill_level(gint level)
{
	return MIN(level * 5 + 30, 100);
}

/* Random.Range(3, 7) levels above the player for the city watch */
gint
lf_formulas_class_enemy_level(
	gint      player_level,
	gboolean  city_watch,
	LfRandom *random
){
	g_return_val_if_fail(LF_IS_RANDOM(random), player_level);

	if (city_watch)
		return player_level + lf_random_range(random, 3, 7);
	return player_level;
}

gint
lf_formulas_hit_points_per_level_up(
	gint      endurance,
	gint      hit_points_per_level,
	LfRandom *random
){
	gint add;

	g_return_val_if_fail(LF_IS_RANDOM(random), 1);

	add = lf_random_range_inclusive(random, hit_points_per_level / 2, hit_points_per_level);
	add += lf_formulas_hit_points_modifier(endurance);
	return MAX(add, 1);
}

gint
lf_formulas_skill_advancement_multiplier(LfSkill skill)
{
	const gchar *nick;

	nick = lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill);
	if (skill == LF_SKILL_NONE || nick == NULL)
		return 0;
	return (gint)table_int(0, "skills", "advancement-multipliers/%s", nick);
}

/*
 * C#: (int * int) * float is single precision, then times the double
 * Math.Pow(1.04, level), * 2 / 5 in double, floored, + 1.
 */
gint
lf_formulas_skill_uses_for_advancement(
	gint    skill_value,
	gint    skill_advancement_multiplier,
	gdouble career_advancement_multiplier,
	gint    level
){
	gfloat product;
	gdouble uses;

	product = (gfloat)(skill_value * skill_advancement_multiplier) *
	          (gfloat)career_advancement_multiplier;
	uses = (gdouble)product * pow(1.04, (gdouble)level) * 2.0 / 5.0;
	return (gint)floor(uses) + 1;
}

gint
lf_formulas_reflexes_skill_uses(
	gint uses,
	gint reflexes
){
	gint64 modifier;

	modifier = (gint64)0x10000 - ((gint64)(reflexes - 2) << 13);
	return (gint)(((gint64)uses * modifier) >> 16);
}

/* primaries + majors - lowest major + highest minor, live values */
gint
lf_formulas_level_up_skill_sum(LfEntity *entity)
{
	LfCareer *career;
	gint sum;
	gint lowest_major;
	gint highest_minor;
	gboolean any;
	guint i;

	g_return_val_if_fail(LF_IS_ENTITY(entity), 0);

	career = lf_entity_get_career(entity);
	if (career == NULL)
		return 0;

	sum = 0;
	for (i = 0; i < G_N_ELEMENTS(career->primary_skills); i++) {
		if (career->primary_skills[i] != LF_SKILL_NONE)
			sum += lf_entity_get_skill(entity, career->primary_skills[i]);
	}

	lowest_major = 0;
	any = FALSE;
	for (i = 0; i < G_N_ELEMENTS(career->major_skills); i++) {
		gint value;

		if (career->major_skills[i] == LF_SKILL_NONE)
			continue;
		value = lf_entity_get_skill(entity, career->major_skills[i]);
		sum += value;
		if (!any || value < lowest_major)
			lowest_major = value;
		any = TRUE;
	}
	sum -= lowest_major;

	highest_minor = 0;
	any = FALSE;
	for (i = 0; i < G_N_ELEMENTS(career->minor_skills); i++) {
		gint value;

		if (career->minor_skills[i] == LF_SKILL_NONE)
			continue;
		value = lf_entity_get_skill(entity, career->minor_skills[i]);
		if (!any || value > highest_minor)
			highest_minor = value;
		any = TRUE;
	}
	return sum + highest_minor;
}

gint
lf_formulas_player_level(
	gint starting_level_up_skill_sum,
	gint current_level_up_skill_sum
){
	return (current_level_up_skill_sum - starting_level_up_skill_sum + 28) / 15;
}

gint
lf_formulas_bonus_pool(LfRandom *random)
{
	g_return_val_if_fail(LF_IS_RANDOM(random), 4);

	return lf_random_range(random, 4, 7);
}

/* --- combat: plain values --- */

gint
lf_formulas_hand_to_hand_min_damage(gint hand_to_hand_skill)
{
	return hand_to_hand_skill / 10 + 1;
}

gint
lf_formulas_hand_to_hand_max_damage(gint hand_to_hand_skill)
{
	return hand_to_hand_skill / 5 + 1;
}

gint
lf_formulas_weapon_template_min_damage(gint template_index)
{
	return (gint)table_int(0, "weapons", "weapons/%d/min-damage", template_index);
}

gint
lf_formulas_weapon_template_max_damage(gint template_index)
{
	return (gint)table_int(0, "weapons", "weapons/%d/max-damage", template_index);
}

LfSkill
lf_formulas_weapon_template_skill(gint template_index)
{
	gint skill;

	if (!table_enum(LF_TYPE_SKILL, &skill, "weapons", "weapons/%d/skill", template_index))
		return LF_SKILL_NONE;
	return (LfSkill)skill;
}

/* the proficiency group of the weapon's skill, as a flag bit */
guint
lf_formulas_weapon_template_proficiency(gint template_index)
{
	switch (lf_formulas_weapon_template_skill(template_index)) {
	case LF_SKILL_SHORT_BLADE:
		return 1u << LF_PROFICIENCY_GROUP_SHORT_BLADES;
	case LF_SKILL_LONG_BLADE:
		return 1u << LF_PROFICIENCY_GROUP_LONG_BLADES;
	case LF_SKILL_AXE:
		return 1u << LF_PROFICIENCY_GROUP_AXES;
	case LF_SKILL_BLUNT_WEAPON:
		return 1u << LF_PROFICIENCY_GROUP_BLUNT_WEAPONS;
	case LF_SKILL_ARCHERY:
		return 1u << LF_PROFICIENCY_GROUP_MISSILE_WEAPONS;
	case LF_SKILL_HAND_TO_HAND:
		return 1u << LF_PROFICIENCY_GROUP_HAND_TO_HAND;
	default:
		return 0;
	}
}

gint
lf_formulas_weapon_min_damage(LfItem *weapon)
{
	g_return_val_if_fail(LF_IS_ITEM(weapon), 0);

	return lf_formulas_weapon_template_min_damage(lf_item_get_template_index(weapon));
}

gint
lf_formulas_weapon_max_damage(LfItem *weapon)
{
	g_return_val_if_fail(LF_IS_ITEM(weapon), 0);

	return lf_formulas_weapon_template_max_damage(lf_item_get_template_index(weapon));
}

gint
lf_formulas_weapon_material_modifier(gint material)
{
	return (gint)table_int(0, "materials", "weapon-materials/%d/modifier", material);
}

gint
lf_formulas_weapon_to_hit(gint material)
{
	return lf_formulas_weapon_material_modifier(material) * 10;
}

gint
lf_formulas_armor_material_value(gint material)
{
	return (gint)table_int(0, "materials", "armor-materials/%d/armor", material);
}

gint
lf_formulas_shield_armor_value(gint template_index)
{
	return (gint)table_int(0, "materials", "shields/%d/armor", template_index);
}

/* walks the shield's `protects` list of body part nicks */
gboolean
lf_formulas_shield_protects(
	gint       template_index,
	LfBodyPart body_part
){
	g_autofree gchar *path = NULL;
	g_autoptr(GVariant) list = NULL;
	gsize i;
	gsize n;

	path = g_strdup_printf("shields/%d/protects", template_index);
	list = lf_tables_lookup(lf_tables_get_default(), "materials", path);
	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return FALSE;
	n = g_variant_n_children(list);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) nick = NULL;
		gint part;

		boxed = g_variant_get_child_value(list, i);
		nick = g_variant_get_variant(boxed);
		if (g_variant_is_of_type(nick, G_VARIANT_TYPE_STRING) &&
		    lf_enum_from_nick(LF_TYPE_BODY_PART, g_variant_get_string(nick, NULL), &part) &&
		    part == (gint)body_part)
			return TRUE;
	}
	return FALSE;
}

LfEquipSlot
lf_formulas_body_part_equip_slot(LfBodyPart body_part)
{
	switch (body_part) {
	case LF_BODY_PART_HEAD:
		return LF_EQUIP_SLOT_HEAD;
	case LF_BODY_PART_RIGHT_ARM:
		return LF_EQUIP_SLOT_RIGHT_ARM;
	case LF_BODY_PART_LEFT_ARM:
		return LF_EQUIP_SLOT_LEFT_ARM;
	case LF_BODY_PART_CHEST:
		return LF_EQUIP_SLOT_CHEST_ARMOR;
	case LF_BODY_PART_HANDS:
		return LF_EQUIP_SLOT_GLOVES;
	case LF_BODY_PART_LEGS:
		return LF_EQUIP_SLOT_LEGS_ARMOR;
	case LF_BODY_PART_FEET:
		return LF_EQUIP_SLOT_FEET;
	default:
		return LF_EQUIP_SLOT_NONE;
	}
}

gint
lf_formulas_condition_damage(
	gint      damage,
	LfRandom *random
){
	gint amount;

	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	amount = (10 * damage + 50) / 100;
	if (amount == 0 && lf_random_success_roll(random, 20))
		amount = 1;
	return amount;
}

LfBodyPart
lf_formulas_struck_body_part(LfRandom *random)
{
	static const LfBodyPart parts[20] = {
		LF_BODY_PART_HEAD, LF_BODY_PART_HEAD,
		LF_BODY_PART_RIGHT_ARM, LF_BODY_PART_RIGHT_ARM, LF_BODY_PART_RIGHT_ARM,
		LF_BODY_PART_LEFT_ARM, LF_BODY_PART_LEFT_ARM, LF_BODY_PART_LEFT_ARM,
		LF_BODY_PART_CHEST, LF_BODY_PART_CHEST, LF_BODY_PART_CHEST, LF_BODY_PART_CHEST,
		LF_BODY_PART_HANDS, LF_BODY_PART_HANDS, LF_BODY_PART_HANDS, LF_BODY_PART_HANDS,
		LF_BODY_PART_LEGS, LF_BODY_PART_LEGS, LF_BODY_PART_LEGS,
		LF_BODY_PART_FEET
	};

	g_return_val_if_fail(LF_IS_RANDOM(random), LF_BODY_PART_CHEST);

	return parts[lf_random_range(random, 0, (gint)G_N_ELEMENTS(parts))];
}

LfWeaponState
lf_formulas_swing_weapon_state(LfSwingDirection direction)
{
	switch (direction) {
	case LF_SWING_DIRECTION_DOWN:
		return LF_WEAPON_STATE_STRIKE_DOWN;
	case LF_SWING_DIRECTION_DOWN_LEFT:
		return LF_WEAPON_STATE_STRIKE_DOWN_LEFT;
	case LF_SWING_DIRECTION_LEFT:
		return LF_WEAPON_STATE_STRIKE_LEFT;
	case LF_SWING_DIRECTION_RIGHT:
		return LF_WEAPON_STATE_STRIKE_RIGHT;
	case LF_SWING_DIRECTION_DOWN_RIGHT:
		return LF_WEAPON_STATE_STRIKE_DOWN_RIGHT;
	case LF_SWING_DIRECTION_UP:
	case LF_SWING_DIRECTION_UP_LEFT:
	case LF_SWING_DIRECTION_UP_RIGHT:
		return LF_WEAPON_STATE_STRIKE_UP;
	case LF_SWING_DIRECTION_NONE:
	default:
		return LF_WEAPON_STATE_IDLE;
	}
}

void
lf_formulas_swing_modifiers(
	LfSwingDirection  direction,
	gint             *out_to_hit,
	gint             *out_damage
){
	gint to_hit;
	gint damage;

	to_hit = 0;
	damage = 0;
	switch (lf_formulas_swing_weapon_state(direction)) {
	case LF_WEAPON_STATE_STRIKE_UP:
		damage = -4;
		to_hit = 10;
		break;
	case LF_WEAPON_STATE_STRIKE_DOWN_RIGHT:
		damage = -2;
		to_hit = 5;
		break;
	case LF_WEAPON_STATE_STRIKE_DOWN_LEFT:
		damage = 2;
		to_hit = -5;
		break;
	case LF_WEAPON_STATE_STRIKE_DOWN:
		damage = 4;
		to_hit = -10;
		break;
	default:
		break;
	}
	if (out_to_hit != NULL)
		*out_to_hit = to_hit;
	if (out_damage != NULL)
		*out_damage = damage;
}

void
lf_formulas_proficiency_modifiers(
	LfEntity *attacker,
	gint      weapon_template,
	gint     *out_to_hit,
	gint     *out_damage
){
	LfCareer *career;
	guint group;
	gint to_hit;
	gint damage;

	to_hit = 0;
	damage = 0;
	g_return_if_fail(LF_IS_ENTITY(attacker));

	career = lf_entity_get_career(attacker);
	if (weapon_template >= 0)
		group = lf_formulas_weapon_template_proficiency(weapon_template);
	else
		group = 1u << LF_PROFICIENCY_GROUP_HAND_TO_HAND;
	if (career != NULL && (career->expert_proficiencies & group) != 0) {
		damage = lf_entity_get_level(attacker) / 3 + 1;
		to_hit = lf_entity_get_level(attacker);
	}
	if (out_to_hit != NULL)
		*out_to_hit = to_hit;
	if (out_damage != NULL)
		*out_damage = damage;
}

gfloat
lf_formulas_melee_weapon_anim_time(
	gint         speed,
	LfWeaponType weapon_type,
	gboolean     two_handed
){
	gfloat frames;

	(void)weapon_type;
	(void)two_handed;
	frames = (gfloat)(3 * (115 - speed));
	return frames / CLASSIC_FRAME_UPDATE;
}

gfloat
lf_formulas_bow_cooldown_time(gint speed)
{
	gfloat frames;

	frames = (gfloat)(10 * (100 - speed) + 800);
	return frames / CLASSIC_FRAME_UPDATE;
}

LfEnemyGroup
lf_formulas_monster_enemy_group(gint mobile_id)
{
	gint group;

	if (!table_enum(LF_TYPE_ENEMY_GROUP, &group, "mobiles", "monsters/%d/group", mobile_id))
		return LF_ENEMY_GROUP_NONE;
	return (LfEnemyGroup)group;
}

/* a pack's own group first, then the classic monsters' table */
LfEnemyGroup
lf_formulas_enemy_group(const LfMobileEnemy *definition)
{
	if (definition == NULL)
		return LF_ENEMY_GROUP_NONE;
	if (definition->has_enemy_group)
		return (LfEnemyGroup)definition->enemy_group;
	if (lf_mobile_enemy_id_is_class(definition->id))
		return LF_ENEMY_GROUP_NONE;
	return lf_formulas_monster_enemy_group(definition->id);
}

/*
 * Humans first (class enemies carry the human affinity), then the
 * monster's group; DFU looks the group up by career index, which for
 * class enemies (index = id - 128) would alias monster rows, so groups
 * are only taken for monster ids below 128.
 */
gint
lf_formulas_enemy_type_bonus(
	LfEntity            *attacker,
	LfEntity            *target,
	const LfMobileEnemy *target_mobile
){
	LfCareer *career;

	g_return_val_if_fail(LF_IS_ENTITY(attacker), 0);
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	career = lf_entity_get_career(attacker);
	if (career == NULL)
		return 0;

	if (lf_entity_get_kind(target) == LF_ENTITY_KIND_PLAYER)
		return attack_modifier_damage(attacker, career->humanoid_attack_modifier);

	if (target_mobile == NULL)
		return 0;
	if (target_mobile->affinity == LF_MOBILE_AFFINITY_HUMAN)
		return attack_modifier_damage(attacker, career->humanoid_attack_modifier);
	/* an enemy pack's Group column names the group of any id */
	if (target_mobile->id >= 128 && !target_mobile->has_enemy_group)
		return 0;
	switch (lf_formulas_enemy_group(target_mobile)) {
	case LF_ENEMY_GROUP_UNDEAD:
		return attack_modifier_damage(attacker, career->undead_attack_modifier);
	case LF_ENEMY_GROUP_DAEDRA:
		return attack_modifier_damage(attacker, career->daedra_attack_modifier);
	case LF_ENEMY_GROUP_ANIMALS:
		return attack_modifier_damage(attacker, career->animals_attack_modifier);
	case LF_ENEMY_GROUP_HUMANOID:
	case LF_ENEMY_GROUP_NONE:
	default:
		return 0;
	}
}

/* --- combat: to-hit components --- */

gint
lf_formulas_armor_to_hit(
	LfEntity   *target,
	LfBodyPart  body_part
){
	LfHookEvent *event;
	gint value;

	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	if ((guint)body_part >= LF_BODY_PART_COUNT)
		return 0;
	value = lf_entity_get_armor_value(target, body_part);

	/* U8.7: the armour value as mods see it */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_ARMOR);
	if (event != NULL) {
		lf_hook_event_set_object(event, "target", G_OBJECT(target));
		lf_hook_event_set_string(event, "body-part", lf_enum_to_nick(LF_TYPE_BODY_PART, (gint)body_part));
		lf_hook_event_set_boolean(event, "player", LF_IS_PLAYER(target));
		/* M11 (U11.3): who is struck */
		lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(target)));
		value = lf_formula_hooks_finish_int(event, value);
	}
	return value;
}

/* below an eighth of the maximum health; improved rush arrives in M5 */
static gboolean
in_adrenaline_rush(LfEntity *entity)
{
	LfCareer *career;

	career = lf_entity_get_career(entity);
	return career != NULL && career->adrenaline_rush &&
	       lf_entity_get_health(entity) < lf_entity_get_max_health(entity) / 8;
}

gint
lf_formulas_adrenaline_rush_to_hit(
	LfEntity *attacker,
	LfEntity *target
){
	gint modifier;

	g_return_val_if_fail(LF_IS_ENTITY(attacker), 0);
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	modifier = 0;
	if (in_adrenaline_rush(attacker))
		modifier += 5;
	if (in_adrenaline_rush(target))
		modifier -= 5;
	return modifier;
}

gint
lf_formulas_stats_to_hit(
	LfEntity *attacker,
	LfEntity *target
){
	g_return_val_if_fail(LF_IS_ENTITY(attacker), 0);
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	return (attr(attacker, LF_ATTRIBUTE_LUCK) - attr(target, LF_ATTRIBUTE_LUCK)) / 10 +
	       (attr(attacker, LF_ATTRIBUTE_AGILITY) - attr(target, LF_ATTRIBUTE_AGILITY)) / 10;
}

/*
 * DFU's comment: classic uses the attacker's Dodging by mistake; DFU
 * (and librefall) use the target's, divided by 4 as measured in classic.
 */
gint
lf_formulas_skills_to_hit(
	LfEntity *attacker,
	LfEntity *target,
	LfRandom *random,
	gboolean *out_critical
){
	gint modifier;
	gint critical;
	gboolean success;

	if (out_critical != NULL)
		*out_critical = FALSE;
	g_return_val_if_fail(LF_IS_ENTITY(attacker), 0);
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);
	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	modifier = -(lf_entity_get_skill(target, LF_SKILL_DODGING) / 4);
	critical = lf_entity_get_skill(attacker, LF_SKILL_CRITICAL_STRIKE);
	success = lf_random_success_roll(random, critical);
	if (success)
		modifier += critical / 10;
	if (out_critical != NULL)
		*out_critical = success;
	return modifier;
}

gint
lf_formulas_adjustments_to_hit(
	LfEntity *attacker,
	LfEntity *target
){
	gint modifier;

	g_return_val_if_fail(LF_IS_ENTITY(attacker), 0);
	g_return_val_if_fail(LF_IS_ENTITY(target), 0);

	modifier = 0;
	if (lf_entity_get_kind(target) == LF_ENTITY_KIND_MONSTER)
		modifier += 40;
	return modifier - 50;
}

/* CalculateSuccessfulHit with the critical strike outcome reported */
static gboolean
successful_hit(
	LfEntity   *attacker,
	LfEntity   *target,
	gint        chance_to_hit_mod,
	LfBodyPart  body_part,
	LfRandom   *random,
	gboolean   *out_critical
){
	LfHookEvent *event;
	gint chance;

	chance = chance_to_hit_mod;
	chance += lf_formulas_armor_to_hit(target, body_part);
	chance += lf_formulas_adrenaline_rush_to_hit(attacker, target);
	chance += lf_formulas_stats_to_hit(attacker, target);
	chance += lf_formulas_skills_to_hit(attacker, target, random, out_critical);
	chance += lf_formulas_adjustments_to_hit(attacker, target);
	chance = CLAMP(chance, 3, 97);

	/* U8.7: mods may change the chance (0 never hits, 100 always) */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_TO_HIT);
	if (event != NULL) {
		lf_hook_event_set_object(event, "attacker", G_OBJECT(attacker));
		lf_hook_event_set_object(event, "target", G_OBJECT(target));
		lf_hook_event_set_string(event, "body-part", lf_enum_to_nick(LF_TYPE_BODY_PART, (gint)body_part));
		lf_hook_event_set_boolean(event, "player", LF_IS_PLAYER(attacker));
		/* M11 (U11.3): the kinds, the weapon, its material's share, a bow's draw */
		lf_hook_event_set_string(event, "attacker-kind",
		                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(attacker)));
		lf_hook_event_set_string(event, "target-kind",
		                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(target)));
		lf_hook_event_set_int(event, "weapon-template", attack_context.weapon_template);
		lf_hook_event_set_int(event, "weapon-material", attack_context.weapon_material);
		lf_hook_event_set_int(event, "material-to-hit", attack_context.material_to_hit);
		lf_hook_event_set_int(event, "anim-time", attack_context.anim_ms);
		lf_hook_event_set_boolean(event, "bow", attack_context.weapon_template >= 0 &&
		                          lf_formulas_weapon_template_skill(attack_context.weapon_template) ==
		                          LF_SKILL_ARCHERY);
		chance = lf_formula_hooks_finish_int(event, chance);
		chance = CLAMP(chance, 0, 100);
	}
	return lf_random_success_roll(random, chance);
}

gboolean
lf_formulas_calculate_successful_hit(
	LfEntity   *attacker,
	LfEntity   *target,
	gint        chance_to_hit_mod,
	LfBodyPart  body_part,
	LfRandom   *random
){
	g_return_val_if_fail(LF_IS_ENTITY(attacker), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	return successful_hit(attacker, target, chance_to_hit_mod, body_part, random, NULL);
}

gint
lf_formulas_reflexes_chance(gint reflexes)
{
	return 50 - 10 * (reflexes - 2);
}

/* --- combat: damage --- */

/* CalculateWeaponAttackDamage */
static gint
weapon_attack_damage(
	LfEntity            *attacker,
	LfEntity            *target,
	const LfMobileEnemy *target_mobile,
	gint                 damage_modifier,
	gint                 weapon_template,
	gint                 weapon_material,
	LfRandom            *random
){
	gint damage;

	damage = lf_random_range(random,
	                         lf_formulas_weapon_template_min_damage(weapon_template),
	                         lf_formulas_weapon_template_max_damage(weapon_template) + 1);
	damage += damage_modifier;

	/*
	 * Skeletal warrior: half damage from edged weapons, double from
	 * silver (mobiles.yaml).  Monsters only, see enemy_type_bonus.
	 */
	if (target_mobile != NULL && lf_entity_get_kind(target) == LF_ENTITY_KIND_MONSTER &&
	    target_mobile->skeletal) {
		/* an enemy pack's Skeletal affinity: the same rule */
		if (!table_bool("weapons", "weapons/%d/blunt", weapon_template))
			damage /= 2;
		if (weapon_material == MATERIAL_SILVER)
			damage *= 2;
	} else if (target_mobile != NULL && lf_entity_get_kind(target) == LF_ENTITY_KIND_MONSTER &&
	           target_mobile->id < 128) {
		if (table_bool("mobiles", "monsters/%d/edged-half", target_mobile->id) &&
		    !table_bool("weapons", "weapons/%d/blunt", weapon_template))
			damage /= 2;
		if (table_bool("mobiles", "monsters/%d/silver-double", target_mobile->id) &&
		    weapon_material == MATERIAL_SILVER)
			damage *= 2;
	}

	damage += lf_formulas_damage_modifier(attr(attacker, LF_ATTRIBUTE_STRENGTH));
	damage += lf_formulas_weapon_material_modifier(weapon_material);
	if (damage < 1)
		damage = 0;
	damage += lf_formulas_enemy_type_bonus(attacker, target, target_mobile);
	return damage;
}

/* CalculateHandToHandAttackDamage: strength counts for the player only */
static gint
hand_to_hand_attack_damage(
	LfEntity            *attacker,
	LfEntity            *target,
	const LfMobileEnemy *target_mobile,
	gint                 damage_modifier,
	gboolean             player,
	LfRandom            *random
){
	gint skill;
	gint damage;

	skill = lf_entity_get_skill(attacker, LF_SKILL_HAND_TO_HAND);
	damage = lf_random_range(random,
	                         lf_formulas_hand_to_hand_min_damage(skill),
	                         lf_formulas_hand_to_hand_max_damage(skill) + 1);
	damage += damage_modifier;
	if (player)
		damage += lf_formulas_damage_modifier(attr(attacker, LF_ATTRIBUTE_STRENGTH));
	damage += lf_formulas_enemy_type_bonus(attacker, target, target_mobile);
	return damage;
}

/* CalculateBackstabDamage with its roll; sets result->backstab */
static gint
roll_backstab(
	gint            damage,
	gint            backstab_chance,
	LfRandom       *random,
	LfAttackResult *result
){
	if (backstab_chance > 1 && lf_random_success_roll(random, backstab_chance)) {
		result->backstab = TRUE;
		return lf_formulas_backstab_damage(damage, backstab_chance);
	}
	return damage;
}

/* the monster's i-th natural attack range from its mobile definition */
static void
monster_attack_range(
	const LfMobileEnemy *mobile,
	gint                 attack,
	gint                *out_min,
	gint                *out_max
){
	switch (attack) {
	case 0:
		*out_min = mobile->min_damage;
		*out_max = mobile->max_damage;
		break;
	case 1:
		*out_min = mobile->min_damage2;
		*out_max = mobile->max_damage2;
		break;
	default:
		*out_min = mobile->min_damage3;
		*out_max = mobile->max_damage3;
		break;
	}
}

/*
 * FormulaHelper.CalculateAttackDamage.  The order of random draws is
 * DFU's (body part, then per branch the hit roll, damage, backstab), so
 * a seed replays the same fight.
 */
/*
 * armor_cover:
 * M11 (U11.3): what covers @part of @target: "none", "leather",
 * "chain", "plate" (with its metal in @out_metal) for an entity with
 * equipment, "hide" for a monster (its natural armour).
 */
static const gchar *
armor_cover(
	LfEntity   *target,
	LfBodyPart  part,
	gint       *out_metal
){
	LfEquipTable *equipment;
	LfItem *piece;
	gint material;

	*out_metal = -1;
	if (lf_entity_get_kind(target) == LF_ENTITY_KIND_MONSTER)
		return "hide";
	equipment = lf_entity_get_equipment(target);
	piece = equipment != NULL ? lf_equip_table_get_item(equipment, lf_formulas_body_part_equip_slot(part)) : NULL;
	if (piece == NULL || lf_item_get_group(piece) != LF_ITEM_GROUP_ARMOR || lf_item_is_shield(piece))
		return "none";
	material = lf_item_get_material(piece);
	if (material >= ARMOR_MATERIAL_PLATE) {
		*out_metal = material - ARMOR_MATERIAL_PLATE;
		return "plate";
	}
	if (material >= ARMOR_MATERIAL_CHAIN)
		return "chain";
	return "leather";
}

/*
 * report_attack:
 * M11 (U11.3): the fields of formula-attack-damage the rule mods read:
 * the weapon's material, skill, hands and a bow's draw, the attacker's
 * strength and its classic damage modifier, the struck part's armour
 * value and what covers it.
 */
static void
report_attack(
	LfHookEvent *event,
	LfEntity    *attacker,
	LfEntity    *target,
	LfBodyPart   part,
	gint         weapon_template,
	gint         weapon_material,
	LfSkill      skill
){
	const gchar *cover;
	gint metal;
	gint strength;

	strength = attr(attacker, LF_ATTRIBUTE_STRENGTH);
	cover = armor_cover(target, part, &metal);
	lf_hook_event_set_int(event, "weapon-material", weapon_template >= 0 ? weapon_material : -1);
	lf_hook_event_set_string(event, "weapon-skill", lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
	lf_hook_event_set_boolean(event, "two-handed", weapon_template >= 0 && attack_context.two_handed);
	lf_hook_event_set_boolean(event, "bow", skill == LF_SKILL_ARCHERY);
	lf_hook_event_set_int(event, "anim-time", attack_context.anim_ms);
	lf_hook_event_set_int(event, "strength", strength);
	lf_hook_event_set_int(event, "damage-modifier", lf_formulas_damage_modifier(strength));
	lf_hook_event_set_boolean(event, "target-player", LF_IS_PLAYER(target));
	lf_hook_event_set_string(event, "attacker-kind",
	                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(attacker)));
	lf_hook_event_set_string(event, "target-kind",
	                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)lf_entity_get_kind(target)));
	lf_hook_event_set_int(event, "armor", lf_entity_get_armor_value(target, part));
	lf_hook_event_set_string(event, "armor-material", cover);
	lf_hook_event_set_int(event, "armor-metal", metal);
}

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
){
	LfEntityKind kind;
	gboolean player;
	gint damage_modifiers;
	gint chance;
	gint backstab_chance;
	gint damage;
	LfSkill skill;
	gboolean critical;
	gint reflexes;
	LfHookEvent *event;

	g_return_if_fail(out_result != NULL);
	memset(out_result, 0, sizeof(*out_result));
	out_result->body_part = LF_BODY_PART_CHEST;
	g_return_if_fail(LF_IS_ENTITY(attacker));
	g_return_if_fail(LF_IS_ENTITY(target));
	g_return_if_fail(LF_IS_RANDOM(random));

	kind = lf_entity_get_kind(attacker);
	player = kind == LF_ENTITY_KIND_PLAYER;
	damage_modifiers = 0;
	backstab_chance = 0;
	damage = 0;
	critical = FALSE;
	/* DFU reads the player's reflexes for every monster attack; a
	 * monster fighting another creature uses the average */
	reflexes = LF_IS_PLAYER(target) ? (gint)lf_player_get_reflexes(LF_PLAYER(target))
	                                : LF_FORMULAS_REFLEXES_AVERAGE;

	/* 1. enemies use their natural attack when it averages more */
	if (!player && weapon_template >= 0 && attacker_mobile != NULL) {
		gint weapon_average;
		gint natural_average;

		weapon_average = (lf_formulas_weapon_template_min_damage(weapon_template) +
		                  lf_formulas_weapon_template_max_damage(weapon_template)) / 2;
		natural_average = (attacker_mobile->min_damage + attacker_mobile->max_damage) / 2;
		if (natural_average > weapon_average)
			weapon_template = -1;
	}

	/* M11 (U11.3): the weapon the reports name (none for a natural attack) */
	attack_context.weapon_template = weapon_template;
	attack_context.weapon_material = weapon_template >= 0 ? weapon_material : -1;

	/* 2. minimum metal; the attack skill */
	if (weapon_template >= 0) {
		gint min_metal;

		min_metal = target_mobile != NULL ? target_mobile->min_metal_to_hit : 0;
		/* M7 (special lane request 6): a vampire, and a lycanthrope in
		 * beast form, are hurt by silver or better only (DFU
		 * VampirismEffect / LycanthropyEffect set MinMetalToHit) */
		if (LF_IS_PLAYER(target) && lf_entity_get_effects(target) != NULL &&
		    (lf_effect_manager_has_vampirism(lf_entity_get_effects(target)) ||
		     lf_curses_is_transformed(lf_entity_get_effects(target))))
			min_metal = MAX(min_metal, MATERIAL_SILVER);
		if (min_metal > MAX(weapon_material, 0)) {
			out_result->ineffective = TRUE;
			attack_context.weapon_template = -1;
			attack_context.weapon_material = -1;
			return;
		}
		skill = lf_formulas_weapon_template_skill(weapon_template);
	} else {
		skill = LF_SKILL_HAND_TO_HAND;
	}
	chance = skill != LF_SKILL_NONE ? lf_entity_get_skill(attacker, skill) : 0;

	/* 3. the player's swing, proficiency and backstab */
	if (player) {
		gint to_hit;
		gint damage_mod;

		lf_formulas_swing_modifiers(swing, &to_hit, &damage_mod);
		damage_modifiers += damage_mod;
		chance += to_hit;
		lf_formulas_proficiency_modifiers(attacker, weapon_template, &to_hit, &damage_mod);
		damage_modifiers += damage_mod;
		chance += to_hit;
		backstab_chance = lf_formulas_backstab_chance(
			lf_entity_get_skill(attacker, LF_SKILL_BACKSTABBING), enemy_facing_away);
		chance += backstab_chance;
	}

	/* 4. body part */
	out_result->body_part = lf_formulas_struck_body_part(random);

	if (skill == LF_SKILL_HAND_TO_HAND) {
		if (player || kind == LF_ENTITY_KIND_CLASS || attacker_mobile == NULL) {
			/* 5a. hand-to-hand (player, class enemies) */
			if (successful_hit(attacker, target, chance, out_result->body_part,
			                   random, &critical)) {
				out_result->hit = TRUE;
				damage = hand_to_hand_attack_damage(attacker, target, target_mobile,
				                                    damage_modifiers, player, random);
				damage = roll_backstab(damage, backstab_chance, random, out_result);
			}
		} else {
			/* 5b. a monster's up to three natural attacks */
			gint attack;

			for (attack = 0; attack < 3; attack++) {
				gint min_damage;
				gint max_damage;
				gint hit_damage;
				gboolean attack_critical;

				monster_attack_range(attacker_mobile, attack, &min_damage, &max_damage);
				hit_damage = 0;
				attack_critical = FALSE;
				if (lf_random_range(random, 0, 100) < lf_formulas_reflexes_chance(reflexes) &&
				    min_damage > 0 &&
				    successful_hit(attacker, target, chance, out_result->body_part,
				                   random, &attack_critical)) {
					out_result->hit = TRUE;
					critical = critical || attack_critical;
					hit_damage = lf_random_range(random, min_damage, max_damage + 1);
					damage += hit_damage;
				}
				if (hit_damage > 0)
					damage += lf_formulas_enemy_type_bonus(attacker, target, target_mobile);
			}
		}
	} else {
		/* 5c. weapons */
		chance += lf_formulas_weapon_to_hit(weapon_material);
		attack_context.material_to_hit = lf_formulas_weapon_to_hit(weapon_material);
		if (successful_hit(attacker, target, chance, out_result->body_part,
		                   random, &critical)) {
			out_result->hit = TRUE;
			damage = weapon_attack_damage(attacker, target, target_mobile, damage_modifiers,
			                              weapon_template, weapon_material, random);
			damage = roll_backstab(damage, backstab_chance, random, out_result);
		}
	}

	/* U8.7: the rolled damage as mods see it, before the damage hook */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_ATTACK_DAMAGE);
	if (event != NULL) {
		lf_hook_event_set_object(event, "attacker", G_OBJECT(attacker));
		lf_hook_event_set_object(event, "target", G_OBJECT(target));
		lf_hook_event_set_boolean(event, "hit", out_result->hit);
		lf_hook_event_set_boolean(event, "critical", critical);
		lf_hook_event_set_boolean(event, "backstab", out_result->backstab);
		lf_hook_event_set_boolean(event, "player", player);
		lf_hook_event_set_int(event, "weapon-template", weapon_template);
		lf_hook_event_set_string(event, "body-part",
		                         lf_enum_to_nick(LF_TYPE_BODY_PART, (gint)out_result->body_part));
		report_attack(event, attacker, target, out_result->body_part, weapon_template, weapon_material,
		              skill);
		damage = lf_formula_hooks_finish_int(event, damage);
	}

	out_result->damage = MAX(0, damage);
	out_result->critical = critical;
	attack_context.material_to_hit = 0;
	attack_context.weapon_template = -1;
	attack_context.weapon_material = -1;
}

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
	const LfMobileEnemy *attacker_mobile;
	const LfMobileEnemy *target_mobile;
	gint weapon_template;
	gint weapon_material;

	g_return_if_fail(out_result != NULL);
	g_return_if_fail(weapon == NULL || LF_IS_ITEM(weapon));

	attacker_mobile = LF_IS_ENEMY(attacker) ? lf_enemy_get_definition(LF_ENEMY(attacker)) : NULL;
	target_mobile = LF_IS_ENEMY(target) ? lf_enemy_get_definition(LF_ENEMY(target)) : NULL;
	weapon_template = weapon != NULL ? lf_item_get_template_index(weapon) : -1;
	weapon_material = weapon != NULL ? lf_item_get_material(weapon) : -1;
	/* M11 (U11.3): what the formula reports tell the rule mods */
	attack_context.anim_ms = isfinite(weapon_anim_time) && weapon_anim_time > 0.0f
	                         ? (gint)(weapon_anim_time * 1000.0f + 0.5f) : 0;
	attack_context.two_handed = weapon != NULL && lf_item_is_two_handed(weapon);
	lf_formulas_calculate_attack_full(attacker, attacker_mobile, target, target_mobile,
	                                  weapon_template, weapon_material, swing,
	                                  enemy_facing_away, random, out_result);
	attack_context.anim_ms = 0;
	attack_context.two_handed = FALSE;
	/* M11: the weapon's own damage affixes and hones (nothing for a
	 * classic weapon) on a hit that did damage */
	if (weapon != NULL && out_result->damage > 0)
		out_result->damage = lf_item_apply_damage_bonus(weapon, out_result->damage);
}

LfSkill
lf_formulas_attack_skill(LfItem *weapon)
{
	g_return_val_if_fail(weapon == NULL || LF_IS_ITEM(weapon), LF_SKILL_HAND_TO_HAND);

	if (weapon == NULL)
		return LF_SKILL_HAND_TO_HAND;
	return lf_formulas_weapon_template_skill(lf_item_get_template_index(weapon));
}

gint
lf_formulas_backstab_chance(
	gint     backstabbing_skill,
	gboolean enemy_facing_away
){
	return enemy_facing_away ? backstabbing_skill : 0;
}

gint
lf_formulas_backstab_damage(
	gint damage,
	gint backstabbing_skill
){
	if (backstabbing_skill > 1)
		return damage * 3;
	return damage;
}

gint
lf_formulas_monster_fatigue_damage(gint damage)
{
	return damage * 2 * LF_FORMULAS_FATIGUE_MULTIPLIER;
}

/* PlayerHealth.ApplyPlayerFallDamage: (int)(5f * (distance - 5f)) */
gint
lf_formulas_fall_damage(gfloat fall_distance)
{
	gfloat damage;

	if (!(fall_distance > 5.0f))
		return 0;
	damage = 5.0f * (fall_distance - 5.0f);
	return (gint)damage;
}

/* --- resistances --- */

guint
lf_formulas_tolerance_flag(LfTolerance tolerance)
{
	switch (tolerance) {
	case LF_TOLERANCE_IMMUNE:
		return TOLERANCE_FLAG_IMMUNE;
	case LF_TOLERANCE_RESISTANT:
		return TOLERANCE_FLAG_RESISTANT;
	case LF_TOLERANCE_LOW_TOLERANCE:
		return TOLERANCE_FLAG_LOW_TOLERANCE;
	case LF_TOLERANCE_CRITICAL_WEAKNESS:
		return TOLERANCE_FLAG_CRITICAL_WEAKNESS;
	case LF_TOLERANCE_NORMAL:
	default:
		return 0;
	}
}

gint
lf_formulas_saving_throw_chance(
	LfEntity *target,
	guint     effect_flags,
	gint      modifier
){
	guint tolerances;
	gint saving_throw;
	gint i;

	g_return_val_if_fail(LF_IS_ENTITY(target), 50);

	/* every tolerance of the effect's kinds, each flag counted once */
	tolerances = 0;
	for (i = 0; i < LF_RESISTANCE_COUNT; i++) {
		if ((effect_flags & LF_FORMULAS_EFFECT_FLAG(i)) != 0)
			tolerances |= lf_formulas_tolerance_flag(
				lf_entity_get_tolerance(target, (LfResistance)i));
	}

	saving_throw = 50;
	if ((tolerances & TOLERANCE_FLAG_IMMUNE) != 0)
		saving_throw += 50;
	if ((tolerances & TOLERANCE_FLAG_CRITICAL_WEAKNESS) != 0)
		saving_throw -= 50;
	if ((tolerances & TOLERANCE_FLAG_LOW_TOLERANCE) != 0)
		saving_throw -= 25;
	if ((tolerances & TOLERANCE_FLAG_RESISTANT) != 0)
		saving_throw += 25;
	saving_throw += modifier;

	/* perfect immunity before Willpower and the clamp */
	if (saving_throw >= 100)
		return 100;
	saving_throw += lf_formulas_magic_resist(attr(target, LF_ATTRIBUTE_WILLPOWER));
	return CLAMP(saving_throw, 5, 95);
}

gint
lf_formulas_saving_throw(
	LfEntity *target,
	guint     effect_flags,
	gint      modifier,
	LfRandom *random
){
	gint saving_throw;
	gint percent;
	gint roll;

	g_return_val_if_fail(LF_IS_ENTITY(target), 100);
	g_return_val_if_fail(LF_IS_RANDOM(random), 100);

	saving_throw = lf_formulas_saving_throw_chance(target, effect_flags, modifier);
	if (saving_throw >= 100)
		return 0;

	percent = 100;
	roll = lf_random_dice100(random);
	if (roll <= saving_throw) {
		/* prorated within 20 of the throw (DF Chronicles) */
		if (saving_throw - 20 <= roll)
			percent = 100 - 5 * (saving_throw - roll);
		else
			percent = 0;
	}
	return CLAMP(percent, 0, 100);
}

gint
lf_formulas_modify_effect_amount(
	LfEntity *target,
	guint     effect_flags,
	gint      amount,
	LfRandom *random
){
	gfloat percent;
	gfloat scaled;

	g_return_val_if_fail(LF_IS_ENTITY(target), amount);
	g_return_val_if_fail(LF_IS_RANDOM(random), amount);

	percent = (gfloat)lf_formulas_saving_throw(target, effect_flags, 0, random) / 100.0f;
	scaled = (gfloat)amount * percent;
	return (gint)scaled;
}

/* --- items --- */

/*
 * classic_weapon_material:
 * FormulaHelper.RandomMaterial without the M11 hook: the armour roll's
 * plate arm uses it too, so a mod sees one report per piece.
 */
static gint
classic_weapon_material(
	gint      player_level,
	LfRandom *random
){
	g_autoptr(GVariant) weights = NULL;
	gint level_modifier;
	gint combined;
	gint material;
	gsize count;

	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	level_modifier = player_level - 10;
	if (level_modifier >= 0)
		level_modifier *= 2;
	else
		level_modifier *= 4;
	/* the draw is taken first: CLAMP() evaluates its argument repeatedly */
	combined = level_modifier + lf_random_range(random, 0, 256);
	combined = CLAMP(combined, 0, 256);

	weights = lf_tables_lookup(lf_tables_get_default(), "materials", "random-material-weights");
	if (weights == NULL || !g_variant_is_of_type(weights, G_VARIANT_TYPE("av")))
		return 0;
	count = g_variant_n_children(weights);

	/* the higher the roll, the further down the list (iron first) */
	material = 0;
	while ((gsize)material < count) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) weight = NULL;
		gint64 value;

		boxed = g_variant_get_child_value(weights, (gsize)material);
		weight = g_variant_get_variant(boxed);
		value = g_variant_is_of_type(weight, G_VARIANT_TYPE_INT64) ?
		        g_variant_get_int64(weight) : 0;
		if (value >= (gint64)combined || (gsize)material + 1 == count)
			break;
		combined -= (gint)value;
		material++;
	}
	return material;
}

/*
 * report_material:
 * M11 (U11.3): the rolled material through formula-loot-material
 * ("kind" weapon or armor, "level" the level it was rolled for); a
 * handler's value outside the kind's range keeps the classic one.
 */
static gint
report_material(
	const gchar *kind,
	gint         player_level,
	gint         material
){
	LfHookEvent *event;
	gint value;
	gboolean armor;

	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_LOOT_MATERIAL);
	if (event == NULL)
		return material;
	armor = g_strcmp0(kind, "armor") == 0;
	lf_hook_event_set_string(event, "kind", kind);
	lf_hook_event_set_int(event, "level", player_level);
	value = lf_formula_hooks_finish_int(event, material);
	if (!armor && value >= 0 && value < WEAPON_MATERIAL_COUNT)
		return value;
	if (armor && (value == 0 || value == ARMOR_MATERIAL_CHAIN ||
	              (value >= ARMOR_MATERIAL_PLATE && value < ARMOR_MATERIAL_PLATE + WEAPON_MATERIAL_COUNT)))
		return value;
	return material;
}

gint
lf_formulas_random_weapon_material(
	gint      player_level,
	LfRandom *random
){
	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	return report_material("weapon", player_level, classic_weapon_material(player_level, random));
}

gint
lf_formulas_random_armor_material(
	gint      player_level,
	LfRandom *random
){
	gint roll;
	gint material;

	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	roll = lf_random_dice100(random);
	material = 0;
	if (roll >= 70) {
		if (roll >= 90)
			material = ARMOR_MATERIAL_PLATE + classic_weapon_material(player_level, random);
		else
			material = ARMOR_MATERIAL_CHAIN;
	}
	return report_material("armor", player_level, material);
}

gboolean
lf_formulas_is_template_stackable(
	LfItemGroup group,
	gint        template_index,
	gboolean    is_ingredient
){
	return is_ingredient ||
	       (group == LF_ITEM_GROUP_USELESS_ITEMS1 && template_index == TEMPLATE_GLASS_BOTTLE) ||
	       group == LF_ITEM_GROUP_BOOKS ||
	       (group == LF_ITEM_GROUP_CURRENCY && template_index == TEMPLATE_GOLD_PIECES) ||
	       (group == LF_ITEM_GROUP_WEAPONS && template_index == TEMPLATE_ARROW) ||
	       (group == LF_ITEM_GROUP_USELESS_ITEMS2 && template_index == TEMPLATE_OIL);
}

gboolean
lf_formulas_is_item_stackable(LfItem *item)
{
	LfItemTemplateTable *templates;
	const LfItemTemplate *item_template;
	gboolean is_ingredient;
	gint template_index;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	template_index = lf_item_get_template_index(item);
	is_ingredient = FALSE;
	templates = lf_item_get_templates(item);
	if (templates != NULL) {
		item_template = lf_item_template_table_get_template(templates, template_index);
		if (item_template != NULL)
			is_ingredient = item_template->is_ingredient;
	}
	/* G9: Roleplay and Realism: Items' stackable bandages, per session:
	 * the flag lives on the session's template table (set from
	 * supply.stackable-bandages); the bandage is useless items 2, group
	 * index 2 */
	if (templates != NULL && lf_item_template_table_get_stackable_bandages(templates) &&
	    lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS2 &&
	    lf_item_get_group_index(item) == 2)
		return TRUE;
	return lf_formulas_is_template_stackable(lf_item_get_group(item), template_index,
	                                         is_ingredient);
}
