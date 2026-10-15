/*
 * lf-entity.c - base of everything that fights
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.3's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <string.h>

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

/* no attribute modifiers before M5: the live value is the permanent one */
gint
lf_entity_get_attribute(
	LfEntity    *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	g_return_val_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT, 0);

	return get_priv(self)->attributes[attribute];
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

void
lf_entity_set_permanent_attribute(
	LfEntity    *self,
	LfAttribute  attribute,
	gint         value
){
	g_return_if_fail(LF_IS_ENTITY(self));
	g_return_if_fail((guint)attribute < LF_ATTRIBUTE_COUNT);

	get_priv(self)->attributes[attribute] = CLAMP(value, 1, LF_FORMULAS_MAX_STAT_VALUE);
}

gint
lf_entity_get_skill(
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

	get_priv(self)->skills[skill] = CLAMP(value, 0, 100);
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
	g_return_val_if_fail(LF_IS_ENTITY(self), 1);

	return get_priv(self)->max_health;
}

void
lf_entity_set_health(
	LfEntity *self,
	gint      health
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->health = CLAMP(health, 0, priv->max_health);
	vitals_changed(self);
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
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);

	return get_priv(self)->max_magicka;
}

void
lf_entity_set_magicka(
	LfEntity *self,
	gint      magicka
){
	LfEntityPrivate *priv;

	g_return_if_fail(LF_IS_ENTITY(self));

	priv = get_priv(self);
	priv->magicka = CLAMP(magicka, 0, priv->max_magicka);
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
		*out_magicka = priv->max_magicka > 0 ? (gfloat)priv->magicka / (gfloat)priv->max_magicka : 0.0f;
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

/* M3 contract stub: U3.3 implements it */
void
lf_entity_apply_career(LfEntity *self)
{
	g_return_if_fail(LF_IS_ENTITY(self));
}

/* M3 contract stub: U3.3 implements it */
gint
lf_entity_damage(
	LfEntity       *self,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker
){
	g_return_val_if_fail(LF_IS_ENTITY(self), 0);
	(void)amount;
	(void)source;
	(void)attacker;
	return 0;
}

/* M3 contract stub: U3.3 implements it */
void
lf_entity_die(
	LfEntity *self,
	LfEntity *killer
){
	g_return_if_fail(LF_IS_ENTITY(self));
	(void)killer;
}

/* M3 contract stub: U3.3 implements it */
GVariant *
lf_entity_save_state(LfEntity *self)
{
	g_return_val_if_fail(LF_IS_ENTITY(self), g_variant_ref_sink(g_variant_new("a{sv}", NULL)));
	return g_variant_ref_sink(g_variant_new("a{sv}", NULL));
}

/* M3 contract stub: U3.3 implements it */
gboolean
lf_entity_restore_state(
	LfEntity             *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ENTITY(self), FALSE);
	(void)state;
	(void)templates;
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_entity_restore_state is not implemented yet (M3 unit U3.3)");
	return FALSE;
}
