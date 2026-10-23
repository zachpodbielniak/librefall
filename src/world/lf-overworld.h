/*
 * lf-overworld.h - the streamed overworld: terrain, nature, locations, sky
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_OVERWORLD_H
#define LF_OVERWORLD_H

#include <glib-object.h>
#include "lf-types.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "assets/lf-assets.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-woods-file.h"
#include "formats/lf-blocks-file.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"
#include "world/lf-terrain-sampler.h"
#include "world/lf-world-time.h"
#include "world/lf-streaming-plan.h"
#include "world/lf-wod-locations.h"

G_BEGIN_DECLS

/**
 * LF_OVERWORLD_DEFAULT_LOAD_BUDGET:
 *
 * Map pixels lf_overworld_update() loads per call by default, so one
 * frame never samples and builds more than one terrain chunk.
 */
#define LF_OVERWORLD_DEFAULT_LOAD_BUDGET (1)

#define LF_TYPE_OVERWORLD (lf_overworld_get_type())

G_DECLARE_FINAL_TYPE(LfOverworld, lf_overworld, LF, OVERWORLD, GObject)

/**
 * LfOverworld:
 *
 * The streamed Daggerfall overworld, Daggerfall Unity's StreamingWorld
 * with its terrain, nature and location game objects.  It owns an
 * #LfTerrainSampler, an #LfStreamingPlan (view distance bound to
 * `world.view-distance`), an #LfWorldTime (scale bound to
 * `world.time-scale`), one terrain chunk per loaded map pixel and, per
 * loaded map pixel, an #LfScene holding the pixel's nature billboards
 * and its location (if any).
 *
 * The core is headless: lf_overworld_update() advances the clock,
 * emits %LF_HOOK_TIME_OF_DAY, %LF_HOOK_MAP_PIXEL_CHANGED,
 * %LF_HOOK_LOCATION_EXIT and %LF_HOOK_LOCATION_ENTER, loads map pixels
 * nearest first within a per-call budget, unloads pixels that left the
 * view distance and moves the floating origin.  Only
 * lf_overworld_upload(), lf_overworld_draw() and
 * lf_overworld_release_gpu() need a graphics context.
 *
 * Per-pixel scenes are built in a local frame anchored at the pixel's
 * location origin (or its south-west corner when it has no location)
 * and drawn translated by the anchor's current engine position, so a
 * floating origin shift moves no geometry.  See
 * lf_overworld_get_pixel_scene_origin().
 *
 * M2: an overworld made with lf_overworld_new_with_clock() runs on a
 * clock owned by someone else (#LfSession's world clock): it reads the
 * clock for seasons and the sky but neither advances it nor emits
 * %LF_HOOK_TIME_OF_DAY.  The #LfOverworld::pixel-loaded and
 * #LfOverworld::pixel-unloaded signals tell #LfWorld when a map pixel's
 * scene appears or goes away, so it can add or remove the pixel's
 * collision chunk.
 */

/**
 * LfOverworld::pixel-loaded:
 * @overworld: the #LfOverworld
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * Emitted when a map pixel finished loading: its record, terrain chunk
 * (when it could be sampled) and scene (lf_overworld_get_pixel_scene())
 * exist.  Emitted by lf_overworld_update(), lf_overworld_load_pending()
 * and the start functions.
 */

/**
 * LfOverworld::pixel-unloaded:
 * @overworld: the #LfOverworld
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * Emitted just before a loaded map pixel is dropped (it left the view
 * distance, or a start function restarts the overworld); its scene is
 * still readable from the handler.
 */

/**
 * lf_overworld_new:
 * @config: the configuration (`world.view-distance`, `world.time-scale`)
 * @hooks: the hook bus events are emitted on
 * @assets: textures and models for scenes and ground tiles
 * @woods: WOODS.WLD
 * @maps: MAPS.BSA with its CLIMATE.PAK and POLITIC.PAK
 * @blocks: (nullable): BLOCKS.BSA; without it locations are not built
 *   and their ground is not flattened
 *
 * The overworld starts with nothing loaded; call
 * lf_overworld_start_at_location() or lf_overworld_start_at_map_pixel().
 *
 * Returns: (transfer full): a new overworld
 */
LfOverworld *
lf_overworld_new(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks
);

/**
 * lf_overworld_new_with_clock:
 * @config: the configuration (`world.view-distance`)
 * @hooks: the hook bus events are emitted on
 * @assets: textures and models for scenes and ground tiles
 * @woods: WOODS.WLD
 * @maps: MAPS.BSA with its CLIMATE.PAK and POLITIC.PAK
 * @blocks: (nullable): BLOCKS.BSA
 * @clock: the world clock to share (a reference is kept)
 *
 * As lf_overworld_new(), but on a shared clock: lf_overworld_update()
 * leaves @clock alone (its owner advances it and emits
 * %LF_HOOK_TIME_OF_DAY), and lf_overworld_get_world_time() returns it.
 *
 * Returns: (transfer full): a new overworld
 */
LfOverworld *
lf_overworld_new_with_clock(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfAssets     *assets,
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks,
	LfWorldTime  *clock
);

/**
 * lf_overworld_get_clock_shared:
 * @self: an #LfOverworld
 *
 * Returns: %TRUE when the clock was given to
 *   lf_overworld_new_with_clock() (and is not advanced here)
 */
gboolean
lf_overworld_get_clock_shared(LfOverworld *self);

/**
 * lf_overworld_get_hooks:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): the hook bus
 */
LfHookBus *
lf_overworld_get_hooks(LfOverworld *self);

/**
 * lf_overworld_get_assets:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): the assets
 */
LfAssets *
lf_overworld_get_assets(LfOverworld *self);

/**
 * lf_overworld_get_maps:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): MAPS.BSA
 */
LfMapsFile *
lf_overworld_get_maps(LfOverworld *self);

/**
 * lf_overworld_get_sampler:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): the terrain sampler
 */
LfTerrainSampler *
lf_overworld_get_sampler(LfOverworld *self);

/**
 * lf_overworld_get_streaming_plan:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): the streaming plan (floating origin and
 *   coordinate conversions)
 */
LfStreamingPlan *
lf_overworld_get_streaming_plan(LfOverworld *self);

/**
 * lf_overworld_get_world_time:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none): the world clock lf_overworld_update()
 *   advances (or the shared clock, which it does not advance)
 */
LfWorldTime *
lf_overworld_get_world_time(LfOverworld *self);

/**
 * lf_overworld_get_load_budget:
 * @self: an #LfOverworld
 *
 * Returns: map pixels loaded per lf_overworld_update()
 */
guint
lf_overworld_get_load_budget(LfOverworld *self);

/**
 * lf_overworld_set_building_tint:
 * @self: an #LfOverworld
 * @func: (nullable) (scope call): a building's tint, %NULL for none
 * @user_data: the data for @func
 *
 * Gaps (G10): the map pixels built from now on draw the buildings @func
 * names darker (lf_world_set_building_tint() sets it for the world).
 */
void
lf_overworld_set_building_tint(
	LfOverworld        *self,
	LfBuildingTintFunc  func,
	gpointer            user_data
);

/**
 * lf_overworld_set_threaded:
 * @self: an #LfOverworld
 * @threaded: sample pending map pixels on worker threads
 *
 * Threaded streaming (M7 contract): the pending map pixels, nearest
 * first, are sampled (terrain heights, tiles, location placement) and
 * their nature laid out on two worker threads, at most six ahead; each
 * lf_overworld_update() builds the scenes of the pixels whose samples
 * are ready (up to the load budget) on the calling thread, so crossing
 * a pixel boundary no longer costs a frame the sampling's 14 ms.  The
 * results are those of synchronous streaming (the same pure
 * functions); only the frame a pixel appears in can differ, so the
 * windowed game turns it on and headless runs keep the deterministic
 * synchronous default.  lf_overworld_load_pending() never waits for a
 * worker.  Turning it off waits for the workers.
 */
void
lf_overworld_set_threaded(
	LfOverworld *self,
	gboolean     threaded
);

/**
 * lf_overworld_get_threaded:
 * @self: an #LfOverworld
 *
 * Returns: whether streaming samples on worker threads
 */
gboolean
lf_overworld_get_threaded(LfOverworld *self);

/**
 * lf_overworld_set_load_budget:
 * @self: an #LfOverworld
 * @budget: map pixels loaded per lf_overworld_update(), at least 1
 */
void
lf_overworld_set_load_budget(
	LfOverworld *self,
	guint        budget
);

/**
 * lf_overworld_start_at_map_pixel:
 * @self: an #LfOverworld
 * @map_pixel_x: start map pixel X (clamped to the map)
 * @map_pixel_y: start map pixel Y (clamped to the map)
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the player's feet position in engine space
 * @error: return location for a #GError
 *
 * StreamingWorld.InitWorld (start, teleport, fast travel): drops every
 * loaded map pixel, makes the pixel the floating origin and loads it at
 * once.  The start position is the location's start marker (feet level)
 * when the pixel has a built location, otherwise the pixel's centre on
 * the ground.  The next lf_overworld_update() reports the map pixel
 * change and queues the rest of the view distance.
 *
 * Returns: %TRUE on success; %FALSE when sampling the start pixel failed
 *   (the overworld is then empty)
 */
gboolean
lf_overworld_start_at_map_pixel(
	LfOverworld  *self,
	gint          map_pixel_x,
	gint          map_pixel_y,
	gfloat       *out_position,
	GError      **error
);

/**
 * lf_overworld_start_at_location:
 * @self: an #LfOverworld
 * @location: a location from the overworld's MAPS.BSA
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the player's feet position in engine space
 * @error: return location for a #GError
 *
 * lf_overworld_start_at_map_pixel() at the location's map pixel (its
 * exterior map id).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_overworld_start_at_location(
	LfOverworld  *self,
	LfLocation   *location,
	gfloat       *out_position,
	GError      **error
);

/**
 * lf_overworld_get_start_position:
 * @self: an #LfOverworld
 * @out_position: (out caller-allocates) (array fixed-size=3): the feet
 *   position chosen by the last start, in current engine space (shifted
 *   by every rebase since)
 */
void
lf_overworld_get_start_position(
	LfOverworld *self,
	gfloat      *out_position
);

/**
 * lf_overworld_update:
 * @self: an #LfOverworld
 * @player_position: (array fixed-size=3): the player's engine position
 *   (feet, or the free camera's eye)
 * @delta: real seconds since the previous update
 * @out_offset: (out caller-allocates) (array fixed-size=3) (optional):
 *   the floating origin shift; add it to every engine position the
 *   caller keeps (player, camera, its own flats)
 *
 * One frame of the overworld, in this order:
 * 1. advance the world clock by @delta; emit %LF_HOOK_TIME_OF_DAY when
 *    the hour changed (skipped on a shared clock);
 * 2. update the streaming plan; when the map pixel changed, emit
 *    %LF_HOOK_MAP_PIXEL_CHANGED, then %LF_HOOK_LOCATION_EXIT for the
 *    location left and %LF_HOOK_LOCATION_ENTER for the one entered;
 * 3. unload map pixels that left the view distance, queue the new ones
 *    nearest first;
 * 4. load up to the load budget of queued pixels (terrain chunk, nature,
 *    location);
 * 5. animate the loaded scenes;
 * 6. move the floating origin when the player left the origin pixel or
 *    is too far above or below it.
 *
 * Returns: %TRUE when the floating origin moved (@out_offset non-zero)
 */
gboolean
lf_overworld_update(
	LfOverworld  *self,
	const gfloat *player_position,
	gdouble       delta,
	gfloat       *out_offset
);

/**
 * lf_overworld_load_pending:
 * @self: an #LfOverworld
 *
 * Loads every queued map pixel now, ignoring the load budget (initial
 * load behind a loading screen, headless statistics).
 *
 * Returns: the number of map pixels loaded
 */
guint
lf_overworld_load_pending(LfOverworld *self);

/**
 * lf_overworld_get_pending_count:
 * @self: an #LfOverworld
 *
 * Returns: map pixels queued for loading
 */
guint
lf_overworld_get_pending_count(LfOverworld *self);

/**
 * lf_overworld_get_loaded_count:
 * @self: an #LfOverworld
 *
 * Returns: map pixels loaded (terrain chunk and scene)
 */
guint
lf_overworld_get_loaded_count(LfOverworld *self);

/**
 * lf_overworld_list_pixels:
 * @self: an #LfOverworld
 *
 * Every loaded map pixel (those with a record and a scene; queued ones
 * are not loaded yet), in no particular order.
 *
 * Returns: (transfer full) (element-type LfMapPixel): the pixels
 */
GArray *
lf_overworld_list_pixels(LfOverworld *self);

/**
 * LfOverworldPixelFilter:
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @user_data: the data given to lf_overworld_reload_pixels()
 *
 * Returns: %TRUE to take the pixel
 */
typedef gboolean (*LfOverworldPixelFilter)(
	gint     map_pixel_x,
	gint     map_pixel_y,
	gpointer user_data
);

/**
 * lf_overworld_reload_pixels:
 * @self: an #LfOverworld
 * @filter: (scope call): which loaded pixels to build again
 * @user_data: data for @filter
 *
 * The gaps unit (G6): the loaded pixels @filter takes are unloaded
 * (announced as a streaming unload is) and queued to be sampled and
 * built again, nearest first, as the streaming loads them; used when
 * an option that shapes the terrain changes (sea.deep-water), so the
 * terrain already in memory does not keep the old ground until it
 * streams out and in.
 *
 * Returns: how many pixels were queued
 */
guint
lf_overworld_reload_pixels(
	LfOverworld            *self,
	LfOverworldPixelFilter  filter,
	gpointer                user_data
);

/**
 * lf_overworld_is_pixel_loaded:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * Returns: %TRUE when the pixel is loaded (not merely queued)
 */
gboolean
lf_overworld_is_pixel_loaded(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
);

/**
 * lf_overworld_get_terrain_chunk_count:
 * @self: an #LfOverworld
 *
 * Returns: terrain chunks held (one per successfully sampled pixel)
 */
guint
lf_overworld_get_terrain_chunk_count(LfOverworld *self);

/**
 * lf_overworld_has_terrain_chunk:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * Returns: %TRUE when the pixel's terrain chunk is held
 */
gboolean
lf_overworld_has_terrain_chunk(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
);

/**
 * lf_overworld_get_flat_count:
 * @self: an #LfOverworld
 *
 * Returns: billboards in every loaded pixel scene (nature and location
 *   flats)
 */
guint
lf_overworld_get_flat_count(LfOverworld *self);

/**
 * lf_overworld_get_location_count:
 * @self: an #LfOverworld
 *
 * Returns: locations built in the loaded pixels
 */
guint
lf_overworld_get_location_count(LfOverworld *self);

/**
 * lf_overworld_get_wod_locations:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none) (nullable): the index of World of
 *   Daggerfall's locations the pixels are built with
 *   (lf_wod_locations_get_for_vfs()), or %NULL when no mounted bundle
 *   has any
 */
LfWodLocations *
lf_overworld_get_wod_locations(LfOverworld *self);

/**
 * lf_overworld_get_wod_location_count:
 * @self: an #LfOverworld
 *
 * Returns: World of Daggerfall locations built in the loaded pixels
 */
guint
lf_overworld_get_wod_location_count(LfOverworld *self);

/**
 * lf_overworld_get_wod_stats:
 * @self: an #LfOverworld
 * @out_stats: (out caller-allocates): what building World of
 *   Daggerfall's locations did, summed over every pixel built so far
 *   (unloads do not subtract)
 */
void
lf_overworld_get_wod_stats(
	LfOverworld *self,
	LfWodStats  *out_stats
);

/**
 * lf_overworld_get_current_map_pixel:
 * @self: an #LfOverworld
 * @map_pixel_x: (out) (optional): the player's map pixel X
 * @map_pixel_y: (out) (optional): the player's map pixel Y
 */
void
lf_overworld_get_current_map_pixel(
	LfOverworld *self,
	gint        *map_pixel_x,
	gint        *map_pixel_y
);

/**
 * lf_overworld_get_current_location:
 * @self: an #LfOverworld
 *
 * Returns: (transfer none) (nullable): the location of the player's map
 *   pixel as of the last map pixel change
 */
LfLocation *
lf_overworld_get_current_location(LfOverworld *self);

/**
 * lf_overworld_get_object_location:
 * @self: an #LfOverworld
 * @object: a scene object
 *
 * The loaded pixel whose scene holds @object.  A door of a neighbouring
 * map pixel belongs to that pixel's location, not the player's.
 *
 * Returns: (transfer none) (nullable): that location, or %NULL when
 *   @object is not in a loaded pixel scene (or the pixel has no location)
 */
LfLocation *
lf_overworld_get_object_location(
	LfOverworld   *self,
	LfSceneObject *object
);

/**
 * lf_overworld_get_pixel_scene:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * The scene positions of a pixel are relative to its anchor; add
 * lf_overworld_get_pixel_scene_origin() for engine positions.
 *
 * Returns: (transfer none) (nullable): the pixel's scene, %NULL when the
 *   pixel is not loaded or its GPU data was released
 */
LfScene *
lf_overworld_get_pixel_scene(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y
);

/**
 * lf_overworld_get_pixel_scene_origin:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @out_origin: (out caller-allocates) (array fixed-size=3): current engine
 *   position of the scene's local origin (map pixel origin plus the
 *   location origin, or the map pixel origin without a location)
 *
 * Returns: %TRUE when the pixel is loaded
 */
gboolean
lf_overworld_get_pixel_scene_origin(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_origin
);

/**
 * lf_overworld_get_pixel_frame_origin:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @out_origin: (out caller-allocates) (array fixed-size=3): current engine
 *   position of the pixel's fixed frame
 *
 * The gaps unit G1: the fixed frame of a map pixel, the same for every
 * game and the realm: its south-west corner (the map pixel origin, no
 * location anchor) at the world's height zero.  Unlike
 * lf_overworld_get_pixel_scene_origin() it needs no loaded pixel and no
 * game data, so two neighbouring pixels' frames differ by exactly
 * (dx * %LF_TERRAIN_SIZE, 0, dy * %LF_TERRAIN_SIZE).  Online exterior
 * rooms, saved exterior positions and the realm's exterior plans use it.
 *
 * Returns: %TRUE (any pixel has its frame)
 */
gboolean
lf_overworld_get_pixel_frame_origin(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_origin
);

/**
 * lf_overworld_get_pixel_location_rect:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @clearance: how far round its blocks the area reaches (engine units)
 * @out_rect: (out caller-allocates) (array fixed-size=4): the area's
 *   engine X minimum, Z minimum, X maximum and Z maximum
 *
 * The gaps unit G1: the area of the pixel's location (its blocks, which
 * run east and north from the location's origin, widened by
 * @clearance), as PlayerGPS.IsPlayerInLocationRect takes it.
 *
 * Returns: %TRUE when the pixel is loaded and has a placed location
 */
gboolean
lf_overworld_get_pixel_location_rect(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat       clearance,
	gfloat      *out_rect
);

/**
 * lf_overworld_get_map_pixel_start:
 * @self: an #LfOverworld
 * @map_pixel_x: map pixel X of a loaded pixel
 * @map_pixel_y: map pixel Y
 * @out_position: (out caller-allocates) (array fixed-size=3): feet
 *   position, engine space
 *
 * Where lf_overworld_start_at_map_pixel() would put the player in a
 * pixel that is already loaded: the built location's most central start
 * marker (lowered from eye level to the feet), else the pixel's centre
 * on the ground.  Nothing is reloaded.
 *
 * Returns: %FALSE when the pixel is not loaded
 */
gboolean
lf_overworld_get_map_pixel_start(
	LfOverworld *self,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gfloat      *out_position
);

/**
 * lf_overworld_get_ground_height:
 * @self: an #LfOverworld
 * @x: engine X
 * @z: engine Z
 * @out_height: (out) (optional): engine Y of the terrain surface
 *
 * Bilinear terrain height from the loaded chunks, honouring the floating
 * origin (horizontal and vertical).
 *
 * Returns: %TRUE when the position lies on a loaded chunk
 */
gboolean
lf_overworld_get_ground_height(
	LfOverworld *self,
	gfloat       x,
	gfloat       z,
	gfloat      *out_height
);

/**
 * lf_overworld_get_tile_at:
 * @self: an #LfOverworld
 * @x: engine X
 * @z: engine Z
 * @out_record: (out) (optional): the ground tile record (0 is water;
 *   the rotate and flip bits are dropped)
 *
 * M7 (the movement lane's exterior water): the terrain tile under an
 * engine position, Daggerfall Unity's StreamingWorld.PlayerTileMapIndex.
 *
 * Returns: %TRUE when the position lies on a loaded, sampled map pixel
 */
gboolean
lf_overworld_get_tile_at(
	LfOverworld *self,
	gfloat       x,
	gfloat       z,
	guint       *out_record
);

/**
 * lf_overworld_fill_inland_water:
 * @self: an #LfOverworld
 * @water: the water to add to
 * @centre: (array fixed-size=3): an engine position (X and Z are read)
 * @radius: half the side of the square around @centre (metres)
 * @level: the level the regions carry (%LF_WATER_INLAND_LEVEL)
 *
 * pack-behaviours: the water volumes of the loaded pixels' inland water
 * (World of Daggerfall's rivers and ponds, raised harbour and stream
 * water) around @centre, in engine space (lf_world_look_fill_inland_water()).
 *
 * Returns: the regions added
 */
guint
lf_overworld_fill_inland_water(
	LfOverworld  *self,
	LfWater      *water,
	const gfloat *centre,
	gfloat        radius,
	gint          level
);

/**
 * lf_overworld_ground_func: (skip)
 * @x: engine X
 * @z: engine Z
 * @height: (out): engine Y of the ground
 * @user_data: the #LfOverworld
 *
 * lf_overworld_get_ground_height() with the #LfGroundFunc signature, for
 * lf_camera_rig_set_ground_func().
 *
 * Returns: %TRUE when the position lies on a loaded chunk
 */
gboolean
lf_overworld_ground_func(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
);

/**
 * lf_overworld_get_draw_distance:
 * @self: an #LfOverworld
 *
 * Returns: how far loaded terrain reaches from the player's map pixel
 *   centre, (view distance + 0.5) map pixels in engine units; a camera
 *   far plane at least this far shows all of it
 */
gfloat
lf_overworld_get_draw_distance(LfOverworld *self);

/**
 * lf_overworld_set_from_ship:
 * @self: an #LfOverworld
 * @from_ship: %TRUE while the player is at a ship's helm
 *
 * Locations built afterwards hide the Mantellan Crux entrance when
 * =world.dungeon-exteriors= is =matched=.  A pixel already built keeps
 * the exterior it has until it is loaded again.
 */
void
lf_overworld_set_from_ship(
	LfOverworld *self,
	gboolean     from_ship
);

/**
 * lf_overworld_get_from_ship:
 * @self: an #LfOverworld
 *
 * Returns: the flag set by lf_overworld_set_from_ship()
 */
gboolean
lf_overworld_get_from_ship(LfOverworld *self);

/**
 * lf_overworld_upload:
 * @self: an #LfOverworld
 * @error: return location for a #GError
 *
 * Uploads what loading added since the last upload: ground tile
 * textures, terrain meshes and pixel scenes.  lf_overworld_draw() does
 * this itself; call it behind a loading screen to avoid the first-frame
 * stall.  Needs a graphics context.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_overworld_upload(
	LfOverworld  *self,
	GError      **error
);

/**
 * lf_overworld_draw_particles:
 * @self: an #LfOverworld
 * @camera_position: (array fixed-size=3): the camera eye
 *
 * The particle systems of mod prefabs in the loaded pixel scenes (the
 * RMB Resource Pack's chimney smoke, World of Daggerfall's camp smoke;
 * docs/mods/models.org): steps them by the time since the last draw
 * (emitters beyond the cull distance from the eye stop and fade) and
 * draws them, alpha blended without depth writes.  Call inside the 3D
 * pass after the opaque world and before the translucent passes.
 */
void
lf_overworld_draw_particles(
	LfOverworld  *self,
	const gfloat *camera_position
);

/**
 * lf_overworld_set_particle_light:
 * @self: an #LfOverworld
 * @rgb: (array fixed-size=3): linear colour, as lf_lighting_get_unlit_tint()
 *
 * Tints the pack smoke of every loaded pixel scene.  Call before
 * lf_overworld_draw_particles().  Scenes start full bright.
 */
void
lf_overworld_set_particle_light(
	LfOverworld  *self,
	const gfloat *rgb
);

/**
 * lf_overworld_draw:
 * @self: an #LfOverworld
 * @camera_position: (array fixed-size=3): the camera eye
 *
 * Uploads pending data (failures are logged once), then draws the sky
 * dome (driven by the world clock), the terrain and every pixel scene.
 * Call inside the 3D pass, before anything else of the world.
 */
void
lf_overworld_draw(
	LfOverworld  *self,
	const gfloat *camera_position
);

/**
 * lf_overworld_release_gpu:
 * @self: an #LfOverworld
 *
 * Releases every GPU resource while the window still exists: terrain
 * meshes are unloaded (CPU data kept, a later upload restores them) and
 * pixel scenes are dropped (they are not rebuilt; restart with
 * lf_overworld_start_at_map_pixel()).  Call before closing the window.
 */
void
lf_overworld_release_gpu(LfOverworld *self);

G_END_DECLS

#endif /* LF_OVERWORLD_H */
