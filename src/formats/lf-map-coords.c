/*
 * lf-map-coords.c - Daggerfall world map coordinate conversions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/MapsFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * C# int arithmetic is unchecked (wraps at 32 bits) and its division
 * truncates toward zero.  GCC's division truncates the same way; the
 * multiplications go through guint32 so out-of-range inputs wrap like
 * C# instead of being undefined behaviour.
 */

#include "librefall.h"

/* MapsFile hard-codes 499 (MaxMapPixelY - 1) to flip the Y axis */
#define LAST_ROW (499)

/* wrapping a * b + c, as unchecked C# int arithmetic */
static gint
wrap_mul_add(
	gint a,
	gint b,
	gint c
){
	return (gint)(gint32)((guint32)a * (guint32)b + (guint32)c);
}

/* wrapping LAST_ROW - v */
static gint
wrap_flip(gint v)
{
	return (gint)(gint32)((guint32)LAST_ROW - (guint32)v);
}

void
lf_map_coords_longitude_latitude_to_map_pixel(
	gint  longitude,
	gint  latitude,
	gint *map_pixel_x,
	gint *map_pixel_y
){
	if (map_pixel_x != NULL)
		*map_pixel_x = longitude / LF_WORLD_MAP_TILE_DIM;
	if (map_pixel_y != NULL)
		*map_pixel_y = LAST_ROW - (latitude / LF_WORLD_MAP_TILE_DIM);
}

void
lf_map_coords_map_pixel_to_longitude_latitude(
	gint  map_pixel_x,
	gint  map_pixel_y,
	gint *longitude,
	gint *latitude
){
	if (longitude != NULL)
		*longitude = wrap_mul_add(map_pixel_x, LF_WORLD_MAP_TILE_DIM, 0);
	if (latitude != NULL)
		*latitude = wrap_mul_add(wrap_flip(map_pixel_y), LF_WORLD_MAP_TILE_DIM, 0);
}

gint
lf_map_coords_get_map_pixel_id(
	gint map_pixel_x,
	gint map_pixel_y
){
	return wrap_mul_add(map_pixel_y, LF_MAP_PIXEL_WIDTH, map_pixel_x);
}

void
lf_map_coords_get_pixel_from_pixel_id(
	gint  pixel_id,
	gint *map_pixel_x,
	gint *map_pixel_y
){
	gint x;

	/* C# % keeps the dividend's sign, like C99 and GCC */
	x = pixel_id % LF_MAP_PIXEL_WIDTH;
	if (map_pixel_x != NULL)
		*map_pixel_x = x;
	if (map_pixel_y != NULL)
		*map_pixel_y = (gint)(gint32)((guint32)pixel_id - (guint32)x) / LF_MAP_PIXEL_WIDTH;
}

gint
lf_map_coords_get_map_pixel_id_from_longitude_latitude(
	gint longitude,
	gint latitude
){
	gint x;
	gint y;

	lf_map_coords_longitude_latitude_to_map_pixel(longitude, latitude, &x, &y);
	return lf_map_coords_get_map_pixel_id(x, y);
}

void
lf_map_coords_map_pixel_to_world_coord(
	gint  map_pixel_x,
	gint  map_pixel_y,
	gint *world_x,
	gint *world_z
){
	if (world_x != NULL)
		*world_x = wrap_mul_add(map_pixel_x, LF_WORLD_MAP_TERRAIN_DIM, 0);
	if (world_z != NULL)
		*world_z = wrap_mul_add(wrap_flip(map_pixel_y), LF_WORLD_MAP_TERRAIN_DIM, 0);
}

void
lf_map_coords_world_coord_to_map_pixel(
	gint  world_x,
	gint  world_z,
	gint *map_pixel_x,
	gint *map_pixel_y
){
	if (map_pixel_x != NULL)
		*map_pixel_x = world_x / LF_WORLD_MAP_TERRAIN_DIM;
	if (map_pixel_y != NULL)
		*map_pixel_y = LAST_ROW - (world_z / LF_WORLD_MAP_TERRAIN_DIM);
}

void
lf_map_coords_world_coord_to_longitude_latitude(
	gint  world_x,
	gint  world_z,
	gint *longitude,
	gint *latitude
){
	gint x;
	gint y;

	/* DFU snaps to the map pixel first, then converts back */
	lf_map_coords_world_coord_to_map_pixel(world_x, world_z, &x, &y);
	lf_map_coords_map_pixel_to_longitude_latitude(x, y, longitude, latitude);
}
