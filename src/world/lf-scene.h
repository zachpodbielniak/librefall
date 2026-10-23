/*
 * lf-scene.h - a built area: batched models, billboards and markers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SCENE_H
#define LF_SCENE_H

#include <glib-object.h>
#include "lf-types.h"
#include "assets/lf-assets.h"
#include "assets/lf-model-batch.h"
#include "world/lf-collision-geometry.h"
#include "world/lf-scene-object.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_SCENE_FLAT_FPS:
 *
 * Animation rate of billboard flats, frames per second (as Daggerfall
 * Unity's Billboard component).
 */
#define LF_SCENE_FLAT_FPS (5.0f)

/**
 * LfSceneMarker:
 * @LF_SCENE_MARKER_START: a place the player may start or arrive
 * @LF_SCENE_MARKER_ENTER: an entrance into this area (e.g. dungeon exit door)
 * @LF_SCENE_MARKER_LIGHT: a light source
 * @LF_SCENE_MARKER_REST: an interior rest marker (editor flat 199.4)
 * @LF_SCENE_MARKER_TREASURE: an interior treasure marker (editor flat 199.19)
 * @LF_SCENE_MARKER_LADDER_BOTTOM: foot of an interior ladder (editor flat 199.21)
 * @LF_SCENE_MARKER_LADDER_TOP: top of an interior ladder (editor flat 199.22)
 * @LF_SCENE_MARKER_DOOR: hinge position of an interior action door
 * @LF_SCENE_MARKER_SPAWN: an interior spawn or waypoint (RMB section 3)
 * @LF_SCENE_MARKER_BULLETIN_BOARD: the centre of a town's bulletin board
 *   model (%LF_SCENE_BULLETIN_BOARD_MODEL_ID; M8)
 * @LF_SCENE_MARKER_PRISON: an interior prison marker (editor flat 199.13;
 *   Rosy's Resources)
 * @LF_SCENE_MARKER_PRISON_EXIT: an interior prison exit (editor flat
 *   199.14; Rosy's Resources)
 *
 * Kinds of positions a builder records besides geometry.  The interior
 * kinds mirror Daggerfall Unity's DaggerfallInterior marker list, action
 * doors and spawn points so later gameplay systems (rest, loot, ladders,
 * opening doors, enemies) can find them without re-reading the block.
 */
typedef enum {
	LF_SCENE_MARKER_START,
	LF_SCENE_MARKER_ENTER,
	LF_SCENE_MARKER_LIGHT,
	LF_SCENE_MARKER_REST,
	LF_SCENE_MARKER_TREASURE,
	LF_SCENE_MARKER_LADDER_BOTTOM,
	LF_SCENE_MARKER_LADDER_TOP,
	LF_SCENE_MARKER_DOOR,
	LF_SCENE_MARKER_SPAWN,
	LF_SCENE_MARKER_BULLETIN_BOARD,
	LF_SCENE_MARKER_PRISON,
	LF_SCENE_MARKER_PRISON_EXIT
} LfSceneMarker;

/**
 * LF_SCENE_BULLETIN_BOARD_MODEL_ID:
 *
 * The model of the towns' bulletin boards (Daggerfall Unity RMBLayout's
 * bulletinBoardModelID).
 */
#define LF_SCENE_BULLETIN_BOARD_MODEL_ID (41739u)

GType lf_scene_marker_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_MARKER (lf_scene_marker_get_type())

/**
 * LfSceneSpawn:
 * @kind: what to place
 * @load_id: stable id of the marker (lf_scene_object_make_load_id() of
 *   the block, its grid position and the marker's record offset), the
 *   load id of the enemy or container placed there
 * @position: engine position of the marker (feet for enemies, the
 *   bottom centre for treasure)
 * @texture_archive: the marker flat's archive (199, or 216 for fixed
 *   treasure)
 * @texture_record: the marker flat's record
 * @faction_or_mobile_id: the RDB flat's `faction_or_mobile_id`; fixed
 *   enemies use its low byte as the mobile id (DFU ignores the garbage
 *   high byte; 99 means none)
 * @flags: the RDB flat's flags (gender for humanoids)
 * @sound_index: the RDB flat's sound index (DFU's classic spawn
 *   distance type for fixed enemies)
 * @block_x: the RDB block's X in the dungeon layout grid
 * @block_z: the RDB block's Z in the dungeon layout grid
 * @starting_block: the marker lies in the dungeon's starting block
 * @team_override: the team the enemy fights for, #LfMobileTeam + 1 (World
 *   of Daggerfall's "TeamOverride"); 0 keeps the enemy's own team
 *
 * One place where entering a space spawns something: RDB editor flats
 * 199.15 (random enemy), 199.16 (fixed enemy), 199.19 (random treasure)
 * and TEXTURE.216 flats (fixed treasure), recorded by the dungeon
 * builder for #LfEntityManager and #LfLootSystem.
 */
typedef struct {
	LfSpawnKind kind;
	guint64     load_id;
	gfloat      position[3];
	gint        texture_archive;
	gint        texture_record;
	guint16     faction_or_mobile_id;
	guint16     flags;
	guint8      sound_index;
	gint        block_x;
	gint        block_z;
	gboolean    starting_block;
	guint8      team_override;
} LfSceneSpawn;

GType lf_scene_spawn_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_SPAWN (lf_scene_spawn_get_type())

/**
 * lf_scene_spawn_copy:
 * @self: a spawn
 *
 * Returns: (transfer full): a copy
 */
LfSceneSpawn *
lf_scene_spawn_copy(const LfSceneSpawn *self);

/**
 * lf_scene_spawn_free:
 * @self: (transfer full): a spawn
 */
void
lf_scene_spawn_free(LfSceneSpawn *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSceneSpawn, lf_scene_spawn_free)

/**
 * LfSceneLight:
 * @kind: where the light came from
 * @load_id: stable id of the light's flat, marker or model
 *   (lf_scene_object_make_load_id() of its block, grid position and
 *   record offset); 0 when it has none
 * @position: engine position of the light's centre (scene space: add the
 *   scene origin like every other scene position)
 * @color: linear RGB colour, each 0 .. 1
 * @radius: reach in metres; the light fades to nothing at @radius
 * @intensity: brightness multiplier (1 is a classic torch)
 * @texture_archive: the flat's archive (210 for light flats), -1 for
 *   markers and models
 * @texture_record: the flat's record, or the model id, -1 for markers
 *
 * One light source of a scene: light flats, light markers and lit
 * models recorded by the builders (M4, U4.6) and read by #LfLighting.
 * Plain data (no pointers): copies are memory copies.
 */
struct _LfSceneLight {
	LfSceneLightKind kind;
	guint64          load_id;
	gfloat           position[3];
	gfloat           color[3];
	gfloat           radius;
	gfloat           intensity;
	gint             texture_archive;
	gint             texture_record;
};

GType lf_scene_light_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SCENE_LIGHT (lf_scene_light_get_type())

/**
 * lf_scene_light_copy:
 * @self: a light record
 *
 * Returns: (transfer full): a copy
 */
LfSceneLight *
lf_scene_light_copy(const LfSceneLight *self);

/**
 * lf_scene_light_free:
 * @self: (transfer full): a light record
 */
void
lf_scene_light_free(LfSceneLight *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSceneLight, lf_scene_light_free)

#define LF_TYPE_SCENE (lf_scene_get_type())

G_DECLARE_FINAL_TYPE(LfScene, lf_scene, LF, SCENE, GObject)

/**
 * LfScene:
 *
 * Everything drawn for one area (a city, a dungeon, an interior): an
 * #LfModelBatch for static models and ground, a libregnum billboard
 * batch for flats (trees, lamps, NPCs, animals) with frame animation,
 * and markers such as start positions.
 *
 * Builders fill a scene headlessly; lf_scene_upload() then needs a
 * graphics context.  Flats go through the %LF_HOOK_SPAWN_FLAT
 * transform hook (fields "archive", "record", "x", "y", "z"; a handler
 * may change them or set the boolean "skip").
 */

/**
 * lf_scene_new:
 * @assets: the asset store
 * @hooks: (nullable): bus for %LF_HOOK_SPAWN_FLAT
 *
 * Returns: (transfer full): an empty scene
 */
LfScene *
lf_scene_new(
	LfAssets  *assets,
	LfHookBus *hooks
);

/**
 * lf_scene_get_assets:
 * @self: an #LfScene
 *
 * Returns: (transfer none): the asset store
 */
LfAssets *
lf_scene_get_assets(LfScene *self);

/**
 * lf_scene_get_models:
 * @self: an #LfScene
 *
 * Returns: (transfer none): the model batch builders add to
 */
LfModelBatch *
lf_scene_get_models(LfScene *self);

/**
 * lf_scene_add_flat:
 * @self: an #LfScene
 * @archive: TEXTURE archive of the billboard
 * @record: record in the archive
 * @position: (array fixed-size=3): engine position of the flat's base
 * @error: return location for a #GError
 *
 * Adds an upright, animated billboard sized from its texture record
 * (lf_assets_get_billboard_size()).  When a mod replaces the billboard
 * with a 3D model (lf_assets_get_flat_model()), the model stands on the
 * flat's base instead and collides (lf_scene_get_flat_model()).
 * A custom archive (lf_assets_is_custom_archive()) draws its pack
 * images; a custom record no pack provides is skipped (reported once
 * by the assets), so one missing image never fails a whole build.
 *
 * Returns: %TRUE when added (or deliberately skipped by a hook, or a
 *   custom flat without an image)
 */
gboolean
lf_scene_add_flat(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	GError       **error
);

/**
 * lf_scene_add_flat_centered:
 * @self: an #LfScene
 * @archive: TEXTURE archive of the billboard
 * @record: record in the archive
 * @position: (array fixed-size=3): engine position of the flat's centre
 * @error: return location for a #GError
 *
 * As lf_scene_add_flat() for data that positions flats by their centre
 * (dungeon RDB blocks).
 *
 * Returns: %TRUE when added (or skipped by a hook)
 */
gboolean
lf_scene_add_flat_centered(
	LfScene       *self,
	guint          archive,
	guint          record,
	const gfloat  *position,
	GError       **error
);

/**
 * lf_scene_get_flat_count:
 * @self: an #LfScene
 *
 * Returns: the number of billboards
 */
guint
lf_scene_get_flat_count(LfScene *self);

/**
 * lf_scene_get_flat:
 * @self: an #LfScene
 * @index: a flat index
 * @archive: (out) (optional): texture archive
 * @record: (out) (optional): texture record
 * @position: (out caller-allocates) (array fixed-size=3) (optional): base
 *   position
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_scene_get_flat(
	LfScene *self,
	guint    index,
	guint   *archive,
	guint   *record,
	gfloat  *position
);

/**
 * lf_scene_get_flat_frame:
 * @self: an #LfScene
 * @index: a flat index
 * @frame: (out) (optional): the frame it shows now
 * @frames: (out) (optional): its frame count
 *   (lf_assets_get_flat_frame_count(), at least 1)
 *
 * The animation state lf_scene_update() steps at %LF_SCENE_FLAT_FPS.
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_scene_get_flat_frame(
	LfScene *self,
	guint    index,
	guint   *frame,
	guint   *frames
);

/**
 * lf_scene_set_flat_position:
 * @self: an #LfScene
 * @index: a flat index
 * @position: (array fixed-size=3): new base position
 *
 * Moves a flat (e.g. the player's body or a walking NPC).
 */
void
lf_scene_set_flat_position(
	LfScene      *self,
	guint         index,
	const gfloat *position
);

/**
 * lf_scene_set_flat_visible:
 * @self: an #LfScene
 * @index: a flat index
 * @visible: whether it is drawn
 */
void
lf_scene_set_flat_visible(
	LfScene  *self,
	guint     index,
	gboolean  visible
);

/**
 * lf_scene_get_flat_visible:
 * @self: an #LfScene
 * @index: a flat index
 *
 * Returns: %TRUE when the flat is drawn (flats start visible)
 */
gboolean
lf_scene_get_flat_visible(
	LfScene *self,
	guint    index
);

/**
 * lf_scene_add_marker:
 * @self: an #LfScene
 * @kind: what the marker is
 * @position: (array fixed-size=3): engine position
 */
void
lf_scene_add_marker(
	LfScene       *self,
	LfSceneMarker  kind,
	const gfloat  *position
);

/**
 * lf_scene_get_marker_count:
 * @self: an #LfScene
 * @kind: a marker kind
 *
 * Returns: markers of @kind
 */
guint
lf_scene_get_marker_count(
	LfScene       *self,
	LfSceneMarker  kind
);

/**
 * lf_scene_get_marker:
 * @self: an #LfScene
 * @kind: a marker kind
 * @index: index among markers of @kind
 * @position: (out caller-allocates) (array fixed-size=3): the position
 *
 * Returns: %TRUE when the marker exists
 */
gboolean
lf_scene_get_marker(
	LfScene       *self,
	LfSceneMarker  kind,
	guint          index,
	gfloat        *position
);

/**
 * lf_scene_add_spawn:
 * @self: an #LfScene
 * @spawn: a spawn record (copied)
 */
void
lf_scene_add_spawn(
	LfScene            *self,
	const LfSceneSpawn *spawn
);

/**
 * lf_scene_get_spawn_count:
 * @self: an #LfScene
 *
 * Returns: spawn records, in build order
 */
guint
lf_scene_get_spawn_count(LfScene *self);

/**
 * lf_scene_get_spawn:
 * @self: an #LfScene
 * @index: an index below lf_scene_get_spawn_count()
 *
 * Returns: (transfer none) (nullable): the record, valid as long as the
 *   scene
 */
const LfSceneSpawn *
lf_scene_get_spawn(
	LfScene *self,
	guint    index
);

/**
 * lf_scene_add_light:
 * @self: an #LfScene
 * @light: a light record (copied)
 *
 * Records a light source (M4 contract; builders call it, U4.6).  Lights
 * are data only: nothing is drawn differently until #LfLighting uses
 * them.
 */
void
lf_scene_add_light(
	LfScene            *self,
	const LfSceneLight *light
);

/**
 * lf_scene_get_light_count:
 * @self: an #LfScene
 *
 * Returns: light records, in build order
 */
guint
lf_scene_get_light_count(LfScene *self);

/**
 * lf_scene_get_light:
 * @self: an #LfScene
 * @index: an index below lf_scene_get_light_count()
 *
 * Returns: (transfer none) (nullable): the record, valid as long as the
 *   scene and until the next lf_scene_add_light()
 */
const LfSceneLight *
lf_scene_get_light(
	LfScene *self,
	guint    index
);

/**
 * lf_scene_get_start:
 * @self: an #LfScene
 * @position: (out caller-allocates) (array fixed-size=3): eye-level
 *   start position
 *
 * The player start: of all start markers, the one nearest the middle of
 * the scene's bounds (horizontally).  Towns carry several start markers
 * in their blocks; the central one is in the streets rather than at an
 * outlying block.
 *
 * Returns: %TRUE when the scene has a start marker
 */
gboolean
lf_scene_get_start(
	LfScene *self,
	gfloat  *position
);

/**
 * lf_scene_get_bounds:
 * @self: an #LfScene
 * @min: (out caller-allocates) (array fixed-size=3): minimum corner
 * @max: (out caller-allocates) (array fixed-size=3): maximum corner
 *
 * Bounds of every model chunk, flat base and scene object (its local
 * bounds at the current transform).  Empty scenes give zeros.
 */
void
lf_scene_get_bounds(
	LfScene *self,
	gfloat  *min,
	gfloat  *max
);

/**
 * lf_scene_update:
 * @self: an #LfScene
 * @delta: seconds since the last update
 *
 * Advances flat animations at %LF_SCENE_FLAT_FPS.
 */
void
lf_scene_update(
	LfScene *self,
	gfloat   delta
);

/**
 * lf_scene_get_collision_geometry:
 * @self: an #LfScene
 *
 * The static collision triangles of the scene, in the same engine
 * space and triangulation as the static model batch.  Builders append
 * every static model they add to the batch (models Daggerfall Unity
 * gives no collider, such as dungeon exit doors and tapestries, are
 * drawn only), the ground plane of exterior blocks, and tag interior
 * ladder models %LF_COLLISION_TAG_LADDER; movable models go to
 * lf_scene_add_object() with their own model-space collision instead.
 *
 * Returns: (transfer none): the scene's collision sink (never %NULL)
 */
LfCollisionGeometry *
lf_scene_get_collision_geometry(LfScene *self);

/**
 * lf_scene_add_object:
 * @self: an #LfScene
 * @object: (transfer none): a movable or activatable object
 *
 * Adds a scene object; the scene keeps a reference and draws its model
 * (if any) at the object's current transform.  Adding an object whose
 * load id is already present replaces nothing and logs a warning (load
 * ids are unique per scene).
 *
 * Models of objects are not part of the static batch: lf_scene_upload()
 * builds one small #LfModelBatch per distinct object model (textures as
 * the static batch at that time, see
 * lf_model_batch_copy_texture_settings()) and uploads it; objects added
 * after the upload get theirs immediately.  Each object is drawn under
 * its current transform.  Adding never loads models, so headless scenes
 * may hold objects of any model id; a model that cannot be loaded at
 * upload time is logged and its objects stay undrawn but present.
 */
void
lf_scene_add_object(
	LfScene       *self,
	LfSceneObject *object
);

/**
 * lf_scene_get_object_count:
 * @self: an #LfScene
 *
 * Returns: the number of scene objects
 */
guint
lf_scene_get_object_count(LfScene *self);

/**
 * lf_scene_get_object:
 * @self: an #LfScene
 * @index: an object index, in insertion order
 *
 * Returns: (transfer none) (nullable): the object, %NULL when @index is
 *   out of range
 */
LfSceneObject *
lf_scene_get_object(
	LfScene *self,
	guint    index
);

/**
 * lf_scene_find_object:
 * @self: an #LfScene
 * @load_id: a load id
 *
 * Returns: (transfer none) (nullable): the object with @load_id, or %NULL
 */
LfSceneObject *
lf_scene_find_object(
	LfScene *self,
	guint64  load_id
);

/**
 * lf_scene_find_closest_static_door:
 * @self: an #LfScene
 * @position: (array fixed-size=3): engine position to measure from
 * @door_type: an #LfStaticDoorType value, or -1 for any type
 *
 * The %LF_SCENE_OBJECT_KIND_STATIC_DOOR object whose door centre
 * (lf_scene_object_get_static_door_world()) is nearest to @position,
 * as Daggerfall Unity's `DaggerfallStaticDoors.FindClosestDoor`
 * (arrival in front of the door used, interior exits).
 *
 * Returns: (transfer none) (nullable): the door, or %NULL when the scene
 *   has no static door of @door_type
 */
LfSceneObject *
lf_scene_find_closest_static_door(
	LfScene      *self,
	const gfloat *position,
	gint          door_type
);

/**
 * lf_scene_find_building_door:
 * @self: an #LfScene
 * @key: the building and door
 * @any_door: %TRUE to accept any door of the building when no door has
 *   @key's door_index
 *
 * Finds the exterior door object of a building by its #LfBuildingKey
 * (block_x, block_y, record and door_index all equal).  With @any_door
 * the first door of the same block and record is returned when no door
 * index matches (scripts and tests that enter a building without
 * choosing a door).
 *
 * Returns: (transfer none) (nullable): the door object, or %NULL
 */
LfSceneObject *
lf_scene_find_building_door(
	LfScene             *self,
	const LfBuildingKey *key,
	gboolean             any_door
);

/**
 * lf_scene_upload:
 * @self: an #LfScene
 * @error: return location for a #GError
 *
 * Uploads geometry and every billboard frame texture.  Missing
 * billboard textures are warnings; the flat is hidden.  Flats added
 * afterwards (from the game thread, with the window open) get their
 * textures immediately; calling this again uploads only what is new.
 *
 * Returns: %TRUE when the model geometry uploaded
 */
gboolean
lf_scene_upload(
	LfScene  *self,
	GError  **error
);

/**
 * lf_scene_draw:
 * @self: an #LfScene
 * @camera_position: (array fixed-size=3): eye position for billboards
 *
 * Draws the static models, then every scene object's model at its
 * current transform, then billboards, inside the active 3D camera.
 */
void
lf_scene_draw(
	LfScene      *self,
	const gfloat *camera_position
);

/* --- M9 (U9.3): added models and billboard replacements --- */

/**
 * lf_scene_add_model_mesh:
 * @self: an #LfScene
 * @mesh: a model (usually a replacement or added model,
 *   docs/mods/models.org)
 * @engine: (nullable): engine-space placement of the model's origin;
 *   %NULL for the identity
 * @collide: append its collision (lf_mesh_get_collision_mesh()) to the
 *   static collision sink
 * @error: return location for a #GError
 *
 * Places a model that draws on its own (not merged into the static
 * batch), so it can be hidden; the world-data layer and scripts use it
 * for added models.  Collision only takes effect for models added while
 * the scene is built, before its collision world is made.
 *
 * Returns: the model's index (lf_scene_get_model()), or -1 with @error
 *   when its textures cannot be resolved
 */
gint
lf_scene_add_model_mesh(
	LfScene            *self,
	LfMesh             *mesh,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
);

/**
 * lf_scene_add_named_model:
 * @self: an #LfScene
 * @name: an added model's name (lf_model_registry_lookup())
 * @engine: (nullable): engine-space placement
 * @collide: as for lf_scene_add_model_mesh()
 * @error: return location for a #GError
 *
 * Looks the model up through the asset store, then as
 * lf_scene_add_model_mesh().
 *
 * Returns: the model's index, or -1 with @error
 */
gint
lf_scene_add_named_model(
	LfScene            *self,
	const gchar        *name,
	const LfTransform  *engine,
	gboolean            collide,
	GError            **error
);

/**
 * lf_scene_get_model_count:
 * @self: an #LfScene
 *
 * Returns: the models placed with lf_scene_add_model_mesh() or drawn in
 *   place of a billboard
 */
guint
lf_scene_get_model_count(LfScene *self);

/**
 * lf_scene_get_model:
 * @self: an #LfScene
 * @index: model index
 * @engine: (out caller-allocates) (optional): its placement
 *
 * Returns: (transfer none) (nullable): the model, or %NULL when @index
 *   is out of range
 */
LfMesh *
lf_scene_get_model(
	LfScene     *self,
	guint        index,
	LfTransform *engine
);

/**
 * lf_scene_set_model_visible:
 * @self: an #LfScene
 * @index: model index
 * @visible: whether it draws
 */
void
lf_scene_set_model_visible(
	LfScene  *self,
	guint     index,
	gboolean  visible
);

/**
 * lf_scene_set_model_transform:
 * @self: an #LfScene
 * @index: model index
 * @engine: the model's new engine-space placement
 *
 * Moves a model placed with lf_scene_add_model_mesh() without adding it
 * again (a carried piece of furniture follows the player this way).
 * Collision appended when the model was added does not move with it.
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_scene_set_model_transform(
	LfScene            *self,
	guint               index,
	const LfTransform  *engine
);

/**
 * lf_scene_get_flat_model:
 * @self: an #LfScene
 * @flat: flat index
 *
 * A flat whose billboard a mod replaced with a 3D model
 * (lf_assets_get_flat_model()) keeps its index, records, position and
 * visibility; the model draws in its place (moving and hiding with it)
 * and its billboard never draws.
 *
 * Returns: the index of the model drawing the flat, or -1 when it is a
 *   billboard
 */
gint
lf_scene_get_flat_model(
	LfScene *self,
	guint    flat
);

/* --- M13 (U13.9): the placed static models --- */

/**
 * lf_scene_add_placement:
 * @self: an #LfScene
 * @model_id: the ARCH3D model id
 * @centre: (array fixed-size=3): the centre of its bounds, scene space
 * @radius: half its horizontal extent in metres
 *
 * Records where a builder placed a static model (the builders call it
 * through lf_scene_geometry_add_static_mesh()), so features that act on
 * furniture (searchables, gravestones; docs/activities/world.org) can
 * find a model by its id after the batch merged it.
 */
void
lf_scene_add_placement(
	LfScene      *self,
	guint32       model_id,
	const gfloat *centre,
	gfloat        radius
);

/**
 * lf_scene_get_placement_count:
 * @self: an #LfScene
 *
 * Returns: the static models recorded with lf_scene_add_placement()
 */
guint
lf_scene_get_placement_count(LfScene *self);

/**
 * lf_scene_get_placement:
 * @self: an #LfScene
 * @index: a placement index
 * @model_id: (out) (optional): the model id
 * @centre: (out caller-allocates) (array fixed-size=3) (optional): the
 *   centre of its bounds
 * @radius: (out) (optional): half its horizontal extent
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_scene_get_placement(
	LfScene *self,
	guint    index,
	guint32 *model_id,
	gfloat  *centre,
	gfloat  *radius
);

G_END_DECLS

#endif /* LF_SCENE_H */
