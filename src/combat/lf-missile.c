/*
 * lf-missile.c - a spell missile in flight
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The record (payload, caster, position, velocity, age) and the flight:
 * every step sweeps the missile's sphere (LF_MISSILE_RADIUS) along its
 * displacement against the collision world's solid surfaces and the
 * living entities (not its caster; the player too, who is not one of the
 * entity manager's), stops at the first contact and delivers the
 * payload there: the entity hit for a single target, every entity
 * within LF_MISSILE_EXPLOSION_RADIUS for an area at range (its caster
 * included, as DFU's DoAreaOfEffect).  A missile that hits nothing
 * expires after LF_MISSILE_LIFESPAN; an area at range spell explodes
 * where it is then.  After an impact the missile stays
 * LF_MISSILE_POST_IMPACT_LIFESPAN for the impact animation.
 *
 * Ported from Daggerfall Unity's DaggerfallMissile.cs (FixedUpdate,
 * DoCollision, DoAreaOfEffect, AssignPayloadToTargets, PlayImpactSound;
 * MIT License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/licenses.org and docs/combat/spells.org.
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"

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

gfloat
lf_missile_get_impact_age_private(LfMissile *self)
{
	g_return_val_if_fail(LF_IS_MISSILE(self), -1.0f);

	return self->impact_age;
}

/* receive_spell on everyone of @targets: spell-hit, then the bundle */
static guint
deliver(
	LfMissile *self,
	GPtrArray *targets
){
	guint delivered;
	guint i;

	delivered = 0;
	for (i = 0; i < targets->len; i++) {
		LfEntity *entity;

		entity = LF_ENTITY(g_ptr_array_index(targets, i));
		if (lf_entity_is_dead(entity) && lf_entity_get_corpse_health(entity) <= 0)
			continue;
		lf_effect_manager_receive_spell(lf_entity_get_effects(entity), self->bundle);
		delivered++;
	}
	return delivered;
}

/*
 * DFU DoCollision + the impact branch of Update: the flight ends here,
 * the impact sound plays at the point (the prefab's ImpactSound), and
 * AssignPayloadToTargets hands the bundle to the target(s).
 */
guint
lf_missile_impact_private(
	LfMissile *self,
	LfSession *session,
	LfEntity  *target,
	LfEntity  *exclude
){
	g_autoptr(LfMissile) hold = NULL;
	g_autoptr(GPtrArray) targets = NULL;
	LfEffectTarget type;
	gint clip;

	g_return_val_if_fail(LF_IS_MISSILE(self), 0);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), 0);
	g_return_val_if_fail(target == NULL || LF_IS_ENTITY(target), 0);

	if (self->impact_age >= 0.0f)
		return 0;
	hold = (LfMissile *)g_object_ref(self);
	self->impact_age = self->age;
	self->velocity[0] = 0.0f;
	self->velocity[1] = 0.0f;
	self->velocity[2] = 0.0f;

	clip = lf_casting_impact_sound(lf_missile_get_element(self));
	if (session != NULL && clip >= 0)
		lf_session_play_sound(session, clip, self->position, 1.0f);

	type = lf_missile_get_target(self);
	if (type == LF_EFFECT_TARGET_AREA_AT_RANGE || type == LF_EFFECT_TARGET_AREA_AROUND_CASTER) {
		targets = lf_casting_area_targets(session, self->position, LF_MISSILE_EXPLOSION_RADIUS,
		                                  exclude);
		/* M7 parity: the player's burst reaches the townsfolk too */
		lf_casting_hit_townsfolk_around(session, self->bundle, self->caster, self->position,
		                                LF_MISSILE_EXPLOSION_RADIUS);
	} else {
		targets = g_ptr_array_new_with_free_func(g_object_unref);
		if (target != NULL && target != exclude)
			g_ptr_array_add(targets, g_object_ref(target));
	}
	return deliver(self, targets);
}

/*
 * DFU FixedUpdate: the sphere sweeps one step's displacement plus its
 * radius; on contact the centre stops at the contact distance.  A
 * missile without a session flies straight (nothing to hit).
 */
void
lf_missile_step(
	LfMissile *self,
	LfSession *session,
	gfloat     delta
){
	g_autoptr(LfMissile) hold = NULL;
	LfEntity *hit_entity;
	gfloat direction[3];
	gfloat speed;
	gfloat travel;
	gfloat entity_distance;
	gfloat wall;
	gfloat stop;
	guint i;

	g_return_if_fail(LF_IS_MISSILE(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	hold = (LfMissile *)g_object_ref(self);
	self->age += delta;
	if (self->impact_age >= 0.0f)
		return;

	/* --- this step's travel along the unit direction --- */
	speed = sqrtf(self->velocity[0] * self->velocity[0] + self->velocity[1] * self->velocity[1] +
	              self->velocity[2] * self->velocity[2]);
	travel = speed * delta;
	for (i = 0; i < 3; i++)
		direction[i] = speed > 0.0f ? self->velocity[i] / speed : 0.0f;

	/* --- contact: the nearest of the world and the entities --- */
	hit_entity = NULL;
	wall = G_MAXFLOAT;
	entity_distance = 0.0f;
	if (session != NULL && travel > 0.0f)
		hit_entity = lf_casting_sweep(session, self->position, direction, LF_MISSILE_RADIUS,
		                              travel, self->caster, &entity_distance, &wall);
	/* M7 parity: the player's missiles stop at a walking townsperson
	 * nearer than the rest (DFU's people have colliders) */
	if (session != NULL && travel > 0.0f && self->caster != NULL &&
	    lf_casting_is_player(session, self->caster)) {
		LfNpc *npc;
		gfloat npc_distance;

		npc = lf_casting_sweep_townsperson(session, self->position, direction,
		                                   hit_entity != NULL ? entity_distance : MIN(wall, travel),
		                                   &npc_distance);
		if (npc != NULL) {
			g_autoptr(LfNpc) hold_npc = (LfNpc *)g_object_ref(npc);

			for (i = 0; i < 3; i++)
				self->position[i] += direction[i] * npc_distance;
			lf_missile_impact_private(self, session, NULL, NULL);
			/* a single target's payload is the person's */
			if (lf_missile_get_target(self) == LF_EFFECT_TARGET_SINGLE_AT_RANGE)
				lf_casting_hit_townsperson(session, self->bundle, self->caster, hold_npc);
			return;
		}
	}
	if (hit_entity != NULL || wall <= travel) {
		stop = hit_entity != NULL ? entity_distance : wall;
		for (i = 0; i < 3; i++)
			self->position[i] += direction[i] * stop;
		lf_missile_impact_private(self, session, hit_entity, NULL);
		return;
	}
	for (i = 0; i < 3; i++)
		self->position[i] += direction[i] * travel;

	/* --- out of time: areas burst where they are, the rest fizzle --- */
	if (self->age >= LF_MISSILE_LIFESPAN &&
	    lf_missile_get_target(self) == LF_EFFECT_TARGET_AREA_AT_RANGE)
		lf_missile_impact_private(self, session, NULL, NULL);
}
