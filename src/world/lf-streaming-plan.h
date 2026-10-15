/*
 * lf-streaming-plan.h - which map pixels to keep loaded, floating origin
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_STREAMING_PLAN_H
#define LF_STREAMING_PLAN_H

#include <glib-object.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_STREAMING_MIN_VIEW_DISTANCE:
 *
 * Smallest streaming radius in map pixels.
 */
#define LF_STREAMING_MIN_VIEW_DISTANCE (1)

/**
 * LF_STREAMING_MAX_VIEW_DISTANCE:
 *
 * Largest streaming radius in map pixels (the world.view-distance
 * range; Daggerfall Unity allows 1-4).
 */
#define LF_STREAMING_MAX_VIEW_DISTANCE (10)

/**
 * LF_FLOATING_ORIGIN_VERTICAL_THRESHOLD:
 *
 * Engine height beyond which the world is shifted vertically
 * (FloatingOrigin.verticalThreshold).
 */
#define LF_FLOATING_ORIGIN_VERTICAL_THRESHOLD (500.0f)

/**
 * LfMapPixel:
 * @x: map pixel X (east), 0-999
 * @y: map pixel Y (south), 0-499
 *
 * A world map pixel, which is one terrain chunk.
 */
typedef struct {
	gint x;
	gint y;
} LfMapPixel;

#define LF_TYPE_STREAMING_PLAN (lf_streaming_plan_get_type())

G_DECLARE_FINAL_TYPE(LfStreamingPlan, lf_streaming_plan, LF, STREAMING_PLAN, GObject)

/**
 * LfStreamingPlan:
 *
 * The bookkeeping half of Daggerfall Unity's StreamingWorld and
 * FloatingOrigin, without any scene objects: from the player's engine
 * position it decides which map pixels (terrain chunks, with their
 * locations and nature) are loaded, reports what to load and unload,
 * detects map pixel changes (for %LF_HOOK_MAP_PIXEL_CHANGED) and keeps
 * the floating origin.
 *
 * Engine space: the origin map pixel's south-west corner is at engine
 * (0, origin height, 0); map pixel (x, y) has its south-west corner, its
 * "map pixel origin", at ((x - ox) * %LF_TERRAIN_SIZE, origin height,
 * (y - oy) * %LF_TERRAIN_SIZE) and extends east (+X) and north (-Z).
 * Daggerfall Unity terrain-local positions (x, y, z north) convert to
 * engine positions as map pixel origin + (x, y, -z).
 *
 * The loaded set is the (2 * view distance + 1)^2 square around the
 * player's map pixel, clipped to the world map (StreamingWorld
 * UpdateWorld/PlaceTerrain/CollectTerrains).
 */

/**
 * lf_streaming_plan_new:
 * @view_distance: streaming radius in map pixels, clamped to
 *   %LF_STREAMING_MIN_VIEW_DISTANCE - %LF_STREAMING_MAX_VIEW_DISTANCE
 *
 * The plan starts reset to map pixel (0, 0); call
 * lf_streaming_plan_reset() with the start pixel.
 *
 * Returns: (transfer full): a new plan
 */
LfStreamingPlan *
lf_streaming_plan_new(gint view_distance);

/**
 * lf_streaming_plan_new_from_config:
 * @config: a configuration
 *
 * As lf_streaming_plan_new() with #LfStreamingPlan:view-distance bound
 * to the config's world.view-distance (`world-view-distance`).
 *
 * Returns: (transfer full): a new plan
 */
LfStreamingPlan *
lf_streaming_plan_new_from_config(LfConfig *config);

/**
 * lf_streaming_plan_get_view_distance:
 * @self: an #LfStreamingPlan
 *
 * Returns: the streaming radius in map pixels
 */
gint
lf_streaming_plan_get_view_distance(LfStreamingPlan *self);

/**
 * lf_streaming_plan_set_view_distance:
 * @self: an #LfStreamingPlan
 * @view_distance: streaming radius in map pixels (clamped)
 *
 * Takes effect at the next lf_streaming_plan_update().
 */
void
lf_streaming_plan_set_view_distance(
	LfStreamingPlan *self,
	gint             view_distance
);

/**
 * lf_streaming_plan_reset:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: the new centre and origin map pixel X (clamped)
 * @map_pixel_y: the new centre and origin map pixel Y (clamped)
 *
 * StreamingWorld.InitWorld (start, teleport, fast travel): forgets the
 * loaded set and makes the pixel the floating origin; the vertical
 * compensation is kept.  The next update loads everything in range.
 */
void
lf_streaming_plan_reset(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
);

/**
 * lf_streaming_plan_update:
 * @self: an #LfStreamingPlan
 * @player_position: (array fixed-size=3): the player's engine position
 *
 * Finds the player's map pixel (through Daggerfall world coordinates,
 * as PlayerGPS does, clamped to the map) and, when it changed or after
 * a reset or view distance change, recomputes the loaded set.  The
 * pixels that entered and left the set are then available from
 * lf_streaming_plan_get_loads() and lf_streaming_plan_get_unloads()
 * until the next update; the caller is expected to apply them.
 *
 * Returns: %TRUE when the player is in a different map pixel than at
 *   the previous update, or on the first update after a reset (emit
 *   %LF_HOOK_MAP_PIXEL_CHANGED)
 */
gboolean
lf_streaming_plan_update(
	LfStreamingPlan *self,
	const gfloat    *player_position
);

/**
 * lf_streaming_plan_get_loads:
 * @self: an #LfStreamingPlan
 * @n_pixels: (out): the number of pixels
 *
 * Map pixels the last update added, nearest (Chebyshev distance) first
 * and in north-to-south, west-to-east order within a ring, so the
 * player's own pixel always comes first (StreamingWorld.InitPlayerTerrain).
 *
 * Returns: (transfer none) (array length=n_pixels) (nullable): the pixels
 */
const LfMapPixel *
lf_streaming_plan_get_loads(
	LfStreamingPlan *self,
	guint           *n_pixels
);

/**
 * lf_streaming_plan_get_unloads:
 * @self: an #LfStreamingPlan
 * @n_pixels: (out): the number of pixels
 *
 * Returns: (transfer none) (array length=n_pixels) (nullable): map
 *   pixels the last update removed (out of range); after a reset these
 *   are every previously loaded pixel
 */
const LfMapPixel *
lf_streaming_plan_get_unloads(
	LfStreamingPlan *self,
	guint           *n_pixels
);

/**
 * lf_streaming_plan_get_loaded:
 * @self: an #LfStreamingPlan
 * @n_pixels: (out): the number of pixels
 *
 * Returns: (transfer none) (array length=n_pixels) (nullable): the
 *   current loaded set
 */
const LfMapPixel *
lf_streaming_plan_get_loaded(
	LfStreamingPlan *self,
	guint           *n_pixels
);

/**
 * lf_streaming_plan_is_loaded:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * Returns: %TRUE when the pixel is in the loaded set
 */
gboolean
lf_streaming_plan_is_loaded(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
);

/**
 * lf_streaming_plan_get_current_map_pixel:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: (out) (optional): map pixel X
 * @map_pixel_y: (out) (optional): map pixel Y
 *
 * The player's map pixel as of the last update or reset.
 */
void
lf_streaming_plan_get_current_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
);

/**
 * lf_streaming_plan_get_previous_map_pixel:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: (out) (optional): map pixel X
 * @map_pixel_y: (out) (optional): map pixel Y
 *
 * The map pixel the player left at the last change (equal to the
 * current one before any change).
 */
void
lf_streaming_plan_get_previous_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
);

/**
 * lf_streaming_plan_get_terrain_distance:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * StreamingWorld.GetTerrainDist.
 *
 * Returns: the Chebyshev distance from the current map pixel
 */
gint
lf_streaming_plan_get_terrain_distance(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y
);

/**
 * lf_streaming_plan_get_origin_map_pixel:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: (out) (optional): X of the pixel whose south-west
 *   corner is the engine origin
 * @map_pixel_y: (out) (optional): its Y
 */
void
lf_streaming_plan_get_origin_map_pixel(
	LfStreamingPlan *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
);

/**
 * lf_streaming_plan_get_origin_height:
 * @self: an #LfStreamingPlan
 *
 * Returns: the engine Y of terrain height 0 (accumulated vertical
 *   floating origin shifts; FloatingOrigin's WorldCompensation.y)
 */
gfloat
lf_streaming_plan_get_origin_height(LfStreamingPlan *self);

/**
 * lf_streaming_plan_get_map_pixel_origin:
 * @self: an #LfStreamingPlan
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @out_origin: (out caller-allocates) (array fixed-size=3): engine
 *   position of the pixel's south-west corner at terrain height 0
 *
 * StreamingWorld.PlaceTerrain's terrain position.
 */
void
lf_streaming_plan_get_map_pixel_origin(
	LfStreamingPlan *self,
	gint             map_pixel_x,
	gint             map_pixel_y,
	gfloat          *out_origin
);

/**
 * lf_streaming_plan_get_absolute_origin:
 * @self: an #LfStreamingPlan
 * @out_origin: (out caller-allocates) (array fixed-size=3): the
 *   absolute position of the engine origin
 *
 * For renderers that keep terrain chunks at absolute chunk coordinates
 * (LrgTerrain chunk (map pixel x, map pixel y) of size
 * %LF_TERRAIN_SIZE): absolute = engine + this origin.  Absolute X is
 * map pixel X * size from the west edge of the map, absolute Z is map
 * pixel Y * size from its north edge.
 */
void
lf_streaming_plan_get_absolute_origin(
	LfStreamingPlan *self,
	gdouble         *out_origin
);

/**
 * lf_streaming_plan_engine_to_world:
 * @self: an #LfStreamingPlan
 * @position: (array fixed-size=3): an engine position
 * @world_x: (out) (optional): Daggerfall world X (east)
 * @world_z: (out) (optional): Daggerfall world Z (north)
 *
 * StreamingWorld's worldX/worldZ: the origin pixel's
 * MapsFile.MapPixelToWorldCoord plus the engine offset times 40.
 */
void
lf_streaming_plan_engine_to_world(
	LfStreamingPlan *self,
	const gfloat    *position,
	gdouble         *world_x,
	gdouble         *world_z
);

/**
 * lf_streaming_plan_world_to_engine:
 * @self: an #LfStreamingPlan
 * @world_x: Daggerfall world X
 * @world_z: Daggerfall world Z
 * @out_position: (out caller-allocates) (array fixed-size=3): the
 *   engine position at the origin height
 */
void
lf_streaming_plan_world_to_engine(
	LfStreamingPlan *self,
	gdouble          world_x,
	gdouble          world_z,
	gfloat          *out_position
);

/**
 * lf_streaming_plan_engine_to_map_pixel:
 * @self: an #LfStreamingPlan
 * @position: (array fixed-size=3): an engine position
 * @map_pixel_x: (out) (optional): map pixel X (MapsFile.WorldCoordToMapPixel)
 * @map_pixel_y: (out) (optional): map pixel Y
 *
 * Returns: %TRUE when the position is inside the world map (the
 *   outputs are clamped to it either way)
 */
gboolean
lf_streaming_plan_engine_to_map_pixel(
	LfStreamingPlan *self,
	const gfloat    *position,
	gint            *map_pixel_x,
	gint            *map_pixel_y
);

/**
 * lf_streaming_plan_rebase:
 * @self: an #LfStreamingPlan
 * @player_position: (array fixed-size=3): the player's engine position
 * @out_offset: (out caller-allocates) (array fixed-size=3): what to add
 *   to every engine position (player, terrain, scenes, flats, camera)
 *
 * FloatingOrigin.FixedUpdate: when the current map pixel (from the
 * last update) is not the origin pixel, moves the origin to it so the
 * player's pixel has its south-west corner at X = Z = 0; when the
 * player is more than %LF_FLOATING_ORIGIN_VERTICAL_THRESHOLD above or
 * below 0, shifts the world vertically to bring the player to 0.
 * World and map pixel conversions stay valid for positions shifted by
 * @out_offset.
 *
 * Returns: %TRUE when the origin moved (@out_offset is non-zero)
 */
gboolean
lf_streaming_plan_rebase(
	LfStreamingPlan *self,
	const gfloat    *player_position,
	gfloat          *out_offset
);

G_END_DECLS

#endif /* LF_STREAMING_PLAN_H */
