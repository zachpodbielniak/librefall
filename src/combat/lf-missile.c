/*
 * lf-missile.c - a spell missile in flight
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0): the record (payload, caster, position, velocity,
 * age) is real; lf_missile_step() is a stub that only flies straight and
 * ages ("M5 contract stub: U5.3 implements it": collision, impact,
 * delivery, following Daggerfall Unity's DaggerfallMissile.cs, MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

#include <math.h>

struct _LfMissile {
	GObject         parent_instance;

	LfEffectBundle *bundle;      /* owned */
	LfEntity       *caster;      /* weak */
	gfloat          position[3];
	gfloat          velocity[3];
	gfloat          age;
	gfloat          impact_age;  /* age at impact, < 0 before */
};

G_DEFINE_FINAL_TYPE(LfMissile, lf_missile, G_TYPE_OBJECT)

static void
lf_missile_dispose(GObject *object)
{
	LfMissile *self;

	self = LF_MISSILE(object);
	g_clear_object(&self->bundle);
	g_clear_weak_pointer(&self->caster);
	G_OBJECT_CLASS(lf_missile_parent_class)->dispose(object);
}

static void
lf_missile_class_init(LfMissileClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_missile_dispose;
}

static void
lf_missile_init(LfMissile *self)
{
	self->impact_age = -1.0f;
}

LfMissile *
lf_missile_new(
	LfEffectBundle *bundle,
	LfEntity       *caster,
	const gfloat   *origin,
	const gfloat   *direction
){
	LfMissile *self;
	gfloat length;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), NULL);
	g_return_val_if_fail(caster == NULL || LF_IS_ENTITY(caster), NULL);
	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	self = (LfMissile *)g_object_new(LF_TYPE_MISSILE, NULL);
	self->bundle = (LfEffectBundle *)g_object_ref(bundle);
	g_set_weak_pointer(&self->caster, caster);
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	for (i = 0; i < 3; i++) {
		self->position[i] = origin[i];
		self->velocity[i] = length > 0.0f ? direction[i] / length * LF_MISSILE_SPEED : 0.0f;
	}
	return self;
}

LfEffectBundle *
lf_missile_get_bundle(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), NULL);

	return self->bundle;
}

LfEntity *
lf_missile_get_caster(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), NULL);

	return self->caster;
}

LfEffectElement
lf_missile_get_element(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), LF_EFFECT_ELEMENT_NONE);

	return lf_effect_bundle_get_settings(self->bundle)->element;
}

LfEffectTarget
lf_missile_get_target(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), LF_EFFECT_TARGET_NONE);

	return lf_effect_bundle_get_settings(self->bundle)->target;
}

void
lf_missile_get_position(
	LfMissile *self,
	gfloat    *out
){
	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(out != NULL);

	out[0] = self->position[0];
	out[1] = self->position[1];
	out[2] = self->position[2];
}

void
lf_missile_set_position(
	LfMissile    *self,
	const gfloat *position
){
	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(position != NULL);

	self->position[0] = position[0];
	self->position[1] = position[1];
	self->position[2] = position[2];
}

void
lf_missile_get_velocity(
	LfMissile *self,
	gfloat    *out
){
	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(out != NULL);

	out[0] = self->velocity[0];
	out[1] = self->velocity[1];
	out[2] = self->velocity[2];
}

gfloat
lf_missile_get_age(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), 0.0f);

	return self->age;
}

gboolean
lf_missile_has_impacted(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), FALSE);

	return self->impact_age >= 0.0f;
}

gboolean
lf_missile_is_finished(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), TRUE);

	if (self->impact_age >= 0.0f)
		return self->age - self->impact_age >= LF_MISSILE_POST_IMPACT_LIFESPAN;
	return self->age >= LF_MISSILE_LIFESPAN;
}

void
lf_missile_translate(
	LfMissile    *self,
	const gfloat *offset
){
	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(offset != NULL);

	self->position[0] += offset[0];
	self->position[1] += offset[1];
	self->position[2] += offset[2];
}

/* M5 contract stub: U5.3 implements it (straight flight, no collision) */
void
lf_missile_step(
	LfMissile *self,
	LfSession *session,
	gfloat     delta
){
	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	self->age += delta;
	if (self->impact_age >= 0.0f)
		return;
	self->position[0] += self->velocity[0] * delta;
	self->position[1] += self->velocity[1] * delta;
	self->position[2] += self->velocity[2] * delta;
}
