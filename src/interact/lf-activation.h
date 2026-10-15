/*
 * lf-activation.h - what the player's "activate" does
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.5 (interaction), porting
 * Daggerfall Unity's PlayerActivate (MIT).  See
 * docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTIVATION_H
#define LF_ACTIVATION_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "world/lf-world.h"
#include "interact/lf-action-system.h"

G_BEGIN_DECLS

/**
 * LF_ACTIVATION_RAY_DISTANCE:
 *
 * Length of the activation ray: classic's farthest view distance (3072
 * Daggerfall units), so info mode can describe distant things.
 */
#define LF_ACTIVATION_RAY_DISTANCE (3072.0f * 0.025f)

/**
 * LF_ACTIVATION_DEFAULT_DISTANCE:
 *
 * Reach for action objects, doors and treasure (128 Daggerfall units).
 */
#define LF_ACTIVATION_DEFAULT_DISTANCE (128.0f * 0.025f)

/**
 * LF_ACTIVATION_DOOR_DISTANCE:
 *
 * Reach for building and dungeon doors (128 Daggerfall units).
 */
#define LF_ACTIVATION_DOOR_DISTANCE (128.0f * 0.025f)

/**
 * LF_ACTIVATION_NPC_DISTANCE:
 *
 * Reach for talking to people (256 Daggerfall units; M6).
 */
#define LF_ACTIVATION_NPC_DISTANCE (256.0f * 0.025f)

/**
 * LfActivationResult:
 * @outcome: what happened
 * @hit: whether the ray hit anything
 * @distance: distance to the hit
 * @position: (array fixed-size=3): hit point, engine space
 * @object_load_id: load id of the scene object hit, or
 *   %LF_SCENE_OBJECT_LOAD_ID_NONE
 * @object_kind: kind of the object hit (meaningful with an object)
 *
 * Result of lf_activation_activate().  Plain value type.
 */
typedef struct {
	LfActivationOutcome outcome;
	gboolean            hit;
	gfloat              distance;
	gfloat              position[3];
	guint64             object_load_id;
	LfSceneObjectKind   object_kind;
} LfActivationResult;

#define LF_TYPE_ACTIVATION (lf_activation_get_type())

G_DECLARE_FINAL_TYPE(LfActivation, lf_activation, LF, ACTIVATION, GObject)

/**
 * LfActivation:
 *
 * The activate action (default key E): casts a ray of
 * %LF_ACTIVATION_RAY_DISTANCE from the eye along the view direction
 * through #LfWorld's collision, then:
 *
 * 1. emits %LF_HOOK_ACTIVATE (consumable) with "mode" (#LfActivationMode
 *    nick), "hit" (bool), "distance", "x", "y", "z" (doubles) and, when
 *    an object was hit, "load-id" (int), "object-kind" (nick),
 *    "model-id" (int) and for building doors "block-x", "block-y",
 *    "record", "door-index" (ints).  A handler returning %TRUE consumes
 *    the activation: nothing else happens
 *    (%LF_ACTIVATION_OUTCOME_CONSUMED);
 * 2. otherwise the default behaviour by target, within reach:
 *    - action door: lf_action_system_toggle_door() (locked: message);
 *    - action object: lf_action_system_trigger();
 *    - building door (static door with #LfBuildingKey, exterior): emits
 *      %LF_HOOK_ENTER_BUILDING (decision; "building-name",
 *      "building-type", "hour", "block-x", "block-y", "record",
 *      "door-index"; default allow in M2, opening hours come with M6)
 *      and calls lf_world_enter_building() when allowed;
 *    - interior exit door or dungeon exit door: lf_world_exit_interior();
 *    - ladder (%LF_COLLISION_TAG_LADDER): moves the player to the
 *      nearest ladder top/bottom marker;
 *    - info mode: describes the target (%LF_ACTIVATION_OUTCOME_INFO).
 *
 * Owned by #LfSession; single-threaded.
 */

/**
 * LfActivation::message:
 * @self: the #LfActivation
 * @text: a player-facing message ("This door is locked.", info mode text)
 *
 * Forwarded by #LfSession to #LfSession::message.
 */

/**
 * lf_activation_new:
 * @config: the configuration
 * @hooks: bus for %LF_HOOK_ACTIVATE and %LF_HOOK_ENTER_BUILDING
 * @world: the world (collision, transitions)
 * @actions: the action system (doors, action chains)
 *
 * Returns: (transfer full): a new activation in %LF_ACTIVATION_MODE_GRAB
 */
LfActivation *
lf_activation_new(
	LfConfig       *config,
	LfHookBus      *hooks,
	LfWorld        *world,
	LfActionSystem *actions
);

/**
 * lf_activation_get_mode:
 * @self: an #LfActivation
 *
 * Returns: the current activation mode
 */
LfActivationMode
lf_activation_get_mode(LfActivation *self);

/**
 * lf_activation_set_mode:
 * @self: an #LfActivation
 * @mode: the new mode
 */
void
lf_activation_set_mode(
	LfActivation     *self,
	LfActivationMode  mode
);

/**
 * lf_activation_activate:
 * @self: an #LfActivation
 * @eye: (array fixed-size=3): ray origin (the player's eye)
 * @direction: (array fixed-size=3): view direction
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * One activation.  Not reaching anything is not an error; a transition
 * that fails is.
 *
 * Returns: %TRUE unless an error occurred
 */
gboolean
lf_activation_activate(
	LfActivation        *self,
	const gfloat        *eye,
	const gfloat        *direction,
	LfActivationResult  *out_result,
	GError             **error
);

/**
 * lf_activation_activate_object:
 * @self: an #LfActivation
 * @object: a scene object of the active space
 * @out_result: (out caller-allocates) (optional): what happened
 * @error: return location for a #GError
 *
 * Activates @object directly, as if the ray hit it within reach (the
 * %LF_HOOK_ACTIVATE hook still runs).  Used by scripts
 * (`lf.world.activate(load_id)`) and tests.
 *
 * Returns: %TRUE unless an error occurred
 */
gboolean
lf_activation_activate_object(
	LfActivation        *self,
	LfSceneObject       *object,
	LfActivationResult  *out_result,
	GError             **error
);

G_END_DECLS

#endif /* LF_ACTIVATION_H */
