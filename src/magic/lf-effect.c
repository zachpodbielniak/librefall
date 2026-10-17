/*
 * lf-effect.c - one magic effect (base class of every effect)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's BaseEntityEffect (EntityEffect.cs, MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 *
 * The private record holds what DFU's base class holds: properties,
 * settings, the enchantment parameter, potion recipes, the manager and
 * caster (both weak pointers: an effect never keeps its host or caster
 * alive), the live bundle (a plain back pointer: the bundle owns the
 * effect), variants, rounds, the chance outcome, the four modifier arrays
 * and the ended flag.  Rolls draw from the manager's random source so a
 * seeded session replays the same magic.
 */

#include "librefall.h"
#include "magic/lf-magic-private.h"

#include <string.h>

typedef struct {
	LfEffectProperties  props;
	LfEffectSettings    settings;
	LfEnchantmentParam *param;            /* owned, nullable */
	GPtrArray          *recipes;          /* LfPotionRecipe, owned */
	LfEffectManager    *manager;          /* weak */
	LfEntity           *caster;           /* weak */
	LfLiveBundle       *bundle;           /* back pointer, the bundle owns us */
	gint                variant_count;
	gint                current_variant;
	gboolean            bypass_saving_throws;
	gint                rounds;
	gboolean            chance_success;
	gint                stat_mods[LF_ATTRIBUTE_COUNT];
	gint                stat_max_mods[LF_ATTRIBUTE_COUNT];
	gint                skill_mods[LF_SKILL_COUNT];
	gint                resistance_mods[LF_RESIST_ELEMENT_COUNT];
	gboolean            ended;
} LfEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfEffect, lf_effect, G_TYPE_OBJECT)

static LfEffectPrivate *
get_priv(LfEffect *self)
{
	return (LfEffectPrivate *)lf_effect_get_instance_private(self);
}

/* --- the process-wide fallback random source --- */

LfRandom *
lf_magic_fallback_random(void)
{
	static LfRandom *fallback = NULL;

	if (g_once_init_enter_pointer(&fallback)) {
		LfRandom *random;

		random = lf_random_new(0);
		g_once_init_leave_pointer(&fallback, random);
	}
	return fallback;
}

LfRandom *
lf_effect_get_random_private(LfEffect *self)
{
	LfEffectPrivate *priv;

	priv = get_priv(self);
	if (priv->manager != NULL)
		return lf_effect_manager_get_random(priv->manager);
	return lf_magic_fallback_random();
}

/* --- GObject --- */

static void
lf_effect_dispose(GObject *object)
{
	LfEffectPrivate *priv;

	priv = get_priv(LF_EFFECT(object));
	g_clear_weak_pointer(&priv->manager);
	g_clear_weak_pointer(&priv->caster);
	priv->bundle = NULL;
	G_OBJECT_CLASS(lf_effect_parent_class)->dispose(object);
}

static void
lf_effect_finalize(GObject *object)
{
	LfEffectPrivate *priv;

	priv = get_priv(LF_EFFECT(object));
	lf_effect_properties_clear(&priv->props);
	lf_enchantment_param_free(priv->param);
	g_ptr_array_unref(priv->recipes);
	G_OBJECT_CLASS(lf_effect_parent_class)->finalize(object);
}

/* --- default virtual methods (DFU BaseEntityEffect) --- */

/*
 * set_duration:
 * DFU SetDuration: with duration support the rounds are base + plus x
 * floor(level / per level), the multiplier at least 1 so a low level
 * never loses a step; otherwise 0.
 */
static void
set_duration(LfEffect *self)
{
	LfEffectPrivate *priv;
	gint per_level;
	gint multiplier;

	priv = get_priv(self);
	if (!priv->props.support_duration) {
		priv->rounds = 0;
		return;
	}
	per_level = MAX(priv->settings.duration_per_level, 1);
	multiplier = lf_effect_get_caster_level(self) / per_level;
	if (multiplier < 1)
		multiplier = 1;
	priv->rounds = priv->settings.duration_base + priv->settings.duration_plus * multiplier;
	if (priv->rounds < 0)
		priv->rounds = 0;
}

static void
lf_effect_real_start(
	LfEffect        *self,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfEffectPrivate *priv;

	priv = get_priv(self);
	g_set_weak_pointer(&priv->manager, manager);
	g_set_weak_pointer(&priv->caster, caster);
	set_duration(self);
	priv->chance_success = lf_effect_roll_chance(self);
}

/* reads an `ai` of exactly @count values into @out; anything else is ignored */
static void
read_int_array(
	GVariant    *state,
	const gchar *key,
	gint        *out,
	guint        count
){
	g_autoptr(GVariant) value = NULL;
	const gint32 *values;
	gsize n;
	guint i;

	value = g_variant_lookup_value(state, key, G_VARIANT_TYPE("ai"));
	if (value == NULL)
		return;
	values = (const gint32 *)g_variant_get_fixed_array(value, &n, sizeof(gint32));
	if (n != count)
		return;
	for (i = 0; i < count; i++)
		out[i] = values[i];
}

static void
lf_effect_real_resume(
	LfEffect        *self,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfEffectPrivate *priv;
	gint value;
	gboolean flag;

	priv = get_priv(self);
	g_set_weak_pointer(&priv->manager, manager);
	g_set_weak_pointer(&priv->caster, caster);
	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return;
	if (g_variant_lookup(state, "rounds", "i", &value))
		priv->rounds = MAX(value, 0);
	if (g_variant_lookup(state, "chance-success", "b", &flag))
		priv->chance_success = flag;
	read_int_array(state, "stat-mods", priv->stat_mods, LF_ATTRIBUTE_COUNT);
	read_int_array(state, "stat-max-mods", priv->stat_max_mods, LF_ATTRIBUTE_COUNT);
	read_int_array(state, "skill-mods", priv->skill_mods, LF_SKILL_COUNT);
	read_int_array(state, "resistance-mods", priv->resistance_mods, LF_RESIST_ELEMENT_COUNT);
	if (g_variant_lookup(state, "variant-count", "i", &value) && value >= 1)
		priv->variant_count = value;
	if (g_variant_lookup(state, "variant", "i", &value))
		priv->current_variant = CLAMP(value, 0, priv->variant_count - 1);
	if (g_variant_lookup(state, "ended", "b", &flag))
		priv->ended = flag;
}

static void
lf_effect_real_constant_effect(LfEffect *self)
{
	(void)self;
}

static void
lf_effect_real_magic_round(LfEffect *self)
{
	lf_effect_remove_round(self);
}

static void
lf_effect_real_end(LfEffect *self)
{
	get_priv(self)->ended = TRUE;
}

static gint
lf_effect_real_remove_round(LfEffect *self)
{
	LfEffectPrivate *priv;

	priv = get_priv(self);
	if (priv->rounds <= 0)
		return 0;
	return --priv->rounds;
}

/* DFU RollChance: effects without chance support never succeed */
static gboolean
lf_effect_real_roll_chance(LfEffect *self)
{
	if (!get_priv(self)->props.support_chance)
		return FALSE;
	return lf_random_success_roll(lf_effect_get_random_private(self),
	                              lf_effect_get_chance_value(self));
}

static void
lf_effect_real_set_variant(
	LfEffect *self,
	gint      variant
){
	(void)self;
	(void)variant;
}

static GVariant *
lf_effect_real_save_data(LfEffect *self)
{
	(void)self;
	return NULL;
}

static gboolean
lf_effect_real_restore_data(
	LfEffect  *self,
	GVariant  *data,
	GError   **error
){
	(void)self;
	(void)data;
	(void)error;
	return TRUE;
}

static GPtrArray *
lf_effect_real_get_enchantment_settings(LfEffect *self)
{
	(void)self;
	return NULL;
}

static gboolean
lf_effect_real_enchantment_payload(
	LfEffect                 *self,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	(void)self;
	(void)context;
	(void)param;
	(void)source;
	(void)target;
	(void)item;
	(void)source_damage;
	(void)result;
	return FALSE;
}

static GPtrArray *
lf_effect_real_get_forced_enchantments(
	LfEffect                 *self,
	const LfEnchantmentParam *param
){
	(void)self;
	(void)param;
	return NULL;
}

static gboolean
lf_effect_real_is_enchantment_exclusive_to(
	LfEffect                 *self,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	(void)self;
	(void)settings;
	(void)param;
	return FALSE;
}

static void
lf_effect_class_init(LfEffectClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_effect_dispose;
	object_class->finalize = lf_effect_finalize;

	klass->start = lf_effect_real_start;
	klass->resume = lf_effect_real_resume;
	klass->constant_effect = lf_effect_real_constant_effect;
	klass->magic_round = lf_effect_real_magic_round;
	klass->end = lf_effect_real_end;
	klass->remove_round = lf_effect_real_remove_round;
	klass->roll_chance = lf_effect_real_roll_chance;
	klass->set_variant = lf_effect_real_set_variant;
	klass->save_data = lf_effect_real_save_data;
	klass->restore_data = lf_effect_real_restore_data;
	klass->get_enchantment_settings = lf_effect_real_get_enchantment_settings;
	klass->enchantment_payload = lf_effect_real_enchantment_payload;
	klass->get_forced_enchantments = lf_effect_real_get_forced_enchantments;
	klass->is_enchantment_exclusive_to = lf_effect_real_is_enchantment_exclusive_to;
}

/* DFU's constructor: default properties and settings before the subclass */
static void
lf_effect_init(LfEffect *self)
{
	LfEffectPrivate *priv;

	priv = get_priv(self);
	lf_effect_properties_init(&priv->props, NULL);
	lf_effect_settings_init_default(&priv->settings);
	priv->recipes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_potion_recipe_free);
	priv->variant_count = 1;
}

/* --- identity and properties --- */

const LfEffectProperties *
lf_effect_get_properties(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return &get_priv(self)->props;
}

LfEffectProperties *
lf_effect_get_properties_mut(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return &get_priv(self)->props;
}

const gchar *
lf_effect_get_key(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), "");

	return get_priv(self)->props.key != NULL ? get_priv(self)->props.key : "";
}

/* DFU GetDisplayName with the key instead of the localized "no name" */
gchar *
lf_effect_get_display_name(LfEffect *self)
{
	const LfEffectProperties *props;
	gboolean has_group;
	gboolean has_subgroup;

	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	props = &get_priv(self)->props;
	if (props->display_name != NULL && props->display_name[0] != '\0')
		return g_strdup(props->display_name);
	has_group = props->group_name != NULL && props->group_name[0] != '\0';
	has_subgroup = props->subgroup_name != NULL && props->subgroup_name[0] != '\0';
	if (has_group && has_subgroup)
		return g_strdup_printf("%s %s", props->group_name, props->subgroup_name);
	if (has_group)
		return g_strdup(props->group_name);
	return g_strdup(lf_effect_get_key(self));
}

gboolean
lf_effect_has_item_maker_flags(
	LfEffect *self,
	guint     flags
){
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);

	return (get_priv(self)->props.item_maker_flags & flags) == flags;
}

gboolean
lf_effect_has_payload_flags(
	LfEffect *self,
	guint     flags
){
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);

	return (get_priv(self)->props.payload_flags & flags) == flags;
}

/* --- settings and variants --- */

const LfEffectSettings *
lf_effect_get_settings(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return &get_priv(self)->settings;
}

void
lf_effect_set_settings(
	LfEffect               *self,
	const LfEffectSettings *settings
){
	g_return_if_fail(LF_IS_EFFECT(self));
	g_return_if_fail(settings != NULL);

	get_priv(self)->settings = *settings;
}

const LfEnchantmentParam *
lf_effect_get_enchantment_param(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return get_priv(self)->param;
}

void
lf_effect_set_enchantment_param(
	LfEffect                 *self,
	const LfEnchantmentParam *param
){
	LfEffectPrivate *priv;

	g_return_if_fail(LF_IS_EFFECT(self));

	priv = get_priv(self);
	lf_enchantment_param_free(priv->param);
	priv->param = param != NULL ? lf_enchantment_param_copy(param) : NULL;
}

gint
lf_effect_get_variant_count(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 1);

	return get_priv(self)->variant_count;
}

void
lf_effect_set_variant_count(
	LfEffect *self,
	gint      count
){
	LfEffectPrivate *priv;

	g_return_if_fail(LF_IS_EFFECT(self));

	priv = get_priv(self);
	priv->variant_count = MAX(count, 1);
	priv->current_variant = CLAMP(priv->current_variant, 0, priv->variant_count - 1);
}

gint
lf_effect_get_current_variant(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return get_priv(self)->current_variant;
}

void
lf_effect_set_current_variant(
	LfEffect *self,
	gint      variant
){
	LfEffectPrivate *priv;

	g_return_if_fail(LF_IS_EFFECT(self));

	priv = get_priv(self);
	priv->current_variant = CLAMP(variant, 0, priv->variant_count - 1);
	LF_EFFECT_GET_CLASS(self)->set_variant(self, priv->current_variant);
}

/* --- potion recipes --- */

void
lf_effect_add_potion_recipe(
	LfEffect             *self,
	const LfPotionRecipe *recipe
){
	LfPotionRecipe *copy;

	g_return_if_fail(LF_IS_EFFECT(self));
	g_return_if_fail(recipe != NULL);

	copy = lf_potion_recipe_copy(recipe);
	g_free(copy->effect_key);
	copy->effect_key = g_strdup(lf_effect_get_key(self));
	g_ptr_array_add(get_priv(self)->recipes, copy);
}

guint
lf_effect_get_potion_recipe_count(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return get_priv(self)->recipes->len;
}

const LfPotionRecipe *
lf_effect_get_potion_recipe(
	LfEffect *self,
	guint     index
){
	GPtrArray *recipes;

	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	recipes = get_priv(self)->recipes;
	if (index >= recipes->len)
		return NULL;
	return (const LfPotionRecipe *)g_ptr_array_index(recipes, index);
}

/* --- live state --- */

LfEffectManager *
lf_effect_get_manager(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return get_priv(self)->manager;
}

LfEntity *
lf_effect_get_entity(LfEffect *self)
{
	LfEffectManager *manager;

	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	manager = get_priv(self)->manager;
	return manager != NULL ? lf_effect_manager_get_entity(manager) : NULL;
}

LfEntity *
lf_effect_get_caster(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return get_priv(self)->caster;
}

LfLiveBundle *
lf_effect_get_bundle(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return get_priv(self)->bundle;
}

void
lf_effect_set_bundle(
	LfEffect     *self,
	LfLiveBundle *bundle
){
	g_return_if_fail(LF_IS_EFFECT(self));

	get_priv(self)->bundle = bundle;
}

gint
lf_effect_get_rounds_remaining(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return get_priv(self)->rounds;
}

void
lf_effect_set_rounds_remaining(
	LfEffect *self,
	gint      rounds
){
	g_return_if_fail(LF_IS_EFFECT(self));

	get_priv(self)->rounds = MAX(rounds, 0);
}

gboolean
lf_effect_get_chance_success(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);

	return get_priv(self)->chance_success;
}

gboolean
lf_effect_has_ended(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), TRUE);

	return get_priv(self)->ended;
}

gboolean
lf_effect_get_bypass_saving_throws(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);

	return get_priv(self)->bypass_saving_throws;
}

void
lf_effect_set_bypass_saving_throws(
	LfEffect *self,
	gboolean  bypass
){
	g_return_if_fail(LF_IS_EFFECT(self));

	get_priv(self)->bypass_saving_throws = bypass;
}

/* --- modifiers --- */

#define VALID_ATTRIBUTE(a) ((guint)(a) < LF_ATTRIBUTE_COUNT)
#define VALID_SKILL(s)     ((s) >= 0 && (s) < LF_SKILL_COUNT)
#define VALID_ELEMENT(e)   ((guint)(e) < LF_RESIST_ELEMENT_COUNT)

gint
lf_effect_get_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return VALID_ATTRIBUTE(attribute) ? get_priv(self)->stat_mods[attribute] : 0;
}

void
lf_effect_set_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         value
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ATTRIBUTE(attribute))
		get_priv(self)->stat_mods[attribute] = value;
}

void
lf_effect_change_stat_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ATTRIBUTE(attribute))
		get_priv(self)->stat_mods[attribute] += amount;
}

gint
lf_effect_get_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute
){
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return VALID_ATTRIBUTE(attribute) ? get_priv(self)->stat_max_mods[attribute] : 0;
}

void
lf_effect_set_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         value
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ATTRIBUTE(attribute))
		get_priv(self)->stat_max_mods[attribute] = value;
}

void
lf_effect_change_stat_max_mod(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ATTRIBUTE(attribute))
		get_priv(self)->stat_max_mods[attribute] += amount;
}

gint
lf_effect_get_skill_mod(
	LfEffect *self,
	LfSkill   skill
){
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return VALID_SKILL(skill) ? get_priv(self)->skill_mods[skill] : 0;
}

void
lf_effect_set_skill_mod(
	LfEffect *self,
	LfSkill   skill,
	gint      value
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_SKILL(skill))
		get_priv(self)->skill_mods[skill] = value;
}

void
lf_effect_change_skill_mod(
	LfEffect *self,
	LfSkill   skill,
	gint      amount
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_SKILL(skill))
		get_priv(self)->skill_mods[skill] += amount;
}

gint
lf_effect_get_resistance_mod(
	LfEffect        *self,
	LfResistElement  element
){
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return VALID_ELEMENT(element) ? get_priv(self)->resistance_mods[element] : 0;
}

void
lf_effect_set_resistance_mod(
	LfEffect        *self,
	LfResistElement  element,
	gint             value
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ELEMENT(element))
		get_priv(self)->resistance_mods[element] = value;
}

void
lf_effect_change_resistance_mod(
	LfEffect        *self,
	LfResistElement  element,
	gint             amount
){
	g_return_if_fail(LF_IS_EFFECT(self));

	if (VALID_ELEMENT(element))
		get_priv(self)->resistance_mods[element] += amount;
}

/* DFU HealAttributeDamage: a negative modifier moves towards 0, never past */
void
lf_effect_heal_attribute_damage(
	LfEffect    *self,
	LfAttribute  attribute,
	gint         amount
){
	LfEffectPrivate *priv;
	gint result;

	g_return_if_fail(LF_IS_EFFECT(self));

	if (amount < 0 || !VALID_ATTRIBUTE(attribute))
		return;
	priv = get_priv(self);
	result = priv->stat_mods[attribute] + amount;
	if (result > 0)
		result = 0;
	priv->stat_mods[attribute] = result;
}

void
lf_effect_cure_attribute_damage(LfEffect *self)
{
	LfEffectPrivate *priv;
	guint i;

	g_return_if_fail(LF_IS_EFFECT(self));

	priv = get_priv(self);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		if (priv->stat_mods[i] < 0)
			priv->stat_mods[i] = 0;
	}
}

void
lf_effect_heal_skill_damage(
	LfEffect *self,
	LfSkill   skill,
	gint      amount
){
	LfEffectPrivate *priv;
	gint result;

	g_return_if_fail(LF_IS_EFFECT(self));

	if (amount < 0 || !VALID_SKILL(skill))
		return;
	priv = get_priv(self);
	result = priv->skill_mods[skill] + amount;
	if (result > 0)
		result = 0;
	priv->skill_mods[skill] = result;
}

void
lf_effect_cure_skill_damage(LfEffect *self)
{
	LfEffectPrivate *priv;
	guint i;

	g_return_if_fail(LF_IS_EFFECT(self));

	priv = get_priv(self);
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if (priv->skill_mods[i] < 0)
			priv->skill_mods[i] = 0;
	}
}

gboolean
lf_effect_all_attributes_healed(LfEffect *self)
{
	LfEffectPrivate *priv;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT(self), TRUE);

	priv = get_priv(self);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		if (priv->stat_mods[i] < 0)
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_effect_all_skills_healed(LfEffect *self)
{
	LfEffectPrivate *priv;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT(self), TRUE);

	priv = get_priv(self);
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		if (priv->skill_mods[i] < 0)
			return FALSE;
	}
	return TRUE;
}

/* --- rolls --- */

gint
lf_effect_get_caster_level(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 1);

	return lf_magic_caster_level(get_priv(self)->caster, self);
}

/* DFU ChanceValue */
gint
lf_effect_get_chance_value(LfEffect *self)
{
	LfEffectPrivate *priv;
	gint per_level;

	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	priv = get_priv(self);
	per_level = MAX(priv->settings.chance_per_level, 1);
	return priv->settings.chance_base +
	       priv->settings.chance_plus * (lf_effect_get_caster_level(self) / per_level);
}

gboolean
lf_effect_roll_chance(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);

	return LF_EFFECT_GET_CLASS(self)->roll_chance(self);
}

/* an inclusive roll that tolerates reversed bounds */
static gint
roll_between(
	LfRandom *random,
	gint      low,
	gint      high
){
	if (high < low) {
		gint swap;

		swap = low;
		low = high;
		high = swap;
	}
	if (low == high)
		return low;
	return lf_random_range_inclusive(random, low, high);
}

/*
 * lf_effect_get_magnitude:
 * DFU GetMagnitude.  The saving throw (other targets only) uses the host
 * entity; "Save versus spell made." when it took a positive magnitude
 * to 0.
 */
gint
lf_effect_get_magnitude(LfEffect *self)
{
	LfEffectPrivate *priv;
	LfRandom *random;
	LfEntity *host;
	gint magnitude;
	gint initial;

	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	priv = get_priv(self);
	random = lf_effect_get_random_private(self);
	magnitude = 0;
	if (priv->props.support_magnitude) {
		gint base;
		gint plus;
		gint multiplier;

		base = roll_between(random, priv->settings.magnitude_base_min,
		                    priv->settings.magnitude_base_max);
		plus = roll_between(random, priv->settings.magnitude_plus_min,
		                    priv->settings.magnitude_plus_max);
		multiplier = lf_effect_get_caster_level(self) /
		             MAX(priv->settings.magnitude_per_level, 1);
		magnitude = base + plus * multiplier;
	}

	/* M11 (U11.4): specialisations, signature spells and mods may
	 * strengthen the rolled magnitude, before the target's saving throw */
	if (priv->props.support_magnitude) {
		LfHookEvent *event;

		event = lf_formula_hooks_begin(LF_HOOK_FORMULA_SPELL_MAGNITUDE);
		if (event != NULL) {
			LfEntity *caster;

			caster = lf_effect_get_caster(self);
			if (caster != NULL)
				lf_hook_event_set_object(event, "caster", G_OBJECT(caster));
			if (lf_effect_get_entity(self) != NULL)
				lf_hook_event_set_object(event, "target", G_OBJECT(lf_effect_get_entity(self)));
			lf_hook_event_set_boolean(event, "player", caster != NULL && LF_IS_PLAYER(caster));
			lf_hook_event_set_string(event, "effect", lf_effect_get_key(self));
			lf_hook_event_set_string(event, "school", priv->props.magic_skill >= 0 &&
			                         priv->props.magic_skill < LF_SKILL_COUNT
			                         ? lf_enum_to_nick(LF_TYPE_SKILL, (gint)priv->props.magic_skill)
			                         : "none");
			lf_hook_event_set_string(event, "spell", priv->bundle != NULL &&
			                         lf_live_bundle_get_name(priv->bundle) != NULL
			                         ? lf_live_bundle_get_name(priv->bundle) : "");
			/* finish once: it consumes the event */
			magnitude = lf_formula_hooks_finish_int(event, magnitude);
			magnitude = MAX(magnitude, 0);
		}
	}

	initial = magnitude;
	host = lf_effect_get_entity(self);
	if (priv->bundle != NULL && host != NULL &&
	    lf_live_bundle_get_target(priv->bundle) != LF_EFFECT_TARGET_CASTER)
		magnitude = lf_magic_modify_effect_amount(self, host, magnitude, random);
	if (initial > 0 && magnitude == 0 && priv->manager != NULL)
		lf_effect_manager_post_message(priv->manager, LF_MAGIC_MSG_SAVE_VERSUS_SPELL);
	return magnitude;
}

/* --- lifecycle --- */

void
lf_effect_start(
	LfEffect        *self,
	LfEffectManager *manager,
	LfEntity        *caster
){
	g_return_if_fail(LF_IS_EFFECT(self));
	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	LF_EFFECT_GET_CLASS(self)->start(self, manager, caster);
}

/* the base resume, then the effect's own data when the save has it */
void
lf_effect_resume(
	LfEffect        *self,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_EFFECT(self));
	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	LF_EFFECT_GET_CLASS(self)->resume(self, state, manager, caster);
	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return;
	data = g_variant_lookup_value(state, "data", G_VARIANT_TYPE_VARIANT);
	if (data != NULL) {
		g_autoptr(GVariant) inner = NULL;

		inner = g_variant_get_variant(data);
		if (!LF_EFFECT_GET_CLASS(self)->restore_data(self, inner, &error))
			g_warning("magic: effect '%s' could not restore its data: %s",
			          lf_effect_get_key(self), error->message);
	}
}

void
lf_effect_constant_effect(LfEffect *self)
{
	g_return_if_fail(LF_IS_EFFECT(self));

	LF_EFFECT_GET_CLASS(self)->constant_effect(self);
}

void
lf_effect_magic_round(LfEffect *self)
{
	g_return_if_fail(LF_IS_EFFECT(self));

	LF_EFFECT_GET_CLASS(self)->magic_round(self);
}

void
lf_effect_end(LfEffect *self)
{
	g_return_if_fail(LF_IS_EFFECT(self));

	LF_EFFECT_GET_CLASS(self)->end(self);
}

gint
lf_effect_remove_round(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), 0);

	return LF_EFFECT_GET_CLASS(self)->remove_round(self);
}

void
lf_effect_mark_ended(
	LfEffect *self,
	gboolean  ended
){
	g_return_if_fail(LF_IS_EFFECT(self));

	get_priv(self)->ended = ended;
}

/* --- enchantments --- */

GPtrArray *
lf_effect_get_enchantment_settings(LfEffect *self)
{
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return LF_EFFECT_GET_CLASS(self)->get_enchantment_settings(self);
}

/* DFU GetEnchantmentSettings(param): the custom parameter when given */
LfEnchantmentSettings *
lf_effect_find_enchantment_settings(
	LfEffect                 *self,
	const LfEnchantmentParam *param
){
	g_autoptr(GPtrArray) all = NULL;
	gboolean custom;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);
	g_return_val_if_fail(param != NULL, NULL);

	all = lf_effect_get_enchantment_settings(self);
	if (all == NULL)
		return NULL;
	custom = param->custom_param != NULL && param->custom_param[0] != '\0';
	for (i = 0; i < all->len; i++) {
		const LfEnchantmentSettings *s;

		s = (const LfEnchantmentSettings *)g_ptr_array_index(all, i);
		if (custom && g_strcmp0(param->custom_param, s->custom_param) == 0)
			return lf_enchantment_settings_copy(s);
		if (!custom && param->classic_param == s->classic_param)
			return lf_enchantment_settings_copy(s);
	}
	return NULL;
}

gboolean
lf_effect_enchantment_payload(
	LfEffect                 *self,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);
	g_return_val_if_fail(result != NULL, FALSE);

	memset(result, 0, sizeof(LfPayloadResult));
	return LF_EFFECT_GET_CLASS(self)->enchantment_payload(self, context, param, source, target,
	                                                      item, source_damage, result);
}

GPtrArray *
lf_effect_get_forced_enchantments(
	LfEffect                 *self,
	const LfEnchantmentParam *param
){
	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	return LF_EFFECT_GET_CLASS(self)->get_forced_enchantments(self, param);
}

gboolean
lf_effect_is_enchantment_exclusive_to(
	LfEffect                 *self,
	GPtrArray                *settings,
	const LfEnchantmentParam *param
){
	g_return_val_if_fail(LF_IS_EFFECT(self), FALSE);
	g_return_val_if_fail(settings != NULL, FALSE);

	return LF_EFFECT_GET_CLASS(self)->is_enchantment_exclusive_to(self, settings, param);
}

/* --- saves --- */

static GVariant *
int_array(
	const gint *values,
	guint       count
){
	return g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, values, count, sizeof(gint32));
}

GVariant *
lf_effect_save_state(LfEffect *self)
{
	LfEffectPrivate *priv;
	GVariantBuilder builder;
	GVariant *data;

	g_return_val_if_fail(LF_IS_EFFECT(self), NULL);

	priv = get_priv(self);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "key", g_variant_new_string(lf_effect_get_key(self)));
	g_variant_builder_add(&builder, "{sv}", "settings",
	                      lf_effect_settings_to_variant(&priv->settings));
	g_variant_builder_add(&builder, "{sv}", "rounds", g_variant_new_int32(priv->rounds));
	g_variant_builder_add(&builder, "{sv}", "chance-success",
	                      g_variant_new_boolean(priv->chance_success));
	g_variant_builder_add(&builder, "{sv}", "stat-mods",
	                      int_array(priv->stat_mods, LF_ATTRIBUTE_COUNT));
	g_variant_builder_add(&builder, "{sv}", "stat-max-mods",
	                      int_array(priv->stat_max_mods, LF_ATTRIBUTE_COUNT));
	g_variant_builder_add(&builder, "{sv}", "skill-mods",
	                      int_array(priv->skill_mods, LF_SKILL_COUNT));
	g_variant_builder_add(&builder, "{sv}", "resistance-mods",
	                      int_array(priv->resistance_mods, LF_RESIST_ELEMENT_COUNT));
	g_variant_builder_add(&builder, "{sv}", "variant-count",
	                      g_variant_new_int32(priv->variant_count));
	g_variant_builder_add(&builder, "{sv}", "variant", g_variant_new_int32(priv->current_variant));
	g_variant_builder_add(&builder, "{sv}", "ended", g_variant_new_boolean(priv->ended));
	if (LF_IS_INCUMBENT_EFFECT(self))
		g_variant_builder_add(&builder, "{sv}", "incumbent",
		                      g_variant_new_boolean(lf_incumbent_effect_is_incumbent(
		                              LF_INCUMBENT_EFFECT(self))));
	if (priv->param != NULL)
		g_variant_builder_add(&builder, "{sv}", "enchantment-param",
		                      g_variant_new("(is)", priv->param->classic_param,
		                                    priv->param->custom_param != NULL
		                                    ? priv->param->custom_param : ""));
	/* save_data may return a floating or a full reference: own it either way */
	data = LF_EFFECT_GET_CLASS(self)->save_data(self);
	if (data != NULL) {
		data = g_variant_take_ref(data);
		g_variant_builder_add(&builder, "{sv}", "data", g_variant_new_variant(data));
		g_variant_unref(data);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

const gchar *
lf_effect_state_get_key(GVariant *state)
{
	const gchar *key;

	g_return_val_if_fail(state != NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return NULL;
	if (!g_variant_lookup(state, "key", "&s", &key))
		return NULL;
	return key;
}
