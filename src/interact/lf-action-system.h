/*
 * lf-action-system.h - RDB action chains and action doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.5 (interaction), porting
 * Daggerfall Unity's DaggerfallAction and DaggerfallActionDoor (MIT,
 * Copyright (C) 2009-2023 Daggerfall Workshop; see docs/licenses.org).
 * See docs/design/m2-contract.org and docs/interact/actions.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTION_SYSTEM_H
#define LF_ACTION_SYSTEM_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "world/lf-scene-object.h"
#include "world/lf-world.h"
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LF_ACTION_DOOR_OPEN_ANGLE:
 *
 * Degrees an action door turns when it opens.
 */
#define LF_ACTION_DOOR_OPEN_ANGLE (90.0f)

/**
 * LF_ACTION_DOOR_OPEN_DURATION:
 *
 * Seconds a full door swing takes.
 */
#define LF_ACTION_DOOR_OPEN_DURATION (1.5f)

/**
 * LF_ACTION_CHAIN_MAX:
 *
 * Longest action chain followed from one trigger; protects against
 * cyclic next-object links in data.
 */
#define LF_ACTION_CHAIN_MAX (64)

/**
 * LF_ACTION_DOOR_MAGIC_LOCK:
 *
 * Lowest lock level that is "magically held": bashing never opens it
 * (Daggerfall Unity's `DaggerfallActionDoor.IsMagicallyHeld`).
 */
#define LF_ACTION_DOOR_MAGIC_LOCK (20)

/**
 * LF_ACTION_DOOR_ACTION_LOCK:
 *
 * Lock level a %LF_ACTION_KIND_LOCK_DOOR action sets (Daggerfall
 * Unity's guess; classic's value is unknown).
 */
#define LF_ACTION_DOOR_ACTION_LOCK (16)

/**
 * LF_ACTION_ANGLE_UNITS:
 *
 * Classic angle units per full turn: a rotation action of magnitude
 * @m turns @m * 360 / %LF_ACTION_ANGLE_UNITS degrees.
 */
#define LF_ACTION_ANGLE_UNITS (2048.0f)

/**
 * LF_ACTION_AXIS_MOVE_DURATION:
 *
 * Seconds the axis-named moves (%LF_ACTION_KIND_POSITIVE_X ..
 * %LF_ACTION_KIND_NEGATIVE_Z) take when their record gives no duration
 * (Daggerfall Unity forces a classic duration of 50, i.e. 2.5 s).
 */
#define LF_ACTION_AXIS_MOVE_DURATION (50.0f / 20.0f)

/**
 * LF_ACTION_TRIGGER_FLAG_NONE:
 *
 * Classic trigger flag (#LfSceneObjectAction trigger_flags): only
 * other actions set the object off.
 */
#define LF_ACTION_TRIGGER_FLAG_NONE (0x00u)

/**
 * LF_ACTION_TRIGGER_FLAG_WALK_ON:
 *
 * Classic trigger flag 0x01: walking on the object.
 */
#define LF_ACTION_TRIGGER_FLAG_WALK_ON (0x01u)

/**
 * LF_ACTION_TRIGGER_FLAG_DIRECT:
 *
 * Classic trigger flag 0x02: the player activates (clicks) it.
 */
#define LF_ACTION_TRIGGER_FLAG_DIRECT (0x02u)

/**
 * LF_ACTION_TRIGGER_FLAG_WALK_INTO:
 *
 * Classic trigger flag 0x03: walking into the object.
 */
#define LF_ACTION_TRIGGER_FLAG_WALK_INTO (0x03u)

/**
 * LF_ACTION_TRIGGER_FLAG_ATTACK:
 *
 * Classic trigger flag 0x05: hitting the object with a weapon.
 */
#define LF_ACTION_TRIGGER_FLAG_ATTACK (0x05u)

/**
 * LF_ACTION_TRIGGER_FLAG_DIRECT6:
 *
 * Classic trigger flag 0x06: as %LF_ACTION_TRIGGER_FLAG_DIRECT (doors
 * with actions).
 */
#define LF_ACTION_TRIGGER_FLAG_DIRECT6 (0x06u)

/**
 * LF_ACTION_TRIGGER_FLAG_MULTI:
 *
 * Classic trigger flag 0x08: activating, attacking or walking into it.
 */
#define LF_ACTION_TRIGGER_FLAG_MULTI (0x08u)

/**
 * LF_ACTION_TRIGGER_FLAG_WALK_ON9:
 *
 * Classic trigger flag 0x09: activating or walking into it.
 */
#define LF_ACTION_TRIGGER_FLAG_WALK_ON9 (0x09u)

/**
 * LF_ACTION_TRIGGER_FLAG_DOOR:
 *
 * Classic trigger flag 0x0A: the action door it belongs to was opened
 * or closed by the player.
 */
#define LF_ACTION_TRIGGER_FLAG_DOOR (0x0Au)

/**
 * LfActionTrigger:
 * @LF_ACTION_TRIGGER_ACTION_OBJECT: another action of the chain (always
 *   accepted; also what lf_action_system_trigger() uses)
 * @LF_ACTION_TRIGGER_DIRECT: the player activated the object
 * @LF_ACTION_TRIGGER_WALK_ON: the player stands on the object
 * @LF_ACTION_TRIGGER_WALK_INTO: the player walked into the object
 * @LF_ACTION_TRIGGER_ATTACK: the player hit the object
 * @LF_ACTION_TRIGGER_DOOR: the player opened or closed the action door
 *   the action belongs to
 *
 * What sets an action off (Daggerfall Unity's
 * `DaggerfallAction.TriggerTypes`).  lf_action_system_receive() checks
 * it against the object's classic trigger flags.
 */
typedef enum {
	LF_ACTION_TRIGGER_ACTION_OBJECT,
	LF_ACTION_TRIGGER_DIRECT,
	LF_ACTION_TRIGGER_WALK_ON,
	LF_ACTION_TRIGGER_WALK_INTO,
	LF_ACTION_TRIGGER_ATTACK,
	LF_ACTION_TRIGGER_DOOR
} LfActionTrigger;

GType lf_action_trigger_get_type(void) G_GNUC_CONST;
#define LF_TYPE_ACTION_TRIGGER (lf_action_trigger_get_type())

#define LF_TYPE_ACTION_SYSTEM (lf_action_system_get_type())

G_DECLARE_FINAL_TYPE(LfActionSystem, lf_action_system, LF, ACTION_SYSTEM, GObject)

/**
 * LfActionSystem:
 *
 * Runs the scene objects of the active space:
 *
 * - action chains: triggering an %LF_SCENE_OBJECT_KIND_ACTION object
 *   starts its action (translate, rotate, open/close/lock a door,
 *   teleport, text, ...) and then its next object, following
 *   #LfSceneObjectAction next/previous load ids, as Daggerfall Unity's
 *   `DaggerfallAction.Receive` / `Play`.  Every link that runs emits
 *   %LF_HOOK_ACTION_TRIGGERED with "load-id" (int), "action" (nick of
 *   #LfActionKind), "model-id" (int), "chain-index" (int, 0 for the
 *   activated object), "magnitude" (int), "x", "y", "z" (doubles,
 *   object position).  Kinds without M2 behaviour (spells, damage,
 *   dialogue, global vars) still emit the hook so mods can implement
 *   them;
 * - action doors: open and close by turning
 *   %LF_ACTION_DOOR_OPEN_ANGLE around the hinge; locked doors
 *   (#LfSceneObjectDoor lock_level > 0) refuse to open from activation.
 *   When a swing finishes, %LF_HOOK_DOOR_OPENED fires with "load-id",
 *   "open" (bool), "lock-level" (int), "x", "y", "z";
 * - movement: lf_action_system_update() animates moving objects and
 *   updates their collision instances.
 *
 * Motion conventions (the scene builders fill #LfSceneObjectAction and
 * #LfSceneObjectDoor to match; poses are always computed from the
 * object's start transform, which is the closed / resting pose):
 *
 * - translations (%LF_ACTION_KIND_TRANSLATION and the axis-named
 *   moves) move by axis × magnitude × %LF_WORLD_SCALE; an axis-named
 *   move with a zero axis uses the engine direction Daggerfall Unity's
 *   `GetTranslationActionVector` gives it (POSITIVE_X is -X, POSITIVE_Z
 *   is +Z after the Z mirror) and a zero duration becomes
 *   %LF_ACTION_AXIS_MOVE_DURATION;
 * - rotations turn magnitude × 360 / %LF_ACTION_ANGLE_UNITS degrees,
 *   right-handed (counter-clockwise looking down the axis towards the
 *   origin) about the engine axis through the object's start position;
 * - a door swings open_angle degrees right-handed about +Y through its
 *   hinge (a zero hinge means the object's origin).  Daggerfall Unity's
 *   Unity-space -90 becomes +90 here because the Z mirror reverses
 *   angles;
 * - triggering a move at its end pose plays it back to the start
 *   (`DaggerfallAction.TweenToStart`); a duration of 0 completes on the
 *   next update.
 *
 * The system runs the objects of one #LfScene and keeps one
 * #LfCollisionWorld in sync.  Given an #LfWorld it follows it: on every
 * #LfWorld::space-changed it resets and takes the world's scene and
 * collision.  Without a world (unit tests) the caller sets both with
 * lf_action_system_set_scene() and
 * lf_action_system_set_collision_world().  Owned by #LfSession;
 * single-threaded.
 */

/**
 * LfActionSystem::message:
 * @self: the #LfActionSystem
 * @text: a player-facing message ("This door is locked.", info mode text)
 *
 * Forwarded by #LfSession to #LfSession::message.
 */

/**
 * LfActionSystem::teleport-player:
 * @self: the #LfActionSystem
 * @x: feet position X, engine space
 * @y: feet position Y
 * @z: feet position Z
 * @yaw: heading in degrees (#LfCameraRig convention: 0 looks along +Z,
 *   90 along +X)
 *
 * A %LF_ACTION_KIND_TELEPORT action moves the player to its next
 * object (Daggerfall Unity `DaggerfallAction.Teleport`).  The system
 * has no player; #LfSession connects this to
 * lf_session_teleport_player() and the look yaw.
 */

/**
 * lf_action_system_new:
 * @hooks: bus for the action and door hooks
 * @world: (nullable): the world to follow, %NULL to drive the system by
 *   hand
 *
 * Returns: (transfer full): a new action system
 */
LfActionSystem *
lf_action_system_new(
	LfHookBus *hooks,
	LfWorld   *world
);

/**
 * lf_action_system_set_scene:
 * @self: an #LfActionSystem
 * @scene: (nullable): the scene whose objects run (next/previous load
 *   ids resolve with lf_scene_find_object()), %NULL for none
 *
 * Resets the system and switches to @scene.
 */
void
lf_action_system_set_scene(
	LfActionSystem *self,
	LfScene        *scene
);

/**
 * lf_action_system_set_collision_world:
 * @self: an #LfActionSystem
 * @collision: (nullable): collision world whose object instances follow
 *   moving objects (lf_collision_world_update_object())
 */
void
lf_action_system_set_collision_world(
	LfActionSystem   *self,
	LfCollisionWorld *collision
);

/**
 * lf_action_system_trigger:
 * @self: an #LfActionSystem
 * @object: the object activated (an action object or an action door)
 * @error: return location for a #GError
 *
 * Starts @object's action and follows its chain (Daggerfall Unity
 * `DaggerfallAction.Play` with an action-object trigger, so the
 * object's trigger flags are not checked; see
 * lf_action_system_receive()).  Every link runs in the same call, in
 * chain order, until a link whose chain is still moving, a
 * %LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT link (it waits for an answer
 * the M2 UI cannot ask), a missing or repeated next object, or
 * %LF_ACTION_CHAIN_MAX links.  An action door without an action record
 * is toggled (without the lock check of
 * lf_action_system_toggle_door()).  An object whose chain is still
 * moving ignores the trigger (returns %FALSE without error).
 *
 * Returns: %TRUE when something started; %FALSE with
 *   %LF_ERROR_UNSUPPORTED when @object has neither an action nor a door
 *   record
 */
gboolean
lf_action_system_trigger(
	LfActionSystem  *self,
	LfSceneObject   *object,
	GError         **error
);

/**
 * lf_action_system_receive:
 * @self: an #LfActionSystem
 * @object: an object with an action record
 * @trigger: what sets it off
 * @error: return location for a #GError
 *
 * Daggerfall Unity's `DaggerfallAction.Receive`: @trigger must match
 * the object's classic trigger flags (%LF_ACTION_TRIGGER_ACTION_OBJECT
 * always does), then the chain runs as with lf_action_system_trigger().
 * #LfActivation uses %LF_ACTION_TRIGGER_DIRECT; the motor's walk-on and
 * walk-into contacts use the walk triggers.
 *
 * Returns: %TRUE when the chain started; %FALSE without error when the
 *   trigger does not match or the chain is still moving; %FALSE with
 *   %LF_ERROR_UNSUPPORTED when @object has no action record
 */
gboolean
lf_action_system_receive(
	LfActionSystem   *self,
	LfSceneObject    *object,
	LfActionTrigger   trigger,
	GError          **error
);

/**
 * lf_action_system_accepts:
 * @self: an #LfActionSystem
 * @object: a scene object
 * @trigger: a trigger
 *
 * Returns: %TRUE when @object has an action record whose trigger flags
 *   accept @trigger
 */
gboolean
lf_action_system_accepts(
	LfActionSystem  *self,
	LfSceneObject   *object,
	LfActionTrigger  trigger
);

/**
 * lf_action_system_toggle_door:
 * @self: an #LfActionSystem
 * @door: an %LF_SCENE_OBJECT_KIND_DOOR object
 * @error: return location for a #GError
 *
 * Opens a closed door or closes an open one, as the player does
 * (Daggerfall Unity `DaggerfallActionDoor.ToggleDoor(true)`): a door
 * with its own action record also receives %LF_ACTION_TRIGGER_DOOR.
 * Opening unlocks the door; while it is open it does not block (it
 * leaves the collision world until it is closed again).  A moving door
 * ignores the call (%FALSE, no error).  A locked door stays shut,
 * posts #LfActionSystem::message and reports %LF_ERROR_FAILED with
 * "locked" in the message (M3 adds lockpicking and keys).
 *
 * Returns: %TRUE when the door started moving
 */
gboolean
lf_action_system_toggle_door(
	LfActionSystem  *self,
	LfSceneObject   *door,
	GError         **error
);

/**
 * lf_action_system_set_door_lock:
 * @self: an #LfActionSystem
 * @door: an %LF_SCENE_OBJECT_KIND_DOOR object
 * @lock_level: new lock level, 0 to unlock
 */
void
lf_action_system_set_door_lock(
	LfActionSystem *self,
	LfSceneObject  *door,
	gint            lock_level
);

/**
 * lf_action_system_get_door_lock:
 * @self: an #LfActionSystem
 * @door: a scene object
 *
 * Returns: the door's current lock level, 0 for unlocked or not a door
 */
gint
lf_action_system_get_door_lock(
	LfActionSystem *self,
	LfSceneObject  *door
);

/**
 * lf_action_system_bash_door:
 * @self: an #LfActionSystem
 * @door: an %LF_SCENE_OBJECT_KIND_DOOR object
 * @roll: a d100 roll, 1..100 (the session's seeded random source)
 * @error: return location for a #GError
 *
 * Daggerfall Unity `DaggerfallActionDoor.AttemptBash` without the
 * sound and crime parts (M3): an open door closes; a closed door that
 * is not magically held (lock below %LF_ACTION_DOOR_MAGIC_LOCK) bursts
 * open when @roll is at most 20 minus its lock level.
 *
 * Returns: %TRUE when the door started moving; %FALSE without error
 *   when the bash failed or the door is moving
 */
gboolean
lf_action_system_bash_door(
	LfActionSystem  *self,
	LfSceneObject   *door,
	gint             roll,
	GError         **error
);

/**
 * lf_action_system_is_open:
 * @self: an #LfActionSystem
 * @door: a scene object
 *
 * Returns: %TRUE when @door is fully open (lf_scene_object_get_open())
 */
gboolean
lf_action_system_is_open(
	LfActionSystem *self,
	LfSceneObject  *door
);

/**
 * lf_action_system_get_activation_count:
 * @self: an #LfActionSystem
 * @object: a scene object
 *
 * Returns: how many times @object's action ran since the last reset
 */
guint
lf_action_system_get_activation_count(
	LfActionSystem *self,
	LfSceneObject  *object
);

/**
 * lf_action_system_get_scene:
 * @self: an #LfActionSystem
 *
 * Returns: (transfer none) (nullable): the scene whose objects run
 */
LfScene *
lf_action_system_get_scene(LfActionSystem *self);

/**
 * lf_action_system_get_collision_world:
 * @self: an #LfActionSystem
 *
 * Returns: (transfer none) (nullable): the collision world kept in sync
 */
LfCollisionWorld *
lf_action_system_get_collision_world(LfActionSystem *self);

/**
 * lf_action_system_find_object:
 * @self: an #LfActionSystem
 * @load_id: a load id
 *
 * Resolves @load_id in the system's scene, then through the followed
 * #LfWorld (exterior pixel scenes).
 *
 * Returns: (transfer none) (nullable): the object, or %NULL
 */
LfSceneObject *
lf_action_system_find_object(
	LfActionSystem *self,
	guint64         load_id
);

/**
 * lf_action_system_get_moving_count:
 * @self: an #LfActionSystem
 *
 * Returns: the number of objects animating right now
 */
guint
lf_action_system_get_moving_count(LfActionSystem *self);

/**
 * lf_action_system_is_moving:
 * @self: an #LfActionSystem
 * @object: a scene object
 *
 * Returns: %TRUE while @object is animating
 */
gboolean
lf_action_system_is_moving(
	LfActionSystem *self,
	LfSceneObject  *object
);

/**
 * lf_action_system_update:
 * @self: an #LfActionSystem
 * @delta: seconds (the session's tick)
 *
 * Advances every moving object (linear, as Daggerfall Unity's tweens)
 * and updates its collision instance.  A move that completes this tick
 * settles exactly on its end pose; a door that finishes its swing
 * emits %LF_HOOK_DOOR_OPENED.  Handlers may trigger actions again.
 */
void
lf_action_system_update(
	LfActionSystem *self,
	gfloat          delta
);

/**
 * lf_action_system_reset:
 * @self: an #LfActionSystem
 *
 * Forgets every moving object and all per-object state (called on
 * space changes).  Objects keep their current transforms.  The records
 * of remembered spaces (lf_action_system_save_state()) are kept.
 */
void
lf_action_system_reset(LfActionSystem *self);

/* --- M3 contract (U3.0): persistence, implemented by U3.6 --- */

/**
 * lf_action_system_save_state:
 * @self: an #LfActionSystem
 * @space_key: the active space's key (lf_world_get_space_key())
 *
 * Remembers the active scene's door and action objects (transform,
 * open, lock level, activation count, by load id) under @space_key and
 * returns every remembered space: `a{sv}` space key -> `a{sv}` load id
 * string -> object record.  Moving objects are saved at their end
 * position (DFU saves finished states).
 *
 * A record is an `a{sv}` with "action-end" (`b`, the move rests at its
 * end pose), "door-open" (`b`) and "lock-level" (`i`) for doors,
 * "activation-count" (`u`) and "transform" (`ad`, the settled pose, 16
 * floats column-major; informational, restores recompute the pose).
 * Objects get a record once the system touched them or their lock
 * differs from the built one.  With a world, the system also remembers
 * the space it leaves on every #LfWorld::space-changed and applies the
 * records of the space it enters.
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_action_system_save_state(
	LfActionSystem *self,
	const gchar    *space_key
);

/**
 * lf_action_system_restore_state:
 * @self: an #LfActionSystem
 * @state: a state from lf_action_system_save_state()
 * @space_key: the active space's key
 * @error: return location for a #GError
 *
 * Replaces the remembered spaces and applies @space_key's records to
 * the current scene (doors open, locks, moved platforms, collision).
 * Re-entering a remembered space applies its records too.  The whole
 * state is checked first (load ids, field types); then every object the
 * system touched in the current scene returns to its built state before
 * the records apply, so an empty `a{sv}` reverts the scene and forgets
 * every space.  Records of objects that cannot be found are skipped.
 *
 * Returns: %TRUE on success; nothing changes on error
 */
gboolean
lf_action_system_restore_state(
	LfActionSystem  *self,
	GVariant        *state,
	const gchar     *space_key,
	GError         **error
);

/**
 * lf_action_system_forget_space:
 * @self: an #LfActionSystem
 * @space_key: a space key (lf_world_get_space_key())
 *
 * M12 (U12.5): forgets the records kept for @space_key, so the next
 * visit starts as the first (a delve run's instance).  The active
 * space is never forgotten.
 *
 * Returns: %TRUE when records were dropped
 */
gboolean
lf_action_system_forget_space(
	LfActionSystem *self,
	const gchar *space_key
);

G_END_DECLS

#endif /* LF_ACTION_SYSTEM_H */
