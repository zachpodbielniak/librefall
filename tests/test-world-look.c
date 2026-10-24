/*
 * test-world-look.c - M14 (U14.3) the world look: option mapping,
 * landforms in the terrain sampler (collision height == visual height,
 * tiles and towns unchanged), low-poly trees replacing tree billboards,
 * the shaded dungeon water, and the climate helpers (temperature, heat
 * haze, tree shapes, grass, shore foam)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Headless and hermetic: the synthetic overworld of lf_tl_make_overworld()
 * (no real ARENA2), G_TEST_OPTION_ISOLATE_DIRS.
 */

#include <librefall.h>
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-data.h"
#include "look/lf-world-look-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>

/* a wilderness pixel of the fixture and the fixture's town */
#define WILD_X  (50)
#define WILD_Y  (50)
#define DOCKS_X (100)
#define DOCKS_Y (200)

#define HDIM (LF_TERRAIN_HEIGHTMAP_DIM)

typedef struct {
	gchar        *root;
	gchar        *arena2;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfWoodsFile  *woods;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
} World;

/* the synthetic world; @tall_nature: nature records 1 x 3 m (trees) */
static void
world_open(
	World    *w,
	gboolean  tall_nature
){
	g_autofree gchar *woods = NULL;
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	g_autoptr(GError) error = NULL;

	w->root = g_dir_make_tmp("lf-world-look-XXXXXX", NULL);
	g_assert_nonnull(w->root);
	w->arena2 = lf_tl_make_overworld(w->root);
	if (tall_nature) {
		g_autoptr(GBytes) nature = NULL;
		g_autofree gchar *path = NULL;

		/* 40 x 120 texels: 1 x 3 engine units, a tree's shape */
		nature = lf_td_texture_archive(LF_TL_NATURE_RECORDS, 40, 120);
		path = g_build_filename(w->arena2, "TEXTURE.504", NULL);
		g_assert_true(g_file_set_contents(path, g_bytes_get_data(nature, NULL),
		                                  (gssize)g_bytes_get_size(nature), NULL));
	}
	w->vfs = lf_vfs_new(w->arena2);
	w->hooks = lf_hook_bus_new();
	w->assets = lf_assets_new(w->vfs, w->hooks);
	woods = g_build_filename(w->arena2, "WOODS.WLD", NULL);
	maps = g_build_filename(w->arena2, "MAPS.BSA", NULL);
	blocks = g_build_filename(w->arena2, "BLOCKS.BSA", NULL);
	w->woods = lf_woods_file_new_from_file(woods, &error);
	g_assert_no_error(error);
	w->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	w->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);
}

static void
world_close(World *w)
{
	g_clear_object(&w->blocks);
	g_clear_object(&w->maps);
	g_clear_object(&w->woods);
	g_clear_object(&w->assets);
	g_clear_object(&w->hooks);
	g_clear_object(&w->vfs);
	lf_td_rm_rf(w->root);
	g_free(w->arena2);
	g_free(w->root);
}

static LfTerrainSample *
sample_pixel(
	World   *w,
	gdouble  relief,
	gint     x,
	gint     y
){
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(GError) error = NULL;
	LfTerrainSample *sample;

	sampler = lf_terrain_sampler_new(w->woods, w->maps, w->blocks);
	lf_terrain_sampler_set_landform_relief(sampler, relief);
	g_assert_cmpfloat(lf_terrain_sampler_get_landform_relief(sampler), ==, relief);
	sample = lf_terrain_sampler_sample(sampler, x, y, &error);
	g_assert_no_error(error);
	g_assert_nonnull(sample);
	return sample;
}

/* ------------------------------------------------------------------ */
/* Options                                                              */

static void
test_options(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	LfWorldLookSettings s;

	/* distant terrain is on, and it turns the horizon ring on */
	lf_world_look_settings_from_config(config, &s);
	g_assert_true(s.distant_terrain && s.horizon_ring);
	g_assert_false(lf_world_look_settings_is_classic(&s));
	g_assert_cmpint(s.water, ==, LF_WATER_LOOK_CLASSIC);
	g_assert_cmpint(s.windows, ==, LF_WINDOW_LOOK_CLASSIC);
	g_assert_cmpint(s.trees, ==, LF_TREE_LOOK_CLASSIC);
	g_assert_false(s.heat_haze || s.landforms || s.grass);
	g_object_set(config, "video-distant-terrain", FALSE, NULL);
	lf_world_look_settings_from_config(config, &s);
	g_assert_true(lf_world_look_settings_is_classic(&s));
	g_assert_false(s.distant_terrain || s.horizon_ring);
	g_assert_cmpint(s.horizon_distance, ==, 8);
	g_assert_cmpfloat(s.landform_relief, ==, 10.0);
	g_assert_cmpfloat(lf_world_look_get_landform_relief(config), ==, 0.0);

	/* the YAML keys and nicks */
	g_assert_true(lf_config_set_from_string(config, "video.water", "shader", &error));
	g_assert_true(lf_config_set_from_string(config, "video.windows", "real", &error));
	g_assert_true(lf_config_set_from_string(config, "video.trees", "low-poly", &error));
	g_assert_true(lf_config_set_from_string(config, "video.heat-haze", "true", &error));
	g_assert_true(lf_config_set_from_string(config, "video.horizon-ring", "true", &error));
	g_assert_true(lf_config_set_from_string(config, "video.horizon-distance", "12", &error));
	g_assert_true(lf_config_set_from_string(config, "video.landforms", "true", &error));
	g_assert_true(lf_config_set_from_string(config, "video.landform-relief", "6.5", &error));
	g_assert_true(lf_config_set_from_string(config, "video.grass", "true", &error));
	g_assert_true(lf_config_set_from_string(config, "video.grass-density", "0.4", &error));
	g_assert_true(lf_config_set_from_string(config, "video.grass-distance", "30", &error));
	g_assert_no_error(error);
	lf_world_look_settings_from_config(config, &s);
	g_assert_false(lf_world_look_settings_is_classic(&s));
	g_assert_cmpint(s.water, ==, LF_WATER_LOOK_SHADER);
	g_assert_cmpint(s.windows, ==, LF_WINDOW_LOOK_REAL);
	g_assert_cmpint(s.trees, ==, LF_TREE_LOOK_LOW_POLY);
	g_assert_true(s.heat_haze && s.horizon_ring && s.landforms && s.grass);
	g_assert_cmpint(s.horizon_distance, ==, 12);
	g_assert_cmpfloat_with_epsilon(s.grass_density, 0.4, 1e-9);
	g_assert_cmpfloat_with_epsilon(s.grass_distance, 30.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(lf_world_look_get_landform_relief(config), 6.5, 1e-9);

	/* bad values are errors and change nothing */
	g_assert_false(lf_config_set_from_string(config, "video.water", "ocean", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "video.horizon-distance", "99", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	lf_world_look_settings_from_config(config, &s);
	g_assert_cmpint(s.water, ==, LF_WATER_LOOK_SHADER);
	g_assert_cmpint(s.horizon_distance, ==, 12);
}

/* ------------------------------------------------------------------ */
/* Landforms                                                            */

static void
test_landforms_sampler(void)
{
	World w;
	g_autoptr(LfTerrainSample) classic = NULL;
	g_autoptr(LfTerrainSample) detailed = NULL;
	g_autoptr(LfTerrainSample) again = NULL;
	g_autoptr(LfTerrainSample) town_classic = NULL;
	g_autoptr(LfTerrainSample) town_detailed = NULL;
	g_autoptr(LfTerrainSample) east = NULL;
	g_autoptr(LfTerrainSample) east_classic = NULL;
	const gfloat *hec;
	const gfloat *hc;
	const gfloat *hd;
	const gfloat *he;
	gsize n;
	gfloat scale;
	gfloat max_diff;
	gsize i;
	gint y;
	LfTerrainRect rect;

	world_open(&w, FALSE);
	classic = sample_pixel(&w, 0.0, WILD_X, WILD_Y);
	detailed = sample_pixel(&w, 10.0, WILD_X, WILD_Y);
	again = sample_pixel(&w, 10.0, WILD_X, WILD_Y);

	/* deterministic */
	hd = lf_terrain_sample_get_heights(detailed, &n);
	g_assert_cmpuint(n, ==, (gsize)HDIM * HDIM);
	g_assert_cmpmem(hd, n * sizeof(gfloat), lf_terrain_sample_get_heights(again, NULL), n * sizeof(gfloat));

	/* the wilderness gains relief within the relief (normalised units) */
	hc = lf_terrain_sample_get_heights(classic, NULL);
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(detailed);
	max_diff = 0.0f;
	for (i = 0; i < n; i++) {
		gfloat d = fabsf(hd[i] - hc[i]) * scale;

		g_assert_cmpfloat(d, <=, 10.0f + 1e-3f);
		max_diff = MAX(max_diff, d);
		/* never under the sea floor */
		g_assert_cmpfloat(hd[i], >=, LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT - 1e-6f);
	}
	g_assert_cmpfloat(max_diff, >, 1.0f);

	/* gameplay data is the classic one: the same ground tiles */
	g_assert_cmpmem(lf_terrain_sample_get_tilemap(classic, NULL), (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM,
	                lf_terrain_sample_get_tilemap(detailed, NULL), (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);

	/* the detail continues across the pixel edge exactly as the classic
	 * heights do (no new seam) */
	east = sample_pixel(&w, 10.0, WILD_X + 1, WILD_Y);
	east_classic = sample_pixel(&w, 0.0, WILD_X + 1, WILD_Y);
	he = lf_terrain_sample_get_heights(east, NULL);
	hec = lf_terrain_sample_get_heights(east_classic, NULL);
	for (y = 0; y < HDIM; y++) {
		gfloat seam_classic = fabsf(hc[y * HDIM + HDIM - 1] - hec[y * HDIM]);
		gfloat seam = fabsf(hd[y * HDIM + HDIM - 1] - he[y * HDIM]);

		g_assert_cmpfloat(seam, <=, seam_classic + 1e-5f);
	}

	/* a town: the same average height, the same tiles, flat as before */
	town_classic = sample_pixel(&w, 0.0, DOCKS_X, DOCKS_Y);
	town_detailed = sample_pixel(&w, 10.0, DOCKS_X, DOCKS_Y);
	g_assert_nonnull(lf_terrain_sample_get_location(town_detailed));
	g_assert_cmpfloat(lf_terrain_sample_get_average_height(town_classic), ==,
	                  lf_terrain_sample_get_average_height(town_detailed));
	g_assert_cmpmem(lf_terrain_sample_get_tilemap(town_classic, NULL), (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM,
	                lf_terrain_sample_get_tilemap(town_detailed, NULL), (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	lf_terrain_sample_get_location_rect(town_detailed, &rect);
	{
		gfloat u;
		gfloat v;

		/* the middle of the location rectangle (tile units) */
		u = (rect.x_min + rect.x_max) * 0.5f / (gfloat)LF_TERRAIN_TILEMAP_DIM;
		v = (rect.y_min + rect.y_max) * 0.5f / (gfloat)LF_TERRAIN_TILEMAP_DIM;
		g_assert_cmpfloat_with_epsilon(lf_terrain_sample_sample_height(town_detailed, u, v),
		                               lf_terrain_sample_sample_height(town_classic, u, v), 1e-3f);
	}

	/* out of range is clamped, not an error */
	{
		g_autoptr(LfTerrainSampler) sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);

		lf_terrain_sampler_set_landform_relief(sampler, 500.0);
		g_assert_cmpfloat(lf_terrain_sampler_get_landform_relief(sampler), ==, LF_TERRAIN_MAX_LANDFORM_RELIEF);
		lf_terrain_sampler_set_landform_relief(sampler, NAN);
		g_assert_cmpfloat(lf_terrain_sampler_get_landform_relief(sampler), ==, 0.0);
	}
	world_close(&w);
}

/* the ground the player walks on is the terrain that is drawn */
static void
test_landforms_collision_matches_visual(void)
{
	World w;
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	gfloat start[3];
	gfloat origin[3];
	gfloat offset;
	gboolean first;
	gint i;
	gint j;

	world_open(&w, FALSE);
	g_object_set(config, "world-view-distance", 1, "video-landforms", TRUE, "video-landform-relief", 12.0, NULL);
	overworld = lf_overworld_new(config, w.hooks, w.assets, w.woods, w.maps, w.blocks);
	g_assert_cmpfloat(lf_terrain_sampler_get_landform_relief(lf_overworld_get_sampler(overworld)), ==, 12.0);
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, WILD_X, WILD_Y, start, &error));
	g_assert_no_error(error);

	/* the visual heights: the sample the terrain chunk was made of */
	sample = lf_terrain_sampler_sample(lf_overworld_get_sampler(overworld), WILD_X, WILD_Y, &error);
	g_assert_no_error(error);
	lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(overworld), WILD_X, WILD_Y, origin);

	/* at every 8th heightmap vertex the collision ground (what the
	 * motor stands on) equals the sample's height, up to the constant
	 * floating-origin offset */
	first = TRUE;
	offset = 0.0f;
	for (j = 1; j < HDIM - 1; j += 8) {
		for (i = 1; i < HDIM - 1; i += 8) {
			gfloat u = (gfloat)i / (gfloat)(HDIM - 1);
			gfloat v = (gfloat)j / (gfloat)(HDIM - 1);
			gfloat x = origin[0] + u * LF_TERRAIN_SIZE;
			gfloat z = origin[2] - v * LF_TERRAIN_SIZE;
			gfloat ground;
			gfloat visual;

			g_assert_true(lf_overworld_get_ground_height(overworld, x, z, &ground));
			visual = lf_terrain_sample_sample_height(sample, u, v);
			if (first) {
				offset = ground - visual;
				first = FALSE;
			}
			g_assert_cmpfloat_with_epsilon(ground - visual, offset, 2e-3f);
		}
	}
	/* the start position is on that ground */
	{
		gfloat ground;

		g_assert_true(lf_overworld_get_ground_height(overworld, start[0], start[2], &ground));
		g_assert_cmpfloat_with_epsilon(start[1], ground, 1e-3f);
	}
	world_close(&w);
}

/* ------------------------------------------------------------------ */
/* Low-poly trees                                                       */

static void
test_trees_replace_billboards(void)
{
	World w;
	g_autoptr(LfConfig) classic_config = lf_config_new();
	g_autoptr(LfConfig) tree_config = lf_config_new();
	g_autoptr(LfOverworld) classic = NULL;
	g_autoptr(LfOverworld) trees = NULL;
	g_autoptr(GError) error = NULL;
	gfloat start[3];
	guint classic_flats;
	guint tree_flats;
	guint n_trees;

	world_open(&w, TRUE);
	g_object_set(classic_config, "world-view-distance", 1, NULL);
	g_object_set(tree_config, "world-view-distance", 1, "video-trees", LF_TREE_LOOK_LOW_POLY, NULL);
	classic = lf_overworld_new(classic_config, w.hooks, w.assets, w.woods, w.maps, w.blocks);
	trees = lf_overworld_new(tree_config, w.hooks, w.assets, w.woods, w.maps, w.blocks);
	g_assert_true(lf_overworld_start_at_map_pixel(classic, WILD_X, WILD_Y, start, &error));
	g_assert_true(lf_overworld_start_at_map_pixel(trees, WILD_X, WILD_Y, start, &error));
	g_assert_no_error(error);

	classic_flats = lf_overworld_get_flat_count(classic);
	tree_flats = lf_overworld_get_flat_count(trees);
	n_trees = lf_world_look_get_tree_count(lf_overworld_get_world_look(trees));
	/* every tall nature billboard became a tree, nothing else changed */
	g_assert_cmpuint(classic_flats, >, 0);
	g_assert_cmpuint(n_trees, ==, classic_flats);
	g_assert_cmpuint(tree_flats, ==, 0);
	g_assert_cmpuint(lf_world_look_get_tree_count(lf_overworld_get_world_look(classic)), ==, 0);
	world_close(&w);

	/* short nature (the fixture's 0.2 x 0.4 records) stays billboards */
	world_open(&w, FALSE);
	{
		g_autoptr(LfOverworld) small = NULL;

		small = lf_overworld_new(tree_config, w.hooks, w.assets, w.woods, w.maps, w.blocks);
		g_assert_true(lf_overworld_start_at_map_pixel(small, WILD_X, WILD_Y, start, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_world_look_get_tree_count(lf_overworld_get_world_look(small)), ==, 0);
		g_assert_cmpuint(lf_overworld_get_flat_count(small), >, 0);
	}
	world_close(&w);
}

static void
test_tree_rules(void)
{
	guint32 seed;
	guint palms;
	guint conifers;

	g_assert_true(lf_world_look_is_tree(1.0f, 3.0f));
	g_assert_true(lf_world_look_is_tree(3.5f, 3.2f));     /* a broad crown */
	g_assert_false(lf_world_look_is_tree(1.0f, 2.2f));    /* too low: a bush */
	g_assert_false(lf_world_look_is_tree(6.0f, 3.0f));    /* a wide thicket */
	g_assert_false(lf_world_look_is_tree(0.0f, 5.0f));
	g_assert_false(lf_world_look_is_tree(1.0f, NAN));

	palms = 0;
	conifers = 0;
	for (seed = 0; seed < 4000; seed += 7) {
		LrgTreeShape desert = lf_world_look_tree_shape(224, FALSE, seed);
		LrgTreeShape mountain = lf_world_look_tree_shape(226, FALSE, seed);

		g_assert_true(desert == LRG_TREE_SHAPE_PALM || desert == LRG_TREE_SHAPE_DEAD ||
		              desert == LRG_TREE_SHAPE_SHRUB);
		g_assert_true(mountain == LRG_TREE_SHAPE_CONIFER || mountain == LRG_TREE_SHAPE_DEAD);
		palms += desert == LRG_TREE_SHAPE_PALM;
		conifers += mountain == LRG_TREE_SHAPE_CONIFER;
		/* no leaves in winter */
		g_assert_cmpint(lf_world_look_tree_shape(231, TRUE, seed), !=, LRG_TREE_SHAPE_BROADLEAF);
		/* the same seed, the same tree */
		g_assert_cmpint(lf_world_look_tree_shape(231, FALSE, seed), ==, lf_world_look_tree_shape(231, FALSE, seed));
	}
	g_assert_cmpuint(palms, >, 300);
	g_assert_cmpuint(conifers, >, 450);
}

/* ------------------------------------------------------------------ */
/* Heat haze, grass, shore                                              */

static void
test_temperature_and_haze(void)
{
	gdouble desert_noon;
	gdouble desert_night;
	gdouble mountain_noon;
	gdouble rain;

	desert_noon = lf_world_look_air_temperature(225, 14, 0, LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SUNNY);
	desert_night = lf_world_look_air_temperature(225, 2, 0, LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SUNNY);
	mountain_noon = lf_world_look_air_temperature(226, 14, 0, LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_SUNNY);
	rain = lf_world_look_air_temperature(225, 14, 0, LF_WORLD_SEASON_SUMMER, LF_WEATHER_TYPE_RAIN);
	g_assert_cmpfloat_with_epsilon(desert_noon, 36.0 + 7.0 + 4.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(desert_night, 36.0 - 7.0 + 4.0, 1e-9);
	g_assert_cmpfloat(mountain_noon, <, LF_WORLD_LOOK_HAZE_TEMPERATURE);
	g_assert_cmpfloat(rain, <, desert_noon);
	g_assert_cmpfloat(lf_world_look_air_temperature(231, 14, 0, LF_WORLD_SEASON_WINTER, LF_WEATHER_TYPE_SNOW),
	                  <, 5.0);

	/* hot desert afternoon: full haze; night: none; mountains: none */
	g_assert_cmpfloat_with_epsilon(lf_world_look_heat_haze_amount(desert_noon, 1.0), 1.0, 1e-9);
	g_assert_cmpfloat(lf_world_look_heat_haze_amount(desert_noon, 0.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_heat_haze_amount(mountain_noon, 1.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_heat_haze_amount(LF_WORLD_LOOK_HAZE_TEMPERATURE + 5.0, 1.0), ==, 0.5);
	g_assert_cmpfloat(lf_world_look_heat_haze_amount(NAN, 1.0), ==, 0.0);
}

static void
test_felt_haze(void)
{
	/* survival's felt temperature: none below warm, full at hot, by day only */
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(0.0, 1.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(LF_WORLD_LOOK_HAZE_FELT, 1.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(LF_WORLD_LOOK_HAZE_FELT + 10.0, 1.0), ==, 0.5);
	g_assert_cmpfloat_with_epsilon(lf_world_look_felt_haze_amount(30.0, 1.0), 1.0, 1e-9);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(50.0, 1.0), ==, 1.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(30.0, 0.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(-30.0, 1.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(NAN, 1.0), ==, 0.0);
	g_assert_cmpfloat(lf_world_look_felt_haze_amount(30.0, NAN), ==, 0.0);
}

static void
test_felt_haze_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfWorldLook) look = NULL;
	LfSurvival *survival;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	look = lf_world_look_new(world.config);
	survival = lf_survival_get_for_session(session);
	g_assert_nonnull(survival);

	/* survival off: the air model drives the haze */
	lf_survival_set_enabled(survival, FALSE);
	lf_world_look_prepare(look, session);
	g_assert_false(lf_world_look_uses_felt_temperature(look));
	g_assert_cmpfloat(lf_world_look_get_felt_temperature(look), ==, 0.0);

	/* survival on: the felt temperature is read, whatever the air says */
	lf_survival_set_enabled(survival, TRUE);
	lf_survival_set_value(survival, LF_SURVIVAL_NEED_TEMPERATURE, 34.0);
	lf_world_look_prepare(look, session);
	g_assert_true(lf_world_look_uses_felt_temperature(look));
	g_assert_cmpfloat_with_epsilon(lf_world_look_get_felt_temperature(look),
	                               lf_survival_get_value(survival, LF_SURVIVAL_NEED_TEMPERATURE), 1e-9);

	/* no session: nothing used */
	lf_world_look_prepare(look, NULL);
	g_assert_false(lf_world_look_uses_felt_temperature(look));
	lf_ts_world_teardown(&world);
}

static void
test_grass_and_shore(void)
{
	g_autofree guint8 *tiles = g_new0(guint8, (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	gint c;
	gint r;

	g_assert_cmpfloat(lf_world_look_grass_density(231, FALSE, LF_TERRAIN_TILE_GRASS), ==, 1.0f);
	g_assert_cmpfloat(lf_world_look_grass_density(231, TRUE, LF_TERRAIN_TILE_GRASS), ==, 0.0f);
	g_assert_cmpfloat(lf_world_look_grass_density(231, FALSE, LF_TERRAIN_TILE_DIRT), ==, 0.0f);
	g_assert_cmpfloat(lf_world_look_grass_density(224, FALSE, LF_TERRAIN_TILE_GRASS), <,
	                  lf_world_look_grass_density(228, FALSE, LF_TERRAIN_TILE_GRASS));
	g_assert_cmpfloat(lf_world_look_grass_density(223, FALSE, LF_TERRAIN_TILE_GRASS), ==, 0.0f);

	/* land (grass) west of column 64, water east of it */
	for (r = 0; r < LF_TERRAIN_TILEMAP_DIM; r++)
		for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++)
			tiles[r * LF_TERRAIN_TILEMAP_DIM + c] = c < 64 ? LF_TERRAIN_TILE_GRASS : LF_TERRAIN_TILE_WATER;
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 10, 5), ==, 0.0f);   /* land */
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 64, 5), ==, 1.0f);   /* the beach */
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 65, 5), <, 1.0f);
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 65, 5), >, 0.0f);
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 66, 5), <, lf_world_look_shore_factor(tiles, 65, 5));
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, 100, 5), ==, 0.0f);  /* open sea */
	g_assert_cmpfloat(lf_world_look_shore_factor(tiles, -5, 500), ==, 0.0f); /* clamped */
}

/* ------------------------------------------------------------------ */
/* The shaded dungeon water and the look's lifetime                     */

static void
test_shaded_dungeon_water(void)
{
	g_autoptr(LfWaterRenderer) renderer = lf_water_renderer_new();
	g_autoptr(LfWater) water = lf_water_new();
	g_autoptr(GError) error = NULL;
	LrgWaterSurface *surface;
	const gfloat *foam;
	guint n;

	lf_water_add_region(water, 0.0f, 0.0f, 6.0f, 3.0f, -1.0f, 1);
	lf_water_add_region(water, 10.0f, 0.0f, 11.5f, 1.5f, -2.0f, 1);
	g_assert_null(lf_water_renderer_get_shaded(renderer));
	g_assert_true(lf_water_renderer_build_shaded(renderer, water, &error));
	g_assert_no_error(error);
	surface = lf_water_renderer_get_shaded(renderer);
	g_assert_nonnull(surface);
	g_assert_cmpuint(lrg_water_surface_get_patch_count(surface), ==, 2);
	/* 6 x 3 at 0.75: 8 x 4 cells */
	foam = lrg_water_surface_get_patch_foam(surface, 0, &n);
	g_assert_cmpuint(n, ==, 9 * 5);
	/* foam at the walls, none in the middle */
	g_assert_cmpfloat(foam[0], ==, 1.0f);
	g_assert_cmpfloat(foam[2 * 9 + 4], <, 0.1f);
	/* calm: a third of the default waves */
	g_assert_cmpfloat(lrg_water_surface_get_max_height(surface), <, 0.1f);

	/* the gaps unit: the sea's surface region is the world look's open sea,
	 * not a pool of the renderer's */
	lf_water_add_region(water, -400.0f, -400.0f, 400.0f, 400.0f, 0.0f, LF_SEA_SURFACE_LEVEL);
	g_assert_true(lf_water_renderer_build_shaded(renderer, water, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_water_surface_get_patch_count(surface), ==, 2);

	/* rebuilt from nothing: no patches */
	g_assert_true(lf_water_renderer_build_shaded(renderer, NULL, &error));
	g_assert_cmpuint(lrg_water_surface_get_patch_count(surface), ==, 0);
}

static void
test_look_lifetime(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfWorldLook) look = lf_world_look_new(config);
	LfWorldLookSettings s;

	/* no session: no haze, nothing counted, the reach is the view's */
	lf_world_look_prepare(look, NULL);
	g_assert_cmpfloat(lf_world_look_get_heat_haze(look), ==, 0.0);
	g_assert_true(lrg_heat_haze_is_identity(lf_world_look_get_heat_haze_effect(look)));
	g_assert_cmpuint(lf_world_look_get_grass_count(look), ==, 0);
	g_assert_cmpuint(lf_world_look_get_water_vertex_count(look), ==, 0);
	g_assert_cmpuint(lf_world_look_get_horizon_vertex_count(look), ==, 0);
	g_object_set(config, "video-distant-terrain", FALSE, NULL);
	g_assert_cmpfloat(lf_world_look_get_horizon_reach(look, 2000.0f), ==, 2000.0f);

	/* the ring reaches its distance beyond the streamed terrain */
	g_object_set(config, "video-horizon-ring", TRUE, "video-horizon-distance", 4, NULL);
	g_assert_cmpfloat_with_epsilon(lf_world_look_get_horizon_reach(look, 2000.0f),
	                               2000.0f - LF_TERRAIN_SIZE * 0.5f + 4.0f * LF_TERRAIN_SIZE, 1e-3f);
	lf_world_look_prepare(look, NULL);
	lf_world_look_get_settings(look, &s);
	g_assert_true(s.horizon_ring);
	/* unloading what was never loaded is harmless */
	lf_world_look_pixel_unloaded(look, 3, 4);
	lf_world_look_release_gpu(look);

	/* distant terrain is the ring, reached the same way */
	g_object_set(config, "video-horizon-ring", FALSE, "video-distant-terrain", TRUE, NULL);
	g_assert_cmpfloat_with_epsilon(lf_world_look_get_horizon_reach(look, 2000.0f),
	                               2000.0f - LF_TERRAIN_SIZE * 0.5f + 4.0f * LF_TERRAIN_SIZE, 1e-3f);
	lf_world_look_get_settings(look, &s);
	g_assert_true(s.distant_terrain && s.horizon_ring);
}

/* gaps G8: river beds hold water: a pixel the channel crosses has levels
 * in the channel, wet cells whose water stands over the ground, none in
 * the dry land; no levels without river beds */
static void
test_river_water(void)
{
	World w;
	gboolean found;
	gint px;
	gint py;

	world_open(&w, FALSE);
	found = FALSE;
	for (py = WILD_Y - 3; py <= WILD_Y + 3 && !found; py++) {
		for (px = WILD_X - 3; px <= WILD_X + 3 && !found; px++) {
			g_autoptr(LfTerrainSampler) sampler = NULL;
			g_autoptr(LfTerrainSample) sample = NULL;
			g_autoptr(LfTerrainSample) dry = NULL;
			g_autoptr(GError) error = NULL;
			g_autofree gfloat *y = NULL;
			g_autofree guint8 *cells = NULL;
			const gfloat *levels;
			const gfloat *heights;
			gfloat scale;
			guint wet;
			guint checked;
			gint k;
			gint c;

			sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);
			dry = lf_terrain_sampler_sample(sampler, px, py, &error);
			g_assert_no_error(error);
			g_assert_null(lf_terrain_sample_get_river_water(dry));
			lf_terrain_sampler_set_river_depth(sampler, 8.0);
			sample = lf_terrain_sampler_sample(sampler, px, py, &error);
			g_assert_no_error(error);
			levels = lf_terrain_sample_get_river_water(sample);
			if (levels == NULL)
				continue;
			wet = lf_world_look_river_water(sample, &y, &cells);
			if (wet == 0)
				continue;
			found = TRUE;
			heights = lf_terrain_sample_get_heights(sample, NULL);
			scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
			/* every wet cell (draw order: rows from the north) has its
			 * corners in the channel and water over the ground at one */
			checked = 0;
			for (k = 0; k < LF_TERRAIN_TILEMAP_DIM; k++) {
				for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++) {
					gsize at;
					gboolean above;
					gint corner;

					if (cells[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] == 0)
						continue;
					above = FALSE;
					for (corner = 0; corner < 4; corner++) {
						gint ck = k + corner / 2;
						gint cc = c + corner % 2;

						at = (gsize)(HDIM - 1 - ck) * HDIM + (gsize)cc;
						g_assert_false(isnan(levels[at]));
						g_assert_cmpfloat_with_epsilon(y[(gsize)ck * HDIM + cc],
						                               levels[at] * scale, 1e-3f);
						above = above || (levels[at] - heights[at]) * scale > 0.05f;
					}
					g_assert_true(above);
					checked++;
				}
			}
			g_assert_cmpuint(checked, ==, wet);
			/* a beds' water does not cover the whole pixel */
			g_assert_cmpuint(wet, <, (guint)(LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM));
		}
	}
	g_assert_true(found);
	world_close(&w);
}

/* gaps G8: streams run down a ramp to the sea: every stream pixel's
 * compass bits are matched by its neighbour's, and a stream reaches the
 * coast; the build is deterministic */
static void
test_streams_build(void)
{
	static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	static const guint8 BIT[8] = { LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
	                               LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW };
	World w;
	g_autofree guint8 *masks = NULL;
	g_autofree guint8 *again = NULL;
	guint streams;
	guint at_coast;
	gint x;
	gint y;

	world_open(&w, FALSE);
	/* the fixture's height map flat sea, and a ramp rising two steps a
	 * pixel east of x = 20 in a band of rows */
	for (y = 0; y < LF_TL_WOODS_HEIGHT; y++)
		for (x = 0; x < LF_TL_WOODS_WIDTH; x++)
			lf_woods_file_set_height_value(w.woods, x, y,
			                               (guint8)(x > 20 && y > 100 && y < 200 ? (x - 20) * 2 : 0));
	masks = lf_terrain_streams_build(w.woods, &streams);
	g_assert_nonnull(masks);
	g_assert_cmpuint(streams, >, 0);
	at_coast = 0;
	for (y = 1; y < LF_MAP_PIXEL_HEIGHT - 1; y++) {
		for (x = 1; x < LF_MAP_PIXEL_WIDTH - 1; x++) {
			guint8 m = masks[(gsize)y * LF_MAP_PIXEL_WIDTH + x];
			gint d;

			for (d = 0; d < 8; d++) {
				if ((m & BIT[d]) == 0)
					continue;
				/* the neighbour links back */
				g_assert_cmpuint(masks[(gsize)(y + DY[d]) * LF_MAP_PIXEL_WIDTH + x + DX[d]] &
				                 BIT[(d + 4) % 8], !=, 0);
			}
			if (m != 0 && lf_woods_file_get_height_value(w.woods, x, y) <= LF_ROADS_WATER_HEIGHT)
				at_coast++;
		}
	}
	g_assert_cmpuint(at_coast, >, 0);
	again = lf_terrain_streams_build(w.woods, NULL);
	g_assert_cmpmem(masks, LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT, again,
	                LF_MAP_PIXEL_WIDTH * LF_MAP_PIXEL_HEIGHT);
	world_close(&w);
}

/* gaps G8: water tiles above the sea are drawn on their ground: a stream
 * painted over a hillside (travel.streams) gives raised water cells at
 * the tiles' own height; the sea's tiles do not.  pack-finish: each
 * vertex stands 5 cm over the highest ground of the raised cells around
 * it, so no corner of a wet cell is above its water (along either
 * diagonal), and a vertex a river set keeps its level */
static void
test_raised_water(void)
{
	World w;
	gint x;
	gint y;
	guint total;

	world_open(&w, FALSE);
	/* a hillside band crossed by the streams' sources */
	for (y = 0; y < LF_TL_WOODS_HEIGHT; y++)
		for (x = 0; x < LF_TL_WOODS_WIDTH; x++)
			lf_woods_file_set_height_value(w.woods, x, y,
			                               (guint8)(x > 20 && y > 30 && y < 120 ? (x - 20) * 2 : 0));
	total = 0;
	for (y = 31; y < 119 && total == 0; y++) {
		for (x = 30; x < 100 && total == 0; x++) {
			g_autoptr(LfTerrainSampler) sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);
			g_autoptr(LfTerrainSample) sample = NULL;
			g_autoptr(GError) error = NULL;
			g_autofree gfloat *wy = NULL;
			g_autofree guint8 *cells = NULL;
			const gfloat *heights;
			gfloat scale;
			gint corner;
			gint k;
			gint c;

			lf_terrain_sampler_set_streams(sampler, TRUE);
			sample = lf_terrain_sampler_sample(sampler, x, y, &error);
			g_assert_no_error(error);
			total = lf_world_look_raised_water(sample, &wy, &cells);
			if (total == 0)
				continue;
			heights = lf_terrain_sample_get_heights(sample, NULL);
			scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
			for (k = 0; k < LF_TERRAIN_TILEMAP_DIM; k++) {
				for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++) {
					if (cells[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] == 0)
						continue;
					/* the water over every corner's ground, above the sea */
					for (corner = 0; corner < 4; corner++) {
						gint ck = k + corner / 2;
						gint cc = c + corner % 2;
						gint ok;
						gint oc;
						gfloat highest;

						g_assert_cmpfloat(wy[(gsize)ck * HDIM + cc], >,
						                  LF_TERRAIN_OCEAN_ELEVATION *
						                  lf_terrain_sample_get_terrain_scale(sample));
						/* no ground of the cell above any of its water */
						for (ok = 0; ok < 2; ok++)
							for (oc = 0; oc < 2; oc++)
								g_assert_cmpfloat(heights[(gsize)(HDIM - 1 - (k + ok)) * HDIM + c + oc] *
								                  scale + 0.049f, <=, wy[(gsize)ck * HDIM + cc]);
						/* and the vertex no higher than the highest ground of
						 * the wet cells around it, 5 cm over */
						highest = -G_MAXFLOAT;
						for (ok = ck - 1; ok <= ck; ok++)
							for (oc = cc - 1; oc <= cc; oc++) {
								gint a;
								gint b2;

								if (ok < 0 || oc < 0 || ok >= LF_TERRAIN_TILEMAP_DIM ||
								    oc >= LF_TERRAIN_TILEMAP_DIM ||
								    cells[(gsize)ok * LF_TERRAIN_TILEMAP_DIM + oc] == 0)
									continue;
								for (a = 0; a < 2; a++)
									for (b2 = 0; b2 < 2; b2++)
										highest = MAX(highest,
										              heights[(gsize)(HDIM - 1 - (ok + a)) * HDIM +
										                      oc + b2] * scale);
							}
						g_assert_cmpfloat_with_epsilon(wy[(gsize)ck * HDIM + cc], highest + 0.05f,
						                               1e-3f);
					}
				}
			}
		}
	}
	g_assert_cmpuint(total, >, 0);
	world_close(&w);
}


/* pack-behaviours: the raised water of a stream on a hillside becomes
 * water volumes (lf_world_look_fill_inland_water()): every wet cell's
 * area is water at the level drawn there (its corners' mean and the
 * drawn lift), above its ground, a row's cells of one level merged; the
 * regions stay inside the pixel, meet its neighbour's edge to edge, and
 * nothing is wet where the pixel has no water */
static void
test_inland_water_volumes(void)
{
	World w;
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfWorldLook) look = NULL;
	g_autoptr(LfWater) water = NULL;
	g_autoptr(LfTerrainSample) found = NULL;
	const gdouble origin[3] = { 0.0, 0.0, 0.0 };
	gint fx;
	gint fy;
	gint x;
	gint y;
	guint regions;
	guint i;
	guint probes;

	world_open(&w, FALSE);
	for (y = 0; y < LF_TL_WOODS_HEIGHT; y++)
		for (x = 0; x < LF_TL_WOODS_WIDTH; x++)
			lf_woods_file_set_height_value(w.woods, x, y,
			                               (guint8)(x > 20 && y > 30 && y < 120 ? (x - 20) * 2 : 0));
	/* the first pixel of the band with raised water */
	fx = -1;
	fy = -1;
	for (y = 31; y < 119 && found == NULL; y++) {
		for (x = 30; x < 100 && found == NULL; x++) {
			g_autoptr(LfTerrainSampler) sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);
			g_autoptr(LfTerrainSample) sample = NULL;
			g_autoptr(GError) error = NULL;
			g_autofree gfloat *wy = NULL;
			g_autofree guint8 *cells = NULL;

			lf_terrain_sampler_set_streams(sampler, TRUE);
			sample = lf_terrain_sampler_sample(sampler, x, y, &error);
			g_assert_no_error(error);
			if (lf_world_look_raised_water(sample, &wy, &cells) > 0) {
				found = (LfTerrainSample *)g_steal_pointer(&sample);
				fx = x;
				fy = y;
			}
		}
	}
	g_assert_nonnull(found);

	look = lf_world_look_new(config);
	lf_world_look_pixel_loaded(look, fx, fy, found);
	water = lf_water_new();
	/* nothing outside the pixel */
	g_assert_cmpuint(lf_world_look_fill_inland_water(look, water, origin, 0.0, 0.0, 10.0, 10.0,
	                                                 LF_WATER_INLAND_LEVEL), ==, 0);
	regions = lf_world_look_fill_inland_water(look, water, origin, (gdouble)fx * LF_TERRAIN_SIZE,
	                                          (gdouble)fy * LF_TERRAIN_SIZE, (gdouble)(fx + 1) * LF_TERRAIN_SIZE,
	                                          (gdouble)(fy + 1) * LF_TERRAIN_SIZE, LF_WATER_INLAND_LEVEL);
	g_assert_cmpuint(regions, >, 0);
	g_assert_cmpuint(lf_water_count_level(water, LF_WATER_INLAND_LEVEL), ==, regions);
	probes = 0;
	{
		const gfloat *heights;
		gfloat scale;

		heights = lf_terrain_sample_get_heights(found, NULL);
		scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(found);
		for (i = 0; i < lf_water_get_region_count(water); i++) {
			gfloat bounds[4];
			gfloat surface;
			gfloat probe[3];
			gfloat got;
			gint level;
			gint c;
			gint k;
			gint corner;

			g_assert_true(lf_water_get_region(water, i, bounds, &surface, &level));
			g_assert_cmpint(level, ==, LF_WATER_INLAND_LEVEL);
			/* inside the pixel, whole cells */
			g_assert_cmpfloat(bounds[0], >=, (gfloat)fx * LF_TERRAIN_SIZE - 1e-2f);
			g_assert_cmpfloat(bounds[2], <=, (gfloat)(fx + 1) * LF_TERRAIN_SIZE + 1e-2f);
			g_assert_cmpfloat(bounds[1], >=, (gfloat)fy * LF_TERRAIN_SIZE - 1e-2f);
			g_assert_cmpfloat(bounds[3], <=, (gfloat)(fy + 1) * LF_TERRAIN_SIZE + 1e-2f);
			g_assert_cmpfloat_with_epsilon(bounds[3] - bounds[1], LF_TERRAIN_TILE_SIZE, 1e-2f);
			/* the first cell of the run: ground under the water (all of a
			 * wet cell's corners; the lowest of a shore cell's, pack-close) */
			c = (gint)lroundf((bounds[0] - (gfloat)fx * LF_TERRAIN_SIZE) / LF_TERRAIN_TILE_SIZE);
			k = (gint)lroundf((bounds[1] - (gfloat)fy * LF_TERRAIN_SIZE) / LF_TERRAIN_TILE_SIZE);
			{
				gfloat low = G_MAXFLOAT;

				for (corner = 0; corner < 4; corner++)
					low = MIN(low, heights[(gsize)(HDIM - 1 - (k + corner / 2)) * HDIM + c + corner % 2] * scale);
				g_assert_cmpfloat(low, <, surface);
			}
			/* the water at the cell's middle is this region's */
			probe[0] = bounds[0] + 0.5f * LF_TERRAIN_TILE_SIZE;
			probe[1] = 0.0f;
			probe[2] = bounds[1] + 0.5f * LF_TERRAIN_TILE_SIZE;
			g_assert_true(lf_water_get_surface(water, probe, &got));
			g_assert_cmpfloat(got, >=, surface - 1e-4f);
			probes++;
		}
	}
	g_assert_cmpuint(probes, ==, regions);
	/* pack-close: the volume reaches into the shore: dry cells beside wet
	 * ones whose ground dips under their water, at their level */
	{
		g_autofree gfloat *wy = NULL;
		g_autofree guint8 *cells = NULL;
		g_autofree gfloat *levels = NULL;
		const gfloat *heights;
		gfloat scale;
		guint shore;
		guint wet_cells;
		gint k;
		gint c;

		(void)lf_world_look_river_water(found, &wy, &cells);
		(void)lf_world_look_raised_water(found, &wy, &cells);
		/* a stream's raised tiles reach into their banks only within a
		 * river bed's depth */
		levels = lf_world_look_volume_levels(found, wy, cells, cells);
		g_assert_nonnull(levels);
		heights = lf_terrain_sample_get_heights(found, NULL);
		scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(found);
		shore = 0;
		wet_cells = 0;
		for (k = 0; k < LF_TERRAIN_TILEMAP_DIM; k++) {
			for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++) {
				gfloat level = levels[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c];
				gfloat low;
				gint corner;

				if (cells[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] != 0) {
					wet_cells++;
					continue;
				}
				if (isnan(level))
					continue;
				shore++;
				low = G_MAXFLOAT;
				for (corner = 0; corner < 4; corner++)
					low = MIN(low, heights[(gsize)(HDIM - 1 - (k + corner / 2)) * HDIM + c + corner % 2] * scale);
				g_assert_cmpfloat(low, <, level);
				g_assert_cmpfloat(level - low, <=, LF_INLAND_SHORE_DEPTH);
			}
		}
		g_test_message("inland water: a stream's %u wet cell(s), %u shore cell(s)", wet_cells, shore);
		g_assert_cmpuint(regions, >, 0);
	}

	/* a river's water reaches into its banks: dry cells beside the
	 * channel whose ground dips under its water, at its level */
	{
		gint px;
		gint py;
		guint shore;

		shore = 0;
		for (py = WILD_Y - 3; py <= WILD_Y + 3 && shore == 0; py++) {
			for (px = WILD_X - 3; px <= WILD_X + 3 && shore == 0; px++) {
				g_autoptr(LfTerrainSampler) sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);
				g_autoptr(LfTerrainSample) river = NULL;
				g_autoptr(GError) error = NULL;
				g_autofree gfloat *ry = NULL;
				g_autofree guint8 *rcells = NULL;
				g_autofree guint8 *channel = NULL;
				g_autofree gfloat *levels = NULL;
				const gfloat *heights;
				gfloat scale;
				gint k;
				gint c;

				lf_terrain_sampler_set_river_depth(sampler, 8.0);
				river = lf_terrain_sampler_sample(sampler, px, py, &error);
				g_assert_no_error(error);
				if (lf_world_look_river_water(river, &ry, &rcells) == 0)
					continue;
				channel = (guint8 *)g_memdup2(rcells, (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
				levels = lf_world_look_volume_levels(river, ry, rcells, channel);
				heights = lf_terrain_sample_get_heights(river, NULL);
				scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(river);
				for (k = 0; k < LF_TERRAIN_TILEMAP_DIM; k++) {
					for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++) {
						gfloat level = levels[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c];
						gfloat low;
						gint corner;

						if (rcells[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] != 0 || isnan(level))
							continue;
						shore++;
						low = G_MAXFLOAT;
						for (corner = 0; corner < 4; corner++)
							low = MIN(low, heights[(gsize)(HDIM - 1 - (k + corner / 2)) * HDIM + c + corner % 2] *
							               scale);
						g_assert_cmpfloat(low, <, level);
					}
				}
				g_test_message("inland water: a river at (%d, %d), %u bank cell(s) in the volume", px, py, shore);
			}
		}
		g_assert_cmpuint(shore, >, 0);
	}
	/* removed by level */
	g_assert_cmpuint(lf_water_remove_level(water, LF_WATER_INLAND_LEVEL), ==, regions);
	g_assert_cmpuint(lf_water_get_region_count(water), ==, 0);

	/* the neighbour to the east, sampled too: regions meeting the shared
	 * edge end and start exactly on it */
	{
		g_autoptr(LfTerrainSampler) sampler = lf_terrain_sampler_new(w.woods, w.maps, w.blocks);
		g_autoptr(LfTerrainSample) east = NULL;
		g_autoptr(GError) error = NULL;
		gfloat edge;
		guint touching;

		lf_terrain_sampler_set_streams(sampler, TRUE);
		east = lf_terrain_sampler_sample(sampler, fx + 1, fy, &error);
		g_assert_no_error(error);
		lf_world_look_pixel_loaded(look, fx + 1, fy, east);
		(void)lf_world_look_fill_inland_water(look, water, origin, (gdouble)fx * LF_TERRAIN_SIZE,
		                                      (gdouble)fy * LF_TERRAIN_SIZE,
		                                      (gdouble)(fx + 2) * LF_TERRAIN_SIZE - 1.0,
		                                      (gdouble)(fy + 1) * LF_TERRAIN_SIZE - 1.0, LF_WATER_INLAND_LEVEL);
		edge = (gfloat)(fx + 1) * LF_TERRAIN_SIZE;
		touching = 0;
		for (i = 0; i < lf_water_get_region_count(water); i++) {
			gfloat bounds[4];

			g_assert_true(lf_water_get_region(water, i, bounds, NULL, NULL));
			/* no region straddles the edge; those at it end or start on it */
			g_assert_false(bounds[0] < edge - 1e-2f && bounds[2] > edge + 1e-2f);
			if (fabsf(bounds[0] - edge) < 1e-2f || fabsf(bounds[2] - edge) < 1e-2f)
				touching++;
		}
		g_test_message("inland water: %u region(s) in pixel (%d, %d), %u at its east edge", regions, fx, fy,
		               touching);
	}
	world_close(&w);
}

/* a location's distant sample is lifted; the option turns the ring on */
static void
test_distant_terrain(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	LfWorldLookSettings s;
	guint8 rgba[4];

	config = lf_config_new();
	lf_world_look_settings_from_config(config, &s);
	g_assert_true(s.distant_terrain);
	g_assert_true(s.horizon_ring);
	g_assert_false(lf_world_look_settings_is_classic(&s));

	g_assert_true(lf_config_set_from_string(config, "video.distant-terrain", "false", &error));
	g_assert_no_error(error);
	lf_world_look_settings_from_config(config, &s);
	g_assert_false(s.distant_terrain || s.horizon_ring);
	g_assert_true(lf_world_look_settings_is_classic(&s));

	g_assert_true(lf_config_set_from_string(config, "video.distant-terrain", "true", &error));
	g_assert_no_error(error);
	lf_world_look_settings_from_config(config, &s);
	g_assert_true(s.distant_terrain);
	g_assert_true(s.horizon_ring);
	g_assert_false(lf_world_look_settings_is_classic(&s));

	rgba[0] = 200;
	rgba[1] = 210;
	rgba[2] = 220;
	rgba[3] = 255;
	lf_world_look_brighten_place(rgba);
	g_assert_cmpuint(rgba[0], ==, 248);
	g_assert_cmpuint(rgba[1], ==, 255);
	g_assert_cmpuint(rgba[2], ==, 255);
	g_assert_cmpuint(rgba[3], ==, 255);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/world-look/options", test_options);
	g_test_add_func("/world-look/distant-terrain", test_distant_terrain);
	g_test_add_func("/world-look/landforms/sampler", test_landforms_sampler);
	g_test_add_func("/world-look/landforms/collision-matches-visual", test_landforms_collision_matches_visual);
	g_test_add_func("/world-look/trees/replace-billboards", test_trees_replace_billboards);
	g_test_add_func("/world-look/trees/rules", test_tree_rules);
	g_test_add_func("/world-look/haze/temperature", test_temperature_and_haze);
	g_test_add_func("/world-look/haze/felt", test_felt_haze);
	g_test_add_func("/world-look/haze/felt-session", test_felt_haze_session);
	g_test_add_func("/world-look/grass-and-shore", test_grass_and_shore);
	g_test_add_func("/world-look/water/dungeon", test_shaded_dungeon_water);
	g_test_add_func("/world-look/lifetime", test_look_lifetime);
	g_test_add_func("/world-look/river-water", test_river_water);
	g_test_add_func("/world-look/streams-build", test_streams_build);
	g_test_add_func("/world-look/raised-water", test_raised_water);
	g_test_add_func("/world-look/inland-water-volumes", test_inland_water_volumes);

	return g_test_run();
}
