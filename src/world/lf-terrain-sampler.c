/*
 * lf-terrain-sampler.c - per map pixel terrain heights, tiles and locations
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Terrain/
 * DefaultTerrainSampler.cs, TerrainHelper.cs and DaggerfallTerrain.cs
 * (BeginMapPixelDataUpdate / CompleteMapPixelDataUpdate) plus the
 * location placement of StreamingWorld.cs.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Daggerfall Unity schedules these steps as Unity jobs with flattened
 * arrays whose index is x * 129 + y; librefall stores y * 129 + x and
 * runs them synchronously.  Floating point is kept in single precision
 * with the same operation order so results match up to the gradient
 * noise, whose Unity implementation is closed source.
 */

#include "librefall.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-terrain-rivers-private.h"
#include "world/lf-wod-rivers-private.h"
#include "world/lf-wod-terrain-private.h"
#include "world/lf-wod-biomes-private.h"

#include <float.h>
#include <math.h>
#include <string.h>

#define HDIM          (LF_TERRAIN_HEIGHTMAP_DIM)
#define TDIM          (LF_TERRAIN_TILEMAP_DIM)
#define N_HEIGHTS     ((gsize)HDIM * HDIM)
#define N_TILES       ((gsize)TDIM * TDIM)

/* RMBLayout.RMBTilesPerTerrain; ground records 56+ mark blend space */
#define TILES_PER_TERRAIN      (128)
#define LOCATION_TILE_LIMIT    (56)

/* the custom 1 x 1 location position (GetLocationTerrainTileOrigin) */
#define CUSTOM_TILE_X          (72)
#define CUSTOM_TILE_Y          (55)

/* StreamingWorld puts locations 2 Daggerfall units above the ground */
#define LOCATION_LIFT          (2.0f * LF_WORLD_SCALE)

/* CLIMATE.PAK value of the ocean */
#define OCEAN_CLIMATE          (223)

struct _LfTerrainSample {
	gint              ref_count;
	gint              map_pixel_x;
	gint              map_pixel_y;
	gint              world_height;
	gint              world_climate;
	gint              world_politic;
	LfClimateSettings climate;
	gfloat            terrain_scale;
	gfloat           *heights;
	guint8           *tilemap;
	gfloat            average_height;
	gfloat            max_height;
	LfLocation       *location;
	guint             region_index;
	guint             location_index;
	gboolean          has_rect;
	LfTerrainRect     rect;
	gint              tile_origin_x;
	gint              tile_origin_y;
	gfloat           *river_water;   /* gaps G8: water level per height sample, NaN dry; nullable */
	gint              biome_archive;        /* World of Daggerfall - Biomes' ground set, -1 classic */
	gint              biome_archive_winter; /* its winter set, -1 classic */
	gboolean          maquis;               /* orange pixel: nature 501 becomes 10030 */
	LfRoadNetwork    *roads;         /* pack gaps: the network painted into it, nullable */
	GArray           *dock_moves;    /* pack gaps / wod-docks: DockRecord of each dock shaped, nullable */
};

struct _LfTerrainSampler {
	GObject       parent_instance;
	LfWoodsFile  *woods;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	gfloat        terrain_scale;
	/* M10 (U10.2): the road network painted into new samples; workers
	 * take a reference under the lock (lf_terrain_sampler_set_roads()) */
	GMutex        roads_lock;
	LfRoadNetwork *roads;
	/* M14 (U14.3): landform detail added to new samples (under the
	 * same lock; NULL with video.landforms off) */
	LrgTerrainDetail *landforms;
	gdouble           landform_relief;
	gdouble           river_depth;      /* gaps G8: river beds, metres (0 off) */
	gboolean          streams;          /* gaps G8: travel.streams (under roads_lock) */
	guint8           *stream_masks;     /* built once, never freed before the sampler */
	/* M15 (U15.1): the seabed lowered under the sea (under roads_lock) */
	LfSeabed     *seabed;
	/* World of Daggerfall's locations, flattened into the ground (under
	 * roads_lock; the index itself is read-only) */
	LfWodLocations *wod;
	/* World of Daggerfall - Terrain's relief and - Biomes' climate map
	 * (under roads_lock; both read-only once set) */
	LfWodTerrain   *wod_terrain;
	LfWodBiomes    *wod_biomes;
	/* the wod-bridges unit: the river network of the climate map and the
	 * bridges (under roads_lock; built on the first sample that needs it,
	 * after the bridges were measured, dropped when either input changes) */
	LfWodRivers    *wod_rivers;
	/* the wod-docks unit: the plans of docks whose basins cross into a
	 * neighbouring pixel (placement index -> LfWodDockPlan) and the
	 * classic location rectangles asked for at the edges (pixel key ->
	 * LfTerrainRect, or none); both cleared when the heights would change */
	GMutex          docks_lock;
	GHashTable     *dock_plans;
	GHashTable     *dock_rects;
	/* the wod-bridges unit: each bridge's plan (placement index ->
	 * LfWodBridgePlan: the parts kept clear of the towns and the level,
	 * decided on its own pixel's heights before bridges are levelled) */
	GHashTable     *bridge_levels;
};

G_DEFINE_BOXED_TYPE(LfTerrainSample, lf_terrain_sample, lf_terrain_sample_ref, lf_terrain_sample_unref)

G_DEFINE_FINAL_TYPE(LfTerrainSampler, lf_terrain_sampler, G_TYPE_OBJECT)

/* ================================================================== */
/* TerrainHelper building blocks                                        */

/*
 * lf_terrain_get_noise:
 * The integer coordinate times the frequency is a float product, as in
 * C# (seed 0 adds nothing).
 */
gfloat
lf_terrain_get_noise(
	gint   x,
	gint   y,
	gfloat frequency,
	gfloat amplitude,
	gfloat persistence,
	gint   octaves
){
	gfloat final_value;
	gint i;

	final_value = 0.0f;
	for (i = 0; i < octaves; i++) {
		final_value += lf_terrain_perlin_noise((gfloat)x * frequency,
		                                       (gfloat)y * frequency) * amplitude;
		frequency *= 2.0f;
		amplitude *= persistence;
	}
	return CLAMP(final_value, 0.0f, 1.0f);
}

gfloat
lf_terrain_cubic_interpolate(
	gfloat v0,
	gfloat v1,
	gfloat v2,
	gfloat v3,
	gfloat fraction
){
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat d;

	a = (v3 - v2) - (v0 - v1);
	b = (v0 - v1) - a;
	c = v2 - v0;
	d = v1;
	return a * (fraction * fraction * fraction) + b * (fraction * fraction) + c * fraction + d;
}

/*
 * lf_terrain_generate_heights:
 * The small map window starts two pixels west and north of the pixel,
 * so the bicubic's middle span (columns 1-2, rows 2 to 1) runs from
 * pixel (x - 1, y) at sample (0, 0) to pixel (x, y - 1) at (128, 128):
 * sample row 0 is the south edge.  The large map window holds the inner
 * 3 x 3 relief samples of pixels x - 1 .. x + 1 going north from y, so
 * the same span of it is the middle three pixels' relief.
 */
/* the heights before the ocean clamp and the normalization (@clamp
 * FALSE: M15's seabed reads them) or after (TRUE) */
static gfloat *
generate_heights(
	LfWoodsFile *woods,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gsize       *n_heights,
	gboolean     clamp
){
	g_autofree guint8 *shm = NULL;
	g_autofree guint8 *lhm = NULL;
	gfloat *heights;
	gfloat div;
	gsize n_large;
	guint ld;
	gint x;
	gint y;

	/* divisor giving a continuous 0..3 relief coordinate */
	div = (gfloat)(HDIM - 1) / 3.0f;
	shm = lf_woods_file_get_height_map_range(woods, map_pixel_x - 2, map_pixel_y - 2, 4, NULL);
	lhm = lf_woods_file_get_large_height_map_range(woods, map_pixel_x - 1, map_pixel_y, 3, &n_large);
	ld = 9;

	heights = g_new(gfloat, N_HEIGHTS);
	for (x = 0; x < HDIM; x++) {
		for (y = 0; y < HDIM; y++) {
			gfloat rx;
			gfloat ry;
			gint ix;
			gint iy;
			gfloat sfracx;
			gfloat sfracy;
			gfloat fracx;
			gfloat fracy;
			gfloat scaled;
			gfloat x1;
			gfloat x2;
			gfloat x3;
			gfloat x4;
			gfloat base_height;
			gfloat noise_height;
			gint noise_x;
			gint noise_y;
			gfloat low_freq;
			gfloat high_freq;

			rx = (gfloat)x / div;
			ry = (gfloat)y / div;
			ix = CLAMP((gint)floorf(rx), 0, (gint)ld - 4);
			iy = CLAMP((gint)floorf(ry), 0, (gint)ld - 4);
			sfracx = (gfloat)x / (gfloat)(HDIM - 1);
			sfracy = (gfloat)y / (gfloat)(HDIM - 1);
			fracx = ((gfloat)x - (gfloat)ix * div) / div;
			fracy = ((gfloat)y - (gfloat)iy * div) / div;
			scaled = 0.0f;

#define SHM(c, r) ((gfloat)shm[(c) + (r) * 4])
#define LHM(c, r) ((gfloat)lhm[(c) + (r) * ld])
			/* bicubic small height map: base elevation */
			x1 = lf_terrain_cubic_interpolate(SHM(0, 3), SHM(1, 3), SHM(2, 3), SHM(3, 3), sfracx);
			x2 = lf_terrain_cubic_interpolate(SHM(0, 2), SHM(1, 2), SHM(2, 2), SHM(3, 2), sfracx);
			x3 = lf_terrain_cubic_interpolate(SHM(0, 1), SHM(1, 1), SHM(2, 1), SHM(3, 1), sfracx);
			x4 = lf_terrain_cubic_interpolate(SHM(0, 0), SHM(1, 0), SHM(2, 0), SHM(3, 0), sfracx);
			base_height = lf_terrain_cubic_interpolate(x1, x2, x3, x4, sfracy);
			scaled += base_height * LF_TERRAIN_BASE_HEIGHT_SCALE;

			/* bicubic large height map: relief over the base */
			x1 = lf_terrain_cubic_interpolate(LHM(ix, iy), LHM(ix + 1, iy),
			                                  LHM(ix + 2, iy), LHM(ix + 3, iy), fracx);
			x2 = lf_terrain_cubic_interpolate(LHM(ix, iy + 1), LHM(ix + 1, iy + 1),
			                                  LHM(ix + 2, iy + 1), LHM(ix + 3, iy + 1), fracx);
			x3 = lf_terrain_cubic_interpolate(LHM(ix, iy + 2), LHM(ix + 1, iy + 2),
			                                  LHM(ix + 2, iy + 2), LHM(ix + 3, iy + 2), fracx);
			x4 = lf_terrain_cubic_interpolate(LHM(ix, iy + 3), LHM(ix + 1, iy + 3),
			                                  LHM(ix + 2, iy + 3), LHM(ix + 3, iy + 3), fracx);
			noise_height = lf_terrain_cubic_interpolate(x1, x2, x3, x4, fracy);
			scaled += noise_height * LF_TERRAIN_NOISE_MAP_SCALE;
#undef SHM
#undef LHM

			/* small ground features: world-continuous noise */
			noise_x = map_pixel_x * (HDIM - 1) + x;
			noise_y = (LF_MAP_PIXEL_HEIGHT - map_pixel_y) * (HDIM - 1) + y;
			low_freq = lf_terrain_get_noise(noise_x, noise_y, 0.3f, 0.5f, 0.5f, 1);
			high_freq = lf_terrain_get_noise(noise_x, noise_y, 0.9f, 0.5f, 0.5f, 1);
			scaled += (low_freq * high_freq) * LF_TERRAIN_EXTRA_NOISE_SCALE;

			if (!clamp) {
				heights[y * HDIM + x] = scaled;
				continue;
			}
			if (scaled < LF_TERRAIN_OCEAN_ELEVATION)
				scaled = LF_TERRAIN_OCEAN_ELEVATION;
			heights[y * HDIM + x] = CLAMP(scaled / LF_TERRAIN_MAX_HEIGHT, 0.0f, 1.0f);
		}
	}

	if (n_heights != NULL)
		*n_heights = N_HEIGHTS;
	return heights;
}

gfloat *
lf_terrain_generate_heights(
	LfWoodsFile *woods,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gsize       *n_heights
){
	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);
	return generate_heights(woods, map_pixel_x, map_pixel_y, n_heights, TRUE);
}

gfloat *
lf_terrain_generate_raw_heights(
	LfWoodsFile *woods,
	gint         map_pixel_x,
	gint         map_pixel_y,
	gsize       *n_heights
){
	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);
	return generate_heights(woods, map_pixel_x, map_pixel_y, n_heights, FALSE);
}

void
lf_terrain_get_location_tile_origin(
	LfLocation *location,
	gint       *tile_x,
	gint       *tile_y
){
	gint x;
	gint y;

	g_return_if_fail(location != NULL);

	x = (TILES_PER_TERRAIN - (gint)lf_location_get_width(location) * LF_RMB_TILES_PER_BLOCK) / 2;
	y = (TILES_PER_TERRAIN - (gint)lf_location_get_height(location) * LF_RMB_TILES_PER_BLOCK) / 2;
	if (lf_location_has_custom_position(location)) {
		x = CUSTOM_TILE_X;
		y = CUSTOM_TILE_Y;
	}
	if (tile_x != NULL)
		*tile_x = x;
	if (tile_y != NULL)
		*tile_y = y;
}

/*
 * lf_terrain_blend_location:
 * In 0..1 space: the location interior is flat at the target; the
 * bands beside it blend with a strength falling linearly to the pixel
 * edge; the corner regions use the product of both strengths
 * (BilinearInterpolator(0, 0, 0, 1, xs, ys)).  "strength" survives
 * between iterations as in DFU, though only the interior (which
 * ignores it) can reach the end of the branch chain without setting it.
 */
gboolean
lf_terrain_blend_location(
	gfloat              *heights,
	gsize                n_heights,
	const LfTerrainRect *rect,
	gfloat               target_height
){
	gfloat x_min;
	gfloat x_max;
	gfloat y_min;
	gfloat y_max;
	gfloat left_scale;
	gfloat right_scale;
	gfloat top_scale;
	gfloat bottom_scale;
	gfloat strength;
	gint x;
	gint y;

	g_return_val_if_fail(heights != NULL, FALSE);
	g_return_val_if_fail(rect != NULL, FALSE);

	if (n_heights != N_HEIGHTS)
		return FALSE;

	x_min = rect->x_min / (gfloat)LF_TERRAIN_TILEMAP_DIM;
	x_max = rect->x_max / (gfloat)LF_TERRAIN_TILEMAP_DIM;
	y_min = rect->y_min / (gfloat)LF_TERRAIN_TILEMAP_DIM;
	y_max = rect->y_max / (gfloat)LF_TERRAIN_TILEMAP_DIM;

	left_scale = 1.0f / x_min;
	right_scale = 1.0f / (1.0f - x_max);
	top_scale = 1.0f / y_min;
	bottom_scale = 1.0f / (1.0f - y_max);

	strength = 0.0f;
	for (y = 0; y < HDIM; y++) {
		gfloat v;
		gboolean inside_y;

		v = (gfloat)y / (gfloat)(HDIM - 1);
		inside_y = (v >= y_min && v <= y_max);

		for (x = 0; x < HDIM; x++) {
			gfloat u;
			gboolean inside_x;
			gfloat height;

			u = (gfloat)x / (gfloat)(HDIM - 1);
			inside_x = (u >= x_min && u <= x_max);

			if (inside_x || inside_y) {
				if (inside_y && u <= x_min)
					strength = u * left_scale;
				else if (inside_y && u >= x_max)
					strength = (1.0f - u) * right_scale;
				else if (inside_x && v <= y_min)
					strength = v * top_scale;
				else if (inside_x && v >= y_max)
					strength = (1.0f - v) * bottom_scale;
			} else {
				gfloat xs;
				gfloat ys;

				xs = 0.0f;
				ys = 0.0f;
				if (u <= x_min)
					xs = u * left_scale;
				else if (u >= x_max)
					xs = (1.0f - u) * right_scale;
				if (v <= y_min)
					ys = v * top_scale;
				else if (v >= y_max)
					ys = (1.0f - v) * bottom_scale;
				/* BilinearInterpolator(0, 0, 0, 1, xs, ys) */
				strength = (1.0f - xs) * ((1.0f - ys) * 0.0f + ys * 0.0f) +
				           xs * ((1.0f - ys) * 0.0f + ys * 1.0f);
			}

			height = heights[y * HDIM + x];
			if (inside_x && inside_y)
				height = target_height;
			else
				height = height + (target_height - height) * CLAMP(strength, 0.0f, 1.0f);
			heights[y * HDIM + x] = height;
		}
	}
	return TRUE;
}

gint
lf_terrain_make_key(
	gint map_pixel_x,
	gint map_pixel_y
){
	return (gint)((guint32)(gint32)(gint16)map_pixel_y << 16) + (gint)(gint16)map_pixel_x;
}

/* the low 20 bits of every location's map id, for HasLocation scans */
static GHashTable *
collect_location_pixels(
	LfMapsFile  *maps,
	GError     **error
){
	g_autoptr(GHashTable) set = NULL;
	guint count;
	guint r;

	set = g_hash_table_new(g_direct_hash, g_direct_equal);
	count = lf_maps_file_get_region_count(maps);
	for (r = 0; r < count; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *locations;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, error);
		if (region == NULL)
			return NULL;
		locations = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			gint id;

			id = (gint)(locations[i].map_id & 0x000fffff);
			g_hash_table_add(set, GINT_TO_POINTER(id + 1));
		}
	}
	return (GHashTable *)g_steal_pointer(&set);
}

/*
 * lf_terrain_smooth_location_neighbourhood:
 * Heights are read back from the map while it is being rewritten, so a
 * pixel smoothed earlier in the scan changes the gradient of later ones,
 * exactly as DFU's in-place loop does.
 */
gboolean
lf_terrain_smooth_location_neighbourhood(
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	gint          threshold,
	GError      **error
){
	g_autoptr(GHashTable) pixels = NULL;
	gint width;
	gint height;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), FALSE);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), FALSE);

	pixels = collect_location_pixels(maps, error);
	if (pixels == NULL)
		return FALSE;

	width = (gint)lf_woods_file_get_width(woods);
	height = (gint)lf_woods_file_get_height(woods);
	for (y = 1; y < height - 1; y++) {
		for (x = 1; x < width - 1; x++) {
			gfloat x0y0;
			gfloat x1y0;
			gfloat x0y1;
			gfloat gradient;
			gfloat average;
			gfloat counter;
			gint ax;
			gint ay;

			if (!g_hash_table_contains(pixels,
			                           GINT_TO_POINTER(lf_map_coords_get_map_pixel_id(x, y) + 1)))
				continue;

			/* GetGradient: |dx| + |dy| of the forward differences */
			x0y0 = (gfloat)lf_woods_file_get_height_value(woods, x, y);
			x1y0 = (gfloat)lf_woods_file_get_height_value(woods, x + 1, y);
			x0y1 = (gfloat)lf_woods_file_get_height_value(woods, x, y + 1);
			gradient = fabsf(x1y0 - x0y0) + fabsf(x0y1 - x0y0);
			if (gradient <= (gfloat)threshold)
				continue;

			/* AverageHeights: mean of the 3 x 3 block, truncated */
			average = 0.0f;
			counter = 0.0f;
			for (ay = y - 1; ay < y + 2; ay++) {
				for (ax = x - 1; ax < x + 2; ax++) {
					average += (gfloat)lf_woods_file_get_height_value(woods, ax, ay);
					counter += 1.0f;
				}
			}
			average /= counter;
			for (ay = y - 1; ay < y + 2; ay++) {
				for (ax = x - 1; ax < x + 2; ax++)
					lf_woods_file_set_height_value(woods, ax, ay, (guint8)average);
			}
		}
	}
	return TRUE;
}

/*
 * lf_terrain_dilate_coastal_climate:
 * TransferLandToOcean reads the PAK at column x + 1 (the same shift
 * MapsFile.GetClimateIndex applies) from the pass's starting copy.
 */
void
lf_terrain_dilate_coastal_climate(
	LfMapsFile *maps,
	guint       passes
){
	static const gint dx[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
	static const gint dy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
	LfPakFile *pak;
	guint pass;

	g_return_if_fail(LF_IS_MAPS_FILE(maps));

	pak = lf_maps_file_get_climate_pak(maps);
	if (pak == NULL)
		return;

	for (pass = 0; pass < passes; pass++) {
		g_autofree guint8 *before = NULL;
		const guint8 *data;
		gsize n;
		gint x;
		gint y;

		data = lf_pak_file_get_data(pak, &n);
		before = (guint8 *)g_memdup2(data, n);

		for (y = 1; y < LF_MAP_PIXEL_HEIGHT - 1; y++) {
			for (x = 1; x < LF_MAP_PIXEL_WIDTH - 1; x++) {
				guint8 src;
				guint k;

				src = before[(gsize)y * LF_PAK_WIDTH + (gsize)(x + 1)];
				if (src == OCEAN_CLIMATE)
					continue;
				for (k = 0; k < 8; k++) {
					gint tx;
					gint ty;

					tx = x + dx[k];
					ty = y + dy[k];
					if (before[(gsize)ty * LF_PAK_WIDTH + (gsize)(tx + 1)] == OCEAN_CLIMATE)
						lf_pak_file_set_value(pak, tx + 1, ty, src);
				}
			}
		}
	}
}

/* ================================================================== */
/* LfTerrainSample                                                      */

static LfTerrainSample *
sample_new(void)
{
	LfTerrainSample *self;

	self = g_new0(LfTerrainSample, 1);
	self->ref_count = 1;
	self->world_climate = -1;
	self->world_politic = -1;
	self->terrain_scale = LF_TERRAIN_DEFAULT_SCALE;
	self->biome_archive = -1;
	self->biome_archive_winter = -1;
	self->maquis = FALSE;
	return self;
}

LfTerrainSample *
lf_terrain_sample_ref(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_terrain_sample_unref(LfTerrainSample *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->heights);
	g_free(self->tilemap);
	g_free(self->river_water);
	g_clear_pointer(&self->location, lf_location_unref);
	g_clear_object(&self->roads);
	g_clear_pointer(&self->dock_moves, g_array_unref);
	g_free(self);
}

/* one dock as the terrain shaped it (the pack-gaps and wod-docks units) */
typedef struct {
	guint    index;
	gint     x;
	gint     y;
	gboolean moved;
	gfloat   level;
	gboolean bridge;   /* the wod-bridges unit: a bridge's level, not a dock */
	guint32  skip;     /* a bridge's parts left out (bits of object indices) */
} DockRecord;

void
lf_terrain_sample_add_dock(
	LfTerrainSample *self,
	guint            index,
	gint             x,
	gint             y,
	gboolean         moved,
	gfloat           level
){
	DockRecord rec;

	g_return_if_fail(self != NULL);

	if (self->dock_moves == NULL)
		self->dock_moves = g_array_new(FALSE, FALSE, sizeof(DockRecord));
	rec.index = index;
	rec.x = x;
	rec.y = y;
	rec.moved = moved;
	rec.level = level;
	rec.bridge = FALSE;
	rec.skip = 0;
	g_array_append_val(self->dock_moves, rec);
}

void
lf_terrain_sample_add_bridge(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat           level,
	guint32          skip
){
	DockRecord rec;

	g_return_if_fail(self != NULL);

	if (self->dock_moves == NULL)
		self->dock_moves = g_array_new(FALSE, FALSE, sizeof(DockRecord));
	memset(&rec, 0, sizeof(rec));
	rec.x = x;
	rec.y = y;
	rec.level = level;
	rec.bridge = TRUE;
	rec.skip = skip;
	g_array_append_val(self->dock_moves, rec);
}

gboolean
lf_terrain_sample_get_bridge(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat          *level,
	guint32         *skip
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	for (i = 0; self->dock_moves != NULL && i < self->dock_moves->len; i++) {
		const DockRecord *rec;

		rec = &g_array_index(self->dock_moves, DockRecord, i);
		if (!rec->bridge || rec->x != x || rec->y != y)
			continue;
		if (level != NULL)
			*level = rec->level;
		if (skip != NULL)
			*skip = rec->skip;
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_terrain_sample_get_dock_move(
	LfTerrainSample *self,
	guint            index,
	gint            *x,
	gint            *y
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	for (i = 0; self->dock_moves != NULL && i < self->dock_moves->len; i++) {
		const DockRecord *rec;

		rec = &g_array_index(self->dock_moves, DockRecord, i);
		if (rec->bridge || rec->index != index || !rec->moved)
			continue;
		if (x != NULL)
			*x = rec->x;
		if (y != NULL)
			*y = rec->y;
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_terrain_sample_get_dock_level(
	LfTerrainSample *self,
	gint             x,
	gint             y,
	gfloat          *level
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	for (i = 0; self->dock_moves != NULL && i < self->dock_moves->len; i++) {
		const DockRecord *rec;

		rec = &g_array_index(self->dock_moves, DockRecord, i);
		if (rec->bridge || rec->x != x || rec->y != y)
			continue;
		if (level != NULL)
			*level = rec->level;
		return TRUE;
	}
	return FALSE;
}

LfRoadNetwork *
lf_terrain_sample_get_roads(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->roads;
}

void
lf_terrain_sample_get_map_pixel(
	LfTerrainSample *self,
	gint            *map_pixel_x,
	gint            *map_pixel_y
){
	g_return_if_fail(self != NULL);
	if (map_pixel_x != NULL)
		*map_pixel_x = self->map_pixel_x;
	if (map_pixel_y != NULL)
		*map_pixel_y = self->map_pixel_y;
}

gint
lf_terrain_sample_get_world_height(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->world_height;
}

gint
lf_terrain_sample_get_world_climate(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->world_climate;
}

gint
lf_terrain_sample_get_world_politic(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, -1);
	return self->world_politic;
}

void
lf_terrain_sample_get_climate_settings(
	LfTerrainSample   *self,
	LfClimateSettings *out_settings
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(out_settings != NULL);
	*out_settings = self->climate;
}

gfloat
lf_terrain_sample_get_terrain_scale(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, LF_TERRAIN_DEFAULT_SCALE);
	return self->terrain_scale;
}

const gfloat *
lf_terrain_sample_get_heights(
	LfTerrainSample *self,
	gsize           *n_heights
){
	g_return_val_if_fail(self != NULL, NULL);
	if (n_heights != NULL)
		*n_heights = N_HEIGHTS;
	return self->heights;
}

gfloat
lf_terrain_sample_get_height(
	LfTerrainSample *self,
	gint             x,
	gint             y
){
	g_return_val_if_fail(self != NULL, 0.0f);
	x = CLAMP(x, 0, HDIM - 1);
	y = CLAMP(y, 0, HDIM - 1);
	return self->heights[y * HDIM + x];
}

const guint8 *
lf_terrain_sample_get_tilemap(
	LfTerrainSample *self,
	gsize           *n_tiles
){
	g_return_val_if_fail(self != NULL, NULL);
	if (n_tiles != NULL)
		*n_tiles = N_TILES;
	return self->tilemap;
}

const gfloat *
lf_terrain_sample_get_river_water(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->river_water;
}

guint8
lf_terrain_sample_get_tile(
	LfTerrainSample *self,
	gint             x,
	gint             y
){
	g_return_val_if_fail(self != NULL, 0);
	x = CLAMP(x, 0, TDIM - 1);
	y = CLAMP(y, 0, TDIM - 1);
	return self->tilemap[y * TDIM + x];
}

gfloat
lf_terrain_sample_get_average_height(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->average_height;
}

gfloat
lf_terrain_sample_get_max_height(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->max_height;
}

LfLocation *
lf_terrain_sample_get_location(LfTerrainSample *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->location;
}

gboolean
lf_terrain_sample_get_location_indices(
	LfTerrainSample *self,
	guint           *region,
	guint           *location
){
	g_return_val_if_fail(self != NULL, FALSE);

	if (self->location == NULL)
		return FALSE;
	if (region != NULL)
		*region = self->region_index;
	if (location != NULL)
		*location = self->location_index;
	return TRUE;
}

gboolean
lf_terrain_sample_get_location_rect(
	LfTerrainSample *self,
	LfTerrainRect   *out_rect
){
	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(out_rect != NULL, FALSE);

	if (!self->has_rect) {
		memset(out_rect, 0, sizeof(*out_rect));
		return FALSE;
	}
	*out_rect = self->rect;
	return TRUE;
}

/*
 * lf_terrain_sample_sample_height:
 * Bilinear between the four surrounding samples; Unity samples its
 * triangulated terrain instead, which differs inside a cell only.
 */
gfloat
lf_terrain_sample_sample_height(
	LfTerrainSample *self,
	gfloat           u,
	gfloat           v
){
	gfloat gx;
	gfloat gy;
	gint x0;
	gint y0;
	gfloat fx;
	gfloat fy;
	gfloat h00;
	gfloat h10;
	gfloat h01;
	gfloat h11;
	gfloat h;

	g_return_val_if_fail(self != NULL, 0.0f);

	gx = CLAMP(u, 0.0f, 1.0f) * (gfloat)(HDIM - 1);
	gy = CLAMP(v, 0.0f, 1.0f) * (gfloat)(HDIM - 1);
	x0 = MIN((gint)floorf(gx), HDIM - 2);
	y0 = MIN((gint)floorf(gy), HDIM - 2);
	fx = gx - (gfloat)x0;
	fy = gy - (gfloat)y0;

	h00 = self->heights[y0 * HDIM + x0];
	h10 = self->heights[y0 * HDIM + x0 + 1];
	h01 = self->heights[(y0 + 1) * HDIM + x0];
	h11 = self->heights[(y0 + 1) * HDIM + x0 + 1];
	h = (h00 * (1.0f - fx) + h10 * fx) * (1.0f - fy) + (h01 * (1.0f - fx) + h11 * fx) * fy;
	return h * LF_TERRAIN_MAX_HEIGHT * self->terrain_scale;
}

gfloat
lf_terrain_sample_get_steepness(
	LfTerrainSample *self,
	gfloat           u,
	gfloat           v
){
	gfloat step;
	gfloat u0;
	gfloat u1;
	gfloat v0;
	gfloat v1;
	gfloat dhdx;
	gfloat dhdz;

	g_return_val_if_fail(self != NULL, 0.0f);

	/* one heightmap cell either side, one-sided at the pixel edges */
	step = 1.0f / (gfloat)(HDIM - 1);
	u = CLAMP(u, 0.0f, 1.0f);
	v = CLAMP(v, 0.0f, 1.0f);
	u0 = MAX(u - step, 0.0f);
	u1 = MIN(u + step, 1.0f);
	v0 = MAX(v - step, 0.0f);
	v1 = MIN(v + step, 1.0f);

	dhdx = (lf_terrain_sample_sample_height(self, u1, v) - lf_terrain_sample_sample_height(self, u0, v)) /
	       ((u1 - u0) * LF_TERRAIN_SIZE);
	dhdz = (lf_terrain_sample_sample_height(self, u, v1) - lf_terrain_sample_sample_height(self, u, v0)) /
	       ((v1 - v0) * LF_TERRAIN_SIZE);
	return (gfloat)(atan(sqrt((gdouble)(dhdx * dhdx + dhdz * dhdz))) * 180.0 / G_PI);
}

gboolean
lf_terrain_sample_get_location_origin(
	LfTerrainSample *self,
	gfloat          *out_origin
){
	gfloat height;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(out_origin != NULL, FALSE);

	if (self->location == NULL) {
		out_origin[0] = 0.0f;
		out_origin[1] = 0.0f;
		out_origin[2] = 0.0f;
		return FALSE;
	}

	/* DFU samples at the same fraction on both axes */
	height = lf_terrain_sample_sample_height(self, LF_TERRAIN_LOCATION_SAMPLE_POS,
	                                         LF_TERRAIN_LOCATION_SAMPLE_POS);
	out_origin[0] = (gfloat)self->tile_origin_x * LF_TERRAIN_TILE_SIZE;
	out_origin[1] = height + LOCATION_LIFT;
	out_origin[2] = -((gfloat)self->tile_origin_y * LF_TERRAIN_TILE_SIZE);
	return TRUE;
}

gint
lf_terrain_sample_get_ground_archive(
	LfTerrainSample *self,
	gboolean         winter
){
	gint archive;

	g_return_val_if_fail(self != NULL, 302);

	/* World of Daggerfall - Biomes' set, when the pixel has one */
	if (self->biome_archive >= 0)
		return winter ? self->biome_archive_winter : self->biome_archive;
	archive = self->climate.ground_archive;
	if (winter && self->climate.climate_type != LF_CLIMATE_BASE_TYPE_DESERT)
		archive += 1;
	return archive;
}

gint
lf_terrain_sample_get_nature_archive(
	LfTerrainSample *self,
	gboolean         winter
){
	gint archive;

	g_return_val_if_fail(self != NULL, 504);

	archive = lf_climate_get_nature_archive(lf_climate_nature_from_archive(self->climate.nature_archive),
	                                        winter ? LF_CLIMATE_SEASON_WINTER : LF_CLIMATE_SEASON_SUMMER);
	/* an orange climate-map pixel: subtropical nature is the Maquis set.
	 * The flag is the decision; the sample does not keep the biomes. */
	if (self->maquis && archive == LF_WOD_BIOMES_SUBTROPICAL_NATURE)
		return LF_WOD_BIOMES_MAQUIS_NATURE;
	return archive;
}

void
lf_terrain_sample_get_chunk_data(
	LfTerrainSample  *self,
	gfloat          **heights,
	gsize            *n_heights,
	guint           **materials,
	guint8          **variants,
	gsize            *n_cells
){
	gfloat *h;
	guint *m;
	guint8 *v;
	gfloat scale;
	gint i;
	gint j;

	g_return_if_fail(self != NULL);
	g_return_if_fail(heights != NULL && materials != NULL && variants != NULL);

	scale = LF_TERRAIN_MAX_HEIGHT * self->terrain_scale;
	h = g_new(gfloat, N_HEIGHTS);
	for (j = 0; j < HDIM; j++) {
		for (i = 0; i < HDIM; i++)
			h[j * HDIM + i] = self->heights[(HDIM - 1 - j) * HDIM + i] * scale;
	}

	m = g_new(guint, N_TILES);
	v = g_new(guint8, N_TILES);
	for (j = 0; j < TDIM; j++) {
		for (i = 0; i < TDIM; i++) {
			guint8 tile;

			tile = self->tilemap[(TDIM - 1 - j) * TDIM + i];
			m[j * TDIM + i] = lf_terrain_tile_get_record(tile);
			v[j * TDIM + i] = lf_terrain_tile_get_uv_variant(tile);
		}
	}

	*heights = h;
	*materials = m;
	*variants = v;
	if (n_heights != NULL)
		*n_heights = N_HEIGHTS;
	if (n_cells != NULL)
		*n_cells = N_TILES;
}

/* ================================================================== */
/* LfTerrainSampler                                                     */

static void
lf_terrain_sampler_finalize(GObject *object)
{
	LfTerrainSampler *self;

	self = LF_TERRAIN_SAMPLER(object);
	g_clear_object(&self->woods);
	g_clear_object(&self->maps);
	g_clear_object(&self->blocks);
	g_clear_object(&self->roads);
	g_clear_object(&self->landforms);
	g_clear_pointer(&self->stream_masks, g_free);
	g_clear_object(&self->seabed);
	g_clear_object(&self->wod);
	g_clear_object(&self->wod_terrain);
	g_clear_object(&self->wod_biomes);
	g_clear_pointer(&self->dock_plans, g_hash_table_unref);
	g_clear_pointer(&self->dock_rects, g_hash_table_unref);
	g_clear_pointer(&self->bridge_levels, g_hash_table_unref);
	g_clear_pointer(&self->wod_rivers, lf_wod_rivers_unref);
	g_mutex_clear(&self->docks_lock);
	g_mutex_clear(&self->roads_lock);
	G_OBJECT_CLASS(lf_terrain_sampler_parent_class)->finalize(object);
}

static void
lf_terrain_sampler_class_init(LfTerrainSamplerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_terrain_sampler_finalize;
}

static void
lf_terrain_sampler_init(LfTerrainSampler *self)
{
	self->terrain_scale = LF_TERRAIN_DEFAULT_SCALE;
	g_mutex_init(&self->roads_lock);
	g_mutex_init(&self->docks_lock);
	self->dock_plans = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->dock_rects = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->bridge_levels = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
}

/* the docks' plans and rectangles are of the heights as they were */
static void
docks_forget(LfTerrainSampler *self)
{
	g_mutex_lock(&self->docks_lock);
	g_hash_table_remove_all(self->dock_plans);
	g_hash_table_remove_all(self->dock_rects);
	g_hash_table_remove_all(self->bridge_levels);
	g_mutex_unlock(&self->docks_lock);
}

/* the river network is of the climate map and the bridges as they were
 * (called under roads_lock) */
static void
rivers_forget_locked(LfTerrainSampler *self)
{
	g_clear_pointer(&self->wod_rivers, lf_wod_rivers_unref);
}

void
lf_terrain_sampler_set_roads(
	LfTerrainSampler *self,
	LfRoadNetwork    *roads
){
	LfRoadNetwork *old;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	g_return_if_fail(roads == NULL || LF_IS_ROAD_NETWORK(roads));

	g_mutex_lock(&self->roads_lock);
	old = self->roads;
	self->roads = roads != NULL ? (LfRoadNetwork *)g_object_ref(roads) : NULL;
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
	if (old != NULL)
		g_object_unref(old);
}

void
lf_terrain_sampler_set_seabed(
	LfTerrainSampler *self,
	LfSeabed         *seabed
){
	LfSeabed *old;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	g_return_if_fail(seabed == NULL || LF_IS_SEABED(seabed));

	g_mutex_lock(&self->roads_lock);
	old = self->seabed;
	self->seabed = seabed != NULL ? (LfSeabed *)g_object_ref(seabed) : NULL;
	g_mutex_unlock(&self->roads_lock);
	if (old != NULL)
		g_object_unref(old);
}

void
lf_terrain_sampler_set_wod_locations(
	LfTerrainSampler *self,
	LfWodLocations   *locations
){
	LfWodLocations *old;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	g_return_if_fail(locations == NULL || LF_IS_WOD_LOCATIONS(locations));

	/* sorted here, on the caller's thread, before any worker reads it */
	if (locations != NULL)
		(void)lf_wod_locations_get_placement_count(locations);
	g_mutex_lock(&self->roads_lock);
	old = self->wod;
	self->wod = locations != NULL ? (LfWodLocations *)g_object_ref(locations) : NULL;
	rivers_forget_locked(self);
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
	if (old != NULL)
		g_object_unref(old);
}

void
lf_terrain_sampler_set_wod_terrain(
	LfTerrainSampler *self,
	LfWodTerrain     *terrain
){
	LfWodTerrain *old;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	g_return_if_fail(terrain == NULL || LF_IS_WOD_TERRAIN(terrain));

	/* an incomplete set gives no relief: the classic heights */
	if (terrain != NULL && !lf_wod_terrain_is_complete(terrain))
		terrain = NULL;
	g_mutex_lock(&self->roads_lock);
	old = self->wod_terrain;
	self->wod_terrain = terrain != NULL ? (LfWodTerrain *)g_object_ref(terrain) : NULL;
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
	if (old != NULL)
		g_object_unref(old);
}

LfWodTerrain *
lf_terrain_sampler_get_wod_terrain(LfTerrainSampler *self)
{
	LfWodTerrain *terrain;

	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), NULL);

	g_mutex_lock(&self->roads_lock);
	terrain = self->wod_terrain != NULL ? (LfWodTerrain *)g_object_ref(self->wod_terrain) : NULL;
	g_mutex_unlock(&self->roads_lock);
	return terrain;
}

void
lf_terrain_sampler_set_wod_biomes(
	LfTerrainSampler *self,
	LfWodBiomes      *biomes
){
	LfWodBiomes *old;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	g_return_if_fail(biomes == NULL || LF_IS_WOD_BIOMES(biomes));

	g_mutex_lock(&self->roads_lock);
	old = self->wod_biomes;
	self->wod_biomes = biomes != NULL ? (LfWodBiomes *)g_object_ref(biomes) : NULL;
	rivers_forget_locked(self);
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
	if (old != NULL)
		g_object_unref(old);
}

LfSeabed *
lf_terrain_sampler_get_seabed(LfTerrainSampler *self)
{
	LfSeabed *seabed;

	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), NULL);

	g_mutex_lock(&self->roads_lock);
	seabed = self->seabed != NULL ? (LfSeabed *)g_object_ref(self->seabed) : NULL;
	g_mutex_unlock(&self->roads_lock);
	return seabed;
}

LfRoadNetwork *
lf_terrain_sampler_get_roads(LfTerrainSampler *self)
{
	LfRoadNetwork *roads;

	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), NULL);

	g_mutex_lock(&self->roads_lock);
	roads = self->roads != NULL ? (LfRoadNetwork *)g_object_ref(self->roads) : NULL;
	g_mutex_unlock(&self->roads_lock);
	return roads;
}

void
lf_terrain_sampler_set_landform_relief(
	LfTerrainSampler *self,
	gdouble           relief
){
	LrgTerrainDetail *detail;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));

	relief = isfinite(relief) ? CLAMP(relief, 0.0, LF_TERRAIN_MAX_LANDFORM_RELIEF) : 0.0;
	detail = NULL;
	if (relief > 0.0) {
		/* rolling hills with ridged, eroded crests, warped off the
		 * noise lattice; one seed for the whole world */
		detail = lrg_terrain_detail_new(LF_WORLD_LOOK_LANDFORM_SEED);
		lrg_terrain_detail_set_amplitude(detail, (gfloat)relief);
		lrg_terrain_detail_set_wavelength(detail, LF_WORLD_LOOK_LANDFORM_WAVELENGTH);
		lrg_terrain_detail_set_octaves(detail, 5);
		lrg_terrain_detail_set_ridge(detail, 0.55f);
		lrg_terrain_detail_set_warp(detail, 0.35f);
	}
	if (detail != NULL || self->river_depth > 0.0) {
		/* gaps G8: the river beds ride on the same generator */
		if (detail == NULL) {
			detail = lrg_terrain_detail_new(LF_WORLD_LOOK_LANDFORM_SEED);
			lrg_terrain_detail_set_amplitude(detail, 0.0f);
		}
		lrg_terrain_detail_set_rivers(detail, (gfloat)self->river_depth, 0.035f, 1500.0);
	}
	g_mutex_lock(&self->roads_lock);
	g_clear_object(&self->landforms);
	self->landforms = detail;
	self->landform_relief = relief;
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
}

void
lf_terrain_sampler_set_streams(
	LfTerrainSampler *self,
	gboolean          streams
){
	g_autofree guint8 *built = NULL;

	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));

	/* built outside the lock (a few milliseconds), installed under it */
	if (streams && self->stream_masks == NULL)
		built = lf_terrain_streams_build(self->woods, NULL);
	g_mutex_lock(&self->roads_lock);
	if (self->stream_masks == NULL && built != NULL)
		self->stream_masks = (guint8 *)g_steal_pointer(&built);
	self->streams = streams;
	g_mutex_unlock(&self->roads_lock);
	docks_forget(self);
}

void
lf_terrain_sampler_set_river_depth(
	LfTerrainSampler *self,
	gdouble           depth
){
	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));

	self->river_depth = isfinite(depth) ? CLAMP(depth, 0.0, 40.0) : 0.0;
	/* rebuild the generator with the new depth */
	lf_terrain_sampler_set_landform_relief(self, self->landform_relief);
}

guint
lf_terrain_cut_roads(
	gfloat       *heights,
	const guint8 *tilemap,
	gboolean      has_rect,
	gfloat        rect_x_min,
	gfloat        rect_x_max,
	gfloat        rect_y_min,
	gfloat        rect_y_max
){
	g_autofree guint8 *road = NULL;
	g_autofree gfloat *result = NULL;
	guint changed;
	gint x;
	gint y;

	g_return_val_if_fail(heights != NULL && tilemap != NULL, 0);

	/* the samples that are a corner of a road tile */
	road = g_new0(guint8, N_HEIGHTS);
	for (y = 0; y < TDIM; y++) {
		for (x = 0; x < TDIM; x++) {
			gint i;

			if ((tilemap[y * TDIM + x] & LF_TERRAIN_TILE_RECORD_MASK) != 46)
				continue;
			i = y * HDIM + x;
			road[i] = road[i + 1] = road[i + HDIM] = road[i + HDIM + 1] = 1;
		}
	}
	result = g_memdup2(heights, N_HEIGHTS * sizeof(gfloat));
	changed = 0;
	for (y = 1; y < HDIM - 1; y++) {
		for (x = 1; x < HDIM - 1; x++) {
			gint i;
			gfloat sum;
			guint n;

			i = y * HDIM + x;
			if (road[i])
				continue;
			if (has_rect && (gfloat)x >= rect_x_min && (gfloat)x < rect_x_max &&
			    (gfloat)y >= rect_y_min && (gfloat)y < rect_y_max)
				continue;
			sum = 0.0f;
			n = 0;
			if (road[i - 1]) { sum += heights[i - 1]; n++; }
			if (road[i + 1]) { sum += heights[i + 1]; n++; }
			if (road[i - HDIM]) { sum += heights[i - HDIM]; n++; }
			if (road[i + HDIM]) { sum += heights[i + HDIM]; n++; }
			if (n == 0)
				continue;
			result[i] = 0.5f * heights[i] + 0.5f * sum / (gfloat)n;
			changed++;
		}
	}
	memcpy(heights, result, N_HEIGHTS * sizeof(gfloat));
	return changed;
}

gdouble
lf_terrain_sampler_get_landform_relief(LfTerrainSampler *self)
{
	gdouble relief;

	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), 0.0);
	g_mutex_lock(&self->roads_lock);
	relief = self->landform_relief;
	g_mutex_unlock(&self->roads_lock);
	return relief;
}

LfWoodsFile *
lf_terrain_sampler_get_woods(LfTerrainSampler *self)
{
	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), NULL);
	return self->woods;
}

/*
 * apply_landforms:
 * M14 (U14.3): adds the landform detail to the heights in place.  The
 * heights are normalised (0 .. 1 of LF_TERRAIN_MAX_HEIGHT), the detail
 * is in engine units (metres), so it is scaled by 1 / (max height x
 * terrain scale); the sample grid is world-continuous (x east, y
 * north, as the extra noise of lf_terrain_generate_heights()), so
 * neighbouring pixels share their edge heights.  The detail fades in
 * over LF_WORLD_LOOK_LANDFORM_FADE above the ocean elevation: water,
 * beaches and the coastline stay where they are.
 */
static void
apply_landforms(
	LrgTerrainDetail *detail,
	gfloat           *heights,
	gint              map_pixel_x,
	gint              map_pixel_y,
	gfloat            terrain_scale
){
	g_autofree gfloat *weights = NULL;
	gdouble step;
	gsize i;

	weights = g_new(gfloat, N_HEIGHTS);
	for (i = 0; i < N_HEIGHTS; i++) {
		gfloat t;

		t = (heights[i] * LF_TERRAIN_MAX_HEIGHT - LF_TERRAIN_OCEAN_ELEVATION) /
		    LF_WORLD_LOOK_LANDFORM_FADE;
		t = CLAMP(t, 0.0f, 1.0f);
		weights[i] = t * t * (3.0f - 2.0f * t);
	}
	step = (gdouble)LF_TERRAIN_SIZE / (gdouble)(HDIM - 1);
	lrg_terrain_detail_apply(detail, heights, N_HEIGHTS, HDIM, HDIM,
	                         (gdouble)map_pixel_x * (gdouble)LF_TERRAIN_SIZE,
	                         (gdouble)(LF_MAP_PIXEL_HEIGHT - map_pixel_y) * (gdouble)LF_TERRAIN_SIZE,
	                         step, step, weights,
	                         1.0f / (LF_TERRAIN_MAX_HEIGHT * terrain_scale));
	for (i = 0; i < N_HEIGHTS; i++) {
		gfloat floor_height;

		/* never under the sea floor the classic heights clamp to */
		floor_height = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
		heights[i] = CLAMP(heights[i], floor_height, 1.0f);
	}
}

/*
 * river_levels:
 * gaps G8 (U14.3 / U10.2): the water level a river bed holds at every
 * height sample, from the landformed heights (@heights, the bed already
 * cut) and the classic ones (@classic, which give the coast fade the cut
 * was weighted by): the bank's height before the cut (the height plus the
 * cut) less 55 % of the bed's full depth, so a bed fills to a little over
 * its middle and the water meets the banks where the channel is 0.55 deep.
 * NaN outside the channel.  The levels are normalized like the heights.
 */
static gfloat *
river_levels(
	LrgTerrainDetail *detail,
	const gfloat     *heights,
	const gfloat     *classic,
	gint              map_pixel_x,
	gint              map_pixel_y,
	gfloat            terrain_scale
){
	gfloat *levels;
	gdouble step;
	gdouble ox;
	gdouble oz;
	gfloat depth;
	gfloat norm;
	gboolean any;
	gint r;
	gint c;

	depth = lrg_terrain_detail_get_river_depth(detail);
	if (depth <= 0.0f)
		return NULL;
	levels = g_new(gfloat, N_HEIGHTS);
	step = (gdouble)LF_TERRAIN_SIZE / (gdouble)(HDIM - 1);
	ox = (gdouble)map_pixel_x * (gdouble)LF_TERRAIN_SIZE;
	oz = (gdouble)(LF_MAP_PIXEL_HEIGHT - map_pixel_y) * (gdouble)LF_TERRAIN_SIZE;
	norm = 1.0f / (LF_TERRAIN_MAX_HEIGHT * terrain_scale);
	any = FALSE;
	for (r = 0; r < HDIM; r++) {
		for (c = 0; c < HDIM; c++) {
			gsize i;
			gfloat channel;
			gfloat t;
			gfloat w;

			i = (gsize)r * HDIM + c;
			channel = lrg_terrain_detail_sample_river(detail, ox + (gdouble)c * step,
			                                          oz + (gdouble)r * step);
			t = (classic[i] * LF_TERRAIN_MAX_HEIGHT - LF_TERRAIN_OCEAN_ELEVATION) /
			    LF_WORLD_LOOK_LANDFORM_FADE;
			t = CLAMP(t, 0.0f, 1.0f);
			w = t * t * (3.0f - 2.0f * t);
			if (channel <= 0.0f || w <= 0.0f) {
				levels[i] = NAN;
				continue;
			}
			levels[i] = heights[i] + (channel - 0.55f) * depth * w * norm;
			any = TRUE;
		}
	}
	if (!any)
		g_clear_pointer(&levels, g_free);
	return levels;
}

LfTerrainSampler *
lf_terrain_sampler_new(
	LfWoodsFile  *woods,
	LfMapsFile   *maps,
	LfBlocksFile *blocks
){
	LfTerrainSampler *self;

	g_return_val_if_fail(LF_IS_WOODS_FILE(woods), NULL);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(blocks == NULL || LF_IS_BLOCKS_FILE(blocks), NULL);

	self = (LfTerrainSampler *)g_object_new(LF_TYPE_TERRAIN_SAMPLER, NULL);
	self->woods = (LfWoodsFile *)g_object_ref(woods);
	self->maps = (LfMapsFile *)g_object_ref(maps);
	self->blocks = blocks != NULL ? (LfBlocksFile *)g_object_ref(blocks) : NULL;
	return self;
}

gfloat
lf_terrain_sampler_get_terrain_scale(LfTerrainSampler *self)
{
	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), LF_TERRAIN_DEFAULT_SCALE);
	return self->terrain_scale;
}

void
lf_terrain_sampler_set_terrain_scale(
	LfTerrainSampler *self,
	gfloat            scale
){
	g_return_if_fail(LF_IS_TERRAIN_SAMPLER(self));
	self->terrain_scale = CLAMP(scale, 1.0f, 10.0f);
	docks_forget(self);
}

/*
 * set_location_tiles:
 * TerrainHelper.SetLocationTiles.  Copies each block's ground tiles
 * into the tilemap (zero bytes become the 0xff placeholder so the
 * texturing pass leaves them alone) and tracks the bounds of tiles
 * below record 56; records 56+ are blend space outside city walls.
 * Blocks that cannot be resolved or read are skipped, as DFU skips
 * blocks GetBlock() fails on.  Returns FALSE when no tile qualified
 * (DFU would then produce a degenerate rectangle; librefall leaves the
 * terrain unflattened instead).
 */
static gboolean
set_location_tiles(
	LfTerrainSampler *self,
	LfTerrainSample  *sample
){
	gint xmin;
	gint ymin;
	gint xmax;
	gint ymax;
	gint extra;
	guint width;
	guint height;
	guint bx;
	guint by;

	if (self->blocks == NULL)
		return FALSE;

	lf_terrain_get_location_tile_origin(sample->location, &sample->tile_origin_x,
	                                    &sample->tile_origin_y);
	xmin = G_MAXINT;
	ymin = G_MAXINT;
	xmax = 0;
	ymax = 0;

	width = lf_location_get_width(sample->location);
	height = lf_location_get_height(sample->location);
	for (by = 0; by < height; by++) {
		for (bx = 0; bx < width; bx++) {
			g_autoptr(LfRmbBlock) block = NULL;
			g_autoptr(GError) block_error = NULL;
			const LfRmbGroundTile *tiles;
			const gchar *raw;
			const gchar *name;
			guint index;
			guint n;
			gint tx;
			gint ty;

			raw = lf_location_get_block_name(sample->location, bx, by);
			name = raw != NULL ? lf_blocks_file_check_name(self->blocks, raw) : NULL;
			if (name == NULL || !lf_blocks_file_find_block(self->blocks, name, &index))
				continue;
			block = lf_blocks_file_get_rmb(self->blocks, index, &block_error);
			if (block == NULL) {
				g_debug("terrain: skipping block %s: %s", name, block_error->message);
				continue;
			}
			tiles = lf_rmb_block_get_ground_tiles(block, &n);
			if (n < LF_RMB_TILES_PER_BLOCK * LF_RMB_TILES_PER_BLOCK)
				continue;

			for (ty = 0; ty < LF_RMB_TILES_PER_BLOCK; ty++) {
				for (tx = 0; tx < LF_RMB_TILES_PER_BLOCK; tx++) {
					const LfRmbGroundTile *tile;
					gint xpos;
					gint ypos;

					/* GroundTiles[tileX, 15 - tileY]: block rows run south */
					tile = &tiles[(LF_RMB_TILES_PER_BLOCK - 1 - ty) * LF_RMB_TILES_PER_BLOCK + tx];
					xpos = sample->tile_origin_x + (gint)bx * LF_RMB_TILES_PER_BLOCK + tx;
					ypos = sample->tile_origin_y + (gint)by * LF_RMB_TILES_PER_BLOCK + ty;
					if (tile->texture_record >= LOCATION_TILE_LIMIT)
						continue;
					if (xpos < 0 || xpos >= TDIM || ypos < 0 || ypos >= TDIM)
						continue;

					xmin = MIN(xmin, xpos);
					xmax = MAX(xmax, xpos);
					ymin = MIN(ymin, ypos);
					ymax = MAX(ymax, ypos);
					sample->tilemap[ypos * TDIM + xpos] = tile->tile_bitfield == 0 ?
					                                      0xff : tile->tile_bitfield;
				}
			}
		}
	}

	if (xmin == G_MAXINT)
		return FALSE;

	extra = lf_location_get_summary(sample->location)->location_type == LF_LOCATION_TYPE_TOWN_CITY ? 3 : 2;
	sample->rect.x_min = (gfloat)(xmin - extra);
	sample->rect.x_max = (gfloat)(xmax + extra);
	sample->rect.y_min = (gfloat)(ymin - extra);
	sample->rect.y_max = (gfloat)(ymax + extra);
	sample->has_rect = TRUE;
	return TRUE;
}

/* CalcAvgMaxHeightJob, summed in DFU's x-major index order */
static void
calc_average_max(LfTerrainSample *sample)
{
	gfloat sum;
	gfloat max;
	gint x;
	gint y;

	sum = 0.0f;
	max = -G_MAXFLOAT;
	for (x = 0; x < HDIM; x++) {
		for (y = 0; y < HDIM; y++) {
			gfloat h;

			h = sample->heights[y * HDIM + x];
			sum += h;
			if (h > max)
				max = h;
		}
	}
	sample->average_height = sum / (gfloat)N_HEIGHTS;
	sample->max_height = max;
}

static LfWodDockNeighbours dock_neighbours_of(LfTerrainSampler *self);
static gboolean bridge_plan(gpointer user_data, const LfWodBridge *bridge, LfWodBridgePlan *plan);
static gboolean dock_rect(gpointer user_data, gint map_x, gint map_y, LfTerrainRect *out);

/*
 * rivers_of:
 * The wod-bridges unit: World of Daggerfall's river network (the climate
 * map's rivers, smoothed and routed under the bridges), built on the
 * first call that has the climate map or the bridges, then kept until
 * either changes; NULL with neither.  The bridges were measured before
 * the first pixel was sampled (lf_wod_locations_measure_docks(), by the
 * overworld), so the network routes them by their measured spans.
 */
static LfWodRivers *
rivers_of(LfTerrainSampler *self)
{
	LfWodRivers *rivers;

	g_mutex_lock(&self->roads_lock);
	if (self->wod_rivers == NULL && (self->wod_biomes != NULL || self->wod != NULL)) {
		const guint8 *masks;

		masks = self->wod_biomes != NULL ? lf_wod_biomes_get_river_masks(self->wod_biomes) : NULL;
		if (masks != NULL || self->wod != NULL)
			self->wod_rivers = lf_wod_rivers_new(masks, self->wod);
	}
	rivers = self->wod_rivers != NULL ? lf_wod_rivers_ref(self->wod_rivers) : NULL;
	g_mutex_unlock(&self->roads_lock);
	return rivers;
}

/*
 * sample_pixel:
 * lf_terrain_sampler_sample(); with @base_only, the heights only as they
 * are before World of Daggerfall's docks are dug (the classic heights
 * handed back in @out_classic, NULL without landforms): what a dock's
 * plan is decided on (the wod-docks unit), so a neighbour that a basin
 * crosses into decides the same as the dock's own pixel.
 */
static LfTerrainSample *
sample_pixel(
	LfTerrainSampler  *self,
	gint               map_pixel_x,
	gint               map_pixel_y,
	gboolean           base_only,
	gfloat           **out_classic,
	GError           **error
){
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autofree guint8 *pond = NULL;
	g_autoptr(GError) find_error = NULL;
	g_autofree guint8 *tile_data = NULL;
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(LrgTerrainDetail) landforms = NULL;
	const guint8 *stream_masks;
	guint painted;
	g_autofree gfloat *classic = NULL;
	g_autoptr(LfSeabed) seabed = NULL;
	g_autoptr(LfWodLocations) wod = NULL;
	g_autoptr(LfWodTerrain) wod_terrain = NULL;
	g_autoptr(LfWodBiomes) wod_biomes = NULL;
	g_autoptr(LfWodRivers) wod_rivers = NULL;
	g_autofree gfloat *raw = NULL;
	gsize n_tile_data;
	guint region;
	guint location;
	gsize i;

	g_return_val_if_fail(LF_IS_TERRAIN_SAMPLER(self), NULL);

	if (map_pixel_x < 0 || map_pixel_x >= LF_MAP_PIXEL_WIDTH ||
	    map_pixel_y < 0 || map_pixel_y >= LF_MAP_PIXEL_HEIGHT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "map pixel %d,%d is outside the world map", map_pixel_x, map_pixel_y);
		return NULL;
	}

	/* TerrainHelper.GetMapPixelData */
	sample = sample_new();
	sample->map_pixel_x = map_pixel_x;
	sample->map_pixel_y = map_pixel_y;
	sample->terrain_scale = self->terrain_scale;
	sample->world_height = (gint)lf_woods_file_get_height_value(self->woods, map_pixel_x, map_pixel_y);
	sample->world_climate = lf_maps_file_get_climate_index(self->maps, map_pixel_x, map_pixel_y);
	sample->world_politic = lf_maps_file_get_politic_index(self->maps, map_pixel_x, map_pixel_y);

	/* World of Daggerfall - Terrain and - Biomes, read once per sample */
	g_mutex_lock(&self->roads_lock);
	wod_terrain = self->wod_terrain != NULL ? (LfWodTerrain *)g_object_ref(self->wod_terrain) : NULL;
	wod_biomes = self->wod_biomes != NULL ? (LfWodBiomes *)g_object_ref(self->wod_biomes) : NULL;
	g_mutex_unlock(&self->roads_lock);
	/* ground by the pixel's own climate and region.  The climate map
	 * does not rewrite CLIMATE.PAK.  An orange pixel swaps nature 501. */
	sample->maquis = FALSE;
	if (wod_biomes != NULL) {
		gint pixel_region;

		pixel_region = lf_maps_file_get_region_for_map_pixel(self->maps, map_pixel_x, map_pixel_y);
		sample->world_climate = lf_wod_biomes_get_climate(wod_biomes, map_pixel_x, map_pixel_y,
		                                                  sample->world_climate);
		sample->biome_archive = lf_wod_biomes_get_ground_archive_for_region(wod_biomes, map_pixel_x,
		                                                                    map_pixel_y,
		                                                                    sample->world_climate,
		                                                                    pixel_region, FALSE);
		sample->biome_archive_winter = lf_wod_biomes_get_ground_archive_for_region(wod_biomes,
		                                                                           map_pixel_x, map_pixel_y,
		                                                                           sample->world_climate,
		                                                                           pixel_region, TRUE);
		sample->maquis = lf_wod_biomes_get_biome(wod_biomes, map_pixel_x, map_pixel_y) ==
		                 LF_WOD_BIOME_SAVANNA;
		if (sample->biome_archive < 0 || sample->biome_archive_winter < 0) {
			sample->biome_archive = -1;
			sample->biome_archive_winter = -1;
		}
	}
	lf_maps_file_get_world_climate_settings(sample->world_climate, &sample->climate);

	if (lf_maps_file_find_location_at_map_pixel(self->maps, map_pixel_x, map_pixel_y,
	                                            &region, &location, &find_error)) {
		sample->location = lf_maps_file_get_location(self->maps, region, location, error);
		if (sample->location == NULL)
			return NULL;
		sample->region_index = region;
		sample->location_index = location;
	} else if (!g_error_matches(find_error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, (GError *)g_steal_pointer(&find_error));
		return NULL;
	}

	/* DefaultTerrainSampler, or World of Daggerfall - Terrain's heights
	 * (the deriv map's blue channel; the classic heights stay on the
	 * shore).  docs/world/wod-terrain.org */
	seabed = lf_terrain_sampler_get_seabed(self);
	roads = lf_terrain_sampler_get_roads(self);
	/* pack gaps: the sample remembers its roads, so World of Daggerfall's
	 * placements keep off the same ribbon when the scene is built */
	sample->roads = roads != NULL ? (LfRoadNetwork *)g_object_ref(roads) : NULL;
	/* the wod-bridges unit: the climate map's rivers and the bridges over
	 * them, one network for the whole map */
	wod_rivers = rivers_of(self);
	if (wod_terrain != NULL) {
		raw = lf_terrain_generate_raw_heights(self->woods, map_pixel_x, map_pixel_y, NULL);
		sample->heights = g_new(gfloat, N_HEIGHTS);
		lf_wod_terrain_shape(wod_terrain, self->maps, roads, wod_rivers,
		                     map_pixel_x, map_pixel_y,
		                     sample->terrain_scale, raw, sample->heights);
	} else {
		sample->heights = lf_terrain_generate_heights(self->woods, map_pixel_x, map_pixel_y, NULL);
		/* M15 (U15.1): with a seabed the sea's floor keeps its depth */
		if (seabed != NULL)
			raw = lf_terrain_generate_raw_heights(self->woods, map_pixel_x, map_pixel_y, NULL);
	}
	sample->tilemap = g_new0(guint8, N_TILES);

	/* M14 (U14.3): landforms.  The classic heights are kept for
	 * everything gameplay reads off them (the location's average
	 * height, the ground tiles); the detailed copy becomes the
	 * sample's heights, so the terrain mesh, the ground height the
	 * player walks on and the nature placement all use the same
	 * numbers.  A location flattens both the same way. */
	g_mutex_lock(&self->roads_lock);
	landforms = self->landforms != NULL ? (LrgTerrainDetail *)g_object_ref(self->landforms) : NULL;
	/* gaps G8: the masks are installed once and kept, so the pointer
	 * read under the lock stays valid */
	stream_masks = self->streams ? self->stream_masks : NULL;
	wod = self->wod != NULL ? (LfWodLocations *)g_object_ref(self->wod) : NULL;
	g_mutex_unlock(&self->roads_lock);
	if (landforms != NULL) {
		classic = (gfloat *)g_memdup2(sample->heights, N_HEIGHTS * sizeof(gfloat));
		apply_landforms(landforms, sample->heights, map_pixel_x, map_pixel_y, sample->terrain_scale);
		sample->river_water = river_levels(landforms, sample->heights, classic, map_pixel_x,
		                                   map_pixel_y, sample->terrain_scale);
	}

	/* location: average, ground tiles, flatten */
	if (sample->location != NULL) {
		gfloat *detailed;

		/* the average of the classic heights: the town sits where it
		 * always did */
		detailed = sample->heights;
		if (classic != NULL)
			sample->heights = classic;
		calc_average_max(sample);
		sample->heights = detailed;
		if (set_location_tiles(self, sample)) {
			lf_terrain_blend_location(sample->heights, N_HEIGHTS, &sample->rect,
			                          sample->average_height);
			if (classic != NULL)
				lf_terrain_blend_location(classic, N_HEIGHTS, &sample->rect,
				                          sample->average_height);
		}
	}

	/* World of Daggerfall's ground locations sit on flattened ground
	 * beside the town's (docs/world/wod-locations.org) */
	if (wod != NULL)
		(void)lf_wod_locations_flatten_ground(wod, map_pixel_x, map_pixel_y, sample->heights, classic,
		                                      sample->river_water,
		                                      sample->has_rect ? &sample->rect : NULL, roads);
	if (base_only) {
		if (out_classic != NULL)
			*out_classic = (gfloat *)g_steal_pointer(&classic);
		return (LfTerrainSample *)g_steal_pointer(&sample);
	}
	/* the wod-bridges unit: the ground under every bridge reaching this
	 * pixel levelled to its deck's foot (each bridge's level decided on
	 * its own pixel's heights as they are here, so this pixel's own are
	 * decided first, before any is levelled) */
	if (wod_rivers != NULL && lf_wod_rivers_get_bridge_count(wod_rivers) > 0) {
		const LfWodBridge *near[64];
		guint n_near;
		guint k;

		n_near = lf_wod_rivers_collect_bridges(wod_rivers, map_pixel_x, map_pixel_y, near, G_N_ELEMENTS(near));
		for (k = 0; k < n_near; k++) {
			LfWodBridgePlan *plan;

			if (near[k]->map_x != map_pixel_x || near[k]->map_y != map_pixel_y)
				continue;
			plan = g_new(LfWodBridgePlan, 1);
			plan->kept = lf_wod_rivers_bridge_kept(near[k], dock_rect, self);
			plan->level = lf_wod_rivers_bridge_level(near[k], plan->kept, sample->heights);
			g_mutex_lock(&self->docks_lock);
			g_hash_table_replace(self->bridge_levels, GUINT_TO_POINTER(near[k]->placement + 1), plan);
			g_mutex_unlock(&self->docks_lock);
		}
		if (n_near > 0)
			(void)lf_wod_rivers_shape_bridges(wod_rivers, map_pixel_x, map_pixel_y, sample->heights, classic,
			                                  sample->has_rect ? &sample->rect : NULL, bridge_plan, self,
			                                  sample, wod);
	}
	/* the wod-docks unit: the docks' basins, this pixel's and those of
	 * the docks around whose basins cross its edges; a pond's water
	 * lies in the river water (made here when the pixel has none) */
	if (wod != NULL) {
		LfWodDockNeighbours neighbours;

		neighbours = dock_neighbours_of(self);
		(void)lf_wod_locations_shape_docks(wod, map_pixel_x, map_pixel_y, sample->heights, classic,
		                                   &sample->river_water, &pond,
		                                   sample->has_rect ? &sample->rect : NULL, sample, &neighbours);
	}

	/* gaps G8: a town's flattened ground holds no river water */
	if (sample->river_water != NULL && sample->location != NULL && sample->has_rect) {
		gint r;
		gint c;

		for (r = 0; r < HDIM; r++)
			for (c = 0; c < HDIM; c++)
				if ((gfloat)c >= sample->rect.x_min && (gfloat)c <= sample->rect.x_max &&
				    (gfloat)r >= sample->rect.y_min && (gfloat)r <= sample->rect.y_max)
					sample->river_water[(gsize)r * HDIM + c] = NAN;
	}

	/* DefaultTerrainTexturing, then the 0xff placeholders back to 0
	 * (from the classic heights: landforms move no tile) */
	tile_data = lf_terrain_tiles_generate_tile_data(classic != NULL ? classic : sample->heights,
	                                                N_HEIGHTS, map_pixel_x, map_pixel_y, &n_tile_data);
	/* M10 (U10.2): roads and tracks at Basic Roads' seam, after the
	 * ground is classified and before the marching squares blend it,
	 * then the heights under the road are smoothed */
	painted = 0;
	if (roads != NULL && tile_data != NULL)
		painted = lf_road_network_paint(roads, map_pixel_x, map_pixel_y, tile_data, sample->tilemap,
		                                sample->location != NULL, sample->rect.x_min,
		                                sample->rect.x_max, sample->rect.y_min, sample->rect.y_max);
	if (painted > 0)
		lf_road_network_smooth(sample->heights, sample->tilemap, sample->location != NULL,
		                       sample->rect.x_min, sample->rect.x_max, sample->rect.y_min,
		                       sample->rect.y_max);
	/* gaps G8: with landforms on, a road on a hillside sits on a cut bench */
	if (painted > 0 && landforms != NULL)
		(void)lf_terrain_cut_roads(sample->heights, sample->tilemap, sample->location != NULL,
		                           sample->rect.x_min, sample->rect.x_max, sample->rect.y_min,
		                           sample->rect.y_max);
	/* gaps G8: the generated streams, water corners along their courses
	 * in a lowered bed, before the marching squares draw their shores */
	if (stream_masks != NULL && tile_data != NULL)
		(void)lf_terrain_streams_paint(stream_masks, map_pixel_x, map_pixel_y, tile_data,
		                               sample->heights,
		                               LF_TERRAIN_STREAM_DIP / (LF_TERRAIN_MAX_HEIGHT * sample->terrain_scale),
		                               sample->location != NULL && sample->has_rect,
		                               sample->rect.x_min, sample->rect.x_max,
		                               sample->rect.y_min, sample->rect.y_max);
	/* World of Daggerfall - Biomes' rivers, painted as the streams are
	 * along the network's smoothed courses (the wod-bridges unit) */
	if (wod_rivers != NULL && tile_data != NULL)
		(void)lf_wod_rivers_paint(wod_rivers, map_pixel_x, map_pixel_y, tile_data, sample->heights,
		                          LF_WOD_RIVER_DIP / (LF_TERRAIN_MAX_HEIGHT * sample->terrain_scale),
		                          sample->location != NULL && sample->has_rect,
		                          sample->rect.x_min, sample->rect.x_max,
		                          sample->rect.y_min, sample->rect.y_max);
	/* the wod-docks unit: a dock's pond is water tiles (what the player
	 * swims in outside, lf_player_motor_set_on_water_tile()) */
	if (pond != NULL && tile_data != NULL) {
		for (i = 0; i < (gsize)N_HEIGHTS && i < n_tile_data; i++)
			if (pond[i] != 0)
				tile_data[i] = LF_TERRAIN_TILE_WATER;
	}
	lf_terrain_tiles_assign(tile_data, n_tile_data, sample->tilemap, N_TILES, TRUE);
	for (i = 0; i < N_TILES; i++) {
		if (sample->tilemap[i] == 0xff)
			sample->tilemap[i] = 0;
	}
	/* M15 (U15.1): the clamped sea lowered to the seabed (the town's
	 * flattened rectangle kept), after the tiles are classified */
	if (seabed != NULL && raw != NULL) {
		gfloat keep[4];

		keep[0] = sample->rect.x_min;
		keep[1] = sample->rect.x_max;
		keep[2] = sample->rect.y_min;
		keep[3] = sample->rect.y_max;
		lf_seabed_lower_terrain(seabed, raw, sample->heights, sample->tilemap,
		                        sample->has_rect ? keep : NULL);
	}

	return (LfTerrainSample *)g_steal_pointer(&sample);
}

LfTerrainSample *
lf_terrain_sampler_sample(
	LfTerrainSampler  *self,
	gint               map_pixel_x,
	gint               map_pixel_y,
	GError           **error
){
	return sample_pixel(self, map_pixel_x, map_pixel_y, FALSE, NULL, error);
}

/* --- the wod-docks unit: the docks of the pixels around --- */

/* the classic location rectangle of map pixel (@map_x, @map_y) (the
 * town's tiles as set_location_tiles() finds them), cached */
static gboolean
dock_rect(
	gpointer       user_data,
	gint           map_x,
	gint           map_y,
	LfTerrainRect *out
){
	LfTerrainSampler *self;
	g_autoptr(LfTerrainSample) probe = NULL;
	LfTerrainRect *cached;
	gpointer key;
	guint region;
	guint location;
	gboolean found;

	self = LF_TERRAIN_SAMPLER(user_data);
	if (map_x < 0 || map_x >= LF_MAP_PIXEL_WIDTH || map_y < 0 || map_y >= LF_MAP_PIXEL_HEIGHT)
		return FALSE;
	key = GUINT_TO_POINTER((guint)map_y * LF_MAP_PIXEL_WIDTH + (guint)map_x + 1);
	g_mutex_lock(&self->docks_lock);
	found = g_hash_table_lookup_extended(self->dock_rects, key, NULL, (gpointer *)&cached);
	if (found && cached != NULL)
		*out = *cached;
	g_mutex_unlock(&self->docks_lock);
	if (found)
		return cached != NULL;

	/* the town's blocks, as the pixel's own sample finds them */
	cached = NULL;
	probe = sample_new();
	probe->tilemap = g_new0(guint8, N_TILES);
	if (lf_maps_file_find_location_at_map_pixel(self->maps, map_x, map_y, &region, &location, NULL)) {
		probe->location = lf_maps_file_get_location(self->maps, region, location, NULL);
		if (probe->location != NULL && set_location_tiles(self, probe))
			cached = (LfTerrainRect *)g_memdup2(&probe->rect, sizeof(probe->rect));
	}
	g_mutex_lock(&self->docks_lock);
	g_hash_table_replace(self->dock_rects, key, cached);
	g_mutex_unlock(&self->docks_lock);
	if (cached != NULL)
		*out = *cached;
	return cached != NULL;
}

/* the plan of dock @placement, decided on its own pixel's heights before
 * its docks are dug (sampled for it once, then cached with every other
 * dock of that pixel) */
static gboolean
dock_plan(
	gpointer       user_data,
	guint          placement,
	LfWodDockPlan *out
){
	LfTerrainSampler *self;
	g_autoptr(LfWodLocations) wod = NULL;
	g_autoptr(LfTerrainSample) base = NULL;
	g_autoptr(GArray) plans = NULL;
	g_autofree gfloat *classic = NULL;
	const LfWodPlacement *all;
	const LfWodDockPlan *cached;
	gboolean found;
	guint n_all;
	guint i;

	self = LF_TERRAIN_SAMPLER(user_data);
	g_mutex_lock(&self->docks_lock);
	cached = (const LfWodDockPlan *)g_hash_table_lookup(self->dock_plans, GUINT_TO_POINTER(placement + 1));
	if (cached != NULL)
		*out = *cached;
	g_mutex_unlock(&self->docks_lock);
	if (cached != NULL)
		return TRUE;

	g_mutex_lock(&self->roads_lock);
	wod = self->wod != NULL ? (LfWodLocations *)g_object_ref(self->wod) : NULL;
	g_mutex_unlock(&self->roads_lock);
	if (wod == NULL)
		return FALSE;
	all = lf_wod_locations_get_all_placements(wod, &n_all);
	if (all == NULL || placement >= n_all)
		return FALSE;
	base = sample_pixel(self, all[placement].map_x, all[placement].map_y, TRUE, &classic, NULL);
	if (base == NULL)
		return FALSE;
	plans = g_array_new(FALSE, FALSE, sizeof(LfWodDockPlan));
	(void)lf_wod_locations_plan_docks(wod, all[placement].map_x, all[placement].map_y, base->heights, classic,
	                                  base->river_water, base->has_rect ? &base->rect : NULL, plans);
	found = FALSE;
	g_mutex_lock(&self->docks_lock);
	for (i = 0; i < plans->len; i++) {
		const LfWodDockPlan *plan;

		plan = &g_array_index(plans, LfWodDockPlan, i);
		g_hash_table_replace(self->dock_plans, GUINT_TO_POINTER(plan->placement + 1),
		                     g_memdup2(plan, sizeof(*plan)));
		if (plan->placement == placement) {
			*out = *plan;
			found = TRUE;
		}
	}
	g_mutex_unlock(&self->docks_lock);
	return found;
}

/* the plan of @bridge: the parts kept clear of the towns, the level
 * decided on its own pixel's heights before any bridge is levelled
 * (sampled for it once, then cached) */
static gboolean
bridge_plan(
	gpointer           user_data,
	const LfWodBridge *bridge,
	LfWodBridgePlan   *plan
){
	LfTerrainSampler *self;
	g_autoptr(LfTerrainSample) base = NULL;
	const LfWodBridgePlan *cached;
	LfWodBridgePlan *stored;

	self = LF_TERRAIN_SAMPLER(user_data);
	g_mutex_lock(&self->docks_lock);
	cached = (const LfWodBridgePlan *)g_hash_table_lookup(self->bridge_levels,
	                                                      GUINT_TO_POINTER(bridge->placement + 1));
	if (cached != NULL)
		*plan = *cached;
	g_mutex_unlock(&self->docks_lock);
	if (cached != NULL)
		return TRUE;

	base = sample_pixel(self, bridge->map_x, bridge->map_y, TRUE, NULL, NULL);
	if (base == NULL)
		return FALSE;
	plan->kept = lf_wod_rivers_bridge_kept(bridge, dock_rect, self);
	plan->level = lf_wod_rivers_bridge_level(bridge, plan->kept, base->heights);
	stored = (LfWodBridgePlan *)g_memdup2(plan, sizeof(*plan));
	g_mutex_lock(&self->docks_lock);
	g_hash_table_replace(self->bridge_levels, GUINT_TO_POINTER(bridge->placement + 1), stored);
	g_mutex_unlock(&self->docks_lock);
	return TRUE;
}

static LfWodDockNeighbours
dock_neighbours_of(LfTerrainSampler *self)
{
	LfWodDockNeighbours nb;

	nb.plan = dock_plan;
	nb.rect = dock_rect;
	nb.user_data = self;
	return nb;
}
