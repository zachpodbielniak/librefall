/*
 * lf-poise.c - poise and the stagger
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Re-derived from Daggerfall Online's TELL1 poise
 * (src/ai/tells.js, MIT License, Copyright (c) 2026 Lattymoy): the
 * weight classes by DFU's classic weight, the blow classes by weapon
 * kind, the stagger times by weight class, the stagger's damage factor
 * and its immunity.  Daggerfall Online keeps its meter for wind-ups
 * only; librefall's runs all the time (the roadmap's "hits reduce
 * poise"), with a larger share of health and a regeneration so a
 * stagger takes a flurry, not one blow.  See docs/combat/poise.org and
 * docs/licenses.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <math.h>

#define POISE_DATA_KEY "lf-poise"

/* DFO TELL: weight class bounds in classic units */
#define WEIGHT_MEDIUM  (200.0f)
#define WEIGHT_HEAVY   (700.0f)
#define WEIGHT_MASSIVE (1500.0f)

/* librefall: the meter as a share of maximum health, its floor, and the
 * stagger time per weight class (light, medium, heavy, massive) */
static const gfloat class_share[4]   = { 0.35f, 0.5f, 0.65f, 0.8f };
static const gfloat class_floor[4]   = { 6.0f, 10.0f, 16.0f, 60.0f };
static const gfloat class_stagger[4] = { 1.2f, 1.0f, 0.8f, 0.6f };

/* DFO TELL: blow weights by weapon kind */
#define K_BLUNT       (1.5f)
#define K_AXE         (1.25f)
#define K_LONG_BLADE  (1.0f)
#define K_SHORT_BLADE (0.7f)
#define K_HANDS       (0.6f)
#define K_CLAWS       (1.0f)
#define K_TWO_HANDED  (1.15f)
#define K_ARROW       (0.5f)

struct _LfPoise {
	GObject   parent_instance;

	LfEntity *entity;          /* weak: the entity owns its poise */
	gfloat    value;
	gboolean  full;            /* value tracks the maximum until the first blow */
	gfloat    since_blow;      /* seconds since the last blow */
	gfloat    stagger;         /* seconds left */
	gfloat    immune;          /* seconds of immunity left after a stagger */
};

G_DEFINE_FINAL_TYPE(LfPoise, lf_poise, G_TYPE_OBJECT)

enum {
	SIGNAL_STAGGERED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_poise_dispose(GObject *object)
{
	LfPoise *self;

	self = LF_POISE(object);
	g_clear_weak_pointer(&self->entity);
	G_OBJECT_CLASS(lf_poise_parent_class)->dispose(object);
}

static void
lf_poise_class_init(LfPoiseClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_poise_dispose;

	/**
	 * LfPoise::staggered:
	 * @self: the poise
	 * @seconds: how long the stagger lasts
	 *
	 * A stagger started (a broken meter or a stun bash).
	 */
	signals[SIGNAL_STAGGERED] = g_signal_new("staggered", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, G_TYPE_FLOAT);
}

static void
lf_poise_init(LfPoise *self)
{
	self->full = TRUE;
	self->since_blow = LF_POISE_REGEN_DELAY;
}

/*
 * weight_class:
 * 0 .. 3 (light .. massive) for an enemy by its classic weight; the
 * player and other entities are medium.
 */
static guint
weight_class(LfEntity *entity)
{
	gfloat weight;

	/* the player, other entities and bare enemies without a definition */
	if (entity == NULL || !LF_IS_ENEMY(entity) || lf_enemy_get_definition(LF_ENEMY(entity)) == NULL)
		return 1;
	weight = lf_enemy_ai_classic_weight_private(LF_ENEMY(entity));
	if (weight >= WEIGHT_MASSIVE)
		return 3;
	if (weight >= WEIGHT_HEAVY)
		return 2;
	if (weight >= WEIGHT_MEDIUM)
		return 1;
	return 0;
}

LfPoise *
lf_poise_get_for(LfEntity *entity)
{
	LfPoise *self;

	g_return_val_if_fail(LF_IS_ENTITY(entity), NULL);

	self = (LfPoise *)g_object_get_data(G_OBJECT(entity), POISE_DATA_KEY);
	if (self != NULL)
		return self;
	self = (LfPoise *)g_object_new(LF_TYPE_POISE, NULL);
	g_set_weak_pointer(&self->entity, entity);
	g_object_set_data_full(G_OBJECT(entity), POISE_DATA_KEY, self, g_object_unref);
	return self;
}

LfPoise *
lf_poise_peek(LfEntity *entity)
{
	g_return_val_if_fail(LF_IS_ENTITY(entity), NULL);

	return (LfPoise *)g_object_get_data(G_OBJECT(entity), POISE_DATA_KEY);
}

/* the full meter: the player's from its attributes, an enemy's from its health */
gfloat
lf_poise_get_max(LfPoise *self)
{
	guint klass;
	gfloat max;

	g_return_val_if_fail(LF_IS_POISE(self), 1.0f);

	if (self->entity == NULL)
		return 1.0f;
	if (LF_IS_PLAYER(self->entity))
		return 15.0f + 0.25f * (gfloat)lf_entity_get_attribute(self->entity, LF_ATTRIBUTE_ENDURANCE) +
		       0.15f * (gfloat)lf_entity_get_attribute(self->entity, LF_ATTRIBUTE_STRENGTH);
	klass = weight_class(self->entity);
	max = class_share[klass] * (gfloat)lf_entity_get_max_health(self->entity);
	return MAX(max, class_floor[klass]);
}

gfloat
lf_poise_get_value(LfPoise *self)
{
	gfloat max;

	g_return_val_if_fail(LF_IS_POISE(self), 0.0f);

	max = lf_poise_get_max(self);
	if (self->full)
		return max;
	return CLAMP(self->value, 0.0f, max);
}

gfloat
lf_poise_get_stagger_seconds(LfPoise *self)
{
	g_return_val_if_fail(LF_IS_POISE(self), 0.0f);

	if (self->entity != NULL && LF_IS_PLAYER(self->entity))
		return LF_POISE_PLAYER_STAGGER;
	return class_stagger[weight_class(self->entity)];
}

gboolean
lf_poise_stagger(
	LfPoise *self,
	gfloat   seconds
){
	g_return_val_if_fail(LF_IS_POISE(self), FALSE);

	if (self->stagger > 0.0f || self->immune > 0.0f)
		return FALSE;
	if (self->entity == NULL || lf_entity_is_dead(self->entity))
		return FALSE;
	if (!isfinite(seconds) || seconds <= 0.0f)
		seconds = lf_poise_get_stagger_seconds(self);
	self->stagger = seconds;
	/* the meter is whole again once it broke */
	self->full = TRUE;
	g_signal_emit(self, signals[SIGNAL_STAGGERED], 0, seconds);
	return TRUE;
}

gboolean
lf_poise_wear(
	LfPoise *self,
	gfloat   amount
){
	gfloat value;

	g_return_val_if_fail(LF_IS_POISE(self), FALSE);

	if (!isfinite(amount) || amount <= 0.0f)
		return FALSE;
	value = lf_poise_get_value(self) - amount;
	self->full = FALSE;
	self->since_blow = 0.0f;
	/* a staggered or immune entity's meter does not move */
	if (self->stagger > 0.0f || self->immune > 0.0f) {
		self->full = TRUE;
		return FALSE;
	}
	if (value > 0.0f) {
		self->value = value;
		return FALSE;
	}
	return lf_poise_stagger(self, 0.0f);
}

gboolean
lf_poise_is_staggered(LfPoise *self)
{
	g_return_val_if_fail(LF_IS_POISE(self), FALSE);

	return self->stagger > 0.0f;
}

gfloat
lf_poise_get_stagger_remaining(LfPoise *self)
{
	g_return_val_if_fail(LF_IS_POISE(self), 0.0f);

	return MAX(self->stagger, 0.0f);
}

gboolean
lf_poise_is_immune(LfPoise *self)
{
	g_return_val_if_fail(LF_IS_POISE(self), FALSE);

	return self->stagger > 0.0f || self->immune > 0.0f;
}

/*
 * lf_poise_update:
 * The stagger runs out into its immunity; the meter regenerates after
 * the delay and turns "full" (tracking a changing maximum) once whole.
 */
void
lf_poise_update(
	LfPoise *self,
	gfloat   delta
){
	gfloat max;

	g_return_if_fail(LF_IS_POISE(self));

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	if (self->stagger > 0.0f) {
		self->stagger -= delta;
		if (self->stagger <= 0.0f) {
			self->stagger = 0.0f;
			self->immune = LF_POISE_STAGGER_IMMUNE;
		}
		return;
	}
	self->immune = MAX(self->immune - delta, 0.0f);
	self->since_blow += delta;
	if (self->full || self->since_blow < LF_POISE_REGEN_DELAY)
		return;
	max = lf_poise_get_max(self);
	self->value += max * LF_POISE_REGEN_RATE * delta;
	if (self->value >= max)
		self->full = TRUE;
}

void
lf_poise_reset(LfPoise *self)
{
	g_return_if_fail(LF_IS_POISE(self));

	self->full = TRUE;
	self->stagger = 0.0f;
	self->immune = 0.0f;
	self->since_blow = LF_POISE_REGEN_DELAY;
}

/* a monster's own blow weighs by its mass (DFO's claws, librefall's mass) */
static gfloat
monster_weight(LfEntity *attacker)
{
	guint klass;

	klass = weight_class(attacker);
	if (klass == 3)
		return K_CLAWS * 1.5f;
	if (klass == 2)
		return K_CLAWS * 1.25f;
	return K_CLAWS;
}

gfloat
lf_poise_blow_weight(
	LfEntity *attacker,
	LfItem   *weapon,
	gboolean  ranged
){
	LfItemTemplateTable *templates;
	LfSkill skill;
	gfloat weight;

	if (ranged)
		return K_ARROW;
	if (weapon == NULL) {
		if (attacker != NULL && lf_entity_get_kind(attacker) == LF_ENTITY_KIND_MONSTER)
			return monster_weight(attacker);
		return K_HANDS;
	}
	g_return_val_if_fail(LF_IS_ITEM(weapon), 1.0f);

	templates = lf_item_get_templates(weapon);
	skill = templates != NULL ? lf_item_template_table_get_skill(templates, lf_item_get_template_index(weapon))
	                          : LF_SKILL_NONE;
	switch (skill) {
	case LF_SKILL_BLUNT_WEAPON:
		weight = K_BLUNT;
		break;
	case LF_SKILL_AXE:
		weight = K_AXE;
		break;
	case LF_SKILL_LONG_BLADE:
		weight = K_LONG_BLADE;
		break;
	case LF_SKILL_SHORT_BLADE:
		weight = K_SHORT_BLADE;
		break;
	case LF_SKILL_ARCHERY:
		return K_ARROW;
	case LF_SKILL_HAND_TO_HAND:
		weight = K_HANDS;
		break;
	default:
		weight = K_LONG_BLADE;
		break;
	}
	if (lf_item_is_two_handed(weapon))
		weight *= K_TWO_HANDED;
	return weight;
}

gboolean
lf_poise_apply_blow(
	LfEntity *target,
	LfEntity *attacker,
	LfItem   *weapon,
	gint      damage,
	gboolean  ranged,
	gfloat    scale
){
	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);

	if (damage <= 0 || lf_entity_is_dead(target) || !isfinite(scale) || scale <= 0.0f)
		return FALSE;
	return lf_poise_wear(lf_poise_get_for(target),
	                     (gfloat)damage * lf_poise_blow_weight(attacker, weapon, ranged) * scale);
}

gboolean
lf_poise_apply_spell(
	LfEntity *target,
	gint      damage
){
	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);

	if (damage <= 0 || lf_entity_is_dead(target))
		return FALSE;
	return lf_poise_wear(lf_poise_get_for(target), (gfloat)damage * LF_POISE_SPELL_WEIGHT);
}

gfloat
lf_poise_damage_scale(LfEntity *entity)
{
	return lf_poise_entity_is_staggered(entity) ? LF_POISE_STAGGER_TAKEN : 1.0f;
}

gboolean
lf_poise_entity_is_staggered(LfEntity *entity)
{
	LfPoise *poise;

	if (entity == NULL || !LF_IS_ENTITY(entity))
		return FALSE;
	poise = lf_poise_peek(entity);
	return poise != NULL && lf_poise_is_staggered(poise);
}
