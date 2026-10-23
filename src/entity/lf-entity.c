/*
 * lf-entity.c - base of everything that fights
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The statistics side of Daggerfall Unity's DaggerfallEntity (MIT):
 * attributes, skills, vitals (FillVitalSigns), armor values, damage and
 * death, plus the save state of every entity.  Damage runs the damage
 * transform hook, death the died signal and the entity-died hook.  The
 * file also holds the small helpers of lf-entity-private.h.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/entities.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <math.h>
#include <string.h>

/*
 * Skill starting values of a career (DFU SkillsRollout minimums: the
 * quick-start character adds a 0..3 roll to each, lf_player_new_quick())
 * and of every other skill (DFU DaggerfallSkills.SetDefaults minimum).
 */
#define LF_ENTITY_PRIMARY_SKILL_START (28)
#define LF_ENTITY_MAJOR_SKILL_START   (18)
#define LF_ENTITY_MINOR_SKILL_START   (13)
#define LF_ENTITY_DEFAULT_SKILL_START (3)

typedef struct {
	LfEntityKind      kind;
	gchar            *name;
	LfCareer         *career;            /* owned, nullable */
	gint              level;
	gint              attributes[LF_ATTRIBUTE_COUNT];
	gint              skills[LF_SKILL_COUNT];
	gint              health;
	gint              max_health;
	gint              fatigue;
	gint              max_fatigue;
	gint              magicka;
	gint              max_magicka;
	gint              armor[LF_BODY_PART_COUNT];
	LfMobileTeam      team;
	LfMobileGender    gender;
	LfItemCollection *items;             /* owned */
	LfEquipTable     *equipment;         /* owned */
	gint              gold;
	gfloat            position[3];
	gfloat            yaw;
	guint64           load_id;
	LfHookBus        *hooks;             /* owned, nullable */
	gboolean          dead;
	gint              corpse_health;     /* a dead body spells can still strike (0: none) */
	gboolean          unsaved;           /* M17: kept out of the space records */

	/* M5: live magic and known spells (owned) */
	LfEffectManager  *effects;
	LfSpellbook      *spellbook;
} LfEntityPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(LfEntity, lf_entity, G_TYPE_OBJECT)

enum {
	PROP_0,
	PROP_KIND,
	PROP_GENDER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum {
	SIGNAL_DAMAGED,
	SIGNAL_DIED,
	SIGNAL_VITALS_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_entity_dispose(GObject *object)
{
	LfEntityPrivate *priv;

	priv = (LfEntityPrivate *)lf_entity_get_instance_private(LF_ENTITY(object));
	g_clear_object(&priv->effects);
	g_clear_object(&priv->spellbook);
	g_clear_object(&priv->equipment);
	g_clear_object(&priv->items);
	g_clear_object(&priv->hooks);
	g_clear_pointer(&priv->career, lf_career_unref);
	G_OBJECT_CLASS(lf_entity_parent_class)->dispose(object);
}

static void
lf_entity_finalize(GObject *object)
{
	LfEntityPrivate *priv;

	priv = (LfEntityPrivate *)lf_entity_get_instance_private(LF_ENTITY(object));
	g_free(priv->name);
	G_OBJECT_CLASS(lf_entity_parent_class)->finalize(object);
}

static void
lf_entity_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfEntityPrivate *priv;

	priv = (LfEntityPrivate *)lf_entity_get_instance_private(LF_ENTITY(object));
	switch (prop_id) {
	case PROP_KIND:
		g_value_set_enum(value, (gint)priv->kind);
		break;
	case PROP_GENDER:
		g_value_set_enum(value, (gint)priv->gender);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_entity_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfEntityPrivate *priv;

	priv = (LfEntityPrivate *)lf_entity_get_instance_private(LF_ENTITY(object));
	switch (prop_id) {
	case PROP_KIND:
		priv->kind = (LfEntityKind)g_value_get_enum(value);
		break;
	case PROP_GENDER:
		priv->gender = (LfMobileGender)g_value_get_enum(value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

/* default die vfunc: health 0 and the dead flag */
static void
lf_entity_real_die(
	LfEntity *self,
	LfEntity *killer
){
	LfEntityPrivate *priv;

	(void)killer;
	priv = (LfEntityPrivate *)lf_entity_get_instance_private(self);
	priv->health = 0;
	priv->dead = TRUE;
}

static void
lf_entity_class_init(LfEntityClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_entity_dispose;
	object_class->finalize = lf_entity_finalize;
	object_class->get_property = lf_entity_get_property;
	object_class->set_property = lf_entity_set_property;
	klass->die = lf_entity_real_die;

	/**
	 * LfEntity:kind:
	 *
	 * What the entity is; set by the subclass at construction.
	 */
	properties[PROP_KIND] = g_param_spec_enum("kind", NULL, NULL,
		LF_TYPE_ENTITY_KIND, LF_ENTITY_KIND_MONSTER,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));

	/**
	 * LfEntity:gender:
	 *
	 * Gender (picks humanoid textures).
	 */
	properties[PROP_GENDER] = g_param_spec_enum("gender", NULL, NULL,
		LF_TYPE_MOBILE_GENDER, LF_MOBILE_GENDER_UNSPECIFIED,
		(GParamFlags)(G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
	g_object_class_install_properties(object_class, N_PROPS, properties);

	/**
	 * LfEntity::damaged:
	 * @entity: the entity
	 * @amount: damage applied
	 * @source: an #LfDamageSource
	 * @attacker: (nullable): the attacker
	 *
	 * Damage was applied (after %LF_HOOK_DAMAGE).
	 */
	signals[SIGNAL_DAMAGED] = g_signal_new("damaged", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
		G_TYPE_INT, LF_TYPE_DAMAGE_SOURCE, LF_TYPE_ENTITY);

	/**
	 * LfEntity::died:
	 * @entity: the entity
	 * @killer: (nullable): who killed it
	 *
	 * The entity died (once).
	 */
	signals[SIGNAL_DIED] = g_signal_new("died", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENTITY);

	/**
	 * LfEntity::vitals-changed:
	 * @entity: the entity
	 *
	 * Health, fatigue or magicka changed.
	 */
	signals[SIGNAL_VITALS_CHANGED] = g_signal_new("vitals-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_entity_init(LfEntity *self)
{
	LfEntityPrivate *priv;
	guint i;

	priv = (LfEntityPrivate *)lf_entity_get_instance_private(self);
	priv->level = 1;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		priv->attributes[i] = 50;
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		priv->armor[i] = 100;
	priv->max_health = 1;
	priv->health = 1;
	priv->max_fatigue = (50 + 50) * 64;
	priv->fatigue = priv->max_fatigue;
	priv->team = LF_MOBILE_TEAM_PLAYER_ENEMY;
	priv->items = lf_item_collection_new();
	priv->equipment = lf_equip_table_new(priv->items);
	priv->effects = lf_effect_manager_new(self);
	priv->spellbook = lf_spellbook_new();
}

/* --- plain state (implemented by the contract) --- */

static LfEntityPrivate *
get_priv(LfEntity *self)
{
	return (LfEntityPrivate *)lf_entity_get_instance_private(self);
}

static void
vitals_changed(LfEntity *self)
{
	g_signal_emit(self, signals[SIGNAL_VITALS_CHANGED], 0);
}

LfEntityKind
lf_entity_get_kind(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), LF_ENTITY_KIND_MONSTER);

	return get_priv(self)->kind;
}

const gchar *
lf_entity_get_name(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->name != NULL ? get_priv(self)->name : "";
}

void
lf_entity_set_name(
	LfEntity    *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_ENTITY(self));

	g_free(get_priv(self)->name);
	get_priv(self)->name = g_strdup(name);
}

LfCareer *
lf_entity_get_career(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->career;
}

void
lf_entity_set_career(
	LfEntity *self,
	LfCareer *career
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	if (career != NULL)
		lf_career_ref(career);
	g_clear_pointer(&priv->career, lf_career_unref);
	priv->career = career;
}

gint
lf_entity_get_level(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 1);

	return get_priv(self)->level;
}

void
lf_entity_set_level(
	LfEntity *self,
	gint      level
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->level = MAX(level, 1);
}

/*
 * lf_entity_get_attribute:
 * DFU DaggerfallStats.GetLiveStatValue: the permanent value plus the
 * effect manager's summed modifier, clamped to 0 .. the maximum plus its
 * modifier.
 */
gint
lf_entity_get_attribute(
	LfEntity    *self,
	LfAttribute  attribute
){
	LfEntityPrivate *priv;
	gint value;
	gint max_value;

	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	priv = get_priv(self);
	value = priv->attributes[attribute] + lf_effect_manager_get_stat_mod(priv->effects, attribute);
	max_value = LF_FORMULAS_MAX_STAT_VALUE +
	            lf_effect_manager_get_stat_max_mod(priv->effects, attribute);
	return CLAMP(value, 0, MAX(max_value, 0));
}

gint
lf_entity_get_permanent_attribute(
	LfEntity    *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	return get_priv(self)->attributes[attribute];
}


/*
 * update_vital_maxima:
 * DFU computes MaxFatigue ((Strength + Endurance) x 64) and MaxMagicka
 * (FormulaHelper.SpellPoints of Intelligence and the career) from the
 * live attributes whenever they are read; librefall stores them, so an
 * attribute change recomputes them (and the effect manager calls
 * lf_entity_refresh_vital_maxima_private() after summing modifiers).  The current values stay, clamped
 * to the new maxima (a raised maximum is not refilled).
 */
static void
update_vital_maxima(LfEntity *self)
{
	LfEntityPrivate *priv;
	gdouble multiplier;
	gint max_fatigue;
	gint max_magicka;

	priv = get_priv(self);
	max_fatigue = (lf_entity_get_attribute(self, LF_ATTRIBUTE_STRENGTH) +
	               lf_entity_get_attribute(self, LF_ATTRIBUTE_ENDURANCE)) * 64;
	multiplier = priv->career != NULL ? priv->career->spell_point_multiplier_value : 0.0;
	max_magicka = MAX(lf_formulas_spell_points(lf_entity_get_attribute(self,
	                                                                   LF_ATTRIBUTE_INTELLIGENCE),
	                                           multiplier), 0);
	if (max_fatigue == priv->max_fatigue && max_magicka == priv->max_magicka)
		return;
	priv->max_fatigue = max_fatigue;
	priv->fatigue = MIN(priv->fatigue, max_fatigue);
	priv->max_magicka = max_magicka;
	priv->magicka = MIN(priv->magicka, lf_entity_get_max_magicka(self));
	vitals_changed(self);
}

/* the maxima of fatigue and magicka follow the attributes they derive from */
void
lf_entity_set_permanent_attribute(
	LfEntity    *self,
	LfAttribute  attribute,
	gint         value
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT);

	get_priv(self)->attributes[attribute] = CLAMP(value, 1, LF_FORMULAS_MAX_STAT_VALUE);
	if (attribute == LF_ATTRIBUTE_STRENGTH || attribute == LF_ATTRIBUTE_ENDURANCE ||
	    attribute == LF_ATTRIBUTE_INTELLIGENCE)
		update_vital_maxima(self);
}

gint
lf_entity_get_skill(
	LfEntity *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0);

	/* DFU GetLiveSkillValue: permanent plus the effects' modifier; M11
	 * (U11.4): a permanent value past 100 reads as the softcap's
	 * effective value (a quarter point per point, plus milestones) */
	return lf_skill_softcap_effective(get_priv(self)->skills[skill]) +
	       lf_effect_manager_get_skill_mod(get_priv(self)->effects, skill);
}

gint
lf_entity_get_base_skill(
	LfEntity *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, 0);

	return get_priv(self)->skills[skill];
}

void
lf_entity_set_skill(
	LfEntity *self,
	LfSkill   skill,
	gint      value
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail(skill >= 0 && skill < LF_SKILL_COUNT);

	/* M11 (U11.4): up to the softcap's hard cap; who may pass 100 is
	 * the skill check's rule (lf_player_raise_skills()) */
	get_priv(self)->skills[skill] = CLAMP(value, 0, LF_SKILL_HARD_CAP);
}

gint
lf_entity_get_health(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->health;
}

gint
lf_entity_get_max_health(LfEntity *self)
{
	LfEntityPrivate *priv;
	gint limiter;

	g_return_val_if_fail(LF_IS_ENTITY(self), 1);

	/* DFU GetMaxHealth: a positive MaxHealthLimiter caps the maximum */
	priv = get_priv(self);
	limiter = lf_effect_manager_get_modifier(priv->effects, LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER);
	if (limiter > 0)
		return MAX(MIN(priv->max_health, limiter), 1);
	return priv->max_health;
}

void
lf_entity_set_health(
	LfEntity *self,
	gint      health
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->health = CLAMP(health, 0, lf_entity_get_max_health(self));
	vitals_changed(self);
}

/*
 * lf_entity_revive:
 * M11 (U11.5): the respawn clears the dead flag the die vfunc set and
 * gives the health back; the effects, items and position stay as they
 * are (the combat feel applies the penalties and places the player).
 */
void
lf_entity_revive(
	LfEntity *self,
	gint      health
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->dead = FALSE;
	priv->corpse_health = 0;
	priv->health = CLAMP(health, 1, lf_entity_get_max_health(self));
	vitals_changed(self);
}

/*
 * lf_entity_set_corpse_health:
 * foes.expansion: a corpse that gets back up is a body of its own in
 * Daggerfall Enemy Expansion (one hit point, spells only); here the dead
 * entity carries that pool, which lf_entity_damage() lowers while dead.
 */
void
lf_entity_set_corpse_health(
	LfEntity *self,
	gint      health
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->corpse_health = MAX(health, 0);
}

gint
lf_entity_get_corpse_health(LfEntity *self)
{
	LfEntityPrivate *priv;

	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	priv = get_priv(self);
	return priv->dead ? priv->corpse_health : 0;
}

void
lf_entity_set_max_health(
	LfEntity *self,
	gint      max_health
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->max_health = MAX(max_health, 1);
	priv->health = MIN(priv->health, priv->max_health);
	vitals_changed(self);
}

gint
lf_entity_get_fatigue(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->fatigue;
}

gint
lf_entity_get_max_fatigue(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->max_fatigue;
}

void
lf_entity_set_fatigue(
	LfEntity *self,
	gint      fatigue
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->fatigue = CLAMP(fatigue, 0, priv->max_fatigue);
	vitals_changed(self);
}

gint
lf_entity_get_magicka(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->magicka;
}

gint
lf_entity_get_max_magicka(LfEntity *self)
{
	LfEntityPrivate *priv;

	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	/* DFU MaxMagicka: the raw maximum plus MaxMagickaModifier */
	priv = get_priv(self);
	return MAX(priv->max_magicka +
	           lf_effect_manager_get_modifier(priv->effects, LF_EFFECT_MODIFIER_MAX_MAGICKA), 0);
}

void
lf_entity_set_magicka(
	LfEntity *self,
	gint      magicka
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->magicka = CLAMP(magicka, 0, lf_entity_get_max_magicka(self));
	vitals_changed(self);
}

/* U17.3: the maximum given outright (a mirrored body) */
void
lf_entity_set_max_magicka(
	LfEntity *self,
	gint      max_magicka
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	if (priv->max_magicka == MAX(max_magicka, 0))
		return;
	priv->max_magicka = MAX(max_magicka, 0);
	priv->magicka = MIN(priv->magicka, priv->max_magicka);
	vitals_changed(self);
}

void
lf_entity_get_vital_fractions(
	LfEntity *self,
	gfloat   *out_health,
	gfloat   *out_fatigue,
	gfloat   *out_magicka
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	if (out_health != NULL)
		*out_health = priv->max_health > 0 ? (gfloat)priv->health / (gfloat)priv->max_health : 0.0f;
	if (out_fatigue != NULL)
		*out_fatigue = priv->max_fatigue > 0 ? (gfloat)priv->fatigue / (gfloat)priv->max_fatigue : 0.0f;
	if (out_magicka != NULL)
		*out_magicka = lf_entity_get_max_magicka(self) > 0
		               ? (gfloat)priv->magicka / (gfloat)lf_entity_get_max_magicka(self) : 0.0f;
}

gint
lf_entity_get_armor_value(
	LfEntity   *self,
	LfBodyPart  part
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 100);
	g_return_val_if_fail((guint)part < LF_BODY_PART_COUNT, 100);

	return get_priv(self)->armor[part];
}

void
lf_entity_set_armor_value(
	LfEntity   *self,
	LfBodyPart  part,
	gint        value
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail((guint)part < LF_BODY_PART_COUNT);

	get_priv(self)->armor[part] = value;
}

LfTolerance
lf_entity_get_tolerance(
	LfEntity     *self,
	LfResistance  resistance
){
	LfEntityPrivate *priv;

	g_return_val_if_fail(LF_IS_ENTITY(self), LF_TOLERANCE_NORMAL);
	g_return_val_if_fail((guint)resistance < LF_RESISTANCE_COUNT, LF_TOLERANCE_NORMAL);

	priv = get_priv(self);
	return priv->career != NULL ? priv->career->tolerances[resistance] : LF_TOLERANCE_NORMAL;
}

LfMobileTeam
lf_entity_get_team(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), LF_MOBILE_TEAM_PLAYER_ENEMY);

	return get_priv(self)->team;
}

void
lf_entity_set_team(
	LfEntity     *self,
	LfMobileTeam  team
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->team = team;
}

LfMobileGender
lf_entity_get_gender(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), LF_MOBILE_GENDER_UNSPECIFIED);

	return get_priv(self)->gender;
}

LfItemCollection *
lf_entity_get_items(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->items;
}

LfEquipTable *
lf_entity_get_equipment(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->equipment;
}

gint
lf_entity_get_gold(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->gold;
}

void
lf_entity_set_gold(
	LfEntity *self,
	gint      gold
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->gold = MAX(gold, 0);
}

void
lf_entity_get_position(
	LfEntity *self,
	gfloat   *out_feet
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail(out_feet != NULL);

	memcpy(out_feet, get_priv(self)->position, sizeof(gfloat) * 3);
}

void
lf_entity_set_position(
	LfEntity     *self,
	const gfloat *feet
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail(feet != NULL);

	memcpy(get_priv(self)->position, feet, sizeof(gfloat) * 3);
}

gfloat
lf_entity_get_yaw(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0.0f);

	return get_priv(self)->yaw;
}

void
lf_entity_set_yaw(
	LfEntity *self,
	gfloat    yaw
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->yaw = yaw;
}

guint64
lf_entity_get_load_id(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->load_id;
}

void
lf_entity_set_load_id(
	LfEntity *self,
	guint64   load_id
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->load_id = load_id;
}

void
lf_entity_set_hook_bus(
	LfEntity  *self,
	LfHookBus *hooks
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	if (hooks != NULL)
		g_object_ref(hooks);
	g_clear_object(&priv->hooks);
	priv->hooks = hooks;
}

gboolean
lf_entity_is_dead(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);

	return get_priv(self)->dead;
}

/* ------------------------------------------------------------------ */
/* Private helpers (lf-entity-private.h)                                */

gboolean
lf_entity_variant_get_int(
	GVariant *value,
	gint64   *out
){
	g_autoptr(GVariant) inner = NULL;
	gdouble d;

	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		return lf_entity_variant_get_int(inner, out);
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		*out = g_variant_get_int64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		*out = (gint64)g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
		*out = (gint64)g_variant_get_uint32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT16))
		*out = (gint64)g_variant_get_int16(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT16))
		*out = (gint64)g_variant_get_uint16(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BYTE))
		*out = (gint64)g_variant_get_byte(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64)) {
		if (g_variant_get_uint64(value) > (guint64)G_MAXINT64)
			return FALSE;
		*out = (gint64)g_variant_get_uint64(value);
	} else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
		d = g_variant_get_double(value);
		if (!isfinite(d) || d != floor(d) || fabs(d) > 9.0e15)
			return FALSE;
		*out = (gint64)d;
	} else {
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_entity_variant_get_double(
	GVariant *value,
	gdouble  *out
){
	g_autoptr(GVariant) inner = NULL;
	gint64 number;

	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		return lf_entity_variant_get_double(inner, out);
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
		*out = g_variant_get_double(value);
		return isfinite(*out);
	}
	if (!lf_entity_variant_get_int(value, &number))
		return FALSE;
	*out = (gdouble)number;
	return TRUE;
}

gboolean
lf_entity_variant_get_int_array(
	GVariant *value,
	gint     *out,
	guint     max,
	guint    *out_count
){
	g_autoptr(GVariant) inner = NULL;
	gsize n;
	gsize i;

	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		return lf_entity_variant_get_int_array(inner, out, max, out_count);
	}
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_ARRAY))
		return FALSE;
	n = g_variant_n_children(value);
	if (n > max)
		return FALSE;
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) child = NULL;
		gint64 number;

		child = g_variant_get_child_value(value, i);
		if (!lf_entity_variant_get_int(child, &number) || number < G_MININT || number > G_MAXINT)
			return FALSE;
		out[i] = (gint)number;
	}
	*out_count = (guint)n;
	return TRUE;
}

GVariant *
lf_entity_dict_lookup(
	GVariant    *dict,
	const gchar *key
){
	GVariant *value;
	GVariant *inner;

	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return NULL;
	value = g_variant_lookup_value(dict, key, NULL);
	/* YAML-built tables may box a value twice ("v" inside "v") */
	while (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		value = inner;
	}
	return value;
}

/* --- M5: magic --- */

LfEffectManager *
lf_entity_get_effects(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->effects;
}

LfSpellbook *
lf_entity_get_spellbook(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->spellbook;
}

LfHookBus *
lf_entity_get_hook_bus(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	return get_priv(self)->hooks;
}

void
lf_entity_refresh_vital_maxima_private(LfEntity *self)
{
	update_vital_maxima(self);
}

void
lf_entity_emit_hook_private(
	LfEntity    *self,
	LfHookEvent *event
){
	LfEntityPrivate *priv;

	priv = get_priv(self);
	if (priv->hooks != NULL)
		lf_hook_bus_emit(priv->hooks, event);
}

void
lf_entity_yaw_forward(
	gfloat  yaw,
	gfloat *out_x,
	gfloat *out_z
){
	gfloat rad;

	rad = yaw * (gfloat)G_PI / 180.0f;
	*out_x = sinf(rad);
	*out_z = cosf(rad);
}

gfloat
lf_entity_yaw_towards(
	const gfloat *from,
	const gfloat *to
){
	return atan2f(to[0] - from[0], to[2] - from[2]) * 180.0f / (gfloat)G_PI;
}

gfloat
lf_entity_angle_delta(
	gfloat from,
	gfloat to
){
	gfloat delta;

	delta = fmodf(to - from, 360.0f);
	if (delta > 180.0f)
		delta -= 360.0f;
	else if (delta < -180.0f)
		delta += 360.0f;
	return delta;
}

gfloat
lf_entity_distance_xz(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dz;

	dx = a[0] - b[0];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dz * dz);
}

gfloat
lf_entity_distance(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* ------------------------------------------------------------------ */
/* Career, damage, death                                                */

/* an enemy's mobile id for hook fields, -1 for anything else */
static gint
mobile_id_of(LfEntity *self)
{
	return LF_IS_ENEMY(self) ? lf_enemy_get_mobile_id(LF_ENEMY(self)) : -1;
}

/*
 * fill_vitals:
 * DFU DaggerfallEntity.FillVitalSigns with the maxima recomputed:
 * fatigue from Strength + Endurance, spell points from Intelligence and
 * the career's multiplier; everything refilled.
 */
static void
fill_vitals(LfEntity *self)
{
	LfEntityPrivate *priv;
	gdouble multiplier;

	priv = get_priv(self);
	priv->max_fatigue = (priv->attributes[LF_ATTRIBUTE_STRENGTH] +
	                     priv->attributes[LF_ATTRIBUTE_ENDURANCE]) * 64;
	priv->fatigue = priv->max_fatigue;
	multiplier = priv->career != NULL ? priv->career->spell_point_multiplier_value : 0.0;
	priv->max_magicka = MAX(lf_formulas_spell_points(priv->attributes[LF_ATTRIBUTE_INTELLIGENCE],
	                                                 multiplier), 0);
	priv->magicka = priv->max_magicka;
	priv->health = priv->max_health;
	vitals_changed(self);
}

/*
 * lf_entity_apply_career:
 * Attributes from the career (DFU DaggerfallStats.SetPermanentFromCareer).
 * Skills: enemies take EnemyEntity.SetEnemyCareer's level * 5 + 30
 * (at most 100) for every skill; anything else (the player) starts each
 * career skill at the classic minimum (primary 28, major 18, minor 13)
 * and every other skill at 3.  Vitals are refilled.
 */
void
lf_entity_apply_career(LfEntity *self)
{
	LfEntityPrivate *priv;
	LfCareer *career;
	gint value;
	guint i;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	career = priv->career;

	/* --- attributes --- */
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		priv->attributes[i] = CLAMP(career != NULL ? career->attributes[i] : 50, 1,
		                            LF_FORMULAS_MAX_STAT_VALUE);

	/* --- skills --- */
	if (priv->kind == LF_ENTITY_KIND_MONSTER || priv->kind == LF_ENTITY_KIND_CLASS) {
		value = MIN(priv->level * 5 + 30, 100);
		for (i = 0; i < LF_SKILL_COUNT; i++)
			priv->skills[i] = value;
	} else {
		for (i = 0; i < LF_SKILL_COUNT; i++)
			priv->skills[i] = LF_ENTITY_DEFAULT_SKILL_START;
		if (career != NULL) {
			for (i = 0; i < 6; i++) {
				if (career->minor_skills[i] >= 0 && career->minor_skills[i] < LF_SKILL_COUNT)
					priv->skills[career->minor_skills[i]] = LF_ENTITY_MINOR_SKILL_START;
			}
			for (i = 0; i < 3; i++) {
				if (career->major_skills[i] >= 0 && career->major_skills[i] < LF_SKILL_COUNT)
					priv->skills[career->major_skills[i]] = LF_ENTITY_MAJOR_SKILL_START;
			}
			for (i = 0; i < 3; i++) {
				if (career->primary_skills[i] >= 0 && career->primary_skills[i] < LF_SKILL_COUNT)
					priv->skills[career->primary_skills[i]] = LF_ENTITY_PRIMARY_SKILL_START;
			}
		}
	}

	fill_vitals(self);
}

/*
 * emit_applied:
 * The damage-applied broadcast.  A real hit reports what was subtracted
 * (@fatal when that reached 0).  A god-mode cancel reports the blow that
 * was not subtracted (@god_mode, @would_kill when the blow alone was at
 * least the health left) so a log can see it; health and ::damaged stay
 * untouched, and the HUD, the rumble and the blood skip @god_mode.
 */
static void
emit_applied(
	LfEntity       *self,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gint            health,
	gboolean        fatal,
	gboolean        god_mode,
	gboolean        would_kill,
	gint            struck
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEntityPrivate *priv;
	gfloat at[3];

	priv = get_priv(self);
	if (priv->hooks == NULL)
		return;
	lf_entity_get_position(self, at);
	event = lf_hook_event_new(LF_HOOK_DAMAGE_APPLIED);
	lf_hook_event_set_int(event, "amount", (gint64)amount);
	lf_hook_event_set_string(event, "source",
	                         lf_enum_to_nick(LF_TYPE_DAMAGE_SOURCE, (gint)source));
	lf_hook_event_set_int(event, "target-load-id", (gint64)priv->load_id);
	lf_hook_event_set_string(event, "target-kind",
	                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)priv->kind));
	if (attacker != NULL)
		lf_hook_event_set_int(event, "attacker-load-id",
		                      (gint64)lf_entity_get_load_id(attacker));
	lf_hook_event_set_int(event, "health", (gint64)health);
	lf_hook_event_set_int(event, "max-health", (gint64)lf_entity_get_max_health(self));
	lf_hook_event_set_boolean(event, "fatal", fatal);
	lf_hook_event_set_int(event, "struck", (gint64)struck);
	lf_hook_event_set_double(event, "x", (gdouble)at[0]);
	lf_hook_event_set_double(event, "y", (gdouble)at[1]);
	lf_hook_event_set_double(event, "z", (gdouble)at[2]);
	if (god_mode) {
		lf_hook_event_set_boolean(event, "god-mode", TRUE);
		lf_hook_event_set_boolean(event, "would-kill", would_kill);
	}
	lf_hook_event_set_subject(event, self);
	lf_hook_bus_emit(priv->hooks, event);
}

/*
 * lf_entity_damage:
 * The damage transform hook, god mode, then health; death at 0.
 * #LfEntity::damaged fires only when something was applied (a handler
 * setting the amount to 0 cancels the hit entirely).  God mode still
 * emits damage-applied for the blow it cancelled.
 */
gint
lf_entity_damage(
	LfEntity       *self,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker
){
	g_autoptr(LfEntity) hold = NULL;
	LfEntityPrivate *priv;
	gint64 transformed;
	gint applied;
	gint struck;

	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail(attacker == NULL || LF_IS_ENTITY(attacker), 0);

	priv = get_priv(self);
	/*
	 * foes.expansion: a dead body with corpse health (a corpse waiting to
	 * get back up) takes the blow on that pool, without the damage hooks
	 * or signals of a living target: it is no fighter any more, and
	 * whoever made it so polls the pool (lf_enemy_expansion_attach()).
	 */
	if (priv->dead) {
		/* spells only: the pack's corpse has no collider for blades */
		if (priv->corpse_health <= 0 || amount <= 0 || source != LF_DAMAGE_SOURCE_SPELL)
			return 0;
		applied = MIN(amount, priv->corpse_health);
		priv->corpse_health -= applied;
		return applied;
	}
	hold = (LfEntity *)g_object_ref(self);

	/* --- the transform hook --- */
	transformed = MAX(amount, 0);
	if (priv->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_DAMAGE);
		lf_hook_event_set_int(event, "amount", transformed);
		lf_hook_event_set_string(event, "source",
		                         lf_enum_to_nick(LF_TYPE_DAMAGE_SOURCE, (gint)source));
		lf_hook_event_set_int(event, "target-load-id", (gint64)priv->load_id);
		lf_hook_event_set_string(event, "target-kind",
		                         lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)priv->kind));
		if (attacker != NULL)
			lf_hook_event_set_int(event, "attacker-load-id",
			                      (gint64)lf_entity_get_load_id(attacker));
		lf_hook_event_set_subject(event, self);
		lf_hook_bus_emit(priv->hooks, event);
		transformed = lf_hook_event_get_int(event, "amount", transformed);
	}
	applied = (gint)CLAMP(transformed, 0, (gint64)G_MAXINT);
	/* the blow before the health cap, so a killing hit can still be overkill */
	struck = applied;

	/* --- god mode: the player's hits apply nothing, but the blow is logged --- */
	if (LF_IS_PLAYER(self) && lf_player_get_god_mode(LF_PLAYER(self))) {
		if (applied > 0)
			emit_applied(self, applied, source, attacker, priv->health, FALSE, TRUE,
			             applied >= priv->health, struck);
		return 0;
	}
	if (applied <= 0 || priv->dead)
		return 0;

	/* --- apply --- */
	applied = MIN(applied, priv->health);
	priv->health -= applied;
	vitals_changed(self);
	g_signal_emit(self, signals[SIGNAL_DAMAGED], 0, applied, source, attacker);

	/* --- M8 (U8.4): what the hit did, for hit numbers and logs --- */
	emit_applied(self, applied, source, attacker, priv->health, priv->health <= 0, FALSE, FALSE,
	             struck);

	if (priv->health <= 0)
		lf_entity_die(self, attacker);
	return applied;
}

/*
 * lf_entity_die:
 * The die vfunc marks the entity dead, then the died signal and the
 * entity-died hook.  Idempotent.
 */
void
lf_entity_die(
	LfEntity *self,
	LfEntity *killer
){
	g_autoptr(LfEntity) hold = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	LfEntityPrivate *priv;
	gint mobile_id;

	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail(killer == NULL || LF_IS_ENTITY(killer));

	priv = get_priv(self);
	if (priv->dead)
		return;
	hold = (LfEntity *)g_object_ref(self);

	/*
	 * M23: combat.dramatic-deaths holds an enemy with a brain at 0
	 * health until its body stops. The finishing call sets a mark
	 * lf_dramatic_death_begin() refuses, and this path runs.
	 */
	if (lf_dramatic_death_begin(self, killer)) {
		priv->health = 0;
		vitals_changed(self);
		return;
	}

	LF_ENTITY_GET_CLASS(self)->die(self, killer);
	priv->health = 0;
	priv->dead = TRUE;
	vitals_changed(self);
	g_signal_emit(self, signals[SIGNAL_DIED], 0, killer);

	if (priv->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_ENTITY_DIED);
	lf_hook_event_set_int(event, "load-id", (gint64)priv->load_id);
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)priv->kind));
	lf_hook_event_set_string(event, "name", lf_entity_get_name(self));
	mobile_id = mobile_id_of(self);
	if (mobile_id >= 0)
		lf_hook_event_set_int(event, "mobile-id", mobile_id);
	if (killer != NULL)
		lf_hook_event_set_int(event, "killer-load-id", (gint64)lf_entity_get_load_id(killer));
	lf_hook_event_set_double(event, "x", (gdouble)priv->position[0]);
	lf_hook_event_set_double(event, "y", (gdouble)priv->position[1]);
	lf_hook_event_set_double(event, "z", (gdouble)priv->position[2]);
	lf_hook_event_set_subject(event, self);
	lf_hook_bus_emit(priv->hooks, event);
}

/* ------------------------------------------------------------------ */
/* Save state                                                           */

/* an "ai" of @n integers */
static GVariant *
int_array(
	const gint *values,
	guint       n
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("ai"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&builder, "i", values[i]);
	return g_variant_builder_end(&builder);
}

GVariant *
lf_entity_save_state(LfEntity *self)
{
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) equipment = NULL;
	g_autoptr(GVariant) spellbook = NULL;
	g_autoptr(GVariant) effects = NULL;
	LfEntityPrivate *priv;
	GVariantDict dict;
	gdouble position[3];

	g_return_val_if_fail(LF_IS_ENTITY(self), NULL);

	priv = get_priv(self);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "kind", "s", lf_enum_to_nick(LF_TYPE_ENTITY_KIND, (gint)priv->kind));
	g_variant_dict_insert(&dict, "name", "s", lf_entity_get_name(self));
	if (priv->career != NULL && priv->career->name != NULL)
		g_variant_dict_insert(&dict, "career", "s", priv->career->name);
	g_variant_dict_insert(&dict, "gender", "s",
	                      lf_enum_to_nick(LF_TYPE_MOBILE_GENDER, (gint)priv->gender));
	g_variant_dict_insert(&dict, "level", "i", priv->level);
	g_variant_dict_insert_value(&dict, "attributes", int_array(priv->attributes, LF_ATTRIBUTE_COUNT));
	g_variant_dict_insert_value(&dict, "skills", int_array(priv->skills, LF_SKILL_COUNT));
	g_variant_dict_insert(&dict, "health", "i", priv->health);
	g_variant_dict_insert(&dict, "max-health", "i", priv->max_health);
	g_variant_dict_insert(&dict, "fatigue", "i", priv->fatigue);
	g_variant_dict_insert(&dict, "max-fatigue", "i", priv->max_fatigue);
	g_variant_dict_insert(&dict, "magicka", "i", priv->magicka);
	g_variant_dict_insert(&dict, "max-magicka", "i", priv->max_magicka);
	g_variant_dict_insert_value(&dict, "armor", int_array(priv->armor, LF_BODY_PART_COUNT));
	g_variant_dict_insert(&dict, "team", "s", lf_enum_to_nick(LF_TYPE_MOBILE_TEAM, (gint)priv->team));
	g_variant_dict_insert(&dict, "gold", "i", priv->gold);
	position[0] = (gdouble)priv->position[0];
	position[1] = (gdouble)priv->position[1];
	position[2] = (gdouble)priv->position[2];
	g_variant_dict_insert_value(&dict, "position",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, position, 3,
	                                                      sizeof(gdouble)));
	g_variant_dict_insert(&dict, "yaw", "d", (gdouble)priv->yaw);
	g_variant_dict_insert(&dict, "load-id", "t", priv->load_id);
	g_variant_dict_insert(&dict, "dead", "b", priv->dead);

	items = lf_item_collection_save_state(priv->items);
	if (items != NULL)
		g_variant_dict_insert_value(&dict, "items", items);
	equipment = lf_equip_table_save_state(priv->equipment);
	if (equipment != NULL)
		g_variant_dict_insert_value(&dict, "equipment", equipment);

	/* M5: the spellbook and the live effects (full references) */
	spellbook = lf_spellbook_save_state(priv->spellbook);
	g_variant_dict_insert_value(&dict, "spellbook", spellbook);
	effects = lf_effect_manager_save_state(priv->effects);
	g_variant_dict_insert_value(&dict, "effects", effects);

	if (LF_ENTITY_GET_CLASS(self)->save_state != NULL)
		LF_ENTITY_GET_CLASS(self)->save_state(self, &dict);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* everything the base restores, validated before anything changes */
typedef struct {
	gchar          *name;
	LfMobileGender  gender;
	gint            level;
	gint            attributes[LF_ATTRIBUTE_COUNT];
	gint            skills[LF_SKILL_COUNT];
	gint            health;
	gint            max_health;
	gint            fatigue;
	gint            max_fatigue;
	gint            magicka;
	gint            max_magicka;
	gint            armor[LF_BODY_PART_COUNT];
	LfMobileTeam    team;
	gint            gold;
	gfloat          position[3];
	gfloat          yaw;
	guint64         load_id;
	gboolean        dead;
} BaseState;

/* a required "i" field */
static gboolean
state_int(
	GVariantDict  *dict,
	const gchar   *key,
	gint           min,
	gint           max,
	gint          *out,
	GError       **error
){
	if (!g_variant_dict_lookup(dict, key, "i", out) || *out < min || *out > max) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"%s\" missing or out of range", key);
		return FALSE;
	}
	return TRUE;
}

/* a required "ai" field of exactly @n values in [min, max] */
static gboolean
state_ints(
	GVariantDict  *dict,
	const gchar   *key,
	gint          *out,
	guint          n,
	gint           min,
	gint           max,
	GError       **error
){
	g_autoptr(GVariant) value = NULL;
	const gint32 *values;
	gsize count;
	guint i;

	value = g_variant_dict_lookup_value(dict, key, G_VARIANT_TYPE("ai"));
	if (value == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"%s\" missing or not an integer array", key);
		return FALSE;
	}
	values = (const gint32 *)g_variant_get_fixed_array(value, &count, sizeof(gint32));
	if (count != n) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"%s\" holds %" G_GSIZE_FORMAT " values, %u expected",
		            key, count, n);
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		if (values[i] < min || values[i] > max) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entity state: \"%s\"[%u] out of range", key, i);
			return FALSE;
		}
		out[i] = (gint)values[i];
	}
	return TRUE;
}

/* a required enum nick field */
static gboolean
state_nick(
	GVariantDict  *dict,
	const gchar   *key,
	GType          type,
	gint          *out,
	GError       **error
){
	const gchar *nick;

	if (!g_variant_dict_lookup(dict, key, "&s", &nick) || !lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"%s\" missing or not a %s nick", key, g_type_name(type));
		return FALSE;
	}
	return TRUE;
}

/*
 * parse_base:
 * Every base field of @dict into @out; the kind must match @self.
 */
static gboolean
parse_base(
	LfEntity      *self,
	GVariantDict  *dict,
	BaseState     *out,
	GError       **error
){
	g_autoptr(GVariant) position = NULL;
	const gdouble *xyz;
	const gchar *name;
	gdouble yaw;
	gsize count;
	gint value;

	if (!state_nick(dict, "kind", LF_TYPE_ENTITY_KIND, &value, error))
		return FALSE;
	if ((LfEntityKind)value != get_priv(self)->kind) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: kind \"%s\" does not match the entity",
		            lf_enum_to_nick(LF_TYPE_ENTITY_KIND, value));
		return FALSE;
	}
	if (!g_variant_dict_lookup(dict, "name", "&s", &name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "entity state: \"name\" missing");
		return FALSE;
	}
	if (!state_nick(dict, "gender", LF_TYPE_MOBILE_GENDER, &value, error))
		return FALSE;
	out->gender = (LfMobileGender)value;
	if (!state_nick(dict, "team", LF_TYPE_MOBILE_TEAM, &value, error))
		return FALSE;
	out->team = (LfMobileTeam)value;
	if (!state_int(dict, "level", 1, 1000, &out->level, error) ||
	    !state_ints(dict, "attributes", out->attributes, LF_ATTRIBUTE_COUNT, 1,
	                LF_FORMULAS_MAX_STAT_VALUE, error) ||
	    !state_ints(dict, "skills", out->skills, LF_SKILL_COUNT, 0, LF_SKILL_HARD_CAP, error) ||
	    !state_ints(dict, "armor", out->armor, LF_BODY_PART_COUNT, -1000, 1000, error) ||
	    !state_int(dict, "max-health", 1, G_MAXINT, &out->max_health, error) ||
	    !state_int(dict, "health", 0, out->max_health, &out->health, error) ||
	    !state_int(dict, "max-fatigue", 0, G_MAXINT, &out->max_fatigue, error) ||
	    !state_int(dict, "fatigue", 0, out->max_fatigue, &out->fatigue, error) ||
	    !state_int(dict, "max-magicka", 0, G_MAXINT, &out->max_magicka, error) ||
	    !state_int(dict, "magicka", 0, out->max_magicka, &out->magicka, error) ||
	    !state_int(dict, "gold", 0, G_MAXINT, &out->gold, error))
		return FALSE;

	position = g_variant_dict_lookup_value(dict, "position", G_VARIANT_TYPE("ad"));
	xyz = position != NULL ?
	      (const gdouble *)g_variant_get_fixed_array(position, &count, sizeof(gdouble)) : NULL;
	if (xyz == NULL || count != 3 || !isfinite(xyz[0]) || !isfinite(xyz[1]) || !isfinite(xyz[2])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"position\" must be three finite doubles");
		return FALSE;
	}
	if (!g_variant_dict_lookup(dict, "yaw", "d", &yaw) || !isfinite(yaw) ||
	    !g_variant_dict_lookup(dict, "load-id", "t", &out->load_id) ||
	    !g_variant_dict_lookup(dict, "dead", "b", &out->dead)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"yaw\", \"load-id\" or \"dead\" missing");
		return FALSE;
	}
	/*
	 * A corpse is dead, so dead with health left is a bad record.
	 * Health 0 and dead false is a killing blow that has not made the
	 * corpse yet (combat.dramatic-deaths): the save stores the enemy
	 * still alive, and the next update finishes the fall.
	 */
	if (out->dead && out->health != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"dead\" contradicts \"health\"");
		return FALSE;
	}
	out->position[0] = (gfloat)xyz[0];
	out->position[1] = (gfloat)xyz[1];
	out->position[2] = (gfloat)xyz[2];
	out->yaw = (gfloat)yaw;
	out->name = g_strdup(name);
	return TRUE;
}

/*
 * restore_inventory:
 * The items, then the equipment; an empty saved list clears without
 * needing templates.  On a failure of the equipment the items are put
 * back, so the inventory is all or nothing.
 */
static gboolean
restore_inventory(
	LfEntity             *self,
	GVariantDict         *dict,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) equipment = NULL;
	g_autoptr(GVariant) previous = NULL;
	LfEntityPrivate *priv;
	gboolean any_equipped;
	gsize i;

	priv = get_priv(self);
	items = g_variant_dict_lookup_value(dict, "items", G_VARIANT_TYPE("av"));
	equipment = g_variant_dict_lookup_value(dict, "equipment", G_VARIANT_TYPE("at"));
	if ((g_variant_dict_contains(dict, "items") && items == NULL) ||
	    (g_variant_dict_contains(dict, "equipment") && equipment == NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: \"items\" must be av and \"equipment\" at");
		return FALSE;
	}
	any_equipped = FALSE;
	for (i = 0; equipment != NULL && i < g_variant_n_children(equipment); i++) {
		g_autoptr(GVariant) uid = NULL;

		uid = g_variant_get_child_value(equipment, i);
		if (g_variant_get_uint64(uid) != 0)
			any_equipped = TRUE;
	}

	/* --- items --- */
	if (items == NULL || g_variant_n_children(items) == 0) {
		if (any_equipped) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "entity state: equipment refers to items of an empty inventory");
			return FALSE;
		}
		lf_equip_table_clear(priv->equipment);
		lf_item_collection_clear(priv->items);
		return TRUE;
	}
	if (templates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: an inventory needs item templates to restore");
		return FALSE;
	}
	previous = lf_item_collection_save_state(priv->items);
	if (!lf_item_collection_restore_state(priv->items, templates, items, error))
		return FALSE;

	/* --- equipment --- */
	if (!any_equipped) {
		lf_equip_table_clear(priv->equipment);
		return TRUE;
	}
	if (!lf_equip_table_restore_state(priv->equipment, equipment, error)) {
		g_autoptr(GError) ignored = NULL;

		if (previous != NULL)
			lf_item_collection_restore_state(priv->items, templates, previous, &ignored);
		return FALSE;
	}
	return TRUE;
}

/* the M5 spellbook and live effects of a state, when it has them */
static gboolean
restore_magic(
	LfEntity      *self,
	GVariantDict  *dict,
	GError       **error
){
	g_autoptr(GVariant) spellbook = NULL;
	g_autoptr(GVariant) effects = NULL;
	LfEntityPrivate *priv;

	priv = get_priv(self);
	spellbook = g_variant_dict_lookup_value(dict, "spellbook", G_VARIANT_TYPE("aa{sv}"));
	if (spellbook != NULL && !lf_spellbook_restore_state(priv->spellbook, spellbook, error))
		return FALSE;
	effects = g_variant_dict_lookup_value(dict, "effects", G_VARIANT_TYPE("aa{sv}"));
	if (effects != NULL)
		return lf_effect_manager_restore_state(priv->effects, effects, error);
	lf_effect_manager_clear(priv->effects);
	return TRUE;
}

/*
 * lf_entity_restore_state:
 * Validates the base fields, restores the inventory (all or nothing),
 * lets the subclass validate and restore its own fields, then applies
 * the base fields.  The career is not part of the state: the owner
 * (entity manager, save game) sets it from the catalog or the classes.
 */
gboolean
lf_entity_restore_state(
	LfEntity             *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_auto(GVariantDict) dict = G_VARIANT_DICT_INIT(NULL);
	LfEntityPrivate *priv;
	BaseState base;

	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "entity state: not an a{sv} dictionary");
		return FALSE;
	}
	g_variant_dict_init(&dict, state);

	/* --- validate everything of the base --- */
	memset(&base, 0, sizeof(base));
	if (!parse_base(self, &dict, &base, error)) {
		g_free(base.name);
		return FALSE;
	}

	/* --- inventory, then the subclass (both all or nothing) --- */
	if (!restore_inventory(self, &dict, templates, error)) {
		g_free(base.name);
		return FALSE;
	}
	if (LF_ENTITY_GET_CLASS(self)->restore_state != NULL &&
	    !LF_ENTITY_GET_CLASS(self)->restore_state(self, &dict, error)) {
		g_free(base.name);
		return FALSE;
	}

	/* --- M5: spellbook and effects (optional: older saves lack them;
	 * each validates its whole state before it changes) --- */
	if (!restore_magic(self, &dict, error)) {
		g_free(base.name);
		return FALSE;
	}

	/* --- apply --- */
	priv = get_priv(self);
	g_free(priv->name);
	priv->name = base.name;
	priv->gender = base.gender;
	priv->level = base.level;
	memcpy(priv->attributes, base.attributes, sizeof(priv->attributes));
	memcpy(priv->skills, base.skills, sizeof(priv->skills));
	memcpy(priv->armor, base.armor, sizeof(priv->armor));
	priv->max_health = base.max_health;
	priv->health = base.health;
	priv->max_fatigue = base.max_fatigue;
	priv->fatigue = base.fatigue;
	priv->max_magicka = base.max_magicka;
	priv->magicka = base.magicka;
	priv->team = base.team;
	priv->gold = base.gold;
	memcpy(priv->position, base.position, sizeof(priv->position));
	priv->yaw = base.yaw;
	priv->load_id = base.load_id;
	priv->dead = base.dead;
	vitals_changed(self);
	return TRUE;
}

/* --- M17 (U17.2): bodies the space records do not keep --- */

void
lf_entity_set_saved(
	LfEntity *self,
	gboolean  saved
){
	g_return_if_fail(LF_IS_ENTITY(self));

	get_priv(self)->unsaved = !saved;
}

gboolean
lf_entity_get_saved(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), TRUE);

	return !get_priv(self)->unsaved;
}
