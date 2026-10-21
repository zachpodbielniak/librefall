/*
 * test-overworld-game.c - the streamed overworld (LfOverworld) and the
 * --overworld command line, headless
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every test runs on lf_tl_make_overworld(): the synthetic world of
 * lf-test-world.h (MAPS.BSA of lf-test-maps.h, woodlands everywhere,
 * every referenced block) plus a WOODS.WLD ramp and a full nature
 * archive.  Relevant fixture facts:
 *   - "Sentinel Docks" (3 x 1 blocks) sits in map pixel (100, 200),
 *     "Castle Test" (1 x 1, custom position) in (101, 200), both in
 *     region 0; (102, 200) and (50, 50) have no location;
 *   - nothing here needs a window: only the headless half of
 *     LfOverworld is exercised.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-world.h"

#include <string.h>

#define EPS (1e-2f)

#define DOCKS_NAME   "Sentinel Docks"
#define CASTLE_NAME  "Castle Test"
#define DOCKS_X      (100)
#define DOCKS_Y      (200)
#define CASTLE_X     (101)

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
	LfOverworld  *overworld;
	GPtrArray    *events;      /* "nick field=value ..." per emitted hook */
} Fixture;

/* ------------------------------------------------------------------ */
/* Fixture                                                              */

static gchar *
arena2_file(
	Fixture     *f,
	const gchar *name
){
	return g_build_filename(f->arena2, name, NULL);
}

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

	f->root = g_dir_make_tmp("lf-overworld-game-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_overworld(f->root);

	/* a 3 x 3 view keeps the tests fast */
	f->config = lf_config_new();
	g_object_set(f->config, "world-view-distance", 1, NULL);

	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);

	woods = arena2_file(f, "WOODS.WLD");
	maps = arena2_file(f, "MAPS.BSA");
	blocks = arena2_file(f, "BLOCKS.BSA");
	f->woods = lf_woods_file_new_from_file(woods, &error);
	g_assert_no_error(error);
	f->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);

	f->overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	f->events = g_ptr_array_new_with_free_func(g_free);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->overworld);
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->woods);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	g_clear_object(&f->config);
	g_ptr_array_unref(f->events);
	lf_td_rm_rf(f->root);
	g_free(f->arena2);
	g_free(f->root);
}

/* ------------------------------------------------------------------ */
/* Hook recording                                                       */

/* one line per event with the fields of the overworld's hook points */
static gboolean
record_event(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	LfHookPoint point;
	gchar *line;

	f = (Fixture *)user_data;
	point = lf_hook_event_get_point(event);
	switch (point) {
	case LF_HOOK_TIME_OF_DAY:
		line = g_strdup_printf("time-of-day hour=%" G_GINT64_FORMAT " day=%" G_GINT64_FORMAT
		                       " month=%" G_GINT64_FORMAT " year=%" G_GINT64_FORMAT,
		                       lf_hook_event_get_int(event, "hour", -1),
		                       lf_hook_event_get_int(event, "day", -1),
		                       lf_hook_event_get_int(event, "month", -1),
		                       lf_hook_event_get_int(event, "year", -1));
		break;
	case LF_HOOK_MAP_PIXEL_CHANGED:
		line = g_strdup_printf("map-pixel-changed map=%" G_GINT64_FORMAT ",%" G_GINT64_FORMAT
		                       " climate=%" G_GINT64_FORMAT " climate-name=%s",
		                       lf_hook_event_get_int(event, "map-x", -1),
		                       lf_hook_event_get_int(event, "map-y", -1),
		                       lf_hook_event_get_int(event, "climate", -1),
		                       lf_hook_event_get_string(event, "climate-name"));
		break;
	default:
		line = g_strdup_printf("%s %s, %s map=%" G_GINT64_FORMAT ",%" G_GINT64_FORMAT,
		                       point == LF_HOOK_LOCATION_ENTER ? "location-enter" : "location-exit",
		                       lf_hook_event_get_string(event, "location-name"),
		                       lf_hook_event_get_string(event, "region-name"),
		                       lf_hook_event_get_int(event, "map-x", -1),
		                       lf_hook_event_get_int(event, "map-y", -1));
		break;
	}
	g_ptr_array_add(f->events, line);
	return FALSE;
}

static void
record_hooks(Fixture *f)
{
	lf_hook_bus_connect(f->hooks, LF_HOOK_TIME_OF_DAY, record_event, f, NULL, 0);
	lf_hook_bus_connect(f->hooks, LF_HOOK_MAP_PIXEL_CHANGED, record_event, f, NULL, 0);
	lf_hook_bus_connect(f->hooks, LF_HOOK_LOCATION_ENTER, record_event, f, NULL, 0);
	lf_hook_bus_connect(f->hooks, LF_HOOK_LOCATION_EXIT, record_event, f, NULL, 0);
}

/* asserts the recorded events, in order, then forgets them */
static void
assert_events(
	Fixture             *f,
	const gchar * const *expected
){
	guint i;

	for (i = 0; expected[i] != NULL; i++) {
		g_assert_cmpuint(i, <, f->events->len);
		g_assert_cmpstr((const gchar *)g_ptr_array_index(f->events, i), ==, expected[i]);
	}
	g_assert_cmpuint(f->events->len, ==, i);
	g_ptr_array_set_size(f->events, 0);
}

static gchar *
expected_map_pixel(
	gint x,
	gint y
){
	return g_strdup_printf("map-pixel-changed map=%d,%d climate=%d climate-name=%s", x, y,
	                       LF_CLIMATE_WOODLANDS,
	                       lf_enum_to_nick(LF_TYPE_CLIMATE, LF_CLIMATE_WOODLANDS));
}

static gchar *
expected_location(
	const gchar *kind,
	const gchar *name,
	gint         x,
	gint         y
){
	return g_strdup_printf("%s %s, %s map=%d,%d", kind, name, lf_maps_file_get_region_name(0), x, y);
}

/* ------------------------------------------------------------------ */
/* Helpers                                                              */

static LfLocation *
find_location(
	Fixture     *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(f->maps, NULL, name, &r, &l, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_no_error(error);
	return location;
}

/* starts at Sentinel Docks; returns the start position in @start */
static void
start_at_docks(
	Fixture *f,
	gfloat  *start
){
	g_autoptr(LfLocation) docks = NULL;
	g_autoptr(GError) error = NULL;

	docks = find_location(f, DOCKS_NAME);
	g_assert_true(lf_overworld_start_at_location(f->overworld, docks, start, &error));
	g_assert_no_error(error);
}

/* engine position of the centre of map pixel (x, y), at height 0 */
static void
pixel_centre(
	Fixture *f,
	gint     x,
	gint     y,
	gfloat  *out
){
	lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(f->overworld), x, y, out);
	out[0] += LF_TERRAIN_SIZE * 0.5f;
	out[1] = 0.0f;
	out[2] -= LF_TERRAIN_SIZE * 0.5f;
}

/* ------------------------------------------------------------------ */
/* Tests                                                                */

static void
test_start_at_location(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	gfloat start[3];
	gfloat again[3];
	gfloat loc_origin[3];
	gfloat scene_origin[3];
	gfloat expected[3];
	gint x;
	gint y;

	(void)data;

	start_at_docks(f, start);

	/* only the start pixel is loaded, synchronously; it is the origin */
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 1);
	g_assert_cmpuint(lf_overworld_get_terrain_chunk_count(f->overworld), ==, 1);
	g_assert_true(lf_overworld_has_terrain_chunk(f->overworld, DOCKS_X, DOCKS_Y));
	g_assert_cmpuint(lf_overworld_get_location_count(f->overworld), ==, 1);
	g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 0);
	g_assert_cmpuint(lf_overworld_get_flat_count(f->overworld), >, 3 * 2);
	lf_overworld_get_current_map_pixel(f->overworld, &x, &y);
	g_assert_cmpint(x, ==, DOCKS_X);
	g_assert_cmpint(y, ==, DOCKS_Y);

	/* the scene anchor is the location origin of the map pixel */
	sample = lf_terrain_sampler_sample(lf_overworld_get_sampler(f->overworld), DOCKS_X, DOCKS_Y, &error);
	g_assert_no_error(error);
	g_assert_true(lf_terrain_sample_get_location_origin(sample, loc_origin));
	g_assert_true(lf_overworld_get_pixel_scene_origin(f->overworld, DOCKS_X, DOCKS_Y, scene_origin));
	g_assert_cmpfloat_with_epsilon(scene_origin[0], loc_origin[0], 1e-4f);
	g_assert_cmpfloat_with_epsilon(scene_origin[1], loc_origin[1], 1e-4f);
	g_assert_cmpfloat_with_epsilon(scene_origin[2], loc_origin[2], 1e-4f);

	/* start marker of the 3 x 1 grid: centred on its south edge, a
	 * tenth of a block outside, eye level 1.8 lowered to the feet */
	expected[0] = loc_origin[0] + 3.0f * LF_RMB_SIDE / 2.0f;
	expected[1] = loc_origin[1] + 1.8f - LF_CAMERA_RIG_EYE_HEIGHT;
	expected[2] = loc_origin[2] + 0.1f * LF_RMB_SIDE;
	g_assert_cmpfloat_with_epsilon(start[0], expected[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(start[1], expected[1], 1e-3f);
	g_assert_cmpfloat_with_epsilon(start[2], expected[2], 1e-3f);
	lf_overworld_get_start_position(f->overworld, again);
	g_assert_cmpmem(again, sizeof(again), start, sizeof(start));

	/* a pixel without a location: its centre on the ground */
	g_assert_true(lf_overworld_start_at_map_pixel(f->overworld, 50, 50, start, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 1);
	g_assert_false(lf_overworld_is_pixel_loaded(f->overworld, DOCKS_X, DOCKS_Y));
	g_assert_cmpuint(lf_overworld_get_location_count(f->overworld), ==, 0);
	g_assert_cmpfloat_with_epsilon(start[0], LF_TERRAIN_SIZE * 0.5f, 1e-3f);
	g_assert_cmpfloat_with_epsilon(start[2], -LF_TERRAIN_SIZE * 0.5f, 1e-3f);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, start[0], start[2], &expected[1]));
	g_assert_cmpfloat_with_epsilon(start[1], expected[1], 1e-4f);
	g_assert_null(lf_overworld_get_current_location(f->overworld));
}

static void
test_streaming_and_hooks(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *mp_docks = NULL;
	g_autofree gchar *mp_castle = NULL;
	g_autofree gchar *mp_east = NULL;
	g_autofree gchar *enter_docks = NULL;
	g_autofree gchar *exit_docks = NULL;
	g_autofree gchar *enter_castle = NULL;
	g_autofree gchar *exit_castle = NULL;
	gfloat start[3];
	gfloat pos[3];
	gfloat offset[3];
	guint loaded;
	guint i;

	(void)data;

	record_hooks(f);
	mp_docks = expected_map_pixel(DOCKS_X, DOCKS_Y);
	mp_castle = expected_map_pixel(CASTLE_X, DOCKS_Y);
	mp_east = expected_map_pixel(CASTLE_X + 1, DOCKS_Y);
	enter_docks = expected_location("location-enter", DOCKS_NAME, DOCKS_X, DOCKS_Y);
	exit_docks = expected_location("location-exit", DOCKS_NAME, DOCKS_X, DOCKS_Y);
	enter_castle = expected_location("location-enter", CASTLE_NAME, CASTLE_X, DOCKS_Y);
	exit_castle = expected_location("location-exit", CASTLE_NAME, CASTLE_X, DOCKS_Y);

	start_at_docks(f, start);
	g_assert_cmpuint(f->events->len, ==, 0);

	/* first update: the start pixel is entered, its 3 x 3 queued and
	 * one more pixel (the first ring starts north-west) loaded */
	g_assert_false(lf_overworld_update(f->overworld, start, 0.0, offset));
	{
		const gchar * const expected[] = { mp_docks, enter_docks, NULL };

		assert_events(f, expected);
	}
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 2);
	g_assert_true(lf_overworld_is_pixel_loaded(f->overworld, DOCKS_X - 1, DOCKS_Y - 1));
	g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 7);
	g_assert_cmpstr(lf_location_get_name(lf_overworld_get_current_location(f->overworld)), ==,
	                DOCKS_NAME);

	/* per-frame budget: one pixel per update */
	for (i = 0; i < 7; i++) {
		loaded = lf_overworld_get_loaded_count(f->overworld);
		lf_overworld_update(f->overworld, start, 0.0, NULL);
		g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, loaded + 1);
		g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 6 - i);
	}
	g_assert_cmpuint(f->events->len, ==, 0);
	g_assert_cmpuint(lf_overworld_get_terrain_chunk_count(f->overworld), ==, 9);
	g_assert_cmpuint(lf_overworld_get_location_count(f->overworld), ==, 2);
	g_assert_nonnull(lf_overworld_get_pixel_scene(f->overworld, CASTLE_X, DOCKS_Y));

	/* east into Castle Test: exit, enter, column 99 out, 102 queued,
	 * the origin follows the player */
	pixel_centre(f, CASTLE_X, DOCKS_Y, pos);
	g_assert_true(lf_overworld_update(f->overworld, pos, 0.0, offset));
	{
		const gchar * const expected[] = { mp_castle, exit_docks, enter_castle, NULL };

		assert_events(f, expected);
	}
	g_assert_cmpfloat_with_epsilon(offset[0], -LF_TERRAIN_SIZE, 1e-3f);
	g_assert_cmpfloat(offset[1], ==, 0.0f);
	g_assert_cmpfloat(offset[2], ==, 0.0f);
	g_assert_false(lf_overworld_is_pixel_loaded(f->overworld, DOCKS_X - 1, DOCKS_Y));
	g_assert_false(lf_overworld_has_terrain_chunk(f->overworld, DOCKS_X - 1, DOCKS_Y));
	g_assert_null(lf_overworld_get_pixel_scene(f->overworld, DOCKS_X - 1, DOCKS_Y));
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 7);
	g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 2);
	g_assert_cmpuint(lf_overworld_load_pending(f->overworld), ==, 2);
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 9);
	g_assert_cmpuint(lf_overworld_get_terrain_chunk_count(f->overworld), ==, 9);
	g_assert_true(lf_overworld_has_terrain_chunk(f->overworld, CASTLE_X + 1, DOCKS_Y + 1));

	/* further east: Castle Test is left, nothing entered; Sentinel
	 * Docks' column unloads with its location */
	pos[0] += offset[0] + LF_TERRAIN_SIZE;
	g_assert_true(lf_overworld_update(f->overworld, pos, 0.0, offset));
	{
		const gchar * const expected[] = { mp_east, exit_castle, NULL };

		assert_events(f, expected);
	}
	g_assert_null(lf_overworld_get_current_location(f->overworld));
	g_assert_false(lf_overworld_is_pixel_loaded(f->overworld, DOCKS_X, DOCKS_Y));
	g_assert_cmpuint(lf_overworld_get_location_count(f->overworld), ==, 1);

	/* a larger budget loads more per update */
	lf_overworld_set_load_budget(f->overworld, 0);
	g_assert_cmpuint(lf_overworld_get_load_budget(f->overworld), ==, 1);
	lf_overworld_set_load_budget(f->overworld, 3);
	g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 2);
	pos[0] += offset[0];
	lf_overworld_update(f->overworld, pos, 0.0, NULL);
	g_assert_cmpuint(lf_overworld_get_pending_count(f->overworld), ==, 0);
	g_assert_cmpuint(lf_overworld_get_loaded_count(f->overworld), ==, 9);
}

static void
test_time_of_day(
	Fixture       *f,
	gconstpointer  data
){
	LfWorldTime *clock;
	gfloat start[3];

	(void)data;

	start_at_docks(f, start);
	lf_overworld_update(f->overworld, start, 0.0, NULL);
	record_hooks(f);

	clock = lf_overworld_get_world_time(f->overworld);
	g_assert_cmpfloat(lf_world_time_get_time_scale(clock), ==, 12.0);

	/* 12:59:59 + 1 s * 12 crosses the hour */
	lf_world_time_set(clock, 405, 5, 0, 12, 59, 59.0);
	lf_world_time_poll_changes(clock);
	lf_overworld_update(f->overworld, start, 1.0, NULL);
	{
		const gchar * const expected[] = { "time-of-day hour=13 day=0 month=5 year=405", NULL };

		assert_events(f, expected);
	}

	/* no change within the hour */
	lf_overworld_update(f->overworld, start, 1.0, NULL);
	g_assert_cmpuint(f->events->len, ==, 0);

	/* midnight at the end of the month: day and month (zero-based) roll */
	lf_world_time_set(clock, 405, 5, 29, 23, 59, 59.0);
	lf_world_time_poll_changes(clock);
	lf_overworld_update(f->overworld, start, 1.0, NULL);
	{
		const gchar * const expected[] = { "time-of-day hour=0 day=0 month=6 year=405", NULL };

		assert_events(f, expected);
	}

	/* world.time-scale is bound: 0 stops the clock */
	g_object_set(f->config, "world-time-scale", 0.0, NULL);
	lf_world_time_set(clock, 405, 5, 0, 12, 59, 59.5);
	lf_world_time_poll_changes(clock);
	lf_overworld_update(f->overworld, start, 10.0, NULL);
	g_assert_cmpuint(f->events->len, ==, 0);
}

static void
test_ground_height(
	Fixture       *f,
	gconstpointer  data
){
	static const gfloat uv[][2] = {
		{ 0.0f, 0.0f }, { 0.5f, 0.5f }, { 0.13f, 0.87f }, { 0.9f, 0.2f }, { 0.31f, 0.02f }
	};
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	gfloat start[3];
	gfloat origin[3];
	gfloat height;
	gfloat via_func;
	guint i;

	(void)data;

	start_at_docks(f, start);
	lf_overworld_update(f->overworld, start, 0.0, NULL);
	lf_overworld_load_pending(f->overworld);

	/* the east neighbour (no location): heights straight from the sampler */
	sample = lf_terrain_sampler_sample(lf_overworld_get_sampler(f->overworld), DOCKS_X + 1,
	                                   DOCKS_Y - 1, &error);
	g_assert_no_error(error);
	lf_streaming_plan_get_map_pixel_origin(lf_overworld_get_streaming_plan(f->overworld),
	                                       DOCKS_X + 1, DOCKS_Y - 1, origin);
	for (i = 0; i < G_N_ELEMENTS(uv); i++) {
		gfloat x;
		gfloat z;

		x = origin[0] + uv[i][0] * LF_TERRAIN_SIZE;
		z = origin[2] - uv[i][1] * LF_TERRAIN_SIZE;
		/* keep inside the pixel on its shared edges */
		if (uv[i][0] == 0.0f)
			x += 1e-3f;
		if (uv[i][1] == 0.0f)
			z -= 1e-3f;
		g_assert_true(lf_overworld_get_ground_height(f->overworld, x, z, &height));
		g_assert_cmpfloat_with_epsilon(height,
		                               origin[1] + lf_terrain_sample_sample_height(sample, uv[i][0], uv[i][1]),
		                               EPS);
		g_assert_true(lf_overworld_ground_func(x, z, &via_func, f->overworld));
		g_assert_cmpfloat(via_func, ==, height);
	}

	/* the ramp rises eastward across pixels */
	g_assert_true(lf_overworld_get_ground_height(f->overworld, origin[0] + 0.5f * LF_TERRAIN_SIZE,
	                                             origin[2] - 0.5f * LF_TERRAIN_SIZE, &height));
	g_assert_true(lf_overworld_get_ground_height(f->overworld, origin[0] - 1.5f * LF_TERRAIN_SIZE,
	                                             origin[2] - 0.5f * LF_TERRAIN_SIZE, &via_func));
	g_assert_cmpfloat(height, >, via_func);

	/* outside the loaded 3 x 3 there is no ground */
	g_assert_false(lf_overworld_get_ground_height(f->overworld, origin[0] + 1.5f * LF_TERRAIN_SIZE,
	                                              origin[2], &height));
}

static void
test_rebase(
	Fixture       *f,
	gconstpointer  data
){
	LfStreamingPlan *plan;
	gfloat start[3];
	gfloat pos[3];
	gfloat moved[3];
	gfloat offset[3];
	gfloat before_origin[3];
	gfloat after_origin[3];
	gfloat before_start[3];
	gfloat after_start[3];
	gfloat h_before;
	gfloat h_after;
	gdouble wx;
	gdouble wz;
	gdouble wx2;
	gdouble wz2;

	(void)data;

	plan = lf_overworld_get_streaming_plan(f->overworld);
	start_at_docks(f, start);
	lf_overworld_update(f->overworld, start, 0.0, NULL);
	lf_overworld_load_pending(f->overworld);

	/* a point in Castle Test's pixel, remembered before the shift */
	pixel_centre(f, CASTLE_X, DOCKS_Y, pos);
	pos[0] += 37.0f;
	pos[2] -= 113.0f;
	lf_streaming_plan_engine_to_world(plan, pos, &wx, &wz);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, pos[0], pos[2], &h_before));
	g_assert_true(lf_overworld_get_pixel_scene_origin(f->overworld, CASTLE_X, DOCKS_Y, before_origin));
	lf_overworld_get_start_position(f->overworld, before_start);

	g_assert_true(lf_overworld_update(f->overworld, pos, 0.0, offset));
	moved[0] = pos[0] + offset[0];
	moved[1] = pos[1] + offset[1];
	moved[2] = pos[2] + offset[2];

	/* world coordinates, terrain and scenes all moved together */
	lf_streaming_plan_engine_to_world(plan, moved, &wx2, &wz2);
	g_assert_cmpfloat_with_epsilon(wx2, wx, 1e-2);
	g_assert_cmpfloat_with_epsilon(wz2, wz, 1e-2);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, moved[0], moved[2], &h_after));
	g_assert_cmpfloat_with_epsilon(h_after, h_before, 1e-3f);
	g_assert_true(lf_overworld_get_pixel_scene_origin(f->overworld, CASTLE_X, DOCKS_Y, after_origin));
	g_assert_cmpfloat_with_epsilon(after_origin[0], before_origin[0] + offset[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(after_origin[2], before_origin[2] + offset[2], 1e-3f);
	lf_overworld_get_start_position(f->overworld, after_start);
	g_assert_cmpfloat_with_epsilon(after_start[0], before_start[0] + offset[0], 1e-3f);

	/* standing still afterwards does not shift again */
	g_assert_false(lf_overworld_update(f->overworld, moved, 0.0, offset));
	g_assert_cmpfloat(offset[0], ==, 0.0f);

	/* far above: vertical shift, the ground follows */
	moved[1] = 600.0f;
	g_assert_true(lf_overworld_update(f->overworld, moved, 0.0, offset));
	g_assert_cmpfloat(offset[0], ==, 0.0f);
	g_assert_cmpfloat(offset[1], ==, -600.0f);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, moved[0], moved[2], &h_after));
	g_assert_cmpfloat_with_epsilon(h_after, h_before - 600.0f, 1e-2f);
	g_assert_true(lf_overworld_get_pixel_scene_origin(f->overworld, CASTLE_X, DOCKS_Y, before_origin));
	g_assert_cmpfloat_with_epsilon(before_origin[1], after_origin[1] - 600.0f, 1e-2f);
}

static void
test_release_without_gpu(
	Fixture       *f,
	gconstpointer  data
){
	gfloat start[3];

	(void)data;

	/* releasing drops the scenes but keeps terrain data and records */
	start_at_docks(f, start);
	lf_overworld_update(f->overworld, start, 0.0, NULL);
	g_assert_nonnull(lf_overworld_get_pixel_scene(f->overworld, DOCKS_X, DOCKS_Y));
	lf_overworld_release_gpu(f->overworld);
	g_assert_null(lf_overworld_get_pixel_scene(f->overworld, DOCKS_X, DOCKS_Y));
	g_assert_cmpuint(lf_overworld_get_flat_count(f->overworld), ==, 0);
	g_assert_cmpuint(lf_overworld_get_terrain_chunk_count(f->overworld), ==, 2);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, start[0], start[2], NULL));
}

static void
test_game_integration(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfGame) game = NULL;
	LfCameraRig *rig;
	LfRigInput input;
	const gfloat offset[3] = { -819.2f, -10.0f, 0.0f };
	gfloat start[3];
	gfloat pos[3];
	gfloat eye[3];
	gfloat ground;

	(void)data;

	start_at_docks(f, start);
	lf_overworld_update(f->overworld, start, 0.0, NULL);
	lf_overworld_load_pending(f->overworld);

	/* the game starts at the overworld's start with an empty features scene */
	game = lf_game_new_overworld(f->config, f->hooks, f->overworld, "Overworld");
	g_assert_true(lf_game_get_overworld(game) == f->overworld);
	g_assert_cmpuint(lf_scene_get_flat_count(lf_game_get_scene(game)), ==, 0);
	rig = lf_game_get_rig(game);
	lf_camera_rig_get_player_position(rig, pos);
	g_assert_cmpmem(pos, sizeof(pos), start, sizeof(start));

	/* walking follows the terrain through the overworld's ground function */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FIRST_PERSON);
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_camera_rig_update(rig, &input, 2.0f);
	lf_camera_rig_get_player_position(rig, pos);
	g_assert_true(lf_overworld_get_ground_height(f->overworld, pos[0], pos[2], &ground));
	g_assert_cmpfloat(pos[1], ==, ground);

	/* a floating origin shift moves body and free camera alike */
	lf_camera_rig_set_mode(rig, LF_CAMERA_MODE_FREE);
	lf_camera_rig_get_eye(rig, eye);
	lf_camera_rig_translate(rig, offset);
	lf_camera_rig_get_player_position(rig, start);
	g_assert_cmpfloat_with_epsilon(start[0], pos[0] + offset[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(start[1], pos[1] + offset[1], 1e-3f);
	lf_camera_rig_get_eye(rig, pos);
	g_assert_cmpfloat_with_epsilon(pos[0], eye[0] + offset[0], 1e-3f);
	g_assert_cmpfloat_with_epsilon(pos[1], eye[1] + offset[1], 1e-3f);
	g_assert_cmpfloat_with_epsilon(pos[2], eye[2], 1e-3f);
}

/* ------------------------------------------------------------------ */
/* The librefall binary                                                 */

/* build/<type>/librefall next to build/<type>/tests/<this test> */
static gchar *
binary_path(void)
{
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autoptr(GError) error = NULL;

	self = g_file_read_link("/proc/self/exe", &error);
	g_assert_no_error(error);
	tests_dir = g_path_get_dirname(self);
	out_dir = g_path_get_dirname(tests_dir);
	return g_build_filename(out_dir, "librefall", NULL);
}

/* runs librefall without configuration files on @arena2; returns the exit status */
static gint
run_librefall(
	const gchar          *arena2,
	const gchar * const  *args,
	gchar               **out_stdout,
	gchar               **out_stderr
){
	g_autofree gchar *binary = NULL;
	g_auto(GStrv) envp = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	gint wait_status;
	guint i;

	binary = binary_path();
	if (!g_file_test(binary, G_FILE_TEST_IS_EXECUTABLE))
		g_error("%s not built; run `make bin tests`", binary);

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, binary);
	g_ptr_array_add(argv, (gpointer)"--no-c-config");
	g_ptr_array_add(argv, (gpointer)"--no-yaml-config");
	g_ptr_array_add(argv, (gpointer)"--no-sound");
	g_ptr_array_add(argv, (gpointer)"--no-mods");
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, (gpointer)args[i]);
	g_ptr_array_add(argv, NULL);

	envp = g_get_environ();
	envp = g_environ_setenv(envp, LF_INSTALL_ENV, arena2, TRUE);
	envp = g_environ_setenv(envp, "LIBREFALL_NO_AUTODETECT", "1", TRUE);

	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, envp, G_SPAWN_DEFAULT,
	                           NULL, NULL, out_stdout, out_stderr, &wait_status, &error));
	g_assert_no_error(error);

	if (g_spawn_check_wait_status(wait_status, &error))
		return 0;
	if (g_error_matches(error, G_SPAWN_EXIT_ERROR, error->code))
		return error->code;
	return -1;
}

static void
assert_exit(
	gint         status,
	gint         expected,
	const gchar *err
){
	if (status != expected)
		g_test_message("librefall stderr:\n%s", err);
	g_assert_cmpint(status, ==, expected);
}

static void
test_binary_overworld(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = {
		"--no-window", "--overworld", "--location", DOCKS_NAME, NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *title = NULL;
	const gchar *flats;
	guint64 n_flats;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	assert_exit(status, 0, err);
	g_test_message("librefall stdout:\n%s", out);

	/* default view distance 2: the whole 5 x 5 loaded, both locations built */
	title = g_strdup_printf("%s, %s (overworld)\n", DOCKS_NAME, lf_maps_file_get_region_name(0));
	g_assert_nonnull(strstr(out, title));
	g_assert_nonnull(strstr(out, "  map pixel  100, 200\n"));
	g_assert_nonnull(strstr(out, "  view       2\n"));
	g_assert_nonnull(strstr(out, "  loaded     25\n"));
	g_assert_nonnull(strstr(out, "  chunks     25\n"));
	g_assert_nonnull(strstr(out, "  locations  2\n"));
	g_assert_nonnull(strstr(out, "  time       12:00 3E 405-06-01\n"));
	g_assert_nonnull(strstr(out, "  start      ("));
	flats = strstr(out, "  flats      ");
	g_assert_nonnull(flats);
	n_flats = g_ascii_strtoull(flats + strlen("  flats      "), NULL, 10);
	g_assert_cmpuint(n_flats, >, 25);
}

static void
test_binary_overworld_view_distance(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const args[] = {
		"--no-window", "--overworld", "--location", CASTLE_NAME,
		"-s", "world.view-distance=1", NULL
	};
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;

	(void)data;

	status = run_librefall(f->arena2, args, &out, &err);
	assert_exit(status, 0, err);
	g_assert_nonnull(strstr(out, "  map pixel  101, 200\n"));
	g_assert_nonnull(strstr(out, "  loaded     9\n"));
	g_assert_nonnull(strstr(out, "  chunks     9\n"));
	g_assert_nonnull(strstr(out, "  locations  2\n"));
}

/* usage errors come before the data directory is even looked at */
static void
test_binary_overworld_conflicts(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar * const dungeon[] = {
		"--no-window", "--overworld", "--dungeon", CASTLE_NAME, NULL
	};
	static const gchar * const building[] = {
		"--no-window", "--overworld", "--location", DOCKS_NAME, "--building", "0", NULL
	};
	g_autofree gchar *missing = NULL;
	gint status;
	guint i;

	(void)data;

	missing = g_build_filename(f->root, "no-such-arena2", NULL);
	for (i = 0; i < 2; i++) {
		g_autofree gchar *out = NULL;
		g_autofree gchar *err = NULL;

		status = run_librefall(missing, i == 0 ? dungeon : building, &out, &err);
		g_assert_cmpint(status, ==, 1);
		g_assert_nonnull(strstr(err, "--overworld"));
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/overworld-game/start-at-location", test_start_at_location);
	ADD("/overworld-game/streaming-and-hooks", test_streaming_and_hooks);
	ADD("/overworld-game/time-of-day", test_time_of_day);
	ADD("/overworld-game/ground-height", test_ground_height);
	ADD("/overworld-game/rebase", test_rebase);
	ADD("/overworld-game/release-without-gpu", test_release_without_gpu);
	ADD("/overworld-game/game-integration", test_game_integration);
	ADD("/overworld-game/binary/overworld", test_binary_overworld);
	ADD("/overworld-game/binary/view-distance", test_binary_overworld_view_distance);
	ADD("/overworld-game/binary/conflicts", test_binary_overworld_conflicts);

#undef ADD

	return g_test_run();
}
