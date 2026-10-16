/*
 * lf-effects-poisons.c - the Poisons effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Port of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Poisons/PoisonEffect.cs (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): one incumbent type with
 * twelve variants, the classic poisons Nux Vomica (128) .. Aegrotat
 * (139), keyed "Poison-<DFU name>" (lf_poison_get_effect_key()).
 *
 * A poison waits a few game minutes, then works once per game minute for
 * its duration (poisons.yaml), lowering health, fatigue, magicka or
 * attributes; drugs (Indulcet .. Aegrotat) also raise some.  When it has
 * run its course a drug's raised attributes fall back, and the poison
 * stays (its damage too) until every lowered attribute is healed or it
 * is cured.  It keeps one round forever until then.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-c-private.h"

#define POISON_VARIANTS (12)

#define LF_TYPE_POISON_EFFECT (lf_poison_effect_get_type())
G_DECLARE_FINAL_TYPE(LfPoisonEffect, lf_poison_effect, LF, POISON_EFFECT, LfIncumbentEffect)

struct _LfPoisonEffect {
	LfIncumbentEffect     parent_instance;

	guint32               last_minute;      /* classic minute of the last update */
	gint                  minutes_to_start;
	gint                  minutes_remaining;
	LfEffectsCPoisonState state;
	gint                  forced_rounds;
	gboolean              positive_stats_removed;
};

G_DEFINE_FINAL_TYPE(LfPoisonEffect, lf_poison_effect, LF_TYPE_INCUMBENT_EFFECT)

/* the poison of the current variant (DFU PoisonType) */
static LfPoison
poison_type(LfPoisonEffect *self)
{
	return (LfPoison)(LF_POISON_NUX_VOMICA + lf_effect_get_current_variant(LF_EFFECT(self)));
}

static gint
poison_index(LfPoisonEffect *self)
{
	return lf_effect_get_current_variant(LF_EFFECT(self));
}

static void
poison_set_forced(
	LfPoisonEffect *self,
	gint            rounds
){
	self->forced_rounds = rounds;
	lf_effect_set_rounds_remaining(LF_EFFECT(self), rounds);
}

/* DFU RoundsRemaining / RemoveRound: the poison keeps its forced round */
static gint
poison_remove_round(LfEffect *effect)
{
	LfPoisonEffect *self;

	self = LF_POISON_EFFECT(effect);
	lf_effect_set_rounds_remaining(effect, self->forced_rounds);
	return self->forced_rounds;
}

/* DFU SetVariantProperties: the variant's key, no icon */
static void
poison_set_variant(
	LfEffect *effect,
	gint      variant
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props,
	                             lf_poison_get_effect_key((LfPoison)(LF_POISON_NUX_VOMICA + variant)));
	props->show_spell_icon = FALSE;
}

/* the inclusive range of column @index of @row_min / @row_max */
static gint
roll_column(
	LfRandom    *random,
	const gchar *row_min,
	const gchar *row_max,
	gint         index
){
	g_autoptr(GArray) mins = NULL;
	g_autoptr(GArray) maxs = NULL;

	mins = lf_effects_c_table_ints("poisons", row_min);
	maxs = lf_effects_c_table_ints("poisons", row_max);
	if (index < 0 || (guint)index >= mins->len || (guint)index >= maxs->len) {
		g_critical("magic: poisons.yaml has no column %d in %s / %s", index, row_min, row_max);
		return 0;
	}
	return lf_random_range_inclusive(random, g_array_index(mins, gint, index),
	                                 g_array_index(maxs, gint, index));
}

/* DFU Start: the minute of poisoning, the wait and the duration */
static void
poison_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfPoisonEffect *self;
	LfRandom *random;

	LF_EFFECT_CLASS(lf_poison_effect_parent_class)->start(effect, manager, caster);
	self = LF_POISON_EFFECT(effect);
	poison_set_forced(self, self->forced_rounds);
	random = lf_effect_manager_get_random(manager);
	self->last_minute = lf_effects_c_classic_minute(manager);
	self->minutes_to_start = roll_column(random, "min-minutes-to-start", "max-minutes-to-start",
	                                     poison_index(self));
	self->minutes_remaining = roll_column(random, "min-rounds", "max-rounds", poison_index(self));
	g_debug("magic: %s poisoned (%s), starting in %d minutes, lasting %d minutes",
	        lf_entity_get_name(lf_effect_manager_get_entity(manager)), lf_effect_get_key(effect),
	        self->minutes_to_start, self->minutes_remaining);
}

/* a poison of a key per host: the same poison again changes nothing */
static void
poison_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

gboolean
lf_effects_c_poison_is_drug(LfEffect *effect)
{
	g_autoptr(GArray) drugs = NULL;
	guint i;

	if (!LF_IS_POISON_EFFECT(effect))
		return FALSE;
	drugs = lf_effects_c_table_ints("poisons", "drugs");
	for (i = 0; i < drugs->len; i++) {
		if (g_array_index(drugs, gint, i) == poison_index(LF_POISON_EFFECT(effect)))
			return TRUE;
	}
	return FALSE;
}

/* lowers health through the damage pipeline (source poison) */
static void
hurt(
	LfEntity *host,
	gint      amount
){
	if (amount > 0)
		lf_entity_damage(host, amount, LF_DAMAGE_SOURCE_POISON, NULL);
}

/* DFU IncrementPoisonEffects: one minute of the poison */
static void
poison_increment(LfPoisonEffect *self)
{
	LfEffect *effect;
	LfEffectManager *manager;
	LfEntity *host;
	LfRandom *random;

	effect = LF_EFFECT(self);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	if (manager == NULL || host == NULL)
		return;

	/* the countdown to the start */
	if (self->state == LF_EFFECTS_C_POISON_WAITING) {
		if (--self->minutes_to_start > 0)
			return;
		self->state = LF_EFFECTS_C_POISON_ACTIVE;
	}

	/* DFU Random.Range(int, int) excludes the upper bound */
	random = lf_effect_manager_get_random(manager);
	switch (poison_type(self)) {
	case LF_POISON_NUX_VOMICA:
		hurt(host, lf_random_range(random, 2, 12));
		break;
	case LF_POISON_ARSENIC:
		hurt(host, 2);
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_ENDURANCE, -1);
		break;
	case LF_POISON_MOONSEED:
		hurt(host, lf_random_range(random, 1, 10));
		break;
	case LF_POISON_DROTHWEED:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_STRENGTH, -lf_random_range(random, 5, 10));
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_AGILITY, -lf_random_range(random, 1, 5));
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_SPEED, -lf_random_range(random, 1, 5));
		break;
	case LF_POISON_SOMNALIUS:
		lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) -
		                            lf_random_range(random, 10, 100) * 64);
		break;
	case LF_POISON_PYRRHIC_ACID:
		hurt(host, lf_random_range(random, 1, 30));
		break;
	case LF_POISON_MAGEBANE:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_WILLPOWER, -lf_random_range(random, 1, 5));
		lf_entity_set_magicka(host, lf_entity_get_magicka(host) - lf_random_range(random, 5, 15));
		break;
	case LF_POISON_THYRWORT:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_WILLPOWER, -lf_random_range(random, 5, 20));
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_PERSONALITY,
		                          -lf_random_range(random, 10, 20));
		break;
	case LF_POISON_INDULCET:
		lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) -
		                            lf_random_range(random, 10, 100) * 64);
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_LUCK, lf_random_range(random, 4, 10));
		break;
	case LF_POISON_SURSUM:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_INTELLIGENCE,
		                          -lf_random_range(random, 10, 30));
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_STRENGTH, lf_random_range(random, 5, 20));
		break;
	case LF_POISON_QUAESTO_VIL:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_WILLPOWER, -lf_random_range(random, 1, 4));
		lf_entity_set_fatigue(host, lf_entity_get_fatigue(host) +
		                            lf_random_range(random, 5, 10) * 64);
		break;
	case LF_POISON_AEGROTAT:
		lf_effect_change_stat_mod(effect, LF_ATTRIBUTE_ENDURANCE, -lf_random_range(random, 1, 5));
		lf_entity_set_magicka(host, lf_entity_get_magicka(host) + lf_random_range(random, 5, 10));
		break;
	case LF_POISON_NONE:
	default:
		break;
	}

	if (lf_effect_manager_is_player(manager))
		lf_effect_manager_post_message(manager, LF_EFFECTS_C_MSG_SOMEWHAT_BAD);
	if (--self->minutes_remaining <= 0)
		self->state = LF_EFFECTS_C_POISON_COMPLETE;
}

/* DFU UpdatePoison: one increment per game minute passed */
static void
poison_update(LfPoisonEffect *self)
{
	guint32 now;
	gint passed;

	now = lf_effects_c_classic_minute(lf_effect_get_manager(LF_EFFECT(self)));
	passed = (gint)(now - self->last_minute);
	while (passed-- > 0 && self->minutes_remaining > 0 &&
	       self->state != LF_EFFECTS_C_POISON_COMPLETE)
		poison_increment(self);
	self->last_minute = now;
}

/* DFU CurePoison: no more rounds, the incumbency goes */
void
lf_effects_c_poison_cure(LfEffect *effect)
{
	LfPoisonEffect *self;

	if (!LF_IS_POISON_EFFECT(effect))
		return;
	self = LF_POISON_EFFECT(effect);
	poison_set_forced(self, 0);
	self->minutes_remaining = 0;
	self->state = LF_EFFECTS_C_POISON_COMPLETE;
	lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(self));
}

/*
 * DFU CompletePoison: a drug's raised attributes fall back; once every
 * attribute the poison lowered is healed it is cured.
 */
static void
poison_complete(LfPoisonEffect *self)
{
	LfEffect *effect;
	guint i;

	effect = LF_EFFECT(self);
	if (!self->positive_stats_removed && lf_effects_c_poison_is_drug(effect)) {
		for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
			if (lf_effect_get_stat_mod(effect, (LfAttribute)i) > 0)
				lf_effect_set_stat_mod(effect, (LfAttribute)i, 0);
		}
		self->positive_stats_removed = TRUE;
	}
	if (lf_effect_all_attributes_healed(effect))
		lf_effects_c_poison_cure(effect);
}

static void
poison_magic_round(LfEffect *effect)
{
	LfPoisonEffect *self;

	LF_EFFECT_CLASS(lf_poison_effect_parent_class)->magic_round(effect);
	self = LF_POISON_EFFECT(effect);
	if (self->state != LF_EFFECTS_C_POISON_COMPLETE)
		poison_update(self);
	else
		poison_complete(self);
}

/* DFU SaveData_v1 */
static GVariant *
poison_save_data(LfEffect *effect)
{
	LfPoisonEffect *self;

	self = LF_POISON_EFFECT(effect);
	return g_variant_new("(uiiiib)", self->last_minute, self->minutes_to_start,
	                     self->minutes_remaining, (gint32)self->state, self->forced_rounds,
	                     self->positive_stats_removed);
}

static gboolean
poison_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfPoisonEffect *self;
	gint32 state;
	gint32 forced;

	self = LF_POISON_EFFECT(effect);
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(uiiiib)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "poison data is not (uiiiib)");
		return FALSE;
	}
	g_variant_get(data, "(uiiiib)", &self->last_minute, &self->minutes_to_start,
	              &self->minutes_remaining, &state, &forced, &self->positive_stats_removed);
	self->state = (LfEffectsCPoisonState)CLAMP(state, LF_EFFECTS_C_POISON_WAITING,
	                                           LF_EFFECTS_C_POISON_COMPLETE);
	poison_set_forced(self, CLAMP(forced, 0, 1));
	return TRUE;
}

static void
lf_poison_effect_class_init(LfPoisonEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = poison_start;
	effect_class->magic_round = poison_magic_round;
	effect_class->remove_round = poison_remove_round;
	effect_class->set_variant = poison_set_variant;
	effect_class->save_data = poison_save_data;
	effect_class->restore_data = poison_restore_data;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = poison_add_state;
}

/* DFU SetProperties: twelve variants, variant 0 Nux Vomica */
static void
lf_poison_effect_init(LfPoisonEffect *self)
{
	self->forced_rounds = 1;
	self->state = LF_EFFECTS_C_POISON_WAITING;
	lf_effect_set_variant_count(LF_EFFECT(self), POISON_VARIANTS);
	poison_set_variant(LF_EFFECT(self), 0);
}

LfEffectsCPoisonState
lf_effects_c_poison_get_state(LfEffect *effect)
{
	if (!LF_IS_POISON_EFFECT(effect))
		return LF_EFFECTS_C_POISON_COMPLETE;
	return LF_POISON_EFFECT(effect)->state;
}

gint
lf_effects_c_poison_get_minutes(LfEffect *effect)
{
	LfPoisonEffect *self;

	if (!LF_IS_POISON_EFFECT(effect))
		return 0;
	self = LF_POISON_EFFECT(effect);
	switch (self->state) {
	case LF_EFFECTS_C_POISON_WAITING:
		return self->minutes_to_start;
	case LF_EFFECTS_C_POISON_ACTIVE:
		return self->minutes_remaining;
	case LF_EFFECTS_C_POISON_COMPLETE:
	default:
		return 0;
	}
}

void
lf_effects_register_poisons(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, LF_TYPE_POISON_EFFECT);
}
