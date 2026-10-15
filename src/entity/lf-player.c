/*
 * lf-player.c - the player character
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of Daggerfall Unity's PlayerEntity (MIT) M3 needs: the
 * quick-start character (StartGameBehaviour with the class's skills and
 * SkillsRollout's rolls, FormulaHelper.RollMaxHealth, ItemHelper
 * .AssignStartingGear), skill tallies and advancement (TallySkill,
 * RaiseSkills, SetCurrentLevelUpSkillSum, CheckForLevelUp), god mode
 * and the readied weapon.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/player.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <string.h>

/* most uses a skill tally holds (DFU TallySkill) */
#define LF_PLAYER_MAX_SKILL_USES (20000)

/* health of a level 1 character when the health roll yields nothing */
#define LF_PLAYER_BASE_HEALTH (25)

/* starting gold (DFU ItemHelper.AssignStartingGear) */
#define LF_PLAYER_STARTING_GOLD (100)

/* template indices of the starting gear (DFU ItemEnums: MensClothing,
 * MiscItems, Weapons values are FALL.EXE template indices) */
#define LF_PLAYER_TEMPLATE_SHORT_SHIRT  (165)
#define LF_PLAYER_TEMPLATE_CASUAL_PANTS (151)
#define LF_PLAYER_TEMPLATE_SPELLBOOK    (132)
#define LF_PLAYER_TEMPLATE_TANTO        (114)
#define LF_PLAYER_TEMPLATE_STAFF        (115)
#define LF_PLAYER_TEMPLATE_SHORTSWORD   (116)
#define LF_PLAYER_TEMPLATE_BROADSWORD   (118)
#define LF_PLAYER_TEMPLATE_SABER        (119)
#define LF_PLAYER_TEMPLATE_LONGSWORD    (120)
#define LF_PLAYER_TEMPLATE_MACE         (124)
#define LF_PLAYER_TEMPLATE_WARHAMMER    (126)
#define LF_PLAYER_TEMPLATE_BATTLE_AXE   (127)
#define LF_PLAYER_TEMPLATE_LONG_BOW     (130)
#define LF_PLAYER_TEMPLATE_ARROW        (131)

/* DFU WeaponMaterialTypes */
#define LF_PLAYER_MATERIAL_IRON  (0)
#define LF_PLAYER_MATERIAL_STEEL (1)

/* the archer's extra arrows */
#define LF_PLAYER_ARCHER_ARROWS (24)

/*
 * Class identifiers in classic class order (DFU ClassCareers), used to
 * find the starting weapon of a career by its name; any other name is a
 * custom class.
 */
static const gchar * const class_ids[18] = {
	"Mage", "Spellsword", "Battlemage", "Sorcerer", "Healer", "Nightblade",
	"Bard", "Burglar", "Rogue", "Acrobat", "Thief", "Assassin", "Monk",
	"Archer", "Ranger", "Barbarian", "Warrior", "Knight"
};

/* DFU StartingWeaponTypesByClass / StartingWeaponMaterialsByClass */
static const gint class_weapons[18] = {
	LF_PLAYER_TEMPLATE_SHORTSWORD, LF_PLAYER_TEMPLATE_SABER, LF_PLAYER_TEMPLATE_SABER,
	LF_PLAYER_TEMPLATE_SHORTSWORD, LF_PLAYER_TEMPLATE_MACE, LF_PLAYER_TEMPLATE_SHORTSWORD,
	LF_PLAYER_TEMPLATE_SHORTSWORD, LF_PLAYER_TEMPLATE_TANTO, LF_PLAYER_TEMPLATE_SABER,
	LF_PLAYER_TEMPLATE_SHORTSWORD, LF_PLAYER_TEMPLATE_SHORTSWORD, LF_PLAYER_TEMPLATE_LONGSWORD,
	LF_PLAYER_TEMPLATE_STAFF, LF_PLAYER_TEMPLATE_LONG_BOW, LF_PLAYER_TEMPLATE_BATTLE_AXE,
	LF_PLAYER_TEMPLATE_WARHAMMER, LF_PLAYER_TEMPLATE_BROADSWORD, LF_PLAYER_TEMPLATE_LONGSWORD
};
static const gint class_materials[18] = { 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0 };

#define LF_PLAYER_ARCHER_CLASS (13)

struct _LfPlayer {
	LfEntity  parent_instance;

	gboolean  god_mode;
	gboolean  weapon_ready;
	gint      skill_uses[LF_SKILL_COUNT];
	gint      starting_level_up_sum;
};

G_DEFINE_FINAL_TYPE(LfPlayer, lf_player, LF_TYPE_ENTITY)

/* the player's own save fields (LfEntity::save_state) */
static void
lf_player_save_state(
	LfEntity     *entity,
	GVariantDict *dict
){
	LfPlayer *self;

	self = LF_PLAYER(entity);
	g_variant_dict_insert(dict, "god-mode", "b", self->god_mode);
	g_variant_dict_insert(dict, "weapon-ready", "b", self->weapon_ready);
	g_variant_dict_insert_value(dict, "skill-uses",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->skill_uses,
	                                                      LF_SKILL_COUNT, sizeof(gint32)));
	g_variant_dict_insert(dict, "starting-level-up-sum", "i", self->starting_level_up_sum);
}

/* reads them back, validated before anything changes */
static gboolean
lf_player_restore_state(
	LfEntity      *entity,
	GVariantDict  *dict,
	GError       **error
){
	g_autoptr(GVariant) uses = NULL;
	LfPlayer *self;
	const gint32 *values;
	gboolean god_mode;
	gboolean weapon_ready;
	gint starting;
	gsize count;
	guint i;

	self = LF_PLAYER(entity);
	uses = g_variant_dict_lookup_value(dict, "skill-uses", G_VARIANT_TYPE("ai"));
	values = uses != NULL ?
	         (const gint32 *)g_variant_get_fixed_array(uses, &count, sizeof(gint32)) : NULL;
	if (!g_variant_dict_lookup(dict, "god-mode", "b", &god_mode) ||
	    !g_variant_dict_lookup(dict, "weapon-ready", "b", &weapon_ready) ||
	    !g_variant_dict_lookup(dict, "starting-level-up-sum", "i", &starting) ||
	    values == NULL || count != LF_SKILL_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "player state: \"god-mode\", \"weapon-ready\", \"skill-uses\" or "
		            "\"starting-level-up-sum\" missing or malformed");
		return FALSE;
	}
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if (values[i] < 0 || values[i] > LF_PLAYER_MAX_SKILL_USES) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: skill-uses[%u] out of range", i);
			return FALSE;
		}
	}

	/* god mode follows debug.god-mode (the session), not the save */
	(void)god_mode;
	self->weapon_ready = weapon_ready;
	self->starting_level_up_sum = starting;
	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->skill_uses[i] = (gint)values[i];
	return TRUE;
}

static void
lf_player_class_init(LfPlayerClass *klass)
{
	LF_ENTITY_CLASS(klass)->save_state = lf_player_save_state;
	LF_ENTITY_CLASS(klass)->restore_state = lf_player_restore_state;
}

static void
lf_player_init(LfPlayer *self)
{
	self->god_mode = FALSE;
	self->weapon_ready = FALSE;
}

/*
 * lf_player_new:
 * Kind, name, career, load id, team; the career's attributes and
 * starting skills; level 1 with 25 health.
 */
LfPlayer *
lf_player_new(
	const gchar *name,
	LfCareer    *career
){
	LfPlayer *self;

	self = (LfPlayer *)g_object_new(LF_TYPE_PLAYER, "kind", LF_ENTITY_KIND_PLAYER, NULL);
	lf_entity_set_name(LF_ENTITY(self), name);
	lf_entity_set_career(LF_ENTITY(self), career);
	lf_entity_set_load_id(LF_ENTITY(self), LF_ENTITY_PLAYER_LOAD_ID);
	lf_entity_set_team(LF_ENTITY(self), LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_entity_set_max_health(LF_ENTITY(self), LF_PLAYER_BASE_HEALTH);
	lf_entity_apply_career(LF_ENTITY(self));
	self->starting_level_up_sum = lf_player_get_level_up_skill_sum(self);
	return self;
}

/* class index 0 .. 17 of @career by name, -1 for a custom class */
static gint
class_index_of(LfCareer *career)
{
	guint i;

	if (career == NULL || career->name == NULL)
		return -1;
	for (i = 0; i < G_N_ELEMENTS(class_ids); i++) {
		if (g_ascii_strcasecmp(career->name, class_ids[i]) == 0)
			return (gint)i;
	}
	return -1;
}

/*
 * add_template_item:
 * Adds one item of template @template_index (weapons with @material)
 * and returns it (borrowed from the inventory), or NULL when the table
 * or the item unit cannot make it (logged at debug level: missing
 * FALL.EXE data only costs the starting gear).
 */
static LfItem *
add_template_item(
	LfPlayer            *self,
	LfItemTemplateTable *templates,
	gint                 template_index,
	gint                 material,
	gint                 stack
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	LfItemGroup group;
	gint group_index;

	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	if (group == LF_ITEM_GROUP_NONE) {
		g_debug("player: starting item template %d is unknown", template_index);
		return NULL;
	}
	if (group == LF_ITEM_GROUP_WEAPONS)
		item = lf_item_new_weapon(templates, group_index, material, &error);
	else
		item = lf_item_new(templates, group, group_index, &error);
	if (item == NULL) {
		g_debug("player: no starting item %d: %s", template_index,
		        error != NULL ? error->message : "unknown");
		return NULL;
	}
	if (stack > 1)
		lf_item_set_stack_count(item, stack);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(self)), item);
	return lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(self)), item) ? item : NULL;
}

/*
 * assign_starting_gear:
 * DFU ItemHelper.AssignStartingGear without the gender, race and torch
 * options: a spellbook, a shirt and pants (worn), the class's weapon
 * (the archer also a steel battle axe and arrows; custom classes an iron
 * longsword) and 100 gold.
 */
static void
assign_starting_gear(
	LfPlayer            *self,
	LfItemTemplateTable *templates
){
	LfEquipTable *equipment;
	LfItem *item;
	gint index;

	equipment = lf_entity_get_equipment(LF_ENTITY(self));
	add_template_item(self, templates, LF_PLAYER_TEMPLATE_SPELLBOOK, -1, 1);
	item = add_template_item(self, templates, LF_PLAYER_TEMPLATE_SHORT_SHIRT, -1, 1);
	if (item != NULL)
		lf_equip_table_equip(equipment, item, NULL);
	item = add_template_item(self, templates, LF_PLAYER_TEMPLATE_CASUAL_PANTS, -1, 1);
	if (item != NULL)
		lf_equip_table_equip(equipment, item, NULL);

	index = class_index_of(lf_entity_get_career(LF_ENTITY(self)));
	if (index < 0) {
		add_template_item(self, templates, LF_PLAYER_TEMPLATE_LONGSWORD, LF_PLAYER_MATERIAL_IRON, 1);
		return;
	}
	add_template_item(self, templates, class_weapons[index], class_materials[index], 1);
	if (index == LF_PLAYER_ARCHER_CLASS) {
		add_template_item(self, templates, LF_PLAYER_TEMPLATE_BATTLE_AXE, LF_PLAYER_MATERIAL_STEEL, 1);
		add_template_item(self, templates, LF_PLAYER_TEMPLATE_ARROW, LF_PLAYER_MATERIAL_IRON,
		                  LF_PLAYER_ARCHER_ARROWS);
	}
}

/*
 * lf_player_new_quick:
 * The career's attributes and skills with SkillsRollout's 0..3 roll on
 * every primary, major and minor skill, rolled maximum health, starting
 * gold and gear, and the starting level-up skill sum.
 */
LfPlayer *
lf_player_new_quick(
	const gchar         *name,
	LfCareer            *career,
	LfItemTemplateTable *templates,
	LfRandom            *random
){
	LfPlayer *self;
	LfEntity *entity;
	gint health;
	guint i;

	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	self = lf_player_new(name, career);
	entity = LF_ENTITY(self);

	/* --- skill rolls (primary, major, minor in that order, as DFU) --- */
	if (career != NULL) {
		for (i = 0; i < 3; i++) {
			if (career->primary_skills[i] >= 0 && career->primary_skills[i] < LF_SKILL_COUNT)
				lf_entity_set_skill(entity, career->primary_skills[i],
				                    lf_entity_get_skill(entity, career->primary_skills[i]) +
				                    lf_random_range(random, 0, 4));
		}
		for (i = 0; i < 3; i++) {
			if (career->major_skills[i] >= 0 && career->major_skills[i] < LF_SKILL_COUNT)
				lf_entity_set_skill(entity, career->major_skills[i],
				                    lf_entity_get_skill(entity, career->major_skills[i]) +
				                    lf_random_range(random, 0, 4));
		}
		for (i = 0; i < 6; i++) {
			if (career->minor_skills[i] >= 0 && career->minor_skills[i] < LF_SKILL_COUNT)
				lf_entity_set_skill(entity, career->minor_skills[i],
				                    lf_entity_get_skill(entity, career->minor_skills[i]) +
				                    lf_random_range(random, 0, 4));
		}
	}

	/* --- health: FormulaHelper.RollMaxHealth at level 1 --- */
	health = lf_formulas_roll_max_health(1, lf_entity_get_attribute(entity, LF_ATTRIBUTE_ENDURANCE),
	                                     career != NULL ? career->hit_points_per_level : 0, random);
	if (health < 1)
		health = LF_PLAYER_BASE_HEALTH;
	lf_entity_set_max_health(entity, health);
	lf_entity_set_health(entity, health);

	/* --- gear and gold --- */
	lf_entity_set_gold(entity, LF_PLAYER_STARTING_GOLD);
	if (templates != NULL)
		assign_starting_gear(self, templates);

	self->starting_level_up_sum = lf_player_get_level_up_skill_sum(self);
	return self;
}

gboolean
lf_player_get_god_mode(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);

	return self->god_mode;
}

void
lf_player_set_god_mode(
	LfPlayer *self,
	gboolean  god_mode
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->god_mode = god_mode;
}

gboolean
lf_player_is_weapon_ready(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);

	return self->weapon_ready;
}

void
lf_player_set_weapon_ready(
	LfPlayer *self,
	gboolean  ready
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->weapon_ready = ready;
}

/* DFU DaggerfallSkills.GetAdvancementMultiplier */
static gint
skill_advancement_multiplier(LfSkill skill)
{
	switch (skill) {
	case LF_SKILL_MEDICAL:
		return 12;
	case LF_SKILL_JUMPING:
		return 5;
	case LF_SKILL_ORCISH:
	case LF_SKILL_HARPY:
	case LF_SKILL_GIANTISH:
	case LF_SKILL_DRAGONISH:
	case LF_SKILL_NYMPH:
	case LF_SKILL_DAEDRIC:
	case LF_SKILL_SPRIGGAN:
	case LF_SKILL_CENTAURIAN:
	case LF_SKILL_IMPISH:
		return 15;
	case LF_SKILL_LOCKPICKING:
	case LF_SKILL_PICKPOCKET:
	case LF_SKILL_STEALTH:
	case LF_SKILL_CLIMBING:
	case LF_SKILL_RESTORATION:
	case LF_SKILL_THAUMATURGY:
	case LF_SKILL_SHORT_BLADE:
	case LF_SKILL_LONG_BLADE:
	case LF_SKILL_HAND_TO_HAND:
	case LF_SKILL_AXE:
	case LF_SKILL_BLUNT_WEAPON:
		return 2;
	case LF_SKILL_DODGING:
		return 4;
	case LF_SKILL_RUNNING:
		return 50;
	case LF_SKILL_CRITICAL_STRIKE:
		return 8;
	case LF_SKILL_ETIQUETTE:
	case LF_SKILL_STREETWISE:
	case LF_SKILL_MERCANTILE:
	case LF_SKILL_SWIMMING:
	case LF_SKILL_BACKSTABBING:
	case LF_SKILL_DESTRUCTION:
	case LF_SKILL_ILLUSION:
	case LF_SKILL_ALTERATION:
	case LF_SKILL_MYSTICISM:
	case LF_SKILL_ARCHERY:
		return 1;
	case LF_SKILL_NONE:
	default:
		return 0;
	}
}

/* whether a primary skill already reached 100 (DFU AlreadyMasteredASkill) */
static gboolean
mastered_a_skill(LfPlayer *self)
{
	LfCareer *career;
	guint i;

	career = lf_entity_get_career(LF_ENTITY(self));
	if (career == NULL)
		return FALSE;
	for (i = 0; i < 3; i++) {
		if (career->primary_skills[i] >= 0 && career->primary_skills[i] < LF_SKILL_COUNT &&
		    lf_entity_get_skill(LF_ENTITY(self), career->primary_skills[i]) >= 100)
			return TRUE;
	}
	return FALSE;
}

/*
 * level_up:
 * One level: health grows by CalculateHitPointsPerLevelUp and the
 * level-up hook reports it.
 */
static void
level_up(
	LfPlayer *self,
	LfRandom *random
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEntity *entity;
	LfCareer *career;
	gint previous;
	gint gained;

	entity = LF_ENTITY(self);
	career = lf_entity_get_career(entity);
	previous = lf_entity_get_level(entity);
	gained = MAX(lf_formulas_hit_points_per_level_up(
	                 lf_entity_get_attribute(entity, LF_ATTRIBUTE_ENDURANCE),
	                 career != NULL ? career->hit_points_per_level : 0, random), 0);
	lf_entity_set_level(entity, previous + 1);
	lf_entity_set_max_health(entity, lf_entity_get_max_health(entity) + gained);
	lf_entity_set_health(entity, lf_entity_get_health(entity) + gained);

	event = lf_hook_event_new(LF_HOOK_LEVEL_UP);
	lf_hook_event_set_int(event, "level", previous + 1);
	lf_hook_event_set_int(event, "previous-level", previous);
	lf_hook_event_set_int(event, "health-gained", gained);
	lf_hook_event_set_subject(event, entity);
	lf_entity_emit_hook_private(entity, event);
}

/*
 * lf_player_tally_skill:
 * DFU TallySkill then RaiseSkills and CheckForLevelUp in one step (no
 * six-hour wait between checks, reflexes at the default): a skill whose
 * uses reach the advancement threshold gains a point (a second primary
 * skill cannot pass 95 while one is mastered) and the level follows the
 * level-up skill sum.
 */
gboolean
lf_player_tally_skill(
	LfPlayer *self,
	LfSkill   skill,
	gint      amount,
	LfRandom *random
){
	LfEntity *entity;
	LfCareer *career;
	gint needed;
	gint value;
	gint target;
	gboolean leveled;

	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	entity = LF_ENTITY(self);
	career = lf_entity_get_career(entity);

	/* --- count --- */
	self->skill_uses[skill] = CLAMP(self->skill_uses[skill] + amount, 0, LF_PLAYER_MAX_SKILL_USES);

	/* --- raise the skill --- */
	value = lf_entity_get_skill(entity, skill);
	needed = lf_formulas_skill_uses_for_advancement(value, skill_advancement_multiplier(skill),
	                                                career != NULL ? career->advancement_multiplier : 1.0,
	                                                lf_entity_get_level(entity));
	if (needed > 0 && self->skill_uses[skill] >= needed) {
		self->skill_uses[skill] = 0;
		if (value < 100 && (value < 95 || !mastered_a_skill(self)))
			lf_entity_set_skill(entity, skill, value + 1);
	}

	/* --- the level --- */
	leveled = FALSE;
	target = lf_formulas_player_level(self->starting_level_up_sum,
	                                  lf_player_get_level_up_skill_sum(self));
	while (target > lf_entity_get_level(entity)) {
		level_up(self, random);
		leveled = TRUE;
	}
	return leveled;
}

gint
lf_player_get_skill_uses(
	LfPlayer *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0);

	return self->skill_uses[skill];
}

/*
 * lf_player_get_level_up_skill_sum:
 * DFU SetCurrentLevelUpSkillSum: every primary skill, the major skills
 * without the lowest one, and the highest minor skill.  Without a
 * career the sum is 0.
 */
gint
lf_player_get_level_up_skill_sum(LfPlayer *self)
{
	LfEntity *entity;
	LfCareer *career;
	gint sum;
	gint lowest_major;
	gint highest_minor;
	gboolean any;
	guint i;

	g_return_val_if_fail(LF_IS_PLAYER(self), 0);

	entity = LF_ENTITY(self);
	career = lf_entity_get_career(entity);
	if (career == NULL)
		return 0;

	sum = 0;
	for (i = 0; i < 3; i++) {
		if (career->primary_skills[i] >= 0 && career->primary_skills[i] < LF_SKILL_COUNT)
			sum += lf_entity_get_skill(entity, career->primary_skills[i]);
	}

	lowest_major = 0;
	any = FALSE;
	for (i = 0; i < 3; i++) {
		gint value;

		if (career->major_skills[i] < 0 || career->major_skills[i] >= LF_SKILL_COUNT)
			continue;
		value = lf_entity_get_skill(entity, career->major_skills[i]);
		sum += value;
		if (!any || value < lowest_major)
			lowest_major = value;
		any = TRUE;
	}
	sum -= lowest_major;

	highest_minor = 0;
	for (i = 0; i < 6; i++) {
		if (career->minor_skills[i] >= 0 && career->minor_skills[i] < LF_SKILL_COUNT)
			highest_minor = MAX(highest_minor, lf_entity_get_skill(entity, career->minor_skills[i]));
	}
	return sum + highest_minor;
}

/* carried weight: the inventory plus gold at 400 pieces per kilogram */
gdouble
lf_player_get_encumbrance(LfPlayer *self)
{
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_PLAYER(self), 0.0);

	entity = LF_ENTITY(self);
	return lf_item_collection_get_weight(lf_entity_get_items(entity)) +
	       (gdouble)lf_entity_get_gold(entity) / 400.0;
}
