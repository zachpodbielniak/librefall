/*
 * lf-world.h - the space switcher: exterior, dungeon, interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M2 contract (U2.0); implemented by U2.4 (world + transitions),
 * porting Daggerfall Unity's PlayerEnterExit (MIT).  See
 * docs/design/m2-contract.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_H
#define LF_WORLD_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "assets/lf-assets.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-woods-file.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"
#include "world/lf-scene-object.h"
#include "world/lf-world-time.h"
#include "world/lf-overworld.h"
#include "world/lf-custom-dungeon.h"
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LfArrivalPoint:
 * @position: (array fixed-size=3): feet position, engine space
 * @yaw: heading in degrees (#LfCameraRig convention)
 *
 * Where a transition put the player.  Plain value type.
 */
typedef struct {
	gfloat position[3];
	gfloat yaw;
} LfArrivalPoint;

#define LF_TYPE_WORLD (lf_world_get_type())

G_DECLARE_FINAL_TYPE(LfWorld, lf_world, LF, WORLD, GObject)

/**
 * LfWorld:
 *
 * The world the player is in, one #LfSpace at a time:
 *
 * - %LF_SPACE_EXTERIOR: the streamed #LfOverworld (created lazily on the
 *   first exterior arrival, kept while inside so leaving is fast);
 * - %LF_SPACE_DUNGEON: an #LfScene built by lf_dungeon_builder_build();
 * - %LF_SPACE_INTERIOR: an #LfScene built by lf_interior_builder_build(),
 *   plus the exterior return point (map pixel, door position, heading).
 *
 * Every transition is synchronous and headless: it builds the new
 * scene and its collision (#LfCollisionWorld: static geometry, scene
 * objects, terrain for the exterior), picks the arrival point, then
 * notifies in this order:
 *
 * 1. %LF_HOOK_INTERIOR_EXIT / %LF_HOOK_DUNGEON_EXIT for the space left;
 * 2. %LF_HOOK_INTERIOR_ENTER / %LF_HOOK_DUNGEON_ENTER for the space
 *    entered (exterior arrivals report location changes through the
 *    overworld's own %LF_HOOK_LOCATION_ENTER at its next update);
 * 3. the #LfWorld::space-changed signal (presentation: #LfGame uploads
 *    the new scene in its transition state and releases the old one);
 * 4. %LF_HOOK_SPACE_CHANGED for scripts.
 *
 * Fields of the enter/exit hooks are those of docs/hooks/reference.org
 * (location-name, region-name, map-x, map-y; interiors add
 * building-index, building-type, building-type-name, block-x, block-y,
 * block-name).  A failed transition leaves the current space untouched.
 *
 * Exterior arrivals run the overworld's first update at the arrival
 * point before the notifications: %LF_HOOK_MAP_PIXEL_CHANGED and
 * %LF_HOOK_LOCATION_ENTER (when the pixel changed) follow the exit hook,
 * the floating origin is rebased (#LfWorld::origin-shifted) and the
 * whole view distance is loaded.  While inside, the overworld is kept
 * but not updated (streaming is suppressed).
 *
 * The world does not move the player: #LfWorld::space-changed handlers
 * (the session) put the player at lf_world_get_arrival().
 *
 * Collision of the active space is rebuilt on every transition: the
 * scene's static triangles and objects inside; outside the terrain and
 * one static chunk per loaded map pixel (plus engine-space proxies of
 * the pixel scenes' objects, whose ray hits carry the real objects'
 * load ids).  Collision failures are logged and never fail a
 * transition.
 *
 * #LfSession owns the world; the world never owns graphics resources.
 * Single-threaded.
 */

/**
 * LfWorld::space-changed:
 * @world: the #LfWorld
 * @space: the new #LfSpace
 * @previous: the #LfSpace left
 *
 * Emitted after a transition completed and its hooks ran.  Handlers
 * may read lf_world_get_scene() and lf_world_get_arrival().
 */

/**
 * LfWorld::origin-shifted:
 * @world: the #LfWorld
 * @x: X offset added to every engine position
 * @y: Y offset
 * @z: Z offset
 *
 * The exterior's floating origin moved (in lf_world_update() or during
 * an exterior arrival).  The world already moved its own positions, the
 * collision and lf_world_get_arrival(); the presentation moves its
 * camera and its own flats.  lf_world_update()'s offset reports the same
 * shift to its caller.
 */

/**
 * lf_world_new:
 * @config: `world.view-distance`, `world.time-scale`
 * @hooks: the bus enter/exit and space hooks are emitted on
 * @assets: textures and models for the scenes
 * @maps: MAPS.BSA (with CLIMATE.PAK / POLITIC.PAK attached)
 * @blocks: BLOCKS.BSA
 * @woods: (nullable): WOODS.WLD; without it the exterior cannot be
 *   entered (lf_world_teleport_map_pixel() fails)
 * @clock: the session's world clock (shared with the overworld)
 *
 * Returns: (transfer full): a world in %LF_SPACE_NONE
 */
LfWorld *
lf_world_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWoodsFile  *woods,
	LfWorldTime  *clock
);

/**
 * lf_world_get_space:
 * @self: an #LfWorld
 *
 * Returns: the current space
 */
LfSpace
lf_world_get_space(LfWorld *self);

/**
 * lf_world_enter_dungeon:
 * @self: an #LfWorld
 * @location: a location with a dungeon
 * @prefer_enter_marker: arrive at the entrance block's enter marker
 *   (walking in through the exterior door) rather than its start marker
 *   (new game, teleport); falls back to the other when missing
 * @error: return location for a #GError
 *
 * Builds the location's dungeon and puts the player in it (Daggerfall
 * Unity `PlayerEnterExit.StartDungeonInterior` /
 * `TransitionDungeonInterior`).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND when @location has no
 *   dungeon
 */
gboolean
lf_world_enter_dungeon(
	LfWorld     *self,
	LfLocation  *location,
	gboolean     prefer_enter_marker,
	GError     **error
);

/**
 * lf_world_enter_custom_dungeon:
 * @self: an #LfWorld
 * @location: the location the dungeon belongs to (its map pixel, its
 *   climate and dungeon textures); it needs no dungeon of its own
 * @dungeon: the layout and enemies (a reference is kept while inside)
 * @error: return location for a #GError
 *
 * M13 (U13.4).  Builds @dungeon's blocks (lf_dungeon_builder_add_rdb()
 * each), rewrites its enemy markers to lf_custom_dungeon_pick_enemy()
 * and puts the player at the starting block's enter marker (else its
 * start marker).  Entered from the exterior, the way back out is where
 * the player stood: lf_world_exit_interior() returns there.  The space
 * is %LF_SPACE_DUNGEON with the key "dungeon:<x>,<y>:<tag>";
 * %LF_HOOK_DUNGEON_ENTER and %LF_HOOK_DUNGEON_EXIT carry "custom-tag".
 * Saved with the world (world section version 2), so a load rebuilds it.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND or
 *   %LF_ERROR_INVALID_DATA (lf_custom_dungeon_validate(), no marker)
 *   leave the current space untouched
 */
gboolean
lf_world_enter_custom_dungeon(
	LfWorld          *self,
	LfLocation       *location,
	LfCustomDungeon  *dungeon,
	GError          **error
);

/**
 * lf_world_get_custom_dungeon:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the custom dungeon the player is
 *   in, %NULL anywhere else
 */
LfCustomDungeon *
lf_world_get_custom_dungeon(LfWorld *self);

/**
 * lf_world_enter_building:
 * @self: an #LfWorld
 * @location: the location the building belongs to
 * @block_x: RMB block column
 * @block_y: RMB block row
 * @record: building subrecord index in the block
 * @door_index: exterior door used (decides the return point), -1 when
 *   unknown (scripts, tests)
 * @error: return location for a #GError
 *
 * Builds the interior and puts the player at its enter marker (the
 * most central %LF_SCENE_MARKER_START, else the first door face), facing
 * away from the nearest door face.  When called from the exterior, the
 * return point is outside the building's static door with @door_index
 * (the nearest of its doors when @door_index is -1), facing away from it;
 * without such a door it is where the player stood (the last
 * lf_world_update() position).  An interior entered from another
 * interior keeps the first one's return point.  The %LF_HOOK_ENTER_BUILDING decision is the
 * caller's (#LfActivation); this function always enters.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_world_enter_building(
	LfWorld     *self,
	LfLocation  *location,
	guint        block_x,
	guint        block_y,
	guint        record,
	gint         door_index,
	GError     **error
);

/**
 * lf_world_exit_interior:
 * @self: an #LfWorld
 * @error: return location for a #GError
 *
 * Leaves an interior or a dungeon for the exterior: an interior returns
 * to its return point (outside the door used), a dungeon to
 * %LF_ARRIVAL_DUNGEON_ENTRANCE of its location (also when the game
 * started inside it and no exterior was ever loaded).
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED when already outside
 */
gboolean
lf_world_exit_interior(
	LfWorld  *self,
	GError  **error
);

/**
 * lf_world_teleport_map_pixel:
 * @self: an #LfWorld
 * @map_x: world map pixel X (0..999)
 * @map_y: world map pixel Y (0..499)
 * @arrival: where in the pixel to arrive
 * @error: return location for a #GError
 *
 * Enters (or stays in) the exterior at a map pixel: Daggerfall Unity's
 * `StreamingWorld.TeleportToCoordinates` with a reposition method.
 * Leaves any interior or dungeon first.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_world_teleport_map_pixel(
	LfWorld    *self,
	gint        map_x,
	gint        map_y,
	LfArrival   arrival,
	GError    **error
);

/**
 * lf_world_update:
 * @self: an #LfWorld
 * @player_feet: (array fixed-size=3): the player's feet position
 * @delta: seconds
 * @out_offset: (out caller-allocates) (array fixed-size=3) (optional):
 *   floating origin shift the caller applies to every position it keeps
 *
 * One simulation tick of the active space: exterior streaming (which
 * also moves collision chunks) and scene animation.  The world clock is
 * advanced by #LfSession, not here.
 *
 * Returns: %TRUE when the floating origin moved
 */
gboolean
lf_world_update(
	LfWorld      *self,
	const gfloat *player_feet,
	gdouble       delta,
	gfloat       *out_offset
);

/**
 * lf_world_get_arrival:
 * @self: an #LfWorld
 * @out: (out caller-allocates): where the last transition put the player
 *
 * Returns: %FALSE before the first transition
 */
gboolean
lf_world_get_arrival(
	LfWorld        *self,
	LfArrivalPoint *out
);

/**
 * lf_world_get_scene:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the dungeon or interior scene,
 *   %NULL in the exterior and before the first transition
 */
LfScene *
lf_world_get_scene(LfWorld *self);

/**
 * lf_world_set_roads:
 * @self: an #LfWorld
 * @roads: (nullable): the road network the exterior paints, %NULL for
 *   none
 *
 * M10 (U10.2): the overworld's sampler paints @roads into the map
 * pixels it loads from now on (lf_terrain_sampler_set_roads()); pixels
 * already loaded keep their tiles until they stream again.
 */
void
lf_world_set_roads(
	LfWorld       *self,
	LfRoadNetwork *roads
);

/**
 * lf_world_set_building_tint:
 * @self: an #LfWorld
 * @func: (nullable) (scope call): asks whether a building is drawn tinted,
 *   %NULL for none
 * @user_data: the data for @func
 *
 * Gaps (G10): the exterior (the overworld's map pixels built from now
 * on) and the location builders draw the buildings @func tints darker:
 * the living world uses it for buildings wrecked by raids.  The caller
 * clears it (%NULL) before @user_data goes.
 */
void
lf_world_set_building_tint(
	LfWorld            *self,
	LfBuildingTintFunc  func,
	gpointer            user_data
);

/**
 * lf_world_get_woods:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): WOODS.WLD, %NULL when the world
 *   was created without it
 */
LfWoodsFile *
lf_world_get_woods(LfWorld *self);

/**
 * lf_world_get_roads:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the road network set with
 *   lf_world_set_roads()
 */
LfRoadNetwork *
lf_world_get_roads(LfWorld *self);

/**
 * lf_world_get_overworld:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the overworld once the exterior
 *   was entered (also while inside, for the return trip), else %NULL
 */
LfOverworld *
lf_world_get_overworld(LfWorld *self);

/**
 * lf_world_get_collision:
 * @self: an #LfWorld
 *
 * Returns: (transfer none): the collision world of the current space
 *   (empty in %LF_SPACE_NONE); the same object across transitions
 */
LfCollisionWorld *
lf_world_get_collision(LfWorld *self);

/**
 * lf_world_get_location:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the dungeon's or interior's
 *   location, or the overworld's current location outside
 */
LfLocation *
lf_world_get_location(LfWorld *self);

/**
 * lf_world_get_interior:
 * @self: an #LfWorld
 * @out_key: (out caller-allocates) (optional): the building entered
 * @out_building_type: (out) (optional): its building type (RMB value)
 *
 * Returns: %TRUE in %LF_SPACE_INTERIOR
 */
gboolean
lf_world_get_interior(
	LfWorld       *self,
	LfBuildingKey *out_key,
	gint          *out_building_type
);

/**
 * lf_world_get_block_name:
 * @self: an #LfWorld
 *
 * Gaps (G10): the RMB block of the interior entered (the RDB block name
 * of a dungeon's entry, when recorded), as resolved against BLOCKS.BSA.
 *
 * Returns: (transfer none) (nullable): the block name, %NULL outside
 */
const gchar *
lf_world_get_block_name(LfWorld *self);

/**
 * lf_world_get_map_pixel:
 * @self: an #LfWorld
 * @map_x: (out) (optional): world map pixel X of the player
 * @map_y: (out) (optional): world map pixel Y
 *
 * Inside, the pixel of the dungeon's or interior's location.
 *
 * Returns: %FALSE in %LF_SPACE_NONE
 */
gboolean
lf_world_get_map_pixel(
	LfWorld *self,
	gint    *map_x,
	gint    *map_y
);

/**
 * lf_world_find_object:
 * @self: an #LfWorld
 * @load_id: a scene object load id
 *
 * Searches the active scene, or the loaded exterior pixel scenes.
 *
 * Returns: (transfer none) (nullable): the object, or %NULL
 */
LfSceneObject *
lf_world_find_object(
	LfWorld *self,
	guint64  load_id
);

/**
 * lf_world_get_clock:
 * @self: an #LfWorld
 *
 * Returns: (transfer none): the world clock given to lf_world_new()
 */
LfWorldTime *
lf_world_get_clock(LfWorld *self);

/**
 * lf_world_get_config:
 * @self: an #LfWorld
 *
 * Returns: (transfer none): the configuration given to lf_world_new()
 *   (the navigator chooses by `ai.navigation`, M12)
 */
LfConfig *
lf_world_get_config(LfWorld *self);

/**
 * lf_world_get_maps:
 * @self: an #LfWorld
 *
 * Returns: (transfer none): MAPS.BSA
 */
LfMapsFile *
lf_world_get_maps(LfWorld *self);

/**
 * lf_world_get_blocks:
 * @self: an #LfWorld
 *
 * Returns: (transfer none): BLOCKS.BSA
 */
LfBlocksFile *
lf_world_get_blocks(LfWorld *self);

/* --- M3 contract (U3.0): persistence --- */

/**
 * lf_world_get_space_key:
 * @self: an #LfWorld
 *
 * A stable name of the active space for per-space records (dead enemies,
 * looted containers, door states): "none", "exterior",
 * "dungeon:<map x>,<map y>" or
 * "interior:<map x>,<map y>:<block x>,<block y>:<record>".
 *
 * Returns: (transfer full): the key
 */
gchar *
lf_world_get_space_key(LfWorld *self);

/**
 * lf_world_save_state:
 * @self: an #LfWorld
 *
 * The active space for save games (U3.6): `a{sv}` with "space" (nick),
 * "map-x", "map-y", the interior's "block-x", "block-y", "record",
 * "door-index", and the exterior return point of an interior
 * ("return-x", "return-y", "return-z", "return-yaw", "return-map-x",
 * "return-map-y", "has-return").
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_world_save_state(LfWorld *self);

/**
 * lf_world_restore_state:
 * @self: an #LfWorld
 * @state: a state from lf_world_save_state()
 * @error: return location for a #GError
 *
 * Rebuilds the saved space through the normal transitions
 * (lf_world_enter_dungeon(), lf_world_enter_building(),
 * lf_world_teleport_map_pixel(); hooks fire as usual) and restores the
 * interior's return point.  The caller places the player afterwards.
 *
 * Returns: %TRUE on success; on failure the world is as before
 */
gboolean
lf_world_restore_state(
	LfWorld   *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_world_pin_dungeon_layout:
 * @self: an #LfWorld
 * @uid: a quest run
 * @region: the dungeon's region index
 * @location: the dungeon's location index in the region
 *
 * A quest bound a site in this dungeon: it keeps the layout of the
 * `enhancements.smaller-dungeons` setting as it is now until the run
 * ends (Daggerfall Unity Quest.SmallerDungeonsState), so the quest's
 * markers stay where they were chosen.  A run's first pin stays; pins
 * are saved with the world.
 */
void
lf_world_pin_dungeon_layout(
	LfWorld *self,
	guint64  uid,
	gint     region,
	gint     location
);

/**
 * lf_world_unpin_dungeon_layout:
 * @self: an #LfWorld
 * @uid: a quest run
 *
 * The run ended: its dungeon follows the setting again.
 */
void
lf_world_unpin_dungeon_layout(
	LfWorld *self,
	guint64  uid
);

/**
 * lf_world_clear_dungeon_layout_pins:
 * @self: an #LfWorld
 *
 * Drops every pin (a new game).
 */
void
lf_world_clear_dungeon_layout_pins(LfWorld *self);

/**
 * lf_world_take_dungeon_layout_changed:
 * @self: an #LfWorld
 *
 * Whether the last lf_world_restore_state() entered a dungeon whose
 * layout differs from the one the save was made in (the smaller-dungeons
 * setting changed since); the flag is cleared.  The player then stays at
 * the start marker (Daggerfall Unity SerializablePlayer).
 *
 * Returns: %TRUE once after such a restore
 */
gboolean
lf_world_take_dungeon_layout_changed(LfWorld *self);

/* --- M10 (U10.3): interiors built by their owners ----------------------- */

/**
 * LfWorldCustomInteriorFunc:
 * @world: the #LfWorld
 * @key: the interior's key ("PREFIX" or "PREFIX:REST", as given to
 *   lf_world_enter_custom_interior() or read from a save)
 * @out_record: (out): the building subrecord of the returned block to lay
 *   out (0 when not set)
 * @out_name: (out) (transfer full) (optional): the name the interior's
 *   stand-in location reports ("Caravan"); the prefix when not set
 * @error: return location for a #GError
 * @user_data: the data given to lf_world_set_custom_interior_func()
 *
 * Builds the RMB block of a custom interior.  Called on entry and when a
 * save made inside is loaded, so the block must follow from @key alone.
 *
 * Returns: (transfer full) (nullable): the block, or %NULL with @error
 */
typedef LfRmbBlock *(*LfWorldCustomInteriorFunc) (LfWorld      *world,
                                                  const gchar  *key,
                                                  guint        *out_record,
                                                  gchar       **out_name,
                                                  GError      **error,
                                                  gpointer      user_data);

/**
 * lf_world_set_custom_interior_func:
 * @self: an #LfWorld
 * @prefix: the keys' prefix (no ':')
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): the builder,
 *   %NULL to remove it
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced or removed
 *
 * Registers the builder of the interiors whose keys start with @prefix
 * (a wagon's caravan registers "caravan").
 */
void
lf_world_set_custom_interior_func(
	LfWorld                    *self,
	const gchar                *prefix,
	LfWorldCustomInteriorFunc   func,
	gpointer                    user_data,
	GDestroyNotify              destroy
);

/**
 * lf_world_enter_custom_interior:
 * @self: an #LfWorld
 * @key: the interior's key; its prefix names the builder
 * @error: return location for a #GError
 *
 * Enters an interior that belongs to no location of the maps: the
 * builder's block is laid out like a building's
 * (lf_interior_builder_build()), the player lands at its start marker
 * (else its first door) facing away from the door.  The space is
 * %LF_SPACE_INTERIOR with no building type (-1) and a stand-in location
 * named by the builder at the player's map pixel and its region, so the
 * interior hooks fire as for a building.  Entered from the exterior, the
 * way back is where the player stood; its doors and
 * lf_world_exit_interior() lead there.  The world's save records @key
 * ("custom-interior"), so a load rebuilds the interior with the same
 * builder (registered before the load).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND without a builder for
 *   the prefix or without an enter marker, else the builder's error
 */
gboolean
lf_world_enter_custom_interior(
	LfWorld      *self,
	const gchar  *key,
	GError      **error
);

/**
 * lf_world_get_custom_interior:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the key of the custom interior
 *   the player is in, %NULL elsewhere
 */
const gchar *
lf_world_get_custom_interior(LfWorld *self);

/* --- M12 (U12.5): dungeon instances (delves) --- */

/**
 * lf_world_enter_dungeon_layout:
 * @self: an #LfWorld
 * @location: a location with a dungeon
 * @blocks: (array length=n_blocks): the layout to build instead of the
 *   location's own (block names must exist in BLOCKS.BSA; one block
 *   should be the starting block)
 * @n_blocks: blocks in @blocks
 * @instance: the instance tag (letters, digits and '-'), e.g. "delve"
 * @prefer_enter_marker: as lf_world_enter_dungeon()
 * @error: return location for a #GError
 *
 * lf_world_enter_dungeon() with another layout of the same dungeon (its
 * texture table, climate and exits stay the location's).  While the
 * player is inside, lf_world_get_space_key() is
 * "dungeon:<map x>,<map y>:<instance>", so the instance's enemies, loot,
 * doors and automap are kept apart from the classic dungeon's; the
 * dungeon-enter and dungeon-exit hooks carry "instance".  Leaving goes
 * to the location's dungeon entrance as usual.  A save made inside
 * stores the classic dungeon (the instance's owner rebuilds it).
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for an empty layout
 *   or a bad tag, %LF_ERROR_NOT_FOUND for a missing block or marker
 */
gboolean
lf_world_enter_dungeon_layout(
	LfWorld               *self,
	LfLocation            *location,
	const LfDungeonBlock  *blocks,
	guint                  n_blocks,
	const gchar           *instance,
	gboolean               prefer_enter_marker,
	GError               **error
);

/**
 * lf_world_get_instance:
 * @self: an #LfWorld
 *
 * Returns: (transfer none) (nullable): the instance tag of the dungeon
 *   the player is in (lf_world_enter_dungeon_layout()), %NULL in a
 *   classic dungeon or outside
 */
const gchar *
lf_world_get_instance(LfWorld *self);

G_END_DECLS

#endif /* LF_WORLD_H */
