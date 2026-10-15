/*
 * lf-map-coords.h - Daggerfall world map coordinate conversions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_COORDS_H
#define LF_MAP_COORDS_H

#include <glib.h>
#include "lf-types.h"

G_BEGIN_DECLS

/*
 * Coordinate systems (see docs/formats/maps.org):
 *
 *  map pixel     1000 x 500 grid, X east, Y south (row 0 is the north
 *                edge).  One map pixel is one terrain tile in the game.
 *  longitude /   map pixel * 128; latitude counts north from the south
 *  latitude      edge, so latitude = (499 - y) * 128.
 *  world coords  native Daggerfall units, map pixel * 32768; world Z
 *                counts north like latitude.
 */

/**
 * LF_MAP_PIXEL_WIDTH:
 *
 * Number of map pixel columns in the world map (MapsFile.MaxMapPixelX).
 */
#define LF_MAP_PIXEL_WIDTH (1000)

/**
 * LF_MAP_PIXEL_HEIGHT:
 *
 * Number of map pixel rows in the world map (MapsFile.MaxMapPixelY).
 */
#define LF_MAP_PIXEL_HEIGHT (500)

/**
 * LF_WORLD_MAP_TERRAIN_DIM:
 *
 * World units covered by one map pixel.
 */
#define LF_WORLD_MAP_TERRAIN_DIM (32768)

/**
 * LF_WORLD_MAP_TILE_DIM:
 *
 * Longitude/latitude units per map pixel.
 */
#define LF_WORLD_MAP_TILE_DIM (128)

/**
 * LF_WORLD_MAP_RMB_DIM:
 *
 * World units covered by one exterior (RMB) block.
 */
#define LF_WORLD_MAP_RMB_DIM (4096)

/**
 * LF_MAX_WORLD_COORD_X:
 *
 * Largest world X (1000 * 32768).
 */
#define LF_MAX_WORLD_COORD_X (32768000)

/**
 * LF_MAX_WORLD_COORD_Z:
 *
 * Largest world Z (500 * 32768).
 */
#define LF_MAX_WORLD_COORD_Z (16384000)

/**
 * LF_MAX_WORLD_TILE_COORD_X:
 *
 * Largest longitude (1000 * 128).
 */
#define LF_MAX_WORLD_TILE_COORD_X (128000)

/**
 * LF_MAX_WORLD_TILE_COORD_Z:
 *
 * Largest latitude (500 * 128).
 */
#define LF_MAX_WORLD_TILE_COORD_Z (64000)

/**
 * lf_map_coords_longitude_latitude_to_map_pixel:
 * @longitude: longitude
 * @latitude: latitude
 * @map_pixel_x: (out) (optional): map pixel X, longitude / 128
 * @map_pixel_y: (out) (optional): map pixel Y, 499 - latitude / 128
 *
 * MapsFile.LongitudeLatitudeToMapPixel.  Integer division truncates
 * toward zero as in C#.
 */
void
lf_map_coords_longitude_latitude_to_map_pixel(
	gint  longitude,
	gint  latitude,
	gint *map_pixel_x,
	gint *map_pixel_y
);

/**
 * lf_map_coords_map_pixel_to_longitude_latitude:
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @longitude: (out) (optional): map_pixel_x * 128
 * @latitude: (out) (optional): (499 - map_pixel_y) * 128
 *
 * MapsFile.MapPixelToLongitudeLatitude.
 */
void
lf_map_coords_map_pixel_to_longitude_latitude(
	gint  map_pixel_x,
	gint  map_pixel_y,
	gint *longitude,
	gint *latitude
);

/**
 * lf_map_coords_get_map_pixel_id:
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 *
 * MapsFile.GetMapPixelID.  The low 20 bits of a location's map id
 * (MapId &amp; 0xfffff) equal this value.
 *
 * Returns: map_pixel_y * 1000 + map_pixel_x
 */
gint
lf_map_coords_get_map_pixel_id(
	gint map_pixel_x,
	gint map_pixel_y
);

/**
 * lf_map_coords_get_pixel_from_pixel_id:
 * @pixel_id: a map pixel id
 * @map_pixel_x: (out) (optional): pixel_id % 1000
 * @map_pixel_y: (out) (optional): (pixel_id - x) / 1000
 *
 * MapsFile.GetPixelFromPixelID.
 */
void
lf_map_coords_get_pixel_from_pixel_id(
	gint  pixel_id,
	gint *map_pixel_x,
	gint *map_pixel_y
);

/**
 * lf_map_coords_get_map_pixel_id_from_longitude_latitude:
 * @longitude: longitude
 * @latitude: latitude
 *
 * MapsFile.GetMapPixelIDFromLongitudeLatitude.
 *
 * Returns: the id of the map pixel containing the position
 */
gint
lf_map_coords_get_map_pixel_id_from_longitude_latitude(
	gint longitude,
	gint latitude
);

/**
 * lf_map_coords_map_pixel_to_world_coord:
 * @map_pixel_x: map pixel X
 * @map_pixel_y: map pixel Y
 * @world_x: (out) (optional): map_pixel_x * 32768
 * @world_z: (out) (optional): (499 - map_pixel_y) * 32768
 *
 * MapsFile.MapPixelToWorldCoord: the south-west corner of the pixel.
 * Products wrap at 32 bits like unchecked C# arithmetic.
 */
void
lf_map_coords_map_pixel_to_world_coord(
	gint  map_pixel_x,
	gint  map_pixel_y,
	gint *world_x,
	gint *world_z
);

/**
 * lf_map_coords_world_coord_to_map_pixel:
 * @world_x: world X in native units
 * @world_z: world Z in native units
 * @map_pixel_x: (out) (optional): world_x / 32768
 * @map_pixel_y: (out) (optional): 499 - world_z / 32768
 *
 * MapsFile.WorldCoordToMapPixel.
 */
void
lf_map_coords_world_coord_to_map_pixel(
	gint  world_x,
	gint  world_z,
	gint *map_pixel_x,
	gint *map_pixel_y
);

/**
 * lf_map_coords_world_coord_to_longitude_latitude:
 * @world_x: world X in native units
 * @world_z: world Z in native units
 * @longitude: (out) (optional): longitude of the containing map pixel
 * @latitude: (out) (optional): latitude of the containing map pixel
 *
 * MapsFile.WorldCoordToLongitudeLatitude: goes through the map pixel,
 * so the result is snapped to a multiple of 128.
 */
void
lf_map_coords_world_coord_to_longitude_latitude(
	gint  world_x,
	gint  world_z,
	gint *longitude,
	gint *latitude
);

G_END_DECLS

#endif /* LF_MAP_COORDS_H */
