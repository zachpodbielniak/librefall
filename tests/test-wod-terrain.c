/*
 * test-wod-terrain.c - World of Daggerfall - Terrain and - Biomes (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Synthetic data only: a generator ini and raster maps written here in
 * the packs' formats (none of the packs' own values), bundles from
 * fixtures/lf-test-dfmod carrying them, and the synthetic overworld of
 * fixtures/lf-test-world.  Covers the ini and the maps (and their
 * malformed forms: a GError and the classic terrain, never a crash),
 * the relief's determinism and seams, the published height (deriv
 * blue, the shore, the road smoother, the port map), the climate map's
 * biomes, ground sets, rivers and climate
 * override, the tile replacements through the VFS, and World of
 * Daggerfall's enemy and treasure markers spawned as their pixel
 * streams in and removed as it streams out.  See
 * docs/world/wod-terrain.org.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-world.h"
#include "world/lf-wod-terrain-private.h"
#include "world/lf-wod-biomes-private.h"

#include <math.h>
#include <string.h>

#define HDIM (LF_TERRAIN_HEIGHTMAP_DIM)

/* a generator ini in the pack's layout, our own numbers */
static const gchar INI[] =
	"\xef\xbb\xbf; mountains\r\n"
	"[swissFolded]\r\n"
	"octaves=6\r\n"
	"frequency=0.004\r\n"
	"amplitude=1\r\n"
	"lacunarity=2\r\n"
	"persistence=0.5\r\n"
	"offset=0.3,0\r\n"
	"ridgeOffset=1\r\n"
	"warp=12\r\n"
	"maxHeight=900\r\n"
	"\r\n"
	"[jordanFolded]\n"
	"octaves=5\n"
	"frequency=0.006\n"
	"amplitude=1\n"
	"persistence=0.5\n"
	"persistence1=0.9\n"
	"offset=100,100\n"
	"warp0=20\n"
	"warp=-10\n"
	"damp0=1\n"
	"damp=0.5\n"
	"damp_scale=1\n"
	"maxHeight=500\n"
	"[perlinBump]\n"
	"octaves=2\n"
	"frequency=0.1\n"
	"lacunarity=3\n"
	"maxHeight=2\n"
	"[iqMountain]\n"
	"octaves=6\n"
	"frequency=0.003\n"
	"warp=1\n"
	"maxHeight=700\n"
	"[swissDune]\n"
	"octaves=2\n"
	"frequency=0.02\n"
	"ridgeOffset=0.7\n"
	"maxHeight=30\n"
	"[colorVar]\n"
	"frequency=0.05\n"
	"[someFutureSection]\n"
	"unknownKey=7\n";

/* ------------------------------------------------------------------ */
/* maps                                                               */
/* ------------------------------------------------------------------ */

#define MAP_W (200)
#define MAP_H (100)

/* an RGBA map of one colour, top row first */
static GBytes *
solid_map(
	guint  width,
	guint  height,
	guint8 r,
	guint8 g,
	guint8 b
){
	guint8 *data;
	gsize i;

	data = g_new(guint8, (gsize)width * height * 4);
	for (i = 0; i < (gsize)width * height; i++) {
		data[i * 4] = r;
		data[i * 4 + 1] = g;
		data[i * 4 + 2] = b;
		data[i * 4 + 3] = 255;
	}
	return g_bytes_new_take(data, (gsize)width * height * 4);
}

/* @base with the texels of map pixels @x0 .. @x1, @y0 .. @y1 set to one
 * colour (a MAP_W x MAP_H map: 0.2 texels per map pixel) */
static GBytes *
spot_map(
	guint8 base,
	gint   x0,
	gint   y0,
	gint   x1,
	gint   y1,
	guint8 r,
	guint8 g
){
	g_autoptr(GBytes) solid = NULL;
	guint8 *data;
	gint tx;
	gint ty;

	solid = solid_map(MAP_W, MAP_H, base, base, base);
	data = (guint8 *)g_memdup2(g_bytes_get_data(solid, NULL), g_bytes_get_size(solid));
	for (ty = y0 * MAP_H / LF_MAP_PIXEL_HEIGHT; ty <= y1 * MAP_H / LF_MAP_PIXEL_HEIGHT; ty++) {
		for (tx = x0 * MAP_W / LF_MAP_PIXEL_WIDTH; tx <= x1 * MAP_W / LF_MAP_PIXEL_WIDTH; tx++) {
			data[((gsize)ty * MAP_W + tx) * 4] = r;
			data[((gsize)ty * MAP_W + tx) * 4 + 1] = g;
		}
	}
	return g_bytes_new_take(data, g_bytes_get_size(solid));
}

/* a complete relief: the ini, the slope map at @slope everywhere */
static LfWodTerrain *
make_terrain(guint8 slope)
{
	g_autoptr(LfWodTerrain) terrain = NULL;
	g_autoptr(GBytes) deriv = NULL;
	g_autoptr(GBytes) noise = NULL;
	g_autoptr(GError) error = NULL;

	terrain = lf_wod_terrain_new();
	g_assert_true(lf_wod_terrain_load_generators(terrain, INI, -1, &error));
	g_assert_no_error(error);
	g_assert_false(lf_wod_terrain_is_complete(terrain));
	deriv = solid_map(MAP_W, MAP_H, slope, slope, slope);
	g_assert_true(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_DERIV, MAP_W, MAP_H, deriv,
	                                     &error));
	g_assert_no_error(error);
	noise = solid_map(16, 16, 128, 128, 128);
	g_assert_true(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 16, 16, noise, &error));
	g_assert_true(lf_wod_terrain_is_complete(terrain));
	return (LfWodTerrain *)g_steal_pointer(&terrain);
}

/* ------------------------------------------------------------------ */
/* the ini and the maps                                               */
/* ------------------------------------------------------------------ */

static void
test_generators(void)
{
	g_autoptr(LfWodTerrain) terrain = NULL;
	g_autoptr(GError) error = NULL;
	LfWodGenerator g;

	terrain = lf_wod_terrain_new();
	g_assert_true(lf_wod_terrain_load_generators(terrain, INI, -1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_wod_terrain_get_generator_count(terrain), ==, 7);

	g_assert_true(lf_wod_terrain_get_generator(terrain, "swissFolded", &g));
	g_assert_cmpint(g.octaves, ==, 6);
	g_assert_cmpfloat_with_epsilon(g.frequency, 0.004, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.offset[0], 0.3, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.offset[1], 0.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.ridge_offset, 1.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.max_height, 900.0, 1e-9);

	g_assert_true(lf_wod_terrain_get_generator(terrain, "jordanFolded", &g));
	g_assert_cmpfloat_with_epsilon(g.persistence1, 0.9, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.warp0, 20.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.warp, -10.0, 1e-12);
	g_assert_cmpfloat_with_epsilon(g.damp, 0.5, 1e-12);
	/* defaults of an absent key */
	g_assert_cmpfloat_with_epsilon(g.lacunarity, 2.0, 1e-12);
	g_assert_true(lf_wod_terrain_get_generator(terrain, "colorVar", &g));
	g_assert_cmpint(g.octaves, ==, 1);
	g_assert_cmpfloat_with_epsilon(g.persistence, 0.5, 1e-12);
	g_assert_false(lf_wod_terrain_get_generator(terrain, "swissFaults", NULL));
}

static void
test_generators_malformed(void)
{
	static const gchar *const BAD[] = {
		"",
		"; only a comment\n",
		"octaves=3\n",                                  /* outside a section */
		"[a]\noctaves\n",                               /* neither */
		"[a]\noctaves=three\n",
		"[a]\noctaves=0\n",
		"[a]\noctaves=99\n",
		"[a]\noctaves=2.5\n",
		"[a]\nfrequency=-1\n",
		"[a]\nmaxHeight=-5\n",
		"[a]\nlacunarity=0\n",
		"[a]\noffset=1\n",
		"[a]\noffset=1,b\n",
		"[a]\nwarp=nan\n",
		"[a\noctaves=2\n",
		"[]\n",
		"[a]\n[a]\n",
		"[a]\nfrequency=1e999\n",
	};
	g_autoptr(LfWodTerrain) terrain = NULL;
	guint i;

	terrain = make_terrain(100);
	for (i = 0; i < G_N_ELEMENTS(BAD); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_wod_terrain_load_generators(terrain, BAD[i], -1, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		/* the generators read before stay */
		g_assert_cmpuint(lf_wod_terrain_get_generator_count(terrain), ==, 7);
		g_assert_true(lf_wod_terrain_is_complete(terrain));
	}
	/* not UTF-8 */
	{
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_wod_terrain_load_generators(terrain, "[a]\n\xff\xfe=1\n", -1, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_maps(void)
{
	g_autoptr(LfWodTerrain) terrain = NULL;
	g_autoptr(GBytes) road = NULL;
	g_autoptr(GBytes) small = NULL;
	g_autoptr(GBytes) noise = NULL;
	g_autoptr(GError) error = NULL;
	gfloat v;

	terrain = lf_wod_terrain_new();
	/* maps that are not set: no hold-back, no port */
	g_assert_false(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_ROAD));
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 10, 10), ==, 1.0f);
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_PORT, 10, 10), ==, 0.0f);

	/* a dark area over map pixels 300 .. 400 x 100 .. 200 */
	road = spot_map(255, 300, 100, 400, 200, 0, 0);
	g_assert_true(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, MAP_W, MAP_H, road, &error));
	g_assert_no_error(error);
	g_assert_true(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_ROAD));
	v = lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 350.0, 150.0);
	g_assert_cmpfloat(v, <, 0.01f);
	v = lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 700.0, 400.0);
	g_assert_cmpfloat(v, >, 0.99f);
	/* smoothed: the edge of the area is between */
	v = lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 297.0, 150.0);
	g_assert_cmpfloat(v, >, 0.05f);
	g_assert_cmpfloat(v, <, 0.95f);

	/* the tiling noise wraps */
	{
		guint8 *data;
		guint i;

		data = g_new0(guint8, 4 * 4 * 4);
		for (i = 0; i < 16; i++)
			data[i * 4] = (guint8)(i * 16);
		noise = g_bytes_new_take(data, 4 * 4 * 4);
	}
	g_assert_true(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 4, 4, noise, &error));
	g_assert_cmpfloat_with_epsilon(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 1, 2),
	                               lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 5, -2),
	                               1e-6);
	g_assert_cmpfloat_with_epsilon(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 1, 2),
	                               (gfloat)(9 * 16) / 255.0f, 1e-3);

	/* malformed: wrong aspect, too small, short pixels; the map stays */
	small = solid_map(40, 20, 0, 0, 0);
	g_assert_false(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 40, 20, small, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, MAP_W, MAP_W, road, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, MAP_W * 2, MAP_H * 2, road,
	                                      &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_NOISE, 0, 4, noise, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 350.0, 150.0), <, 0.01f);
	/* no generators, no slope map: never complete */
	g_assert_false(lf_wod_terrain_is_complete(terrain));
}

/* ------------------------------------------------------------------ */
/* the relief in the sampler                                          */
/* ------------------------------------------------------------------ */

typedef struct {
	gchar        *root;
	gchar        *arena2;
	LfConfig     *config;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfWoodsFile  *woods;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *woods = NULL;
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	f->root = g_dir_make_tmp("lf-wod-terrain-XXXXXX", NULL);
	f->arena2 = lf_tl_make_overworld(f->root);
	f->config = lf_config_new();
	g_object_set(f->config, "world-view-distance", 1, NULL);
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	woods = g_build_filename(f->arena2, "WOODS.WLD", NULL);
	maps = g_build_filename(f->arena2, "MAPS.BSA", NULL);
	blocks = g_build_filename(f->arena2, "BLOCKS.BSA", NULL);
	f->woods = lf_woods_file_new_from_file(woods, &error);
	g_assert_no_error(error);
	f->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_maps_file_get_climate_pak(f->maps));
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->woods);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	g_clear_object(&f->config);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

/* the climate of a map pixel, written into CLIMATE.PAK in memory */
static void
set_climate(
	Fixture *f,
	gint     x,
	gint     y,
	guint8   climate
){
	g_assert_true(lf_pak_file_set_value(lf_maps_file_get_climate_pak(f->maps), x + 1, y, climate));
}

static LfTerrainSample *
sample_at(
	LfTerrainSampler *sampler,
	gint              x,
	gint              y
){
	g_autoptr(GError) error = NULL;
	LfTerrainSample *sample;

	sample = lf_terrain_sampler_sample(sampler, x, y, &error);
	g_assert_no_error(error);
	g_assert_nonnull(sample);
	return sample;
}

/* the largest |relief| of a sample against the classic one */
static gfloat
max_relief(
	LfTerrainSample *wod,
	LfTerrainSample *classic
){
	gfloat most;
	gint x;
	gint y;

	most = 0.0f;
	for (y = 0; y < HDIM; y++)
		for (x = 0; x < HDIM; x++)
			most = MAX(most, fabsf(lf_terrain_sample_get_height(wod, x, y) -
			                       lf_terrain_sample_get_height(classic, x, y)));
	return most;
}

typedef struct {
	LfTerrainSampler *sampler;
	gint              x;
	gint              y;
	LfTerrainSample  *out;
} Job;

static gpointer
sample_thread(gpointer data)
{
	Job *job;

	job = (Job *)data;
	job->out = lf_terrain_sampler_sample(job->sampler, job->x, job->y, NULL);
	return NULL;
}

static void
test_relief(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfWodTerrain) terrain = NULL;
	g_autoptr(LfTerrainSampler) classic = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSampler) other = NULL;
	g_autoptr(LfTerrainSample) c = NULL;
	g_autoptr(LfTerrainSample) a = NULL;
	g_autoptr(LfTerrainSample) b = NULL;
	g_autoptr(LfTerrainSample) east = NULL;
	g_autoptr(LfTerrainSample) north = NULL;
	g_autoptr(LfWodTerrain) incomplete = NULL;
	const gfloat *ha;
	const gfloat *hb;
	gsize n;
	GThread *threads[4];
	Job jobs[4];
	gint i;

	(void)data;
	terrain = make_terrain(110);
	classic = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	sampler = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	lf_terrain_sampler_set_wod_terrain(sampler, terrain);
	{
		g_autoptr(LfWodTerrain) back = lf_terrain_sampler_get_wod_terrain(sampler);

		g_assert_true(back == terrain);
	}

	/* relief on the woodland hills, deterministic */
	c = sample_at(classic, 50, 50);
	a = sample_at(sampler, 50, 50);
	b = sample_at(sampler, 50, 50);
	g_assert_cmpfloat(max_relief(a, c), >, 1.0f / LF_TERRAIN_MAX_HEIGHT);
	ha = lf_terrain_sample_get_heights(a, &n);
	hb = lf_terrain_sample_get_heights(b, &n);
	g_assert_cmpint(memcmp(ha, hb, n * sizeof(gfloat)), ==, 0);
	/* the same on any thread, with another sampler */
	other = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	lf_terrain_sampler_set_wod_terrain(other, terrain);
	for (i = 0; i < 4; i++) {
		jobs[i].sampler = (i % 2) == 0 ? sampler : other;
		jobs[i].x = 50;
		jobs[i].y = 50;
		jobs[i].out = NULL;
		threads[i] = g_thread_new("sample", sample_thread, &jobs[i]);
	}
	for (i = 0; i < 4; i++) {
		g_thread_join(threads[i]);
		g_assert_nonnull(jobs[i].out);
		g_assert_cmpint(memcmp(lf_terrain_sample_get_heights(jobs[i].out, NULL), ha,
		                       n * sizeof(gfloat)), ==, 0);
		lf_terrain_sample_unref(jobs[i].out);
	}

	/* seams: the shared edges of the neighbours east and north agree */
	east = sample_at(sampler, 51, 50);
	north = sample_at(sampler, 50, 49);
	for (i = 0; i < HDIM; i++) {
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(a, HDIM - 1, i),
		                               lf_terrain_sample_get_height(east, 0, i), 1e-6);
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(a, i, HDIM - 1),
		                               lf_terrain_sample_get_height(north, i, 0), 1e-6);
	}

	/* a higher deriv-map blue is a higher base */
	{
		g_autoptr(LfWodTerrain) raised = NULL;
		g_autoptr(LfTerrainSampler) raised_sampler = NULL;
		g_autoptr(LfTerrainSample) high = NULL;
		gdouble sum_lo;
		gdouble sum_hi;
		gint sx;
		gint sy;

		raised = make_terrain(200);
		raised_sampler = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
		lf_terrain_sampler_set_wod_terrain(raised_sampler, raised);
		high = sample_at(raised_sampler, 50, 50);
		sum_lo = 0.0;
		sum_hi = 0.0;
		for (sy = 0; sy < HDIM; sy++) {
			for (sx = 0; sx < HDIM; sx++) {
				sum_lo += (gdouble)lf_terrain_sample_get_height(a, sx, sy);
				sum_hi += (gdouble)lf_terrain_sample_get_height(high, sx, sy);
			}
		}
		g_assert_cmpfloat((gfloat)(sum_hi / (gdouble)(HDIM * HDIM)), >,
		                  (gfloat)(sum_lo / (gdouble)(HDIM * HDIM)));
	}

	/* an incomplete set (no slope map) leaves the classic heights */
	incomplete = lf_wod_terrain_new();
	g_assert_true(lf_wod_terrain_load_generators(incomplete, INI, -1, NULL));
	lf_terrain_sampler_set_wod_terrain(other, incomplete);
	{
		g_autoptr(LfTerrainSample) plain = sample_at(other, 50, 50);
		g_autoptr(LfWodTerrain) none = lf_terrain_sampler_get_wod_terrain(other);

		g_assert_null(none);
		g_assert_cmpint(memcmp(lf_terrain_sample_get_heights(plain, NULL),
		                       lf_terrain_sample_get_heights(c, NULL), n * sizeof(gfloat)), ==, 0);
	}
	/* and so does none */
	lf_terrain_sampler_set_wod_terrain(sampler, NULL);
	{
		g_autoptr(LfTerrainSample) plain = sample_at(sampler, 50, 50);

		g_assert_cmpint(memcmp(lf_terrain_sample_get_heights(plain, NULL),
		                       lf_terrain_sample_get_heights(c, NULL), n * sizeof(gfloat)), ==, 0);
	}
}

/* the standard deviation of the heights within @band rows of row @row */
static gfloat
band_std(
	LfTerrainSample *sample,
	gint             row,
	gint             band
){
	gdouble sum;
	gdouble sum2;
	guint count;
	gint x;
	gint y;
	gdouble mean;

	sum = 0.0;
	sum2 = 0.0;
	count = 0;
	for (y = MAX(row - band, 0); y <= MIN(row + band, HDIM - 1); y++) {
		for (x = 8; x < HDIM - 8; x++) {
			gdouble h;

			h = (gdouble)lf_terrain_sample_get_height(sample, x, y);
			sum += h;
			sum2 += h * h;
			count++;
		}
	}
	mean = sum / (gdouble)count;
	return (gfloat)sqrt(sum2 / (gdouble)count - mean * mean);
}

static gfloat
sample_mean_metres(LfTerrainSample *sample)
{
	gdouble sum;
	gint x;
	gint y;
	gfloat scale;

	sum = 0.0;
	scale = lf_terrain_sample_get_terrain_scale(sample);
	for (y = 0; y < HDIM; y++)
		for (x = 0; x < HDIM; x++)
			sum += (gdouble)lf_terrain_sample_get_height(sample, x, y);
	return (gfloat)(sum / (gdouble)(HDIM * HDIM) * (gdouble)LF_TERRAIN_MAX_HEIGHT * (gdouble)scale);
}

static void
test_roads_and_ports(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfWodTerrain) terrain = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(LfTerrainSample) w = NULL;
	g_autoptr(GBytes) port = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *heights = NULL;
	LfRoadNode nodes[2];
	gfloat on_road;
	gfloat off_road;
	gfloat port_m;
	gfloat away_m;

	(void)data;
	terrain = make_terrain(110);
	sampler = lf_terrain_sampler_new(f->woods, f->maps, NULL);
	lf_terrain_sampler_set_wod_terrain(sampler, terrain);

	/* a road along map row 60 between two cities */
	heights = g_new(guint8, (gsize)LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	memset(heights, 20, (gsize)LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	nodes[0].x = 40;
	nodes[0].y = 60;
	nodes[0].type = LF_LOCATION_TYPE_TOWN_CITY;
	nodes[1].x = 60;
	nodes[1].y = 60;
	nodes[1].type = LF_LOCATION_TYPE_TOWN_CITY;
	roads = lf_road_network_build(nodes, 2, heights, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_road_network_get_kind(roads, 50, 60), ==, LF_ROAD_KIND_ROAD);
	lf_terrain_sampler_set_roads(sampler, roads);

	/* the road runs across the pixel's middle (row 64): the added noise
	 * is smoothed there, so that band varies less than open ground */
	w = sample_at(sampler, 50, 60);
	on_road = band_std(w, 64, 2);
	off_road = band_std(w, 20, 2);
	g_assert_cmpfloat(off_road, >, 0.0f);
	g_assert_cmpfloat(on_road, <, off_road);
	g_clear_pointer(&w, lf_terrain_sample_unref);

	/* red on the port map pulls the pixel toward 105 m */
	port = spot_map(0, 20, 20, 40, 40, 215, 0);
	g_assert_true(lf_wod_terrain_set_map(terrain, LF_WOD_TERRAIN_MAP_PORT, MAP_W, MAP_H, port, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_PORT, 30.5, 30.5), >, 0.3f);
	w = sample_at(sampler, 30, 30);
	{
		g_autoptr(LfTerrainSample) away = sample_at(sampler, 70, 70);

		port_m = sample_mean_metres(w);
		away_m = sample_mean_metres(away);
		g_assert_cmpfloat(fabsf(port_m - 105.0f), <, fabsf(away_m - 105.0f));
	}
}

static gfloat
array_mean_metres(const gfloat *heights)
{
	gdouble sum;
	gint i;

	sum = 0.0;
	for (i = 0; i < HDIM * HDIM; i++)
		sum += (gdouble)heights[i];
	return (gfloat)(sum / (gdouble)(HDIM * HDIM) * (gdouble)LF_TERRAIN_MAX_HEIGHT *
	                (gdouble)LF_TERRAIN_DEFAULT_SCALE);
}

static gfloat
array_range_metres(const gfloat *heights)
{
	gfloat lo;
	gfloat hi;
	gint i;

	lo = heights[0];
	hi = heights[0];
	for (i = 1; i < HDIM * HDIM; i++) {
		lo = MIN(lo, heights[i]);
		hi = MAX(hi, heights[i]);
	}
	return (hi - lo) * LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE;
}

/* the spread inside one window of the height grid, in metres */
static gfloat
window_std_metres(
	const gfloat *heights,
	gint          x0,
	gint          y0,
	gint          x1,
	gint          y1
){
	gdouble sum;
	gdouble sum2;
	gdouble mean;
	gint x;
	gint y;
	gint n;

	sum = 0.0;
	n = 0;
	for (y = y0; y <= y1; y++)
		for (x = x0; x <= x1; x++) {
			sum += (gdouble)heights[(gsize)y * HDIM + (gsize)x];
			n++;
		}
	mean = sum / (gdouble)n;
	sum2 = 0.0;
	for (y = y0; y <= y1; y++)
		for (x = x0; x <= x1; x++) {
			gdouble d;

			d = (gdouble)heights[(gsize)y * HDIM + (gsize)x] - mean;
			sum2 += d * d;
		}
	return (gfloat)(sqrt(sum2 / (gdouble)n) * (gdouble)LF_TERRAIN_MAX_HEIGHT *
	                (gdouble)LF_TERRAIN_DEFAULT_SCALE);
}

static void
shape_filled(
	LfWodTerrain *terrain,
	LfMapsFile   *maps,
	gint          map_x,
	gint          map_y,
	gfloat        raw_value,
	gfloat       *heights
){
	gfloat raw[HDIM * HDIM];
	gint i;

	for (i = 0; i < HDIM * HDIM; i++)
		raw[i] = raw_value;
	lf_wod_terrain_shape(terrain, maps, NULL, NULL, map_x, map_y, LF_TERRAIN_DEFAULT_SCALE, raw,
	                     heights);
}

/* the published height: deriv blue, the shore, the road smoother, the
 * port channels, perlinDune, and a location's pad */
static void
test_height_formula(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfWodTerrain) sea = NULL;
	g_autoptr(LfWodTerrain) low = NULL;
	g_autoptr(LfWodTerrain) high = NULL;
	g_autoptr(LfWodTerrain) white = NULL;
	g_autoptr(LfWodTerrain) dark = NULL;
	g_autoptr(LfWodTerrain) port = NULL;
	g_autoptr(LfWodTerrain) blue = NULL;
	g_autoptr(LfWodTerrain) green = NULL;
	g_autoptr(LfWodTerrain) dune = NULL;
	g_autoptr(GBytes) solid = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dune_ini = NULL;
	gfloat heights[HDIM * HDIM];
	gfloat low_m;
	gfloat high_m;
	gfloat plain_m;
	gfloat ocean;

	(void)data;
	ocean = LF_TERRAIN_OCEAN_ELEVATION * LF_TERRAIN_DEFAULT_SCALE;

	/* below the beach, the classic height stays, even on a high deriv */
	sea = make_terrain(220);
	shape_filled(sea, f->maps, 40, 40, 10.0f, heights);
	g_assert_cmpfloat(array_mean_metres(heights), <, ocean + 0.5f);

	/* a zero land weight keeps the classic inland height */
	low = make_terrain(0);
	shape_filled(low, f->maps, 40, 40, 400.0f, heights);
	g_assert_cmpfloat_with_epsilon(array_mean_metres(heights), 400.0f * LF_TERRAIN_DEFAULT_SCALE, 1.0f);

	/* a higher blue byte is a higher base, above that classic height */
	g_clear_pointer(&low, g_object_unref);
	low = make_terrain(110);
	shape_filled(low, f->maps, 40, 40, 400.0f, heights);
	low_m = array_mean_metres(heights);
	high = make_terrain(220);
	shape_filled(high, f->maps, 40, 40, 400.0f, heights);
	high_m = array_mean_metres(heights);
	g_assert_cmpfloat(low_m, >, 400.0f * LF_TERRAIN_DEFAULT_SCALE);
	g_assert_cmpfloat(high_m, >, low_m);

	/* a white road map smooths the added noise; a black one does not */
	white = make_terrain(110);
	dark = make_terrain(110);
	solid = solid_map(MAP_W, MAP_H, 255, 255, 255);
	g_assert_true(lf_wod_terrain_set_map(white, LF_WOD_TERRAIN_MAP_ROAD, MAP_W, MAP_H, solid, &error));
	g_assert_no_error(error);
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(MAP_W, MAP_H, 0, 0, 0);
	g_assert_true(lf_wod_terrain_set_map(dark, LF_WOD_TERRAIN_MAP_ROAD, MAP_W, MAP_H, solid, &error));
	shape_filled(white, f->maps, 40, 40, 400.0f, heights);
	low_m = array_range_metres(heights);
	shape_filled(dark, f->maps, 40, 40, 400.0f, heights);
	high_m = array_range_metres(heights);
	g_assert_cmpfloat(high_m, >, low_m);

	/* red pulls toward 105 m; blue is the ocean; green lifts */
	port = make_terrain(110);
	shape_filled(port, f->maps, 40, 40, 400.0f, heights);
	plain_m = array_mean_metres(heights);
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(MAP_W, MAP_H, 255, 0, 0);
	g_assert_true(lf_wod_terrain_set_map(port, LF_WOD_TERRAIN_MAP_PORT, MAP_W, MAP_H, solid, &error));
	shape_filled(port, f->maps, 40, 40, 400.0f, heights);
	g_assert_cmpfloat(fabsf(array_mean_metres(heights) - 105.0f), <, fabsf(plain_m - 105.0f));

	blue = make_terrain(110);
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(MAP_W, MAP_H, 0, 0, 255);
	g_assert_true(lf_wod_terrain_set_map(blue, LF_WOD_TERRAIN_MAP_PORT, MAP_W, MAP_H, solid, &error));
	shape_filled(blue, f->maps, 40, 40, 400.0f, heights);
	g_assert_cmpfloat(array_mean_metres(heights), <, ocean + 0.5f);

	green = make_terrain(110);
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(MAP_W, MAP_H, 0, 255, 0);
	g_assert_true(lf_wod_terrain_set_map(green, LF_WOD_TERRAIN_MAP_PORT, MAP_W, MAP_H, solid, &error));
	shape_filled(green, f->maps, 40, 40, 400.0f, heights);
	g_assert_cmpfloat(array_mean_metres(heights), >, plain_m + 200.0f);

	/* perlinDune, present, widens the pixel */
	dune_ini = g_strdup_printf("%s[perlinDune]\noctaves=3\nfrequency=0.15\nmaxHeight=400\n", INI);
	dune = lf_wod_terrain_new();
	g_assert_true(lf_wod_terrain_load_generators(dune, dune_ini, -1, &error));
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(MAP_W, MAP_H, 110, 110, 110);
	g_assert_true(lf_wod_terrain_set_map(dune, LF_WOD_TERRAIN_MAP_DERIV, MAP_W, MAP_H, solid, &error));
	g_clear_pointer(&solid, g_bytes_unref);
	solid = solid_map(16, 16, 128, 128, 128);
	g_assert_true(lf_wod_terrain_set_map(dune, LF_WOD_TERRAIN_MAP_NOISE, 16, 16, solid, &error));
	g_assert_true(lf_wod_terrain_is_complete(dune));
	shape_filled(dune, f->maps, 40, 40, 400.0f, heights);
	{
		gfloat with_dune;

		with_dune = array_range_metres(heights);
		shape_filled(low, f->maps, 40, 40, 400.0f, heights);
		g_assert_cmpfloat(with_dune, >, array_range_metres(heights));
	}

	/* Sentinel Docks is 3 x 1 blocks at (100, 200): 48 x 16 vertices
	 * centred in the pixel (local 40..88, 56..72).  The corners stay
	 * noisy, so the check is that band, against the same band of an
	 * empty pixel */
	shape_filled(low, f->maps, 100, 200, 400.0f, heights);
	low_m = window_std_metres(heights, 48, 60, 80, 68);
	shape_filled(low, f->maps, 40, 40, 400.0f, heights);
	g_assert_cmpfloat(low_m, <, window_std_metres(heights, 48, 60, 80, 68));
}

/* ------------------------------------------------------------------ */
/* bundles                                                            */
/* ------------------------------------------------------------------ */

#define MAX_ASSETS (80)

typedef struct {
	LfTestDfmodAsset a[MAX_ASSETS];
	guint            n;
	GPtrArray       *keep;
} Bundle;

static guint
add(
	Bundle          *b,
	LfTestDfmodKind  kind,
	const gchar     *name
){
	g_assert_cmpuint(b->n, <, MAX_ASSETS);
	memset(&b->a[b->n], 0, sizeof(b->a[b->n]));
	b->a[b->n].kind = kind;
	b->a[b->n].name = name;
	return b->n++;
}

static void
add_text(
	Bundle      *b,
	const gchar *name,
	const gchar *container,
	const gchar *text
){
	GBytes *bytes;
	guint i;

	bytes = g_bytes_new(text, strlen(text));
	g_ptr_array_add(b->keep, bytes);
	i = add(b, LF_TEST_DFMOD_TEXT, name);
	b->a[i].container = container;
	b->a[i].data = bytes;
}

/* an RGBA32 texture of @top_first pixels (the bundle stores rows bottom first) */
static void
add_texture(
	Bundle      *b,
	const gchar *name,
	const gchar *container,
	guint        width,
	guint        height,
	GBytes      *top_first
){
	const guint8 *src;
	guint8 *rows;
	GBytes *bytes;
	guint y;
	guint i;

	src = (const guint8 *)g_bytes_get_data(top_first, NULL);
	rows = g_new(guint8, (gsize)width * height * 4);
	for (y = 0; y < height; y++)
		memcpy(rows + (gsize)(height - 1 - y) * width * 4, src + (gsize)y * width * 4, (gsize)width * 4);
	bytes = g_bytes_new_take(rows, (gsize)width * height * 4);
	g_ptr_array_add(b->keep, bytes);
	i = add(b, LF_TEST_DFMOD_TEXTURE, name);
	b->a[i].container = container;
	b->a[i].format = 4;
	b->a[i].width = width;
	b->a[i].height = height;
	b->a[i].data = bytes;
}

static void
bundle_init(Bundle *b)
{
	memset(b, 0, sizeof(*b));
	b->keep = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
}

static void
mount(
	Fixture     *f,
	Bundle      *b,
	const gchar *name
){
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *owner = NULL;

	bytes = lf_test_dfmod_build(NULL, b->a, b->n);
	g_ptr_array_unref(b->keep);
	b->keep = NULL;
	mod = lf_dfmod_new_from_bytes(bytes, name, &error);
	g_assert_no_error(error);
	owner = g_strconcat(LF_DFMOD_OWNER_PREFIX, name, NULL);
	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), owner);
}

/* the terrain pack: the ini and the four maps; @ini replaces the ini */
static void
mount_terrain(
	Fixture     *f,
	const gchar *ini
){
	g_autoptr(GBytes) deriv = NULL;
	g_autoptr(GBytes) road = NULL;
	g_autoptr(GBytes) port = NULL;
	g_autoptr(GBytes) noise = NULL;
	Bundle b;

	bundle_init(&b);
	deriv = solid_map(MAP_W, MAP_H, 110, 110, 110);
	road = spot_map(255, 300, 100, 400, 200, 0, 0);
	port = spot_map(0, 20, 20, 40, 40, 215, 0);
	noise = solid_map(16, 16, 128, 128, 128);
	add_text(&b, "interesting_terrains", "assets/game/mods/wod-terrain/interesting_terrains.txt",
	         ini != NULL ? ini : INI);
	add_texture(&b, "daggerfall_deriv_map", "assets/game/mods/wod-terrain/maps/daggerfall_deriv_map.png",
	            MAP_W, MAP_H, deriv);
	add_texture(&b, "daggerfall_road_map", "assets/game/mods/wod-terrain/maps/daggerfall_road_map.png",
	            MAP_W, MAP_H, road);
	add_texture(&b, "daggerfall_port_map", "assets/game/mods/wod-terrain/maps/daggerfall_port_map.png",
	            MAP_W, MAP_H, port);
	add_texture(&b, "tileable_noise", "assets/game/mods/wod-terrain/maps/tileable_noise.png", 16, 16,
	            noise);
	mount(f, &b, "wod terrain test");
}

static void
test_terrain_vfs(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(LfWodTerrain) applied = NULL;
	LfWodTerrain *terrain;

	(void)data;
	/* no bundle: the classic terrain */
	g_assert_null(lf_wod_terrain_get_for_vfs(f->vfs));

	mount_terrain(f, NULL);
	terrain = lf_wod_terrain_get_for_vfs(f->vfs);
	g_assert_nonnull(terrain);
	g_assert_true(lf_wod_terrain_get_for_vfs(f->vfs) == terrain);
	g_assert_true(lf_wod_terrain_is_complete(terrain));
	g_assert_true(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_ROAD));
	g_assert_true(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_PORT));
	g_assert_cmpuint(lf_wod_terrain_get_generator_count(terrain), ==, 7);
	/* the decoded texture keeps the map's orientation (north at the top) */
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 350.0, 150.0), <, 0.01f);
	g_assert_cmpfloat(lf_wod_terrain_sample_map(terrain, LF_WOD_TERRAIN_MAP_ROAD, 350.0, 350.0), >, 0.99f);

	/* the overworld's sampler takes it */
	overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	applied = lf_terrain_sampler_get_wod_terrain(lf_overworld_get_sampler(overworld));
	g_assert_true(applied == terrain);
}

static void
test_terrain_vfs_malformed(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(LfWodTerrain) applied = NULL;
	gfloat start[3];

	(void)data;
	/* a broken ini: logged, the classic terrain, the world still loads */
	mount_terrain(f, "[swissFolded]\noctaves=many\n");
	g_assert_null(lf_wod_terrain_get_for_vfs(f->vfs));
	overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	applied = lf_terrain_sampler_get_wod_terrain(lf_overworld_get_sampler(overworld));
	g_assert_null(applied);
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 50, 50, start, NULL));
}

/* ------------------------------------------------------------------ */
/* biomes                                                             */
/* ------------------------------------------------------------------ */

/* a climate map: black, a savanna block, a heath block and a river line
 * along map row 20 from x 10 to 14 that turns north at 14 */
static GBytes *
climate_map(gboolean bad_colour)
{
	guint8 *data;
	gsize count;
	gint x;
	gint y;

	count = (gsize)LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT;
	data = g_new0(guint8, count * 4);
	for (y = 0; y < LF_MAP_PIXEL_HEIGHT; y++)
		for (x = 0; x < LF_MAP_PIXEL_WIDTH; x++)
			data[((gsize)y * LF_MAP_PIXEL_WIDTH + x) * 4 + 3] = 255;
#define PUT(px, py, r, g, b) G_STMT_START { \
		guint8 *p = data + ((gsize)(py) * LF_MAP_PIXEL_WIDTH + (px)) * 4; \
		p[0] = (r); p[1] = (g); p[2] = (b); \
	} G_STMT_END
	for (y = 40; y < 44; y++)
		for (x = 40; x < 44; x++)
			PUT(x, y, 255, 165, 0);
	for (y = 40; y < 44; y++)
		for (x = 60; x < 64; x++)
			PUT(x, y, 1, 255, 226);
	for (x = 10; x <= 14; x++)
		PUT(x, 20, 255, 255, 255);
	PUT(14, 19, 255, 255, 255);
	PUT(14, 18, 255, 255, 255);
	/* a lone diagonal step: 15,17 touches 14,18 only by its corner */
	PUT(15, 17, 255, 255, 255);
	if (bad_colour)
		PUT(500, 250, 12, 34, 56);
#undef PUT
	return g_bytes_new_take(data, count * 4);
}

static void
test_biomes(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfWodBiomes) biomes = NULL;
	g_autoptr(GBytes) map = NULL;
	g_autoptr(GBytes) bad = NULL;
	g_autoptr(GBytes) small = NULL;
	g_autoptr(GError) error = NULL;
	guint8 m;

	(void)data;
	biomes = lf_wod_biomes_new();
	g_assert_false(lf_wod_biomes_has_climate_map(biomes));
	g_assert_cmpint(lf_wod_biomes_get_biome(biomes, 41, 41), ==, LF_WOD_BIOME_NONE);

	/* malformed maps: a colour the pack does not use, the wrong size */
	bad = climate_map(TRUE);
	g_assert_false(lf_wod_biomes_set_climate_map(biomes, LF_MAP_PIXEL_WIDTH, LF_MAP_PIXEL_HEIGHT, bad,
	                                             &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	small = solid_map(MAP_W, MAP_H, 0, 0, 0);
	g_assert_false(lf_wod_biomes_set_climate_map(biomes, MAP_W, MAP_H, small, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_wod_biomes_set_climate_map(biomes, LF_MAP_PIXEL_WIDTH, LF_MAP_PIXEL_HEIGHT, small,
	                                             &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_wod_biomes_has_climate_map(biomes));

	map = climate_map(FALSE);
	g_assert_true(lf_wod_biomes_set_climate_map(biomes, LF_MAP_PIXEL_WIDTH, LF_MAP_PIXEL_HEIGHT, map,
	                                            &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_SAVANNA), ==, 16);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_HEATH), ==, 16);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_RIVER), ==, 8);
	g_assert_cmpint(lf_wod_biomes_get_biome(biomes, 41, 41), ==, LF_WOD_BIOME_SAVANNA);
	g_assert_cmpint(lf_wod_biomes_get_biome(biomes, 61, 41), ==, LF_WOD_BIOME_HEATH);
	g_assert_cmpint(lf_wod_biomes_get_biome(biomes, 12, 20), ==, LF_WOD_BIOME_RIVER);
	g_assert_cmpint(lf_wod_biomes_get_biome(biomes, -1, 20), ==, LF_WOD_BIOME_NONE);

	/* the map does not rewrite a climate, orange and aqua included */
	g_assert_cmpint(lf_wod_biomes_get_climate(biomes, 41, 41, LF_CLIMATE_MOUNTAIN), ==,
	                LF_CLIMATE_MOUNTAIN);
	g_assert_cmpint(lf_wod_biomes_get_climate(biomes, 61, 41, LF_CLIMATE_HAUNTED_WOODLANDS), ==,
	                LF_CLIMATE_HAUNTED_WOODLANDS);
	g_assert_cmpint(lf_wod_biomes_get_climate(biomes, 61, 41, LF_CLIMATE_OCEAN), ==, LF_CLIMATE_OCEAN);
	g_assert_cmpint(lf_wod_biomes_get_climate(biomes, 12, 20, LF_CLIMATE_MOUNTAIN), ==,
	                LF_CLIMATE_MOUNTAIN);

	/* the ground sets follow the climate, and only where a bundle replaces
	 * the summer archive.  Orange and aqua select nothing. */
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 41, 41, LF_CLIMATE_SUBTROPICAL, FALSE), ==, -1);
	lf_wod_biomes_add_tile(biomes, 4, 0);
	lf_wod_biomes_add_tile(biomes, 4, 0);
	lf_wod_biomes_add_tile(biomes, 304, 55);
	lf_wod_biomes_add_tile(biomes, 304, 56);     /* out of range: ignored */
	lf_wod_biomes_add_tile(biomes, 302, 1);      /* not the pack's: ignored */
	lf_wod_biomes_add_tile(biomes, 3, 7);
	lf_wod_biomes_add_tile(biomes, 104, 7);
	g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, 4), ==, 1);
	g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, 304), ==, 1);
	g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, 302), ==, 0);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 0, 0, LF_CLIMATE_SUBTROPICAL, FALSE), ==, 4);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 41, 41, LF_CLIMATE_SUBTROPICAL, TRUE), ==, 4);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 41, 41, LF_CLIMATE_WOODLANDS, FALSE), ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 61, 41, LF_CLIMATE_WOODLANDS, FALSE), ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 61, 41, LF_CLIMATE_HAUNTED_WOODLANDS, FALSE),
	                ==, 304);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 61, 41, LF_CLIMATE_HAUNTED_WOODLANDS, TRUE),
	                ==, 303);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_DESERT2, FALSE), ==, 3);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_DESERT2, TRUE), ==, 3);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_MOUNTAIN_WOODS, FALSE),
	                ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_MOUNTAIN, FALSE), ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_DESERT, FALSE), ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_RAINFOREST, TRUE), ==, -1);
	g_assert_cmpint(lf_wod_biomes_get_ground_archive(biomes, 500, 250, LF_CLIMATE_WOODLANDS, FALSE), ==, -1);
	{
		static const gint hammerfell[] = { 0, 1, 11, 22, 46, 51, 52 };
		static const gint other[] = { -1, 2, 9, 17, 20 };
		guint i;

		for (i = 0; i < G_N_ELEMENTS(hammerfell); i++) {
			g_assert_cmpint(lf_wod_biomes_get_ground_archive_for_region(biomes, 0, 0,
			                LF_CLIMATE_MOUNTAIN, hammerfell[i], FALSE), ==, 104);
			g_assert_cmpint(lf_wod_biomes_get_ground_archive_for_region(biomes, 0, 0,
			                LF_CLIMATE_MOUNTAIN, hammerfell[i], TRUE), ==, 103);
		}
		for (i = 0; i < G_N_ELEMENTS(other); i++)
			g_assert_cmpint(lf_wod_biomes_get_ground_archive_for_region(biomes, 0, 0,
			                LF_CLIMATE_MOUNTAIN, other[i], FALSE), ==, -1);
	}

	/* orange swaps 501 to the Maquis archive; nothing else */
	g_assert_cmpint(lf_wod_biomes_swap_nature_archive(biomes, 41, 41,
	                LF_WOD_BIOMES_SUBTROPICAL_NATURE), ==, LF_WOD_BIOMES_MAQUIS_NATURE);
	g_assert_cmpint(lf_wod_biomes_swap_nature_archive(biomes, 50, 50,
	                LF_WOD_BIOMES_SUBTROPICAL_NATURE), ==, LF_WOD_BIOMES_SUBTROPICAL_NATURE);
	g_assert_cmpint(lf_wod_biomes_swap_nature_archive(biomes, 41, 41, 504), ==, 504);

	/* the river's compass bits: along the row, the turn north, the lone
	 * diagonal step, symmetric */
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 10, 20), ==, LF_ROAD_DIR_E);
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 12, 20), ==, LF_ROAD_DIR_E | LF_ROAD_DIR_W);
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 14, 20), ==, LF_ROAD_DIR_N | LF_ROAD_DIR_W);
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 14, 18), ==, LF_ROAD_DIR_S | LF_ROAD_DIR_NE);
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 15, 17), ==, LF_ROAD_DIR_SW);
	/* 13,20 and 14,19 touch by a corner but share 14,20: no diagonal */
	m = lf_wod_biomes_get_river_mask(biomes, 13, 20);
	g_assert_cmpuint(m & LF_ROAD_DIR_NE, ==, 0);
	g_assert_cmpuint(lf_wod_biomes_get_river_mask(biomes, 300, 300), ==, 0);
	g_assert_nonnull(lf_wod_biomes_get_river_masks(biomes));

	/* CLIMATE.PAK is not rewritten */
	g_assert_cmpuint(lf_wod_biomes_apply_climate(biomes, f->maps), ==, 0);
	g_assert_cmpint(lf_maps_file_get_climate_index(f->maps, 41, 41), ==, LF_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_maps_file_get_climate_index(f->maps, 61, 41), ==, LF_CLIMATE_WOODLANDS);
	g_assert_cmpint(lf_maps_file_get_climate_index(f->maps, 50, 50), ==, LF_CLIMATE_WOODLANDS);
}

static void
test_biomes_sampler(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfWodBiomes) biomes = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSampler) classic = NULL;
	g_autoptr(GBytes) map = NULL;
	g_autoptr(LfTerrainSample) savanna = NULL;
	g_autoptr(LfTerrainSample) heath = NULL;
	g_autoptr(LfTerrainSample) river = NULL;
	g_autoptr(LfTerrainSample) river_c = NULL;
	g_autoptr(LfTerrainSample) east = NULL;
	LfClimateSettings settings;
	guint water;
	guint water_c;
	gint i;

	(void)data;
	biomes = lf_wod_biomes_new();
	map = climate_map(FALSE);
	g_assert_true(lf_wod_biomes_set_climate_map(biomes, LF_MAP_PIXEL_WIDTH, LF_MAP_PIXEL_HEIGHT, map,
	                                            NULL));
	lf_wod_biomes_add_tile(biomes, 4, 1);
	lf_wod_biomes_add_tile(biomes, 304, 1);

	sampler = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	classic = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	lf_terrain_sampler_set_wod_biomes(sampler, biomes);

	/* an orange pixel keeps its climate.  Subtropical there is archive 4
	 * and nature 10030; a black subtropical pixel keeps nature 501. */
	set_climate(f, 41, 41, LF_CLIMATE_SUBTROPICAL);
	set_climate(f, 50, 50, LF_CLIMATE_SUBTROPICAL);
	savanna = sample_at(sampler, 41, 41);
	g_assert_cmpint(lf_terrain_sample_get_world_climate(savanna), ==, LF_CLIMATE_SUBTROPICAL);
	lf_terrain_sample_get_climate_settings(savanna, &settings);
	g_assert_cmpint(settings.nature_archive, ==, LF_WOD_BIOMES_SUBTROPICAL_NATURE);
	g_assert_cmpint(lf_terrain_sample_get_nature_archive(savanna, FALSE), ==, LF_WOD_BIOMES_MAQUIS_NATURE);
	g_assert_cmpint(lf_terrain_sample_get_nature_archive(savanna, TRUE), ==, LF_WOD_BIOMES_MAQUIS_NATURE);
	g_assert_cmpint(lf_terrain_sample_get_ground_archive(savanna, FALSE), ==, 4);
	g_assert_cmpint(lf_terrain_sample_get_ground_archive(savanna, TRUE), ==, 4);
	{
		g_autoptr(LfTerrainSample) plain = sample_at(sampler, 50, 50);

		g_assert_cmpint(lf_terrain_sample_get_world_climate(plain), ==, LF_CLIMATE_SUBTROPICAL);
		g_assert_cmpint(lf_terrain_sample_get_nature_archive(plain, FALSE), ==,
		                LF_WOD_BIOMES_SUBTROPICAL_NATURE);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(plain, FALSE), ==, 4);
	}
	{
		g_autoptr(LfTerrainSample) black = sample_at(sampler, 51, 51);

		g_assert_cmpint(lf_terrain_sample_get_world_climate(black), ==, LF_CLIMATE_WOODLANDS);
		g_assert_cmpint(lf_terrain_sample_get_nature_archive(black, FALSE), ==, 504);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(black, FALSE), ==, 302);
	}
	/* aqua selects no set; haunted woodlands do, mountain woods do not */
	heath = sample_at(sampler, 61, 41);
	g_assert_cmpint(lf_terrain_sample_get_ground_archive(heath, FALSE), ==, 302);
	set_climate(f, 61, 41, LF_CLIMATE_HAUNTED_WOODLANDS);
	{
		g_autoptr(LfTerrainSample) haunted = sample_at(sampler, 61, 41);

		g_assert_cmpint(lf_terrain_sample_get_ground_archive(haunted, FALSE), ==, 304);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(haunted, TRUE), ==, 303);
	}
	/* without the replaced tiles the classic set stays; desert2 then
	 * takes 003, mountain woods never take 104 */
	set_climate(f, 80, 80, LF_CLIMATE_MOUNTAIN_WOODS);
	set_climate(f, 82, 80, LF_CLIMATE_DESERT2);
	{
		g_autoptr(LfTerrainSample) woods = sample_at(sampler, 80, 80);
		g_autoptr(LfTerrainSample) hot = sample_at(sampler, 82, 80);

		g_assert_cmpint(lf_terrain_sample_get_ground_archive(woods, FALSE), ==, 102);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(woods, TRUE), ==, 103);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(hot, FALSE), ==, 2);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(hot, TRUE), ==, 2);
	}
	lf_wod_biomes_add_tile(biomes, 104, 1);
	lf_wod_biomes_add_tile(biomes, 3, 1);
	{
		g_autoptr(LfTerrainSample) woods = sample_at(sampler, 80, 80);
		g_autoptr(LfTerrainSample) hot = sample_at(sampler, 82, 80);

		g_assert_cmpint(lf_terrain_sample_get_ground_archive(woods, FALSE), ==, 102);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(woods, TRUE), ==, 103);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(hot, FALSE), ==, 3);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(hot, TRUE), ==, 3);
	}
	/* the pixel's own region: (100, 200) is Alik'r, (99, 200) is not */
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(f->maps, 100, 200), ==, 0);
	g_assert_cmpint(lf_maps_file_get_region_for_map_pixel(f->maps, 99, 200), ==, 2);
	set_climate(f, 100, 200, LF_CLIMATE_MOUNTAIN);
	set_climate(f, 99, 200, LF_CLIMATE_MOUNTAIN);
	{
		g_autoptr(LfTerrainSample) alikr = sample_at(sampler, 100, 200);
		g_autoptr(LfTerrainSample) glen = sample_at(sampler, 99, 200);

		g_assert_cmpint(lf_terrain_sample_get_ground_archive(alikr, FALSE), ==, 104);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(alikr, TRUE), ==, 103);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(glen, FALSE), ==, 102);
		g_assert_cmpint(lf_terrain_sample_get_ground_archive(glen, TRUE), ==, 103);
	}

	/* the river: water tiles along the pixel's middle row, lowered */
	river = sample_at(sampler, 12, 20);
	river_c = sample_at(classic, 12, 20);
	water = 0;
	water_c = 0;
	for (i = 0; i < LF_TERRAIN_TILEMAP_DIM; i++) {
		if ((lf_terrain_sample_get_tile(river, i, 64) & LF_TERRAIN_TILE_RECORD_MASK) == 0)
			water++;
		if ((lf_terrain_sample_get_tile(river_c, i, 64) & LF_TERRAIN_TILE_RECORD_MASK) == 0)
			water_c++;
	}
	g_assert_cmpuint(water, >, water_c + 64);
	g_assert_cmpfloat(lf_terrain_sample_get_height(river, 64, 64), <,
	                  lf_terrain_sample_get_height(river_c, 64, 64));
	/* the river meets its neighbour's at the shared edge */
	east = sample_at(sampler, 13, 20);
	for (i = 0; i < HDIM; i++)
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_get_height(river, HDIM - 1, i),
		                               lf_terrain_sample_get_height(east, 0, i), 1e-6);
}

/* climate_map() plus one extra orange pixel, or the map as it is at -1 */
static GBytes *
climate_map_orange(
	gint     extra_x,
	gint     extra_y,
	gboolean bad_colour
){
	g_autoptr(GBytes) base = NULL;
	guint8 *copy;
	gsize n;
	const guint8 *src;

	base = climate_map(bad_colour);
	src = (const guint8 *)g_bytes_get_data(base, &n);
	copy = (guint8 *)g_memdup2(src, n);
	if (extra_x >= 0 && extra_y >= 0 && extra_x < LF_MAP_PIXEL_WIDTH && extra_y < LF_MAP_PIXEL_HEIGHT) {
		guint8 *p;

		p = copy + ((gsize)extra_y * LF_MAP_PIXEL_WIDTH + (gsize)extra_x) * 4;
		p[0] = 255;
		p[1] = 165;
		p[2] = 0;
		p[3] = 255;
	}
	return g_bytes_new_take(copy, n);
}

/* the biomes pack, the climate map and tiles; a DET stand-in when @det.
 * @extra_x, @extra_y (-1 to skip) is painted orange on top of the map. */
static void
mount_biomes(
	Fixture  *f,
	gboolean  det,
	gboolean  bad_map,
	gint      extra_x,
	gint      extra_y
){
	g_autoptr(GBytes) map = NULL;
	g_autoptr(GBytes) tile = NULL;
	Bundle b;

	bundle_init(&b);
	map = climate_map_orange(extra_x, extra_y, bad_map);
	tile = solid_map(8, 8, 10, 200, 30);
	add_texture(&b, "climate_map", "assets/game/mods/wod-biomes/climate_map.png", LF_MAP_PIXEL_WIDTH,
	            LF_MAP_PIXEL_HEIGHT, map);
	add_texture(&b, "304_1-0", "assets/game/mods/wod-biomes/textures/304_1-0.png", 8, 8, tile);
	add_texture(&b, "004_1-0", "assets/game/mods/wod-biomes/textures/004_1-0.png", 8, 8, tile);
	add_texture(&b, "302_1-9", "assets/game/mods/wod-biomes/textures/302_1-9.png", 8, 8, tile);
	mount(f, &b, "wod biomes test");
	if (det) {
		g_autoptr(GBytes) flat = NULL;

		bundle_init(&b);
		flat = solid_map(4, 4, 1, 2, 3);
		add_texture(&b, "10002_0-0", "assets/game/mods/det/textures/10002_0-0.png", 4, 4, flat);
		/* Maquis flora, the record the synthetic castle's one nature flat uses */
		add_texture(&b, "10030_1-0", "assets/game/mods/det/textures/10030_1-0.png", 4, 4, flat);
		mount(f, &b, "daggerfall expanded textures");
	}
}

static void
test_biomes_vfs(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	LfWodBiomes *biomes;

	(void)data;
	g_assert_null(lf_wod_biomes_get_for_vfs(f->vfs));
	g_assert_cmpuint(lf_wod_biomes_apply_for_vfs(f->vfs, f->maps), ==, 0);

	mount_biomes(f, TRUE, FALSE, -1, -1);
	biomes = lf_wod_biomes_get_for_vfs(f->vfs);
	g_assert_nonnull(biomes);
	g_assert_true(lf_wod_biomes_get_for_vfs(f->vfs) == biomes);
	g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, 304), ==, 1);
	g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, 4), ==, 1);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_RIVER), ==, 8);
	g_assert_cmpuint(lf_wod_biomes_apply_for_vfs(f->vfs, f->maps), ==, 0);
	g_assert_cmpint(lf_maps_file_get_climate_index(f->maps, 41, 41), ==, LF_CLIMATE_WOODLANDS);

	/* the replacement tile is what the terrain draws for TEXTURE.304 */
	image = lf_assets_load_texture_image(f->assets, 304, 1, 0, FALSE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(image);
	g_assert_cmpint(grl_image_get_width(image), ==, 8);
	{
		GrlColor *c;

		c = grl_image_get_pixel(image, 3, 3);
		g_assert_cmpuint(c->r, ==, 10);
		g_assert_cmpuint(c->g, ==, 200);
		grl_color_free(c);
	}
}

static void
test_biomes_vfs_refused(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	/* without Daggerfall Expanded Textures the pack does not apply */
	mount_biomes(f, FALSE, FALSE, -1, -1);
	g_assert_null(lf_wod_biomes_get_for_vfs(f->vfs));
	g_assert_cmpuint(lf_wod_biomes_apply_for_vfs(f->vfs, f->maps), ==, 0);
	g_assert_cmpint(lf_maps_file_get_climate_index(f->maps, 41, 41), ==, LF_CLIMATE_WOODLANDS);
}

static void
test_biomes_vfs_malformed(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) overworld = NULL;
	gfloat start[3];

	(void)data;
	/* a climate map with a colour the pack never uses: logged, classic */
	mount_biomes(f, TRUE, TRUE, -1, -1);
	g_assert_null(lf_wod_biomes_get_for_vfs(f->vfs));
	overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 41, 41, start, NULL));
}

static guint
count_archive(
	LfScene *scene,
	guint    archive
){
	guint n;
	guint i;
	guint found;

	n = lf_scene_get_flat_count(scene);
	found = 0;
	for (i = 0; i < n; i++) {
		guint got;

		if (lf_scene_get_flat(scene, i, &got, NULL, NULL) && got == archive)
			found++;
	}
	return found;
}

/* a whole location on an orange pixel swaps 501; a lone block does not */
static void
test_biomes_maquis(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfScene) swapped = NULL;
	g_autoptr(LfScene) classic = NULL;
	g_autoptr(LfScene) single = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationSummary *summary;
	const gchar * const *names;
	LfBuildOptions options;
	guint n_names;
	guint index;

	(void)data;
	location = lf_maps_file_get_location(f->maps, 2, 0, &error);
	g_assert_no_error(error);
	summary = lf_location_get_summary(location);
	g_assert_nonnull(summary);

	mount_biomes(f, TRUE, FALSE, summary->map_pixel_x, summary->map_pixel_y);
	g_assert_cmpint(lf_wod_biomes_get_biome(lf_wod_biomes_get_for_vfs(f->vfs), summary->map_pixel_x,
	                                        summary->map_pixel_y), ==, LF_WOD_BIOME_SAVANNA);

	lf_build_options_init(&options);
	options.nature = LF_CLIMATE_NATURE_SUB_TROPICAL;
	options.ground = FALSE;
	swapped = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_build(swapped, f->blocks, location, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_archive(swapped, LF_WOD_BIOMES_MAQUIS_NATURE), ==, 1);
	g_assert_cmpuint(count_archive(swapped, LF_WOD_BIOMES_SUBTROPICAL_NATURE), ==, 0);

	options.nature = LF_CLIMATE_NATURE_TEMPERATE_WOODLAND;
	classic = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_build(classic, f->blocks, location, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_archive(classic, 504), ==, 1);
	g_assert_cmpuint(count_archive(classic, LF_WOD_BIOMES_MAQUIS_NATURE), ==, 0);

	names = lf_location_get_block_names(location, &n_names);
	g_assert_cmpuint(n_names, >=, 1);
	g_assert_true(lf_blocks_file_find_block(f->blocks, names[0], &index));
	block = lf_blocks_file_get_rmb(f->blocks, index, &error);
	g_assert_no_error(error);
	/* the synthetic install's TEXTURE.501 is an empty placeholder; the
	 * temperate nature file is a real archive, so the lone block can draw 501 */
	{
		g_autofree gchar *src = NULL;
		g_autofree gchar *dst = NULL;
		g_autofree gchar *bytes = NULL;
		gsize n;

		src = g_build_filename(f->arena2, "TEXTURE.504", NULL);
		dst = g_build_filename(f->arena2, "TEXTURE.501", NULL);
		g_assert_true(g_file_get_contents(src, &bytes, &n, &error));
		g_assert_no_error(error);
		g_assert_true(g_file_set_contents(dst, bytes, (gssize)n, &error));
		g_assert_no_error(error);
	}
	options.nature = LF_CLIMATE_NATURE_SUB_TROPICAL;
	single = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_location_builder_add_rmb(single, block, 0, 0, &options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_archive(single, LF_WOD_BIOMES_SUBTROPICAL_NATURE), ==, 1);
	g_assert_cmpuint(count_archive(single, LF_WOD_BIOMES_MAQUIS_NATURE), ==, 0);
}

/* ------------------------------------------------------------------ */
/* World of Daggerfall's markers in the streamed overworld            */
/* ------------------------------------------------------------------ */

#define ID_RAT  (0)
#define ID_MAGE (128)

static void
put_int(
	GVariantDict *d,
	const gchar  *key,
	gint64        value
){
	g_variant_dict_insert_value(d, key, g_variant_new_int64(value));
}

static void
put_str(
	GVariantDict *d,
	const gchar  *key,
	const gchar  *value
){
	g_variant_dict_insert_value(d, key, g_variant_new_string(value));
}

static GVariant *
int_seq(
	const gint *values,
	guint       n
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&builder, "v", g_variant_new_int64(values[i]));
	return g_variant_builder_end(&builder);
}

static void
enemy_row(
	GVariantBuilder *rows,
	gint             id,
	gint             texture,
	const gchar     *team
){
	static const gint corpse[2] = { 401, 1 };
	static const gint frames[4] = { 0, 1, -1, 2 };
	GVariantDict d;

	g_variant_dict_init(&d, NULL);
	put_int(&d, "id", id);
	put_str(&d, "behaviour", "general");
	put_str(&d, "affinity", id == ID_MAGE ? "human" : "animal");
	put_int(&d, "male-texture", texture);
	g_variant_dict_insert_value(&d, "corpse-texture", int_seq(corpse, 2));
	put_str(&d, "team", team);
	put_int(&d, "min-health", 10);
	put_int(&d, "max-health", 12);
	put_int(&d, "level", 1);
	g_variant_dict_insert_value(&d, "attack-frames", int_seq(frames, 4));
	g_variant_builder_add(rows, "v", g_variant_dict_end(&d));
}

static LfEnemyCatalog *
make_catalog(void)
{
	static const gint rats[6] = { ID_RAT, ID_RAT, ID_RAT, ID_RAT, ID_RAT, ID_RAT };
	g_autoptr(GVariant) enemies = NULL;
	g_autoptr(GVariant) encounters = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder rows;
	GVariantBuilder tables;
	GVariantDict d;
	LfEnemyCatalog *catalog;
	LfCareer *career;
	guint i;

	g_variant_builder_init(&rows, G_VARIANT_TYPE("av"));
	enemy_row(&rows, ID_RAT, 255, "vermin");
	enemy_row(&rows, ID_MAGE, 486, "knights-and-mages");
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert_value(&d, "enemies", g_variant_builder_end(&rows));
	enemies = g_variant_ref_sink(g_variant_dict_end(&d));

	g_variant_builder_init(&tables, G_VARIANT_TYPE("av"));
	/* the dungeon tables and the wilderness ones (up to 37) */
	for (i = 0; i < 38; i++)
		g_variant_builder_add(&tables, "v", int_seq(rats, 6));
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert_value(&d, "tables", g_variant_builder_end(&tables));
	put_int(&d, "underwater-table", 19);
	encounters = g_variant_ref_sink(g_variant_dict_end(&d));

	classes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_career_unref);
	career = lf_career_new();
	career->name = g_strdup("Mage");
	career->hit_points_per_level = 6;
	g_ptr_array_add(classes, career);
	g_ptr_array_add(classes, NULL);

	catalog = lf_enemy_catalog_new_from_data(enemies, encounters, NULL, classes, &error);
	g_assert_no_error(error);
	return catalog;
}

/* a camp: a fixed rat, a mage of the undead, a random enemy, treasure */
static const gchar CAMP[] =
	"<locationPrefab><height>4</height><width>4</width>"
	"<object><type>2</type><objectID>0</objectID><name>199.16</name>"
	"<extraData>{\"EnemyId\":0}</extraData>"
	"<posX>2</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>2</type><objectID>1</objectID><name>199.16</name>"
	"<extraData>{\"EnemyId\":128,\"TeamOverride\":13}</extraData>"
	"<posX>-2</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>2</type><objectID>2</objectID><name>199.15</name>"
	"<posX>0</posX><posY>0</posY><posZ>2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>2</type><objectID>3</objectID><name>199.19</name>"
	"<posX>0</posX><posY>0</posY><posZ>-2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"</locationPrefab>";

static const gchar CAMP_CSV[] =
	"name,type,prefab,worldX,worldY,terrainX,terrainY,locationID,gisX,gisY\n"
	"WOD_Camp,0,WOD_Camp,50,50,64,64,1,50.5,-50.5\n";

/* the enemies the manager holds, by team */
static guint
count_enemies(
	LfEntityManager *manager,
	gint             team
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (!LF_IS_ENEMY(entity))
			continue;
		if (team < 0 || lf_entity_get_team(entity) == (LfMobileTeam)team)
			n++;
	}
	return n;
}

static void
test_spawns(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfEntity *rat;
	gfloat origin[3];
	gfloat feet[3];
	guint i;
	Bundle b;

	(void)data;
	bundle_init(&b);
	add_text(&b, "WOD_Camp", "assets/game/mods/wod/locations/WOD_Camp.txt", CAMP);
	add_text(&b, "Test_Locations", "assets/game/mods/wod/locations/Test_Locations.csv", CAMP_CSV);
	mount(f, &b, "wod camp test");

	catalog = make_catalog();
	clock = lf_world_time_new();
	world = lf_world_new(f->config, f->hooks, f->assets, f->maps, f->blocks, f->woods, clock);
	random = lf_random_new(7);
	manager = lf_entity_manager_new(f->config, f->hooks, world, catalog, random);
	loot = lf_loot_system_new(f->hooks, world, NULL, NULL, random);

	/* streamed in: the camp's three enemies and its pile */
	g_assert_true(lf_world_teleport_map_pixel(world, 50, 50, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(world);
	g_assert_true(lf_overworld_is_pixel_loaded(overworld, 50, 50));
	g_assert_cmpuint(count_enemies(manager, -1), ==, 3);
	g_assert_cmpuint(count_enemies(manager, LF_MOBILE_TEAM_UNDEAD), ==, 1);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);

	/* the rat stands at its marker on the ground (tile 64, 64, + 2 m east) */
	rat = NULL;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (LF_IS_ENEMY(entity) && lf_enemy_get_mobile_id(LF_ENEMY(entity)) == ID_RAT &&
		    lf_entity_get_team(entity) == LF_MOBILE_TEAM_VERMIN && rat == NULL) {
			gfloat at[3];

			lf_entity_get_position(entity, at);
			g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, 50, 50, origin));
			if (fabsf(at[0] - origin[0] - (64.0f * LF_TERRAIN_TILE_SIZE + 2.0f)) < 0.05f)
				rat = entity;
		}
	}
	g_assert_nonnull(rat);
	lf_entity_get_position(rat, feet);
	{
		gfloat ground;

		g_assert_true(lf_overworld_get_ground_height(overworld, feet[0], feet[2], &ground));
		g_assert_cmpfloat_with_epsilon(feet[1], ground, 0.1f);
	}
	/* the rat dies */
	lf_entity_damage(rat, 1000, LF_DAMAGE_SOURCE_FALL, NULL);
	g_assert_true(lf_entity_is_dead(rat) || lf_entity_get_health(rat) <= 0);

	/* streamed out: far away, the camp's enemies and pile are gone */
	g_assert_true(lf_world_teleport_map_pixel(world, 80, 50, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_false(lf_overworld_is_pixel_loaded(lf_world_get_overworld(world), 50, 50));
	g_assert_cmpuint(count_enemies(manager, -1), ==, 0);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 0);

	/* and back: the living return, the rat stays dead, the pile is there */
	g_assert_true(lf_world_teleport_map_pixel(world, 50, 50, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_enemies(manager, -1), ==, 3);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);
	{
		guint dead;

		dead = 0;
		for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(manager, i);
			if (LF_IS_ENEMY(entity) && lf_entity_get_health(entity) <= 0)
				dead++;
		}
		g_assert_cmpuint(dead, ==, 1);
	}

	/* the pack-gaps unit: the save keeps the streamed enemies and piles
	 * apart ("wild"), not in the exterior's space */
	{
		g_autoptr(GVariant) state = lf_entity_manager_save_state(manager);
		g_autoptr(GVariant) spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) exterior = NULL;
		g_autoptr(GVariant) wild = g_variant_lookup_value(state, "wild", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) piles = NULL;
		g_autoptr(GVariant) loot_state = lf_loot_system_save_state(loot);

		g_assert_nonnull(spaces);
		exterior = g_variant_lookup_value(spaces, "exterior", G_VARIANT_TYPE_VARDICT);
		g_assert_true(exterior == NULL || g_variant_n_children(exterior) == 0);
		g_assert_nonnull(wild);
		g_assert_cmpuint(g_variant_n_children(wild), ==, 3);
		piles = g_variant_lookup_value(loot_state, "wild", G_VARIANT_TYPE("av"));
		g_assert_nonnull(piles);
		g_assert_cmpuint(g_variant_n_children(piles), ==, 1);
		/* nothing was dropped from the active space by saving */
		g_assert_cmpuint(count_enemies(manager, -1), ==, 3);
	}

	/* saved, the pile emptied first; a new game elsewhere; loaded: the
	 * camp comes back as it was saved: the rat dead, the pile gone */
	{
		g_autoptr(GVariant) entity_state = NULL;
		g_autoptr(GVariant) loot_state = NULL;
		LfContainer *pile;
		guint dead;

		g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);
		pile = lf_loot_system_get_container(loot, 0);
		lf_item_collection_clear(lf_container_get_items(pile));
		entity_state = lf_entity_manager_save_state(manager);
		loot_state = lf_loot_system_save_state(loot);

		g_assert_true(lf_world_teleport_map_pixel(world, 80, 50, LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		lf_entity_manager_clear(manager);
		lf_loot_system_clear(loot);
		g_assert_true(lf_loot_system_restore_state(loot, loot_state, &error));
		g_assert_no_error(error);
		g_assert_true(lf_entity_manager_restore_state(manager, entity_state, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(count_enemies(manager, -1), ==, 0);

		g_assert_true(lf_world_teleport_map_pixel(world, 50, 50, LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(count_enemies(manager, -1), ==, 3);
		dead = 0;
		for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(manager, i);
			if (LF_IS_ENEMY(entity) && lf_entity_get_health(entity) <= 0)
				dead++;
		}
		g_assert_cmpuint(dead, ==, 1);
		/* the emptied pile came back empty (a looted pile stays as left) */
		g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);
		pile = lf_loot_system_get_container(loot, 0);
		g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 0);
	}

	/* a malformed "wild" refuses the whole state, nothing changed */
	{
		g_autoptr(GVariant) good = lf_entity_manager_save_state(manager);
		g_autoptr(GVariant) bad_loot = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, good);
		g_variant_dict_insert(&dict, "wild", "s", "not a dictionary");
		{
			g_autoptr(GVariant) bad = g_variant_ref_sink(g_variant_dict_end(&dict));

			g_assert_false(lf_entity_manager_restore_state(manager, bad, NULL, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
		g_variant_dict_init(&dict, good);
		{
			GVariantBuilder records;
			g_autoptr(GVariant) bad = NULL;

			g_variant_builder_init(&records, G_VARIANT_TYPE_VARDICT);
			g_variant_builder_add(&records, "{sv}", "12", g_variant_new_string("no record"));
			g_variant_dict_insert_value(&dict, "wild", g_variant_builder_end(&records));
			bad = g_variant_ref_sink(g_variant_dict_end(&dict));
			g_assert_false(lf_entity_manager_restore_state(manager, bad, NULL, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
		g_assert_cmpuint(count_enemies(manager, -1), ==, 3);
		{
			g_autoptr(GVariant) loot_good = lf_loot_system_save_state(loot);

			g_variant_dict_init(&dict, loot_good);
			g_variant_dict_insert(&dict, "wild", "i", 3);
			bad_loot = g_variant_ref_sink(g_variant_dict_end(&dict));
			g_assert_false(lf_loot_system_restore_state(loot, bad_loot, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
			g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);
		}
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/wod-terrain/generators/read", test_generators);
	g_test_add_func("/wod-terrain/generators/malformed", test_generators_malformed);
	g_test_add_func("/wod-terrain/maps", test_maps);
	g_test_add("/wod-terrain/sampler/relief", Fixture, NULL, fixture_setup, test_relief,
	           fixture_teardown);
	g_test_add("/wod-terrain/sampler/roads-and-ports", Fixture, NULL, fixture_setup,
	           test_roads_and_ports, fixture_teardown);
	g_test_add("/wod-terrain/height-formula", Fixture, NULL, fixture_setup,
	           test_height_formula, fixture_teardown);
	g_test_add("/wod-terrain/vfs/load", Fixture, NULL, fixture_setup, test_terrain_vfs,
	           fixture_teardown);
	g_test_add("/wod-terrain/vfs/malformed", Fixture, NULL, fixture_setup, test_terrain_vfs_malformed,
	           fixture_teardown);
	g_test_add("/wod-biomes/map", Fixture, NULL, fixture_setup, test_biomes, fixture_teardown);
	g_test_add("/wod-biomes/sampler", Fixture, NULL, fixture_setup, test_biomes_sampler,
	           fixture_teardown);
	g_test_add("/wod-biomes/vfs/load", Fixture, NULL, fixture_setup, test_biomes_vfs, fixture_teardown);
	g_test_add("/wod-biomes/vfs/needs-det", Fixture, NULL, fixture_setup, test_biomes_vfs_refused,
	           fixture_teardown);
	g_test_add("/wod-biomes/vfs/malformed", Fixture, NULL, fixture_setup, test_biomes_vfs_malformed,
	           fixture_teardown);
	g_test_add("/wod-biomes/maquis", Fixture, NULL, fixture_setup, test_biomes_maquis, fixture_teardown);
	g_test_add("/wod-spawns/stream", Fixture, NULL, fixture_setup, test_spawns, fixture_teardown);
	return g_test_run();
}
