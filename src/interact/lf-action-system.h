/*
 * lf-action-system.h - RDB action chains and action doors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.5 (interaction), porting
 * Daggerfall Unity's DaggerfallAction and DaggerfallActionDoor (MIT).
 * See docs/design/m2-contract.org.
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
 * Starts @object's action and follows its chain.  An object still
 * moving ignores the trigger (returns %FALSE without error).
 *
 * Returns: %TRUE when something started
 */
gboolean
lf_action_system_trigger(
	LfActionSystem  *self,
	LfSceneObject   *object,
	GError         **error
);

/**
 * lf_action_system_toggle_door:
 * @self: an #LfActionSystem
 * @door: an %LF_SCENE_OBJECT_KIND_DOOR object
 * @error: return location for a #GError
 *
 * Opens a closed door or closes an open one.  A locked door stays shut
 * and reports %LF_ERROR_FAILED with "locked" in the message (M3 adds
 * lockpicking and keys).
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
 * Advances every moving object and updates its collision instance.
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
 * Forgets every moving object (called on space changes).
 */
void
lf_action_system_reset(LfActionSystem *self);

G_END_DECLS

#endif /* LF_ACTION_SYSTEM_H */
