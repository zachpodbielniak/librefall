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
 * RaiseSkills with the reflexes' scaling, SetCurrentLevelUpSkillSum,
 * CheckForLevelUp), god mode and the readied weapon.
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

/*
 * Class identifiers in classic class order (DFU ClassCareers), used to
 * give the item builder the class number of a career by its name; any
 * other name is a custom class.
 */
static const gchar * const class_ids[18] = {
	"Mage", "Spellsword", "Battlemage", "Sorcerer", "Healer", "Nightblade",
	"Bard", "Burglar", "Rogue", "Acrobat", "Thief", "Assassin", "Monk",
	"Archer", "Ranger", "Barbarian", "Warrior", "Knight"
};

struct _LfPlayer {
	LfEntity  parent_instance;

	gboolean  god_mode;
	gboolean  weapon_ready;
	gint      skill_uses[LF_SKILL_COUNT];
	gint      starting_level_up_sum;

	/* M4 contract: the character creation record */
	LfRace     race;
	gint       face_index;
	LfReflexes reflexes;
	gint       reputation[LF_SOCIAL_GROUP_COUNT];
	gint       biography[LF_BIOGRAPHY_MODIFIER_COUNT];

	/* M11 (U11.4): the softcap and the leveling mode (applied by
	 * LfProgression, not saved here); the softcap's banked progress
	 * towards the next point past 100, the skill points gained since
	 * creation and per governing attribute since the last level (saved,
	 * player layout 3) */
	gboolean        softcap;
	LfLevelingMode  leveling;
	gdouble         skill_progress[LF_SKILL_COUNT];
	gint            skill_gains;
	gint            attribute_gains[LF_ATTRIBUTE_COUNT];
	/* M11 (U11.5): wallet.gold-per-kilogram */
	gint       gold_per_kilogram;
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

	/* M4: the character creation record */
	g_variant_dict_insert(dict, "race", "s", lf_enum_to_nick(LF_TYPE_RACE, (gint)self->race));
	g_variant_dict_insert(dict, "face-index", "i", self->face_index);
	g_variant_dict_insert(dict, "reflexes", "s",
	                      lf_enum_to_nick(LF_TYPE_REFLEXES, (gint)self->reflexes));
	g_variant_dict_insert_value(dict, "reputation",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->reputation,
	                                                      LF_SOCIAL_GROUP_COUNT, sizeof(gint32)));
	g_variant_dict_insert_value(dict, "biography-modifiers",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->biography,
	                                                      LF_BIOGRAPHY_MODIFIER_COUNT,
	                                                      sizeof(gint32)));

	/* M11 (U11.4, player layout 3): the softcap's bank and the gains */
	g_variant_dict_insert_value(dict, "skill-progress",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, self->skill_progress,
	                                                      LF_SKILL_COUNT, sizeof(gdouble)));
	g_variant_dict_insert(dict, "skill-gains", "i", self->skill_gains);
	g_variant_dict_insert_value(dict, "attribute-gains",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, self->attribute_gains,
	                                                      LF_ATTRIBUTE_COUNT, sizeof(gint32)));
}

/*
 * restore_m11:
 * The fields of player layout 3.  Older layouts reach the load through
 * the player step 2 -> 3 (zeros); a state without them (a hand-made one)
 * keeps zeros too.  Present but malformed ones fail the load.  Parses
 * into @out_* only.
 */
static gboolean
restore_m11(
	GVariantDict  *dict,
	gdouble       *out_progress,
	gint          *out_gains,
	gint          *out_attribute_gains,
	GError       **error
){
	g_autoptr(GVariant) progress = NULL;
	g_autoptr(GVariant) attribute_gains = NULL;
	gsize count;
	guint i;

	progress = g_variant_dict_lookup_value(dict, "skill-progress", NULL);
	if (progress != NULL) {
		const gdouble *values;

		values = g_variant_is_of_type(progress, G_VARIANT_TYPE("ad"))
		         ? (const gdouble *)g_variant_get_fixed_array(progress, &count, sizeof(gdouble))
		         : NULL;
		if (values == NULL || count != LF_SKILL_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: \"skill-progress\" needs %d numbers", LF_SKILL_COUNT);
			return FALSE;
		}
		for (i = 0; i < LF_SKILL_COUNT; i++) {
			if (!(values[i] >= 0.0 && values[i] < 1.0)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "player state: skill-progress[%u] %g out of 0 .. 1", i, values[i]);
				return FALSE;
			}
			out_progress[i] = values[i];
		}
	}
	if (g_variant_dict_contains(dict, "skill-gains") &&
	    (!g_variant_dict_lookup(dict, "skill-gains", "i", out_gains) || *out_gains < 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "player state: \"skill-gains\" is not a count");
		return FALSE;
	}
	attribute_gains = g_variant_dict_lookup_value(dict, "attribute-gains", NULL);
	if (attribute_gains != NULL) {
		const gint32 *values;

		values = g_variant_is_of_type(attribute_gains, G_VARIANT_TYPE("ai"))
		         ? (const gint32 *)g_variant_get_fixed_array(attribute_gains, &count,
		                                                     sizeof(gint32))
		         : NULL;
		if (values == NULL || count != LF_ATTRIBUTE_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: \"attribute-gains\" needs %d counts", LF_ATTRIBUTE_COUNT);
			return FALSE;
		}
		for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
			if (values[i] < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "player state: attribute-gains[%u] is negative", i);
				return FALSE;
			}
			out_attribute_gains[i] = (gint)values[i];
		}
	}
	return TRUE;
}

/*
 * restore_m4:
 * The M4 fields are optional (saves written before M4 lack them and keep
 * the defaults); present but malformed ones fail the load.  Parses into
 * @out_* only; the caller applies them once everything validated.
 */
static gboolean
restore_m4(
	GVariantDict  *dict,
	LfRace        *out_race,
	gint          *out_face,
	LfReflexes    *out_reflexes,
	gint          *out_reputation,
	gint          *out_biography,
	GError       **error
){
	g_autoptr(GVariant) reputation = NULL;
	g_autoptr(GVariant) biography = NULL;
	const gchar *nick;
	const gint32 *values;
	gsize count;
	gint value;
	guint i;

	if (g_variant_dict_lookup(dict, "race", "&s", &nick)) {
		if (!lf_enum_from_nick(LF_TYPE_RACE, nick, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "player state: unknown race '%s'",
			            nick);
			return FALSE;
		}
		*out_race = (LfRace)value;
	}
	if (g_variant_dict_lookup(dict, "face-index", "i", &value))
		*out_face = value;
	if (g_variant_dict_lookup(dict, "reflexes", "&s", &nick)) {
		if (!lf_enum_from_nick(LF_TYPE_REFLEXES, nick, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: unknown reflexes '%s'", nick);
			return FALSE;
		}
		*out_reflexes = (LfReflexes)value;
	}
	reputation = g_variant_dict_lookup_value(dict, "reputation", G_VARIANT_TYPE("ai"));
	if (reputation != NULL) {
		values = (const gint32 *)g_variant_get_fixed_array(reputation, &count, sizeof(gint32));
		if (count != LF_SOCIAL_GROUP_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: \"reputation\" needs %d values", LF_SOCIAL_GROUP_COUNT);
			return FALSE;
		}
		for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++)
			out_reputation[i] = (gint)values[i];
	}
	biography = g_variant_dict_lookup_value(dict, "biography-modifiers", G_VARIANT_TYPE("ai"));
	if (biography != NULL) {
		values = (const gint32 *)g_variant_get_fixed_array(biography, &count, sizeof(gint32));
		if (count != LF_BIOGRAPHY_MODIFIER_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "player state: \"biography-modifiers\" needs %d values",
			            LF_BIOGRAPHY_MODIFIER_COUNT);
			return FALSE;
		}
		for (i = 0; i < LF_BIOGRAPHY_MODIFIER_COUNT; i++)
			out_biography[i] = (gint)values[i];
	}
	return TRUE;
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
	LfRace race;
	gint face;
	LfReflexes reflexes;
	gint reputation[LF_SOCIAL_GROUP_COUNT];
	gint biography[LF_BIOGRAPHY_MODIFIER_COUNT];
	gdouble progress[LF_SKILL_COUNT];
	gint gains;
	gint attribute_gains[LF_ATTRIBUTE_COUNT];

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

	race = self->race;
	face = self->face_index;
	reflexes = self->reflexes;
	memcpy(reputation, self->reputation, sizeof(reputation));
	memcpy(biography, self->biography, sizeof(biography));
	if (!restore_m4(dict, &race, &face, &reflexes, reputation, biography, error))
		return FALSE;
	memset(progress, 0, sizeof(progress));
	gains = 0;
	memset(attribute_gains, 0, sizeof(attribute_gains));
	if (!restore_m11(dict, progress, &gains, attribute_gains, error))
		return FALSE;

	/* god mode follows debug.god-mode (the session), not the save */
	(void)god_mode;
	self->race = race;
	self->face_index = face;
	self->reflexes = reflexes;
	memcpy(self->reputation, reputation, sizeof(reputation));
	memcpy(self->biography, biography, sizeof(biography));
	self->weapon_ready = weapon_ready;
	self->starting_level_up_sum = starting;
	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->skill_uses[i] = (gint)values[i];
	memcpy(self->skill_progress, progress, sizeof(progress));
	self->skill_gains = gains;
	memcpy(self->attribute_gains, attribute_gains, sizeof(attribute_gains));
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
	self->race = LF_RACE_NONE;
	self->face_index = 0;
	self->reflexes = LF_REFLEXES_AVERAGE;
	self->softcap = FALSE;
	self->leveling = LF_LEVELING_MODE_CLASSIC;
	self->skill_gains = 0;
	self->gold_per_kilogram = 400;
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

	/*
	 * --- gear and gold ---
	 * DFU ItemHelper.AssignStartingGear through the item builder (it adds
	 * the 100 gold); the quick start hands the player the weapon ready
	 * to swing.  Without FALL.EXE templates only the gold is given.
	 */
	if (templates != NULL) {
		g_autoptr(GError) gear_error = NULL;

		if (!lf_item_builder_assign_starting_gear(templates, entity, class_index_of(career), TRUE,
		                                          random, &gear_error)) {
			g_debug("player: no starting gear: %s", gear_error->message);
			lf_entity_set_gold(entity, LF_PLAYER_STARTING_GOLD);
		}
	} else {
		lf_entity_set_gold(entity, LF_PLAYER_STARTING_GOLD);
	}

	/* M4: DFU's quick start (StartGameBehaviour) is a Breton */
	self->race = LF_RACE_BRETON;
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
 * DFU TallySkill: the uses are counted, nothing rises yet.
 */
void
lf_player_tally_skill(
	LfPlayer *self,
	LfSkill   skill,
	gint      amount
){
	LfHookEvent *event;

	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(skill >= 0 && skill < LF_SKILL_COUNT);

	/* U8.7: faster or slower skill gains are a mod's business */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_SKILL_GAIN);
	if (event != NULL) {
		lf_hook_event_set_string(event, "skill", lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
		lf_hook_event_set_int(event, "uses", self->skill_uses[skill]);
		amount = lf_formula_hooks_finish_int(event, amount);
	}
	self->skill_uses[skill] = CLAMP(self->skill_uses[skill] + amount, 0, LF_PLAYER_MAX_SKILL_USES);
}

/*
 * raise_point:
 * One point of @skill (from @value): the permanent value, the gains the
 * remastered leveling counts, and U8.5's skill-raised hook.
 */
static void
raise_point(
	LfPlayer *self,
	LfSkill   skill,
	gint      value
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEntity *entity;

	entity = LF_ENTITY(self);
	lf_entity_set_skill(entity, skill, value + 1);
	self->skill_gains++;
	self->attribute_gains[lf_skill_get_governing_attribute(skill)]++;

	/* U8.5: the skills tracker's recent gains and achievements */
	event = lf_hook_event_new(LF_HOOK_SKILL_RAISED);
	lf_hook_event_set_string(event, "skill", lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
	lf_hook_event_set_int(event, "value", value + 1);
	lf_hook_event_set_int(event, "previous", value);
	lf_hook_event_set_subject(event, entity);
	lf_entity_emit_hook_private(entity, event);
}

/* the classic uses a raise from @value needs (DFU's threshold) */
static gint
classic_needed(
	LfPlayer *self,
	LfSkill   skill,
	gint      value
){
	LfEntity *entity;
	LfCareer *career;

	entity = LF_ENTITY(self);
	career = lf_entity_get_career(entity);
	return lf_formulas_skill_uses_for_advancement(value, skill_advancement_multiplier(skill),
		career != NULL ? career->advancement_multiplier : 1.0, lf_entity_get_level(entity));
}

/* whether @skill climbs past 100 now (the softcap, a career skill) */
static gboolean
passes_cap(
	LfPlayer *self,
	LfSkill   skill
){
	return self->softcap && lf_skill_softcap_can_pass(lf_entity_get_career(LF_ENTITY(self)), skill);
}

/*
 * bank_past_cap:
 * M11 (U11.4), DFO's move-bank: past 100 the scaled uses of every check
 * are spent as progress against the point's cost (the classic threshold
 * times the ladder's multiplier), which may exceed the tally's 20000
 * clamp.  Whole points are raised; what is left is re-priced at the next
 * point's cost and kept.
 */
static void
bank_past_cap(
	LfPlayer *self,
	LfSkill   skill,
	gint      value,
	gint      uses
){
	gdouble cost;

	self->skill_uses[skill] = 0;
	cost = (gdouble)classic_needed(self, skill, value) *
	       (gdouble)lf_skill_softcap_cost_multiplier(value);
	if (cost <= 0.0) {
		self->skill_progress[skill] = 0.0;
		return;
	}
	self->skill_progress[skill] += (gdouble)uses / cost;
	while (self->skill_progress[skill] >= 1.0 && value < LF_SKILL_HARD_CAP) {
		gdouble next;

		self->skill_progress[skill] -= 1.0;
		raise_point(self, skill, value);
		value++;
		next = (gdouble)classic_needed(self, skill, value) *
		       (gdouble)lf_skill_softcap_cost_multiplier(value);
		if (next <= 0.0)
			break;
		self->skill_progress[skill] *= cost / next;
		cost = next;
	}
	if (value >= LF_SKILL_HARD_CAP || !(self->skill_progress[skill] >= 0.0) ||
	    self->skill_progress[skill] >= 1.0)
		self->skill_progress[skill] = 0.0;
}

/*
 * lf_player_raise_skills:
 * DFU RaiseSkills (without its six-hour gate, which LfProgression
 * keeps) and CheckForLevelUp: for every skill the tallied uses are
 * scaled by the reflexes (faster reflexes count less), a skill whose
 * scaled uses reach the advancement threshold gains a point and its
 * tally restarts (a second primary skill cannot pass 95 while one is
 * mastered), then the level follows the level-up skill sum.  M11: the
 * softcap's climb past 100 and the remastered level.
 */
gboolean
lf_player_raise_skills(
	LfPlayer *self,
	LfRandom *random
){
	LfEntity *entity;
	gboolean leveled;
	gint target;
	gint i;

	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	entity = LF_ENTITY(self);

	/* --- the skills --- */
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		gint value;
		gint needed;
		gint uses;

		/* DFU RaiseSkills reads the permanent value */
		value = lf_entity_get_base_skill(entity, (LfSkill)i);
		needed = classic_needed(self, (LfSkill)i, value);
		uses = lf_formulas_reflexes_skill_uses(self->skill_uses[i], (gint)self->reflexes);
		if (value >= LF_SKILL_SOFT_CAP && passes_cap(self, (LfSkill)i)) {
			if (needed > 0 && uses > 0 && value < LF_SKILL_HARD_CAP)
				bank_past_cap(self, (LfSkill)i, value, uses);
			continue;
		}
		if (needed <= 0 || uses < needed)
			continue;
		self->skill_uses[i] = 0;
		/* the 95 lock is lifted with the softcap (DFO's Master Skills) */
		if (value < LF_SKILL_SOFT_CAP && (value < 95 || self->softcap || !mastered_a_skill(self)))
			raise_point(self, (LfSkill)i, value);
	}

	/* --- the level --- */
	leveled = FALSE;
	if (self->leveling == LF_LEVELING_MODE_REMASTERED)
		target = lf_remastered_level_for_gains(self->skill_gains);
	else
		target = lf_formulas_player_level(self->starting_level_up_sum,
		                                  lf_player_get_level_up_skill_sum(self));
	while (target > lf_entity_get_level(entity)) {
		level_up(self, random);
		leveled = TRUE;
	}
	return leveled;
}

/*
 * lf_player_get_skill_uses_needed:
 * The same threshold lf_player_raise_skills() compares with; past 100
 * with the softcap, the point's cost on the ladder.
 */
gint
lf_player_get_skill_uses_needed(
	LfPlayer *self,
	LfSkill   skill
){
	gint value;
	gint needed;

	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0);

	value = lf_entity_get_base_skill(LF_ENTITY(self), skill);
	needed = classic_needed(self, skill, value);
	if (value >= LF_SKILL_SOFT_CAP && passes_cap(self, skill))
		needed = (gint)MIN((gint64)needed * lf_skill_softcap_cost_multiplier(value),
		                   (gint64)G_MAXINT);
	return needed;
}

/* the tally as lf_player_raise_skills() counts it (the reflexes' scale) */
gint
lf_player_get_scaled_skill_uses(
	LfPlayer *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0);

	return lf_formulas_reflexes_skill_uses(self->skill_uses[skill], (gint)self->reflexes);
}

/* whether the next skill check may still raise @skill (100, the 95 cap, the softcap) */
gboolean
lf_player_can_raise_skill(
	LfPlayer *self,
	LfSkill   skill
){
	gint value;

	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, FALSE);

	value = lf_entity_get_base_skill(LF_ENTITY(self), skill);
	if (value >= LF_SKILL_SOFT_CAP)
		return passes_cap(self, skill) && value < LF_SKILL_HARD_CAP;
	return value < 95 || self->softcap || !mastered_a_skill(self);
}

void
lf_player_set_softcap(
	LfPlayer *self,
	gboolean  softcap
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->softcap = softcap;
}

gboolean
lf_player_get_softcap(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), FALSE);

	return self->softcap;
}

void
lf_player_set_leveling(
	LfPlayer       *self,
	LfLevelingMode  mode
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(mode == LF_LEVELING_MODE_CLASSIC || mode == LF_LEVELING_MODE_REMASTERED);

	self->leveling = mode;
}

LfLevelingMode
lf_player_get_leveling(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), LF_LEVELING_MODE_CLASSIC);

	return self->leveling;
}

gdouble
lf_player_get_skill_progress(
	LfPlayer *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0.0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0.0);

	return self->skill_progress[skill];
}

gint
lf_player_get_skill_gains(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);

	return self->skill_gains;
}

gint
lf_player_get_attribute_gains(
	LfPlayer    *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	return self->attribute_gains[attribute];
}

void
lf_player_take_attribute_gains(
	LfPlayer *self,
	gint     *out_gains
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(out_gains != NULL);

	memcpy(out_gains, self->attribute_gains, sizeof(self->attribute_gains));
	memset(self->attribute_gains, 0, sizeof(self->attribute_gains));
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

/* carried weight: the inventory plus gold at 400 pieces per kilogram
 * (M11: wallet.gold-per-kilogram sets another weight) */
gdouble
lf_player_get_encumbrance(LfPlayer *self)
{
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_PLAYER(self), 0.0);

	entity = LF_ENTITY(self);
	return lf_item_collection_get_weight(lf_entity_get_items(entity)) +
	       (gdouble)lf_entity_get_gold(entity) / (gdouble)MAX(self->gold_per_kilogram, 1);
}

/* --- M4 contract (U4.0): the character creation record --- */

LfRace
lf_player_get_race(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), LF_RACE_NONE);

	return self->race;
}

void
lf_player_set_race(
	LfPlayer *self,
	LfRace    race
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->race = race;
}

gint
lf_player_get_face_index(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);

	return self->face_index;
}

void
lf_player_set_face_index(
	LfPlayer *self,
	gint      face_index
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(face_index >= 0);

	self->face_index = face_index;
}

LfReflexes
lf_player_get_reflexes(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), LF_REFLEXES_AVERAGE);

	return self->reflexes;
}

void
lf_player_set_reflexes(
	LfPlayer   *self,
	LfReflexes  reflexes
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(reflexes >= LF_REFLEXES_VERY_HIGH && reflexes <= LF_REFLEXES_VERY_LOW);

	self->reflexes = reflexes;
}

gint
lf_player_get_reputation(
	LfPlayer      *self,
	LfSocialGroup  group
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail(group >= 0 && group < LF_SOCIAL_GROUP_COUNT, 0);

	return self->reputation[group];
}

void
lf_player_set_reputation(
	LfPlayer      *self,
	LfSocialGroup  group,
	gint           value
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(group >= 0 && group < LF_SOCIAL_GROUP_COUNT);

	self->reputation[group] = CLAMP(value, -100, 100);
}

gint
lf_player_get_biography_modifier(
	LfPlayer            *self,
	LfBiographyModifier  modifier
){
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);
	g_return_val_if_fail(modifier >= 0 && modifier < LF_BIOGRAPHY_MODIFIER_COUNT, 0);

	return self->biography[modifier];
}

void
lf_player_set_biography_modifier(
	LfPlayer            *self,
	LfBiographyModifier  modifier,
	gint                 value
){
	g_return_if_fail(LF_IS_PLAYER(self));
	g_return_if_fail(modifier >= 0 && modifier < LF_BIOGRAPHY_MODIFIER_COUNT);

	self->biography[modifier] = value;
}

gint
lf_player_get_starting_level_up_skill_sum(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 0);

	return self->starting_level_up_sum;
}

void
lf_player_set_starting_level_up_skill_sum(
	LfPlayer *self,
	gint      sum
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->starting_level_up_sum = sum;
}

/* M11 (U11.5): the weight of gold */
void
lf_player_set_gold_per_kilogram(
	LfPlayer *self,
	gint      pieces
){
	g_return_if_fail(LF_IS_PLAYER(self));

	self->gold_per_kilogram = MAX(pieces, 1);
}

gint
lf_player_get_gold_per_kilogram(LfPlayer *self)
{
	g_return_val_if_fail(LF_IS_PLAYER(self), 400);

	return self->gold_per_kilogram;
}
