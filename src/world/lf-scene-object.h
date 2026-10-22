/*
 * lf-scene-object.h - movable and activatable models split from the static batch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0, complete container); created from blocks by U2.2
 * (scene geometry), animated by U2.5 (interaction).  See docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SCENE_OBJECT_H
#define LF_SCENE_OBJECT_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-transform.h"
#include "world/lf-collision-geometry.h"

G_BEGIN_DECLS

/**
 * LfSceneObjectAction:
 * @kind: the action type
 * @axis: (array fixed-size=3): unit axis (engine space, world axes)
 *   translations move along and rotations turn around; zero when the
 *   record names no valid axis.  Translations move the object by
 *   `axis * magnitude * LF_WORLD_SCALE`.  Rotations turn the object
 *   about @axis through its origin (the transform's translation) by
 *   `magnitude * 360 / 2048` degrees, right-handed (counter-clockwise
 *   when looking from the tip of @axis towards its base); the axis
 *   already includes the object's own rotation and the
 *   Unity-to-engine mirror, so `R(axis, angle) * transform` is the end
 *   pose
 * @magnitude: classic magnitude, never negative: Daggerfall units to
 *   move (%LF_ACTION_KIND_TRANSLATION and the ±X/Y/Z kinds, whose
 *   classic magnitude is resolved as Daggerfall Unity does: axis byte
 *   × 8), classic angle units (2048 per turn) to rotate, or the
 *   damage, text or spell index depending on @kind; the global
 *   variable (the classic axis byte) of %LF_ACTION_KIND_SET_GLOBAL_VAR
 * @duration: seconds the movement takes (classic duration / 20 as
 *   Daggerfall Unity's DaggerfallAction; the ±X/Y/Z kinds use classic 50)
 * @sound_index: DAGGER.SND sound played when the action starts, -1 for none
 * @trigger_flags: classic trigger flags (Daggerfall Unity
 *   `RdbTriggerFlags`): how the action is set off (activate, walk-on,
 *   collision, ...)
 * @next_load_id: load id of the object this action triggers next, 0 for none
 * @previous_load_id: load id of the object that triggers this one, 0 for none
 *
 * The action record of an RDB model (Daggerfall Unity
 * `DaggerfallAction`), resolved to engine space and load ids.  Plain
 * value type.
 */
typedef struct {
	LfActionKind kind;
	gfloat       axis[3];
	gint         magnitude;
	gfloat       duration;
	gint         sound_index;
	guint        trigger_flags;
	guint64      next_load_id;
	guint64      previous_load_id;
} LfSceneObjectAction;

/**
 * LfSceneObjectDoor:
 * @lock_level: classic lock level; 0 is unlocked, 255 can only be opened
 *   by an action or a quest
 * @start_lock_level: the lock level the door was built with (a
 *   %LF_ACTION_KIND_CLOSE_DOOR action relocks to it)
 * @open_angle: degrees the door turns when open (default 90, Daggerfall
 *   Unity's DaggerfallActionDoor)
 * @open_duration: seconds a full swing takes
 * @hinge: (array fixed-size=3): hinge position, engine space; door
 *   models have their origin on the hinge, so this is the start
 *   transform's translation and the door swings about its own up axis
 *
 * Action door state of an %LF_SCENE_OBJECT_KIND_DOOR object.  Plain value
 * type.
 */
typedef struct {
	gint   lock_level;
	gint   start_lock_level;
	gfloat open_angle;
	gfloat open_duration;
	gfloat hinge[3];
} LfSceneObjectDoor;

/**
 * LfBuildingKey:
 * @block_x: RMB block column in the location's block grid
 * @block_y: RMB block row
 * @record: building subrecord index in the block (as `--building X,Y:N`)
 * @door_index: door index within the building's exterior doors
 *
 * Identifies the building a static door leads into (Daggerfall Unity's
 * `StaticDoor` / `BuildingDirectory` key).  Plain value type.
 */
typedef struct {
	guint block_x;
	guint block_y;
	guint record;
	guint door_index;
} LfBuildingKey;

/**
 * LfStaticDoorType:
 * @LF_STATIC_DOOR_TYPE_BUILDING: a building door (TEXTURE.074 and its
 *   climate variants): enters a building from the exterior, or leaves
 *   it from the interior
 * @LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE: an exterior dungeon entrance
 *   (TEXTURE.056, ruin entrances TEXTURE.331 from record 1)
 * @LF_STATIC_DOOR_TYPE_DUNGEON_EXIT: a dungeon exit door (TEXTURE.095)
 *
 * What a static door leads to (Daggerfall Unity `DoorTypes`, decided by
 * the texture archive of the door face as `MeshReader.LoadVertices`
 * does).  Value nicks are the names used by scripts.
 */
typedef enum {
	LF_STATIC_DOOR_TYPE_BUILDING,
	LF_STATIC_DOOR_TYPE_DUNGEON_ENTRANCE,
	LF_STATIC_DOOR_TYPE_DUNGEON_EXIT
} LfStaticDoorType;

GType lf_static_door_type_get_type(void) G_GNUC_CONST;
#define LF_TYPE_STATIC_DOOR_TYPE (lf_static_door_type_get_type())

/**
 * LfSceneObjectStaticDoor:
 * @type: where the door leads
 * @centre: (array fixed-size=3): door centre in model space (engine
 *   axes, before the object's transform): the midpoint of the door
 *   face's points 0 and 2 (Daggerfall Unity `StaticDoor.centre`)
 * @normal: (array fixed-size=3): unit normal of the door face in model
 *   space, pointing away from the door into the space the player
 *   arrives in when using it from the other side (Daggerfall Unity
 *   `ModelDoor.Normal`, mirrored into engine axes)
 * @size: (array fixed-size=3): extent of the door face in model space
 *   (absolute differences of points 0 and 2 per axis)
 *
 * The door record of an %LF_SCENE_OBJECT_KIND_STATIC_DOOR object.  The
 * object's transform is the transform of the model the door belongs to
 * (Daggerfall Unity `StaticDoor.buildingMatrix`), so the door's world
 * position and facing follow from it: see
 * lf_scene_object_get_static_door_world().  Plain value type.
 */
typedef struct {
	LfStaticDoorType type;
	gfloat           centre[3];
	gfloat           normal[3];
	gfloat           size[3];
} LfSceneObjectStaticDoor;

/**
 * LF_SCENE_OBJECT_LOAD_ID_NONE:
 *
 * The load id meaning "no object".  lf_scene_object_make_load_id()
 * never returns it.
 */
#define LF_SCENE_OBJECT_LOAD_ID_NONE (G_GUINT64_CONSTANT(0))

#define LF_TYPE_SCENE_OBJECT (lf_scene_object_get_type())

G_DECLARE_FINAL_TYPE(LfSceneObject, lf_scene_object, LF, SCENE_OBJECT, GObject)

/**
 * LfSceneObject:
 *
 * One model (or, for %LF_SCENE_OBJECT_KIND_STATIC_DOOR, one trigger
 * box) that is not part of the scene's static #LfModelBatch because it
 * moves or can be activated: RDB action models, action doors,
 * containers and building doors.
 *
 * - transform: current model-to-engine transform; the start transform
 *   is kept for saves and resets;
 * - load id: a stable 64-bit id (lf_scene_object_make_load_id()) that
 *   is the same every time the same block is built, used by action
 *   chains, saves (M3) and scripts;
 * - local bounds and collision: model-space geometry the
 *   #LfCollisionWorld instances at the current transform;
 * - kind specific records: #LfSceneObjectAction, #LfSceneObjectDoor,
 *   #LfBuildingKey.
 *
 * Scene objects are owned by their #LfScene (lf_scene_add_object()).
 * Headless; the renderer draws them through the scene.  Not
 * thread-safe.
 */

/**
 * lf_scene_object_new:
 * @kind: what the object is
 * @model_id: ARCH3D model id, 0 for a static door trigger
 * @load_id: stable id from lf_scene_object_make_load_id()
 * @transform: model to engine transform at build time
 *
 * Returns: (transfer full): a new scene object
 */
LfSceneObject *
lf_scene_object_new(
	LfSceneObjectKind  kind,
	guint32            model_id,
	guint64            load_id,
	const LfTransform *transform
);

/**
 * lf_scene_object_make_load_id:
 * @block_name: block name as stored in BLOCKS.BSA (e.g. "N0000004.RDB");
 *   compared case-insensitively
 * @record_index: object root / subrecord index within the block
 * @object_offset: byte offset of the object record inside the block
 *
 * The stable load id: FNV-1a 64 over the ASCII-uppercased block name,
 * then over @record_index and @object_offset as little-endian 32-bit
 * values.  A result of %LF_SCENE_OBJECT_LOAD_ID_NONE is replaced by 1.
 * Saves store these ids, so the algorithm never changes.
 *
 * Returns: the load id
 */
guint64
lf_scene_object_make_load_id(
	const gchar *block_name,
	guint        record_index,
	guint32      object_offset
);

/**
 * lf_scene_object_get_kind:
 * @self: an #LfSceneObject
 *
 * Returns: the kind
 */
LfSceneObjectKind
lf_scene_object_get_kind(LfSceneObject *self);

/**
 * lf_scene_object_get_model_id:
 * @self: an #LfSceneObject
 *
 * Returns: the ARCH3D model id, 0 for static door triggers
 */
guint32
lf_scene_object_get_model_id(LfSceneObject *self);

/**
 * lf_scene_object_get_load_id:
 * @self: an #LfSceneObject
 *
 * Returns: the stable load id
 */
guint64
lf_scene_object_get_load_id(LfSceneObject *self);

/**
 * lf_scene_object_get_transform:
 * @self: an #LfSceneObject
 * @out: (out caller-allocates): the current transform
 */
void
lf_scene_object_get_transform(
	LfSceneObject *self,
	LfTransform   *out
);

/**
 * lf_scene_object_set_transform:
 * @self: an #LfSceneObject
 * @transform: the new current transform
 *
 * Moves the object (action animation, floating origin).  The owner of
 * the #LfCollisionWorld calls lf_collision_world_update_object()
 * afterwards.
 */
void
lf_scene_object_set_transform(
	LfSceneObject     *self,
	const LfTransform *transform
);

/**
 * lf_scene_object_get_start_transform:
 * @self: an #LfSceneObject
 * @out: (out caller-allocates): the transform it was built with
 */
void
lf_scene_object_get_start_transform(
	LfSceneObject *self,
	LfTransform   *out
);

/**
 * lf_scene_object_get_position:
 * @self: an #LfSceneObject
 * @out: (out caller-allocates) (array fixed-size=3): the current
 *   transform's translation (engine space)
 */
void
lf_scene_object_get_position(
	LfSceneObject *self,
	gfloat        *out
);

/**
 * lf_scene_object_set_local_bounds:
 * @self: an #LfSceneObject
 * @min: (array fixed-size=3): model-space minimum corner
 * @max: (array fixed-size=3): model-space maximum corner
 *
 * Model-space box; for static doors the trigger volume.
 */
void
lf_scene_object_set_local_bounds(
	LfSceneObject *self,
	const gfloat  *min,
	const gfloat  *max
);

/**
 * lf_scene_object_get_local_bounds:
 * @self: an #LfSceneObject
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 */
void
lf_scene_object_get_local_bounds(
	LfSceneObject *self,
	gfloat        *min,
	gfloat        *max
);

/**
 * lf_scene_object_set_collision:
 * @self: an #LfSceneObject
 * @geometry: (nullable) (transfer none): model-space triangles; %NULL
 *   for objects that do not block (static door triggers)
 */
void
lf_scene_object_set_collision(
	LfSceneObject       *self,
	LfCollisionGeometry *geometry
);

/**
 * lf_scene_object_get_collision:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): model-space collision triangles
 */
LfCollisionGeometry *
lf_scene_object_get_collision(LfSceneObject *self);

/**
 * lf_scene_object_set_action:
 * @self: an #LfSceneObject
 * @action: (nullable): the action, %NULL to remove it
 */
void
lf_scene_object_set_action(
	LfSceneObject             *self,
	const LfSceneObjectAction *action
);

/**
 * lf_scene_object_get_action:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): the action, or %NULL
 */
const LfSceneObjectAction *
lf_scene_object_get_action(LfSceneObject *self);

/**
 * lf_scene_object_set_door:
 * @self: an #LfSceneObject
 * @door: (nullable): door state, %NULL to remove it
 */
void
lf_scene_object_set_door(
	LfSceneObject           *self,
	const LfSceneObjectDoor *door
);

/**
 * lf_scene_object_get_door:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): the door state, or %NULL
 */
const LfSceneObjectDoor *
lf_scene_object_get_door(LfSceneObject *self);

/**
 * lf_scene_object_set_building:
 * @self: an #LfSceneObject
 * @key: (nullable): the building a static door enters, %NULL to remove it
 */
void
lf_scene_object_set_building(
	LfSceneObject       *self,
	const LfBuildingKey *key
);

/**
 * lf_scene_object_get_building:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): the building key of a static
 *   door, or %NULL (interior and dungeon exit doors have none)
 */
const LfBuildingKey *
lf_scene_object_get_building(LfSceneObject *self);

/**
 * lf_scene_object_set_interior:
 * @self: an #LfSceneObject
 * @key: (nullable): the custom interior a static door enters
 *   (lf_world_enter_custom_interior()), %NULL or empty to remove it
 *
 * A door of a building no location of the map owns (World of
 * Daggerfall's farms and docks: docs/world/wod-locations.org) leads into
 * a custom interior by its key instead of through the building
 * directory; activating it enters that interior.
 */
void
lf_scene_object_set_interior(
	LfSceneObject *self,
	const gchar   *key
);

/**
 * lf_scene_object_get_interior:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): the custom interior key of a
 *   static door, or %NULL
 */
const gchar *
lf_scene_object_get_interior(LfSceneObject *self);

/**
 * lf_scene_object_set_static_door:
 * @self: an #LfSceneObject
 * @door: (nullable): the static door record, %NULL to remove it
 */
void
lf_scene_object_set_static_door(
	LfSceneObject                 *self,
	const LfSceneObjectStaticDoor *door
);

/**
 * lf_scene_object_get_static_door:
 * @self: an #LfSceneObject
 *
 * Returns: (transfer none) (nullable): the static door record of an
 *   %LF_SCENE_OBJECT_KIND_STATIC_DOOR object, or %NULL
 */
const LfSceneObjectStaticDoor *
lf_scene_object_get_static_door(LfSceneObject *self);

/**
 * lf_scene_object_get_static_door_world:
 * @self: an #LfSceneObject with a static door record
 * @centre: (out caller-allocates) (array fixed-size=3) (optional): the
 *   door centre in engine space (the record's centre through the
 *   current transform)
 * @normal: (out caller-allocates) (array fixed-size=3) (optional): the
 *   door normal in engine space (the record's normal turned by the
 *   transform's rotation, renormalized)
 *
 * Where a static door is and which way it faces in the scene, as
 * Daggerfall Unity's `DaggerfallStaticDoors.GetDoorPosition` /
 * `GetDoorNormal`.  Arrivals in front of a door use
 * `centre + normal * distance`.
 *
 * Returns: %FALSE (outputs untouched) when @self has no static door record
 */
gboolean
lf_scene_object_get_static_door_world(
	LfSceneObject *self,
	gfloat        *centre,
	gfloat        *normal
);

/**
 * lf_scene_object_get_world_bounds:
 * @self: an #LfSceneObject
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * The axis-aligned engine-space box around the local bounds' eight
 * corners at the current transform.
 */
void
lf_scene_object_get_world_bounds(
	LfSceneObject *self,
	gfloat        *min,
	gfloat        *max
);

/**
 * lf_scene_object_get_open:
 * @self: an #LfSceneObject
 *
 * Returns: %TRUE when a door is open (or opening), or an action object
 *   rests at its end position
 */
gboolean
lf_scene_object_get_open(LfSceneObject *self);

/**
 * lf_scene_object_set_open:
 * @self: an #LfSceneObject
 * @open: the logical end state (animation is #LfActionSystem's job)
 */
void
lf_scene_object_set_open(
	LfSceneObject *self,
	gboolean       open
);

G_END_DECLS

#endif /* LF_SCENE_OBJECT_H */
