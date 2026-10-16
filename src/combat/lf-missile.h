/*
 * lf-missile.h - a spell missile in flight
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0); flight and impact by U5.3 (m5-casting), following Daggerfall Unity's DaggerfallMissile.cs (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/design/m5-contract.org and docs/combat/spells.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MISSILE_H
#define LF_MISSILE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_MISSILE_SPEED:
 *
 * Metres per second (DFU `MovementSpeed`).
 */
#define LF_MISSILE_SPEED (25.0f)

/**
 * LF_MISSILE_RADIUS:
 *
 * Contact sphere radius in metres (DFU `ColliderRadius`).
 */
#define LF_MISSILE_RADIUS (0.45f)

/**
 * LF_MISSILE_EXPLOSION_RADIUS:
 *
 * Area effect radius in metres (DFU `ExplosionRadius`), also of area
 * around caster spells.
 */
#define LF_MISSILE_EXPLOSION_RADIUS (4.0f)

/**
 * LF_MISSILE_LIFESPAN:
 *
 * Seconds a missile flies without hitting anything (DFU
 * `LifespanInSeconds`).
 */
#define LF_MISSILE_LIFESPAN (8.0f)

/**
 * LF_MISSILE_POST_IMPACT_LIFESPAN:
 *
 * Seconds the impact animation stays (DFU `PostImpactLifespanInSeconds`).
 */
#define LF_MISSILE_POST_IMPACT_LIFESPAN (0.6f)

#define LF_TYPE_MISSILE (lf_missile_get_type())

G_DECLARE_FINAL_TYPE(LfMissile, lf_missile, LF, MISSILE, GObject)

/**
 * LfMissile:
 *
 * A spell missile (target at range, area at range) or the area pulse of
 * an area-around-caster spell: its bundle, caster (weak), engine-space
 * position and velocity, age, and whether it hit.  #LfSpellCast owns
 * and steps them; presentation draws them as element billboards with a
 * particle trail and an impact animation.
 */

/**
 * lf_missile_new:
 * @bundle: the payload (referenced)
 * @caster: (nullable): the caster (weak)
 * @origin: (array fixed-size=3): start, engine space
 * @direction: (array fixed-size=3): flight direction (normalized here)
 *
 * Returns: (transfer full): a missile of the bundle's element flying at
 *   %LF_MISSILE_SPEED
 */
LfMissile *
lf_missile_new(
	LfEffectBundle *bundle,
	LfEntity       *caster,
	const gfloat   *origin,
	const gfloat   *direction
);

/**
 * lf_missile_get_bundle:
 * @self: an #LfMissile
 *
 * Returns: (transfer none): the payload
 */
LfEffectBundle *
lf_missile_get_bundle(LfMissile *self);

/**
 * lf_missile_get_caster:
 * @self: an #LfMissile
 *
 * Returns: (transfer none) (nullable): the caster
 */
LfEntity *
lf_missile_get_caster(LfMissile *self);

/**
 * lf_missile_get_element:
 * @self: an #LfMissile
 *
 * Returns: the payload's element
 */
LfEffectElement
lf_missile_get_element(LfMissile *self);

/**
 * lf_missile_get_target:
 * @self: an #LfMissile
 *
 * Returns: the payload's target type
 */
LfEffectTarget
lf_missile_get_target(LfMissile *self);

/**
 * lf_missile_get_position:
 * @self: an #LfMissile
 * @out: (out caller-allocates) (array fixed-size=3): engine position
 */
void
lf_missile_get_position(
	LfMissile *self,
	gfloat    *out
);

/**
 * lf_missile_set_position:
 * @self: an #LfMissile
 * @position: (array fixed-size=3): engine position
 */
void
lf_missile_set_position(
	LfMissile    *self,
	const gfloat *position
);

/**
 * lf_missile_get_velocity:
 * @self: an #LfMissile
 * @out: (out caller-allocates) (array fixed-size=3): metres per second
 */
void
lf_missile_get_velocity(
	LfMissile *self,
	gfloat    *out
);

/**
 * lf_missile_get_age:
 * @self: an #LfMissile
 *
 * Returns: seconds since launch
 */
gfloat
lf_missile_get_age(LfMissile *self);

/**
 * lf_missile_has_impacted:
 * @self: an #LfMissile
 *
 * Returns: %TRUE after the impact (the payload was delivered)
 */
gboolean
lf_missile_has_impacted(LfMissile *self);

/**
 * lf_missile_is_finished:
 * @self: an #LfMissile
 *
 * Returns: %TRUE when the missile can go (lifespan over, or impact
 *   animation over)
 */
gboolean
lf_missile_is_finished(LfMissile *self);

/**
 * lf_missile_translate:
 * @self: an #LfMissile
 * @offset: (array fixed-size=3): the floating-origin shift
 */
void
lf_missile_translate(
	LfMissile    *self,
	const gfloat *offset
);

/**
 * lf_missile_step:
 * @self: an #LfMissile
 * @session: the session (collision world, entities)
 * @delta: seconds
 *
 * Moves the missile, sweeps its sphere against the collision world and
 * the entities (not its caster), and on contact or at the end of its
 * lifespan delivers the payload: one target, or every entity within
 * %LF_MISSILE_EXPLOSION_RADIUS for area at range (%LF_HOOK_SPELL_HIT
 * then lf_effect_manager_assign_bundle() each, through
 * lf_effect_manager_receive_spell()).  The sphere stops at the first
 * contact; the impact sound plays there.  At the end of its lifespan an
 * area at range missile bursts where it is and any other fizzles.
 * Without a session the missile flies straight and hits nothing.
 * Non-finite or non-positive @delta does nothing.
 */
void
lf_missile_step(
	LfMissile *self,
	LfSession *session,
	gfloat     delta
);

G_END_DECLS

#endif /* LF_MISSILE_H */
