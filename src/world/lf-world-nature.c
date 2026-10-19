/*
 * lf-world-nature.c - nature billboards scattered over a map pixel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Terrain/TerrainNature.cs
 * (DefaultTerrainNature) and the random start frame draw of
 * Internal/DaggerfallBillboardBatch.cs AddItem().
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Every random draw happens in the same order as in DFU so the stream
 * stays aligned: one draw for the tile chance (only on dirt, grass and
 * stone tiles), one for the record and one for the start frame of each
 * placed flat.
 */

#include "librefall.h"
#include "world/lf-terrain-random-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>

#define TDIM (LF_TERRAIN_TILEMAP_DIM)
#define HDIM (LF_TERRAIN_HEIGHTMAP_DIM)

#define BASE_CHANCE_ON_DIRT   (0.2f)
#define BASE_CHANCE_ON_GRASS  (0.9f)
#define BASE_CHANCE_ON_STONE  (0.05f)
#define DESERT_CLIMATE_SCALE  (0.25f)

/* Rect.Contains: min inclusive, max exclusive */
static gboolean
rect_contains(
	const LfTerrainRect *rect,
	gfloat               x,
	gfloat               y
){
	return x >= rect->x_min && x < rect->x_max && y >= rect->y_min && y < rect->y_max;
}

LfNatureFlat *
lf_world_nature_layout(
	LfTerrainSample *sample,
	gboolean         winter,
	guint           *n_flats
){
	g_autoptr(GArray) flats = NULL;
	LfClimateSettings climate;
	LfTerrainRect rect;
	LfUnityRandom rng;
	const guint8 *tilemap;
	const gfloat *heights;
	const gfloat *river;
	gboolean use_rect;
	gfloat elevation_scale;
	gfloat climate_scale;
	gfloat chance_on_dirt;
	gfloat chance_on_grass;
	gfloat chance_on_stone;
	guint archive;
	gint map_pixel_x;
	gint map_pixel_y;
	gint x;
	gint y;

	g_return_val_if_fail(sample != NULL, NULL);
	g_return_val_if_fail(n_flats != NULL, NULL);

	/* location rect grown for clearance (zero rect: no location) */
	lf_terrain_sample_get_location_rect(sample, &rect);
	use_rect = rect.x_min > 0.0f && rect.y_min > 0.0f;
	if (use_rect) {
		rect.x_min -= (gfloat)LF_NATURE_CLEARANCE;
		rect.x_max += (gfloat)LF_NATURE_CLEARANCE;
		rect.y_min -= (gfloat)LF_NATURE_CLEARANCE;
		rect.y_max += (gfloat)LF_NATURE_CLEARANCE;
	}

	/* sparser lowlands, denser highlands; deserts are sparse */
	elevation_scale = (gfloat)lf_terrain_sample_get_world_height(sample) / 128.0f;
	elevation_scale = CLAMP(elevation_scale, 0.4f, 1.0f);
	lf_terrain_sample_get_climate_settings(sample, &climate);
	climate_scale = climate.climate_type == LF_CLIMATE_BASE_TYPE_DESERT ? DESERT_CLIMATE_SCALE : 1.0f;
	chance_on_dirt = BASE_CHANCE_ON_DIRT * elevation_scale * climate_scale;
	chance_on_grass = BASE_CHANCE_ON_GRASS * elevation_scale * climate_scale;
	chance_on_stone = BASE_CHANCE_ON_STONE * elevation_scale * climate_scale;

	archive = (guint)lf_terrain_sample_get_nature_archive(sample, winter);
	tilemap = lf_terrain_sample_get_tilemap(sample, NULL);
	heights = lf_terrain_sample_get_heights(sample, NULL);
	river = lf_terrain_sample_get_river_water(sample);
	lf_terrain_sample_get_map_pixel(sample, &map_pixel_x, &map_pixel_y);
	lf_unity_random_init(&rng, (guint32)lf_terrain_make_key(map_pixel_x, map_pixel_y));

	flats = g_array_new(FALSE, TRUE, sizeof(LfNatureFlat));
	for (y = 0; y < TDIM; y++) {
		for (x = 0; x < TDIM; x++) {
			LfNatureFlat flat;
			gfloat steepness;
			gfloat u;
			gfloat v;
			gint tile;
			gint hx;
			gint hy;
			gfloat height;

			u = (gfloat)x / (gfloat)TDIM;
			v = (gfloat)y / (gfloat)TDIM;
			steepness = lf_terrain_sample_get_steepness(sample, u, v);
			if (steepness > LF_NATURE_MAX_STEEPNESS)
				continue;
			if (use_rect && rect_contains(&rect, (gfloat)x, (gfloat)y))
				continue;

			/* chance by tile type; anything but dirt/grass/stone is bare */
			tile = tilemap[y * TDIM + x] & LF_TERRAIN_TILE_RECORD_MASK;
			if (tile == LF_TERRAIN_TILE_DIRT) {
				if (lf_unity_random_range_float(&rng, 0.0f, 1.0f) > chance_on_dirt)
					continue;
			} else if (tile == LF_TERRAIN_TILE_GRASS) {
				if (lf_unity_random_range_float(&rng, 0.0f, 1.0f) > chance_on_grass)
					continue;
			} else if (tile == LF_TERRAIN_TILE_STONE) {
				if (lf_unity_random_range_float(&rng, 0.0f, 1.0f) > chance_on_stone)
					continue;
			} else {
				continue;
			}

			/* not too close to the water (unscaled height) */
			hx = (gint)CLAMP((gfloat)HDIM * ((gfloat)x / (gfloat)TDIM), 0.0f, (gfloat)(HDIM - 1));
			hy = (gint)CLAMP((gfloat)HDIM * ((gfloat)y / (gfloat)TDIM), 0.0f, (gfloat)(HDIM - 1));
			height = heights[hy * HDIM + hx] * LF_TERRAIN_MAX_HEIGHT;
			if (height < LF_TERRAIN_BEACH_ELEVATION)
				continue;

			flat.record = (guint)lf_unity_random_range_int(&rng, 1, 32);
			flat.frame_seed = lf_unity_random_next(&rng);
			/* gaps G8: nothing grows where a river bed holds water (the
			 * draws above are made anyway, so the other flats stay put) */
			if (river != NULL && !isnan(river[hy * HDIM + hx]) &&
			    river[hy * HDIM + hx] > heights[hy * HDIM + hx])
				continue;
			flat.archive = archive;
			flat.position[0] = (gfloat)x * LF_TERRAIN_TILE_SIZE;
			flat.position[1] = lf_terrain_sample_sample_height(sample, u, v) -
			                   steepness / LF_NATURE_SLOPE_SINK_RATIO;
			flat.position[2] = -((gfloat)y * LF_TERRAIN_TILE_SIZE);
			flat.tile_x = x;
			flat.tile_y = y;
			g_array_append_val(flats, flat);
		}
	}

	*n_flats = flats->len;
	return (LfNatureFlat *)g_array_free((GArray *)g_steal_pointer(&flats), FALSE);
}

gboolean
lf_world_nature_add_to_scene(
	LfScene             *scene,
	const LfNatureFlat  *flats,
	guint                n_flats,
	const gfloat        *origin,
	GError             **error
){
	guint i;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(flats != NULL || n_flats == 0, FALSE);
	g_return_val_if_fail(origin != NULL, FALSE);

	for (i = 0; i < n_flats; i++) {
		gfloat pos[3];

		pos[0] = origin[0] + flats[i].position[0];
		pos[1] = origin[1] + flats[i].position[1];
		pos[2] = origin[2] + flats[i].position[2];
		if (!lf_scene_add_flat(scene, flats[i].archive, flats[i].record, pos, error))
			return FALSE;
	}
	return TRUE;
}
