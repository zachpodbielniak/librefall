/*
 * lf-activation.h - what the player's "activate" does
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.5 (interaction), porting
 * Daggerfall Unity's PlayerActivate and DaggerfallLadder (MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop; see docs/licenses.org).
 * See docs/design/m2-contract.org and docs/interact/activation.org.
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
#include "physics/lf-collision-world.h"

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
 * LF_ACTIVATION_DOOR_POINT_TOLERANCE:
 *
 * How far outside a static door's trigger box a hit on the wall behind
 * it may lie and still count as the door (Daggerfall Unity tests the
 * wall hit point against its door boxes, `DaggerfallStaticDoors.HasHit`).
 */
#define LF_ACTIVATION_DOOR_POINT_TOLERANCE (0.1f)

/**
 * LfActivationRaycastFunc:
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): unit ray direction
 * @max_distance: longest hit accepted
 * @out_hit: (out caller-allocates): the nearest hit
 * @user_data: (closure): data given to lf_activation_set_raycast_func()
 *
 * Replaces the ray cast through lf_world_get_collision() (tests, custom
 * physics).
 *
 * Returns: %TRUE when something was hit within @max_distance
 */
typedef gboolean (*LfActivationRaycastFunc)(
	const gfloat   *origin,
	const gfloat   *direction,
	gfloat          max_distance,
	LfCollisionHit *out_hit,
	gpointer        user_data
);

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
 * through #LfWorld's collision (or the function given to
 * lf_activation_set_raycast_func()) and against the local bounds of the
 * objects of the action system's scene; the nearest hit wins.  A hit on
 * static geometry within %LF_ACTIVATION_DOOR_POINT_TOLERANCE of a static
 * door's trigger box counts as that door.  Then:
 *
 * 1. emits %LF_HOOK_ACTIVATE (consumable) with "mode" (#LfActivationMode
 *    nick), "hit" (bool), "distance", "x", "y", "z" (doubles) and, when
 *    an object was hit, "load-id" (int), "object-kind" (nick),
 *    "model-id" (int) and for building doors "block-x", "block-y",
 *    "record", "door-index" (ints); the object is also the event's
 *    subject.  A handler returning %TRUE consumes the activation:
 *    nothing else happens (%LF_ACTIVATION_OUTCOME_CONSUMED);
 * 2. otherwise the default behaviour by target.  Info mode describes
 *    whatever was hit at any ray distance and does nothing else
 *    (%LF_ACTIVATION_OUTCOME_INFO); every other mode needs the target
 *    within reach (%LF_ACTIVATION_DOOR_DISTANCE for doors,
 *    %LF_ACTIVATION_DEFAULT_DISTANCE otherwise), else
 *    %LF_ACTIVATION_OUTCOME_OUT_OF_REACH and a message:
 *    - action door: lf_action_system_toggle_door()
 *      (%LF_ACTIVATION_OUTCOME_DOOR_TOGGLED, or
 *      %LF_ACTIVATION_OUTCOME_DOOR_LOCKED with a message); a door with an
 *      action record then also receives %LF_ACTION_TRIGGER_DIRECT, as
 *      Daggerfall Unity does;
 *    - action object: lf_action_system_receive() with
 *      %LF_ACTION_TRIGGER_DIRECT, so the classic trigger flags decide
 *      (%LF_ACTIVATION_OUTCOME_ACTION_TRIGGERED, or nothing);
 *    - static door inside a dungeon or interior (interior exit doors, the
 *      dungeon exit door): lf_world_exit_interior()
 *      (%LF_ACTIVATION_OUTCOME_EXITED);
 *    - building door (static door with #LfBuildingKey, outside): emits
 *      %LF_HOOK_ENTER_BUILDING (decision; "building-name" (empty until
 *      building names arrive in M6), "building-type" (int, -1 when
 *      unknown), "hour", "block-x", "block-y", "record", "door-index";
 *      default allow in M2, opening hours come with M6) and calls
 *      lf_world_enter_building() on the door's owning pixel location
 *      (lf_overworld_get_object_location(), else lf_world_get_location())
 *      when allowed (%LF_ACTIVATION_OUTCOME_ENTERED_BUILDING or
 *      %LF_ACTIVATION_OUTCOME_BUILDING_DENIED).  A building the owner's
 *      block does not have does nothing and is not an error;
 *    - static door without a building key outside, at a location with a
 *      dungeon (the dungeon entrance): lf_world_enter_dungeon() at the
 *      enter marker (%LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
 *    - ladder (%LF_COLLISION_TAG_LADDER): Daggerfall Unity's
 *      `DaggerfallLadder.ClimbLadder`: of the scene's ladder markers
 *      nearest the player, the top one when the player's body is below
 *      it, else the bottom one when above it; emits
 *      #LfActivation::teleport-player (%LF_ACTIVATION_OUTCOME_LADDER).
 *
 * A failed world transition is the only error (a building the owner's
 * block does not have is not one); the result then says
 * %LF_ACTIVATION_OUTCOME_NOTHING.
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
 * LfActivation::teleport-player:
 * @self: the #LfActivation
 * @x: feet position X, engine space
 * @y: feet position Y
 * @z: feet position Z
 * @yaw: heading in degrees (the activation's view direction)
 *
 * Climbing a ladder moves the player to a ladder marker.  #LfSession
 * connects this to lf_session_teleport_player().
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
 * lf_activation_set_raycast_func:
 * @self: an #LfActivation
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   the ray cast, %NULL for lf_collision_world_raycast() on the world's
 *   collision
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 */
void
lf_activation_set_raycast_func(
	LfActivation            *self,
	LfActivationRaycastFunc  func,
	gpointer                 user_data,
	GDestroyNotify           destroy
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
 * lf_activation_probe:
 * @self: an #LfActivation
 * @eye: (array fixed-size=3): ray origin (the player's eye)
 * @direction: (array fixed-size=3): view direction
 * @out_result: (out caller-allocates) (optional): the hit (outcome
 *   %LF_ACTIVATION_OUTCOME_NOTHING)
 * @out_tag: (out) (optional): the collision tag of the hit
 *   (%LF_COLLISION_TAG_LADDER for ladders)
 *
 * M8 (U8.4): what lf_activation_activate() would aim at along this ray,
 * without emitting %LF_HOOK_ACTIVATE or doing anything (world tooltips).
 *
 * Returns: (transfer none) (nullable): the scene object hit, %NULL for
 *   static geometry or nothing
 */
LfSceneObject *
lf_activation_probe(
	LfActivation       *self,
	const gfloat       *eye,
	const gfloat       *direction,
	LfActivationResult *out_result,
	guint32            *out_tag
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
