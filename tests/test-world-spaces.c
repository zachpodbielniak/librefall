/*
 * test-world-spaces.c - LfWorld spaces and transitions, headless
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every test runs on lf_tl_make_spaces_world(): the synthetic world of
 * lf-test-world.h with building interiors in every RMB block.  Facts:
 *   - "Sentinel Docks" (3 x 1 blocks) sits in map pixel (100, 200);
 *     building 1 of each of its blocks is a tavern with an enter marker;
 *     building 0 has no interior;
 *   - "Castle Test" (1 x 1) sits in (101, 200) and has a 14-block
 *     dungeon of lf_tb_rdb() blocks: the entrance block has a start
 *     marker and no enter marker;
 *   - the builders of this milestone (U2.2) may add scene objects; the
 *     tests that need static doors add their own;
 *   - the collision world may still be the U2.0 stub: expectations hold
 *     for both (arrivals fall back to the eye-level marker convention).
 * Arrivals are compared against scenes built here with the same
 * builders, so the tests pin LfWorld's choices, not builder details.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "formats/lf-mesh-private.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-world.h"

#include <math.h>
#include <string.h>

#define EPS (1e-3f)

#define DOCKS_NAME   "Sentinel Docks"
#define CASTLE_NAME  "Castle Test"
#define DOCKS_X      (100)
#define DOCKS_Y      (200)
#define CASTLE_X     (101)
#define CASTLE_Y     (200)
#define TAVERN       (1)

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
	LfWorldTime  *clock;
	LfWorld      *world;
	LfLocation   *docks;
	LfLocation   *castle;
	GPtrArray    *events;     /* "nick key=value ..." per hook or signal */
	gfloat        shift[3];   /* sum of origin-shifted offsets */
	guint         shifts;
} Fixture;

/* ------------------------------------------------------------------ */
/* Fixture                                                              */

static LfLocation *
find_location(
	LfMapsFile  *maps,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &r, &l, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	return location;
}

/* one line per transition hook, with the fields the tests look at */
static gboolean
record_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fixture *f;
	LfHookPoint point;
	const gchar *nick;
	GString *line;
	const gchar *name;

	f = (Fixture *)user_data;
	point = lf_hook_event_get_point(event);
	nick = lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)point);
	line = g_string_new(nick);

	switch (point) {
	case LF_HOOK_SPACE_CHANGED:
		g_string_append_printf(line, " %s<-%s",
		                       lf_hook_event_get_string(event, "space"),
		                       lf_hook_event_get_string(event, "previous"));
		break;
	case LF_HOOK_INTERIOR_ENTER:
	case LF_HOOK_INTERIOR_EXIT:
		name = lf_hook_event_get_string(event, "building-type-name");
		g_string_append_printf(line, " building=%" G_GINT64_FORMAT " type=%s block=%"
		                       G_GINT64_FORMAT ",%" G_GINT64_FORMAT,
		                       lf_hook_event_get_int(event, "building-index", -1),
		                       name != NULL ? name : "?",
		                       lf_hook_event_get_int(event, "block-x", -1),
		                       lf_hook_event_get_int(event, "block-y", -1));
		break;
	case LF_HOOK_DUNGEON_ENTER:
	case LF_HOOK_DUNGEON_EXIT:
	case LF_HOOK_LOCATION_ENTER:
	case LF_HOOK_LOCATION_EXIT:
		name = lf_hook_event_get_string(event, "location-name");
		g_string_append_printf(line, " %s %" G_GINT64_FORMAT ",%" G_GINT64_FORMAT,
		                       name != NULL ? name : "?",
		                       lf_hook_event_get_int(event, "map-x", -1),
		                       lf_hook_event_get_int(event, "map-y", -1));
		break;
	default:
		break;
	}
	g_ptr_array_add(f->events, g_string_free(line, FALSE));
	return FALSE;
}

static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	Fixture *f;

	(void)world;
	f = (Fixture *)user_data;
	g_ptr_array_add(f->events, g_strdup_printf("signal %s<-%s",
	                                           lf_enum_to_nick(LF_TYPE_SPACE, (gint)space),
	                                           lf_enum_to_nick(LF_TYPE_SPACE, (gint)previous)));
}

static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	Fixture *f;

	(void)world;
	f = (Fixture *)user_data;
	f->shift[0] += x;
	f->shift[1] += y;
	f->shift[2] += z;
	f->shifts++;
}

static void
fixture_setup_full(
	Fixture  *f,
	gboolean  with_woods
){
	g_autofree gchar *woods = NULL;
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	g_autoptr(GError) error = NULL;
	static const LfHookPoint points[] = {
		LF_HOOK_DUNGEON_ENTER, LF_HOOK_DUNGEON_EXIT, LF_HOOK_INTERIOR_ENTER,
		LF_HOOK_INTERIOR_EXIT, LF_HOOK_SPACE_CHANGED, LF_HOOK_LOCATION_ENTER,
		LF_HOOK_LOCATION_EXIT, LF_HOOK_MAP_PIXEL_CHANGED, LF_HOOK_TIME_OF_DAY
	};
	guint i;

	f->root = g_dir_make_tmp("lf-world-spaces-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_spaces_world(f->root);

	/* a 3 x 3 view keeps the tests fast; a seed fixes random markers */
	f->config = lf_config_new();
	g_object_set(f->config, "world-view-distance", 1, "debug-seed", 7, NULL);

	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);

	woods = g_build_filename(f->arena2, "WOODS.WLD", NULL);
	maps = g_build_filename(f->arena2, "MAPS.BSA", NULL);
	blocks = g_build_filename(f->arena2, "BLOCKS.BSA", NULL);
	if (with_woods) {
		f->woods = lf_woods_file_new_from_file(woods, &error);
		g_assert_no_error(error);
	}
	f->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);
	f->clock = lf_world_time_new();

	f->world = lf_world_new(f->config, f->hooks, f->assets, f->maps, f->blocks, f->woods, f->clock);
	f->docks = find_location(f->maps, DOCKS_NAME);
	f->castle = find_location(f->maps, CASTLE_NAME);

	f->events = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < G_N_ELEMENTS(points); i++)
		lf_hook_bus_connect(f->hooks, points[i], record_hook, f, NULL, 0);
	g_signal_connect(f->world, "space-changed", G_CALLBACK(on_space_changed), f);
	g_signal_connect(f->world, "origin-shifted", G_CALLBACK(on_origin_shifted), f);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	fixture_setup_full(f, TRUE);
}

static void
fixture_setup_no_woods(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	fixture_setup_full(f, FALSE);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->world);
	g_clear_pointer(&f->docks, lf_location_unref);
	g_clear_pointer(&f->castle, lf_location_unref);
	g_clear_object(&f->clock);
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
/* Helpers                                                              */

/* asserts the recorded events, then forgets them */
static void
assert_events(
	Fixture             *f,
	const gchar * const *expected
){
	guint n;
	guint i;

	n = g_strv_length((gchar **)expected);
	for (i = 0; i < MAX(n, f->events->len); i++) {
		const gchar *got;

		got = i < f->events->len ? (const gchar *)g_ptr_array_index(f->events, i) : "(none)";
		g_assert_cmpstr(got, ==, i < n ? expected[i] : "(none)");
	}
	g_ptr_array_set_size(f->events, 0);
}

/* drops map-pixel-changed and time-of-day lines (tested elsewhere) */
static void
drop_noise(Fixture *f)
{
	guint i;

	for (i = 0; i < f->events->len; ) {
		const gchar *line;

		line = (const gchar *)g_ptr_array_index(f->events, i);
		if (g_str_has_prefix(line, "map-pixel-changed") || g_str_has_prefix(line, "time-of-day"))
			g_ptr_array_remove_index(f->events, i);
		else
			i++;
	}
}

/* seconds since the start of the year: enough to see the clock move */
static gdouble
clock_stamp(LfWorldTime *clock)
{
	return (gdouble)lf_world_time_get_day_of_year(clock) * 86400.0 +
	       (gdouble)lf_world_time_get_minute_of_day(clock) * 60.0 +
	       (gdouble)lf_world_time_get_second(clock);
}

static void
assert_vec(
	const gfloat *got,
	const gfloat *want
){
	g_assert_cmpfloat_with_epsilon(got[0], want[0], EPS);
	g_assert_cmpfloat_with_epsilon(got[1], want[1], EPS);
	g_assert_cmpfloat_with_epsilon(got[2], want[2], EPS);
}

/* the dungeon start marker LfWorld must land on, built independently */
static void
expected_dungeon_start(
	Fixture *f,
	gfloat  *out_eye
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;

	scene = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_dungeon_builder_build(scene, f->blocks, f->castle, NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, out_eye));
}

/* the tavern's central enter marker, built independently */
static void
expected_tavern_start(
	Fixture *f,
	gfloat  *out_eye
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *name;
	guint index;

	name = lf_blocks_file_check_name(f->blocks, lf_location_get_block_name(f->docks, 0, 0));
	g_assert_nonnull(name);
	g_assert_true(lf_blocks_file_find_block(f->blocks, name, &index));
	block = lf_blocks_file_get_rmb(f->blocks, index, &error);
	g_assert_no_error(error);
	scene = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_interior_builder_build(scene, block, TAVERN, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_scene_get_start(scene, out_eye));
}

/* feet under an eye-level marker with the stub (or a floorless) collision */
static gboolean
collision_is_stub(Fixture *f)
{
	return lf_collision_world_get_triangle_count(lf_world_get_collision(f->world)) == 0;
}

/*
 * add_static_door:
 * A static door trigger (0.2 x 2 x 1 box) centred on @centre in
 * @scene's frame, its model origin at @model_origin; @key NULL for a
 * dungeon entrance.
 */
static LfSceneObject *
add_static_door(
	LfScene             *scene,
	guint64              load_id,
	const gfloat        *model_origin,
	const gfloat        *centre,
	const LfBuildingKey *key
){
	g_autoptr(LfSceneObject) door = NULL;
	LfTransform transform;
	gfloat min[3];
	gfloat max[3];

	lf_transform_identity(&transform);
	transform.m[12] = model_origin[0];
	transform.m[13] = model_origin[1];
	transform.m[14] = model_origin[2];
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, load_id, &transform);
	min[0] = centre[0] - model_origin[0] - 0.1f;
	min[1] = centre[1] - model_origin[1] - 1.0f;
	min[2] = centre[2] - model_origin[2] - 0.5f;
	max[0] = centre[0] - model_origin[0] + 0.1f;
	max[1] = centre[1] - model_origin[1] + 1.0f;
	max[2] = centre[2] - model_origin[2] + 0.5f;
	lf_scene_object_set_local_bounds(door, min, max);
	if (key != NULL)
		lf_scene_object_set_building(door, key);
	lf_scene_add_object(scene, door);
	return door;
}

/* ------------------------------------------------------------------ */
/* Tests                                                                */

static void
test_initial(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	gfloat feet[3] = { 1.0f, 2.0f, 3.0f };
	gfloat offset[3];
	gint x;
	gint y;

	(void)data;
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_NONE);
	g_assert_null(lf_world_get_scene(f->world));
	g_assert_null(lf_world_get_overworld(f->world));
	g_assert_null(lf_world_get_location(f->world));
	g_assert_true(LF_IS_COLLISION_WORLD(lf_world_get_collision(f->world)));
	g_assert_false(lf_world_get_arrival(f->world, &arrival));
	g_assert_false(lf_world_get_map_pixel(f->world, &x, &y));
	g_assert_false(lf_world_get_interior(f->world, NULL, NULL));
	g_assert_null(lf_world_find_object(f->world, 1));
	g_assert_true(lf_world_get_clock(f->world) == f->clock);
	g_assert_true(lf_world_get_maps(f->world) == f->maps);
	g_assert_true(lf_world_get_blocks(f->world) == f->blocks);

	/* nothing to update or to leave */
	g_assert_false(lf_world_update(f->world, feet, 0.1, offset));
	g_assert_cmpfloat(offset[0], ==, 0.0f);
	g_assert_false(lf_world_exit_interior(f->world, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_cmpuint(f->events->len, ==, 0);
}

/* a new game in the dungeon: start marker, facing north */
static void
test_dungeon_start(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const expected[] = {
		"dungeon-enter Castle Test 101,200",
		"signal dungeon<-none",
		"space-changed dungeon<-none",
		NULL
	};
	LfArrivalPoint arrival;
	gfloat eye[3];
	gint x;
	gint y;

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	assert_events(f, expected);

	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_DUNGEON);
	g_assert_nonnull(lf_world_get_scene(f->world));
	g_assert_null(lf_world_get_overworld(f->world));
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, CASTLE_NAME);
	g_assert_true(lf_world_get_map_pixel(f->world, &x, &y));
	g_assert_cmpint(x, ==, CASTLE_X);
	g_assert_cmpint(y, ==, CASTLE_Y);
	g_assert_false(lf_world_get_interior(f->world, NULL, NULL));

	expected_dungeon_start(f, eye);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_cmpfloat_with_epsilon(arrival.yaw, 180.0f, EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[0], eye[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], eye[2], EPS);
	if (collision_is_stub(f))
		g_assert_cmpfloat_with_epsilon(arrival.position[1], eye[1] - LF_CAMERA_RIG_EYE_HEIGHT, EPS);
	else
		g_assert_cmpfloat(arrival.position[1], <=, eye[1]);
}

/*
 * gaps G8: a model placed after the dungeon's collision went to the
 * collision world (lf.models.place) is solid from the next update.
 */
static void
test_dungeon_late_model_collision(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMesh) mesh = NULL;
	g_autoptr(GrlImage) image = NULL;
	static const guint8 white[4] = { 255, 255, 255, 255 };
	LfMeshPoint face[4];
	LfCollisionHit hit;
	LfCollisionWorld *collision;
	LfTransform engine;
	gfloat from[3];
	gfloat toward[3] = { 1.0f, 0.0f, 0.0f };
	gfloat feet[3];
	gfloat offset[3];
	guint before;
	guint submesh;
	gint index;
	guint k;

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	collision = lf_world_get_collision(f->world);
	before = lf_collision_world_get_triangle_count(collision);

	/* a wall two metres east of a spot clear of the dungeon, 2 m high and 2 m wide:
	 * Daggerfall's Y points down, 40 units a metre */
	memset(face, 0, sizeof(face));
	face[0].x = 80.0f;  face[0].y = 0.0f;   face[0].z = -40.0f;
	face[1].x = 80.0f;  face[1].y = 0.0f;   face[1].z = 40.0f;
	face[2].x = 80.0f;  face[2].y = -80.0f; face[2].z = 40.0f;
	face[3].x = 80.0f;  face[3].y = -80.0f; face[3].z = -40.0f;
	for (k = 0; k < 4; k++)
		face[k].nx = -1.0f;
	image = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, white);
	mesh = lf_mesh_new(7000, 0.0f);
	submesh = lf_mesh_submesh_for_image(mesh, "late-wall", image, white, FALSE);
	lf_mesh_add_face(mesh, submesh, face, 4);
	lf_transform_identity(&engine);
	engine.m[12] = 1000.0f;                 /* far from the dungeon's own walls */
	engine.m[13] = 500.0f;
	engine.m[14] = 1000.0f;
	index = lf_scene_add_model_mesh(lf_world_get_scene(f->world), mesh, &engine, TRUE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(index, >=, 0);

	/* the scene's geometry has it; the world does not yet */
	from[0] = 1000.0f;
	from[1] = 501.0f;
	from[2] = 1000.0f;
	g_assert_false(lf_collision_world_raycast(collision, from, toward, 10.0f, &hit));
	g_assert_cmpuint(lf_collision_world_get_triangle_count(collision), ==, before);

	/* the next update hands the new triangles over */
	feet[0] = 0.0f;
	feet[1] = 0.0f;
	feet[2] = 0.0f;
	lf_world_update(f->world, feet, 0.0, offset);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(collision), >, before);
	g_assert_true(lf_collision_world_raycast(collision, from, toward, 10.0f, &hit));
	g_assert_cmpfloat_with_epsilon(hit.distance, 2.0f, 0.01f);

	/* nothing is added twice by later updates */
	before = lf_collision_world_get_triangle_count(collision);
	lf_world_update(f->world, feet, 0.0, offset);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(collision), ==, before);
}

/* walking in prefers the enter marker; without one, the start marker */
static void
test_dungeon_enter_marker_fallback(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	gfloat eye[3];

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, TRUE, &error));
	g_assert_no_error(error);
	expected_dungeon_start(f, eye);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_cmpfloat_with_epsilon(arrival.position[0], eye[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], eye[2], EPS);
}

/* no dungeon: NOT_FOUND and nothing happens */
static void
test_dungeon_missing(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_world_enter_dungeon(f->world, f->docks, FALSE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_NONE);
	g_assert_null(lf_world_get_scene(f->world));
	g_assert_cmpuint(f->events->len, ==, 0);
}

/* started inside, never outside: the exit loads the exterior at the
 * dungeon's location */
static void
test_dungeon_exit(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const expected[] = {
		"dungeon-exit Castle Test 101,200",
		"location-enter Castle Test 101,200",
		"signal exterior<-dungeon",
		"space-changed exterior<-dungeon",
		NULL
	};
	LfOverworld *overworld;
	LfArrivalPoint arrival;
	gfloat start[3];
	gint x;
	gint y;

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	g_ptr_array_set_size(f->events, 0);

	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);
	drop_noise(f);
	assert_events(f, expected);

	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_EXTERIOR);
	g_assert_null(lf_world_get_scene(f->world));
	overworld = lf_world_get_overworld(f->world);
	g_assert_nonnull(overworld);
	g_assert_true(lf_overworld_get_clock_shared(overworld));
	g_assert_true(lf_overworld_get_world_time(overworld) == f->clock);
	g_assert_true(lf_world_get_map_pixel(f->world, &x, &y));
	g_assert_cmpint(x, ==, CASTLE_X);
	g_assert_cmpint(y, ==, CASTLE_Y);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, CASTLE_NAME);

	/* the whole view distance streamed in */
	g_assert_cmpuint(lf_overworld_get_loaded_count(overworld), ==, 9);
	g_assert_cmpuint(lf_overworld_get_pending_count(overworld), ==, 0);

	/* no dungeon door in the synthetic town: the location's origin */
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_true(lf_overworld_get_map_pixel_start(overworld, CASTLE_X, CASTLE_Y, start));
	assert_vec(arrival.position, start);

	/* outside, nothing more to leave */
	g_assert_false(lf_world_exit_interior(f->world, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
}

/* the dungeon exit arrives outside the location's dungeon door, facing
 * away from it, and the kept exterior is not restarted */
static void
test_dungeon_exit_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfScene *scene;
	LfArrivalPoint arrival;
	gfloat origin[3];
	gfloat model_origin[3];
	gfloat centre[3];
	guint loaded;

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, CASTLE_X, CASTLE_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(f->world);
	scene = lf_overworld_get_pixel_scene(overworld, CASTLE_X, CASTLE_Y);
	g_assert_nonnull(scene);
	g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, CASTLE_X, CASTLE_Y, origin));

	/* a dungeon door 4 units east of its block's origin: out is east */
	model_origin[0] = 10.0f;
	model_origin[1] = 0.0f;
	model_origin[2] = -10.0f;
	centre[0] = 14.0f;
	centre[1] = 1.0f;
	centre[2] = -10.0f;
	add_static_door(scene, 4242, model_origin, centre, NULL);
	g_assert_true(lf_world_find_object(f->world, 4242) != NULL);
	loaded = lf_overworld_get_loaded_count(overworld);

	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, TRUE, &error));
	g_assert_no_error(error);
	/* the real object is only found in its own space */
	g_assert_null(lf_world_find_object(f->world, 4242));
	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);

	g_assert_true(lf_world_get_overworld(f->world) == overworld);
	g_assert_cmpuint(lf_overworld_get_loaded_count(overworld), ==, loaded);
	g_assert_true(lf_overworld_get_pixel_scene(overworld, CASTLE_X, CASTLE_Y) == scene);

	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, CASTLE_X, CASTLE_Y, origin));
	g_assert_cmpfloat_with_epsilon(arrival.position[0],
	                               origin[0] + centre[0] + LF_PLAYER_MOTOR_RADIUS + 0.1f, EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], origin[2] + centre[2], EPS);
	/* facing east (+X) is yaw 90 */
	g_assert_cmpfloat_with_epsilon(arrival.yaw, 90.0f, EPS);
}

/* the exterior: streaming in lf_world_update, the clock left alone */
static void
test_exterior_update(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfArrivalPoint arrival;
	gfloat feet[3];
	gfloat offset[3];
	gdouble before;
	gint x;
	gint y;

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, DOCKS_X, DOCKS_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(f->world);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, DOCKS_NAME);

	/* the session advances the clock, never the world */
	before = clock_stamp(f->clock);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_false(lf_world_update(f->world, arrival.position, 3600.0, offset));
	g_assert_cmpfloat(clock_stamp(f->clock), ==, before);

	/* walking a pixel east streams and moves the floating origin */
	g_ptr_array_set_size(f->events, 0);
	feet[0] = arrival.position[0] + LF_TERRAIN_SIZE;
	feet[1] = arrival.position[1];
	feet[2] = arrival.position[2];
	g_assert_true(lf_world_update(f->world, feet, 0.0, offset));
	g_assert_cmpuint(f->shifts, >=, 1);
	g_assert_cmpfloat_with_epsilon(offset[0], -LF_TERRAIN_SIZE, 0.01f);
	g_assert_true(lf_world_get_map_pixel(f->world, &x, &y));
	g_assert_cmpint(x, ==, CASTLE_X);
	g_assert_cmpint(y, ==, CASTLE_Y);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, CASTLE_NAME);
	g_assert_cmpuint(lf_overworld_get_pending_count(overworld), >, 0);
}

/* enter the tavern from the street and leave it again */
static void
test_building_round_trip(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const enter[] = {
		"interior-enter building=1 type=tavern block=0,0",
		"signal interior<-exterior",
		"space-changed interior<-exterior",
		NULL
	};
	static const gchar * const leave[] = {
		"interior-exit building=1 type=tavern block=0,0",
		"signal exterior<-interior",
		"space-changed exterior<-interior",
		NULL
	};
	LfOverworld *overworld;
	LfArrivalPoint arrival;
	LfBuildingKey key;
	gfloat street[3];
	gfloat eye[3];
	gfloat offset[3];
	gfloat far[3];
	gint type;
	guint loaded;

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, DOCKS_X, DOCKS_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(f->world);
	loaded = lf_overworld_get_loaded_count(overworld);

	/* the player walks a little, then enters through an unknown door */
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	street[0] = arrival.position[0] + 2.0f;
	street[1] = arrival.position[1];
	street[2] = arrival.position[2] - 1.0f;
	lf_world_update(f->world, street, 0.0, NULL);
	g_ptr_array_set_size(f->events, 0);

	g_assert_true(lf_world_enter_building(f->world, f->docks, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	assert_events(f, enter);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_INTERIOR);
	g_assert_nonnull(lf_world_get_scene(f->world));
	g_assert_true(lf_world_get_overworld(f->world) == overworld);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, DOCKS_NAME);
	g_assert_true(lf_world_get_interior(f->world, &key, &type));
	g_assert_cmpuint(key.block_x, ==, 0);
	g_assert_cmpuint(key.block_y, ==, 0);
	g_assert_cmpuint(key.record, ==, TAVERN);
	g_assert_cmpint(type, ==, LF_BUILDING_TYPE_TAVERN);

	expected_tavern_start(f, eye);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_cmpfloat_with_epsilon(arrival.position[0], eye[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], eye[2], EPS);

	/* streaming is suppressed inside: far away updates load nothing */
	far[0] = 10.0f * LF_TERRAIN_SIZE;
	far[1] = 0.0f;
	far[2] = 0.0f;
	g_assert_false(lf_world_update(f->world, far, 1.0, offset));
	g_assert_cmpuint(lf_overworld_get_loaded_count(overworld), ==, loaded);
	g_assert_cmpuint(lf_overworld_get_pending_count(overworld), ==, 0);

	/* out again: where the player stood, same overworld, same pixel */
	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);
	drop_noise(f);
	assert_events(f, leave);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_EXTERIOR);
	g_assert_null(lf_world_get_scene(f->world));
	g_assert_true(lf_world_get_overworld(f->world) == overworld);
	g_assert_cmpuint(lf_overworld_get_loaded_count(overworld), ==, loaded);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_cmpfloat_with_epsilon(arrival.position[0], street[0] + f->shift[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], street[2] + f->shift[2], EPS);
	g_assert_false(lf_world_get_interior(f->world, NULL, NULL));
}

/* through a known door: back out in front of it, facing away */
static void
test_building_door_return(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfScene *scene;
	LfArrivalPoint arrival;
	LfBuildingKey key;
	LfBuildingKey other;
	gfloat origin[3];
	gfloat model_origin[3];
	gfloat centre[3];
	gfloat front[3];
	gfloat expected[3];

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, DOCKS_X, DOCKS_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	scene = lf_overworld_get_pixel_scene(lf_world_get_overworld(f->world), DOCKS_X, DOCKS_Y);
	g_assert_true(lf_overworld_get_pixel_scene_origin(lf_world_get_overworld(f->world),
	                                                  DOCKS_X, DOCKS_Y, origin));

	/* door 0 of the tavern faces south (+Z); door 1 elsewhere */
	key.block_x = 0;
	key.block_y = 0;
	key.record = TAVERN;
	key.door_index = 0;
	other = key;
	other.door_index = 1;
	model_origin[0] = 20.0f;
	model_origin[1] = 0.0f;
	model_origin[2] = -20.0f;
	centre[0] = 20.0f;
	centre[1] = 1.0f;
	centre[2] = -16.0f;
	add_static_door(scene, 5001, model_origin, centre, &key);
	centre[2] = -24.0f;
	add_static_door(scene, 5002, model_origin, centre, &other);
	centre[2] = -16.0f;

	/* the player stands 1.5 south of door 0 */
	front[0] = origin[0] + centre[0];
	front[1] = origin[1];
	front[2] = origin[2] + centre[2] + 1.5f;
	lf_world_update(f->world, front, 0.0, NULL);

	g_assert_true(lf_world_enter_building(f->world, f->docks, 0, 0, TAVERN, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);

	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	expected[0] = origin[0] + centre[0] + f->shift[0];
	expected[2] = origin[2] + centre[2] + LF_PLAYER_MOTOR_RADIUS * 3.0f + f->shift[2];
	g_assert_cmpfloat_with_epsilon(arrival.position[0], expected[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], expected[2], EPS);
	/* facing south (+Z) is yaw 0 */
	g_assert_cmpfloat_with_epsilon(arrival.yaw, 0.0f, EPS);
}

/* failing builds change nothing */
static void
test_building_failures(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfScene *scene;

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	scene = lf_world_get_scene(f->world);
	g_ptr_array_set_size(f->events, 0);

	/* a block outside the 3 x 1 grid */
	g_assert_false(lf_world_enter_building(f->world, f->docks, 5, 0, TAVERN, -1, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* building 0 has no interior */
	g_assert_false(lf_world_enter_building(f->world, f->docks, 0, 0, 0, -1, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);

	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_world_get_scene(f->world) == scene);
	g_assert_cmpuint(f->events->len, ==, 0);
}

/* dungeon -> building (a script teleport) -> out: no return point, so
 * the location's origin */
static void
test_dungeon_to_building(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const expected[] = {
		"dungeon-exit Castle Test 101,200",
		"interior-enter building=1 type=tavern block=1,0",
		"signal interior<-dungeon",
		"space-changed interior<-dungeon",
		NULL
	};
	LfArrivalPoint arrival;
	gfloat start[3];

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	g_ptr_array_set_size(f->events, 0);
	g_assert_true(lf_world_enter_building(f->world, f->docks, 1, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	assert_events(f, expected);

	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_true(lf_overworld_get_map_pixel_start(lf_world_get_overworld(f->world),
	                                               DOCKS_X, DOCKS_Y, start));
	assert_vec(arrival.position, start);
}

/* teleports: random start marker (one marker: the origin) and keep */
static void
test_teleport_arrivals(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	static const gchar * const expected[] = {
		"location-exit Sentinel Docks 100,200",
		"signal exterior<-exterior",
		"space-changed exterior<-exterior",
		NULL
	};
	LfOverworld *overworld;
	LfStreamingPlan *plan;
	LfArrivalPoint arrival;
	gfloat origin[3];
	gfloat start[3];
	gfloat rel[3];
	gfloat feet[3];

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, DOCKS_X, DOCKS_Y,
	                                          LF_ARRIVAL_RANDOM_START_MARKER, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(f->world);
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	g_assert_true(lf_overworld_get_map_pixel_start(overworld, DOCKS_X, DOCKS_Y, start));
	assert_vec(arrival.position, start);

	/* stand somewhere in the pixel, keep that offset in (102, 200) */
	plan = lf_overworld_get_streaming_plan(overworld);
	lf_streaming_plan_get_map_pixel_origin(plan, DOCKS_X, DOCKS_Y, origin);
	rel[0] = 10.0f;
	rel[1] = 0.0f;
	rel[2] = -20.0f;
	feet[0] = origin[0] + rel[0];
	feet[1] = origin[1] + rel[1];
	feet[2] = origin[2] + rel[2];
	lf_world_update(f->world, feet, 0.0, NULL);
	g_ptr_array_set_size(f->events, 0);

	g_assert_true(lf_world_teleport_map_pixel(f->world, DOCKS_X + 2, DOCKS_Y,
	                                          LF_ARRIVAL_KEEP, &error));
	g_assert_no_error(error);
	drop_noise(f);
	assert_events(f, expected);
	g_assert_null(lf_world_get_location(f->world));
	g_assert_true(lf_world_get_arrival(f->world, &arrival));
	lf_streaming_plan_get_map_pixel_origin(plan, DOCKS_X + 2, DOCKS_Y, origin);
	g_assert_cmpfloat_with_epsilon(arrival.position[0], origin[0] + rel[0], EPS);
	g_assert_cmpfloat_with_epsilon(arrival.position[2], origin[2] + rel[2], EPS);
}

/* find_object: the active scene inside, the pixel scenes outside */
static void
test_find_object(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat model_origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat centre[3] = { 1.0f, 1.0f, 0.0f };
	LfSceneObject *door;

	(void)data;
	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	door = add_static_door(lf_world_get_scene(f->world), 77, model_origin, centre, NULL);
	g_assert_true(lf_world_find_object(f->world, 77) == door);
	g_assert_null(lf_world_find_object(f->world, 78));
}

/* without WOODS.WLD there is no exterior; a failed exit stays inside */
static void
test_no_woods(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_false(lf_world_teleport_map_pixel(f->world, DOCKS_X, DOCKS_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_NONE);

	g_assert_true(lf_world_enter_dungeon(f->world, f->castle, FALSE, &error));
	g_assert_no_error(error);
	g_ptr_array_set_size(f->events, 0);
	g_assert_false(lf_world_exit_interior(f->world, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_DUNGEON);
	g_assert_nonnull(lf_world_get_scene(f->world));
	g_assert_cmpuint(f->events->len, ==, 0);
}

/* the overworld's pixel signals and shared clock (U2.4 additions) */
static void
on_pixel(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	(void)overworld;
	(void)x;
	(void)y;
	(*(gint *)user_data)++;
}

static void
test_overworld_signals(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(LfOverworld) own = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) pixels = NULL;
	gfloat start[3];
	gint loaded;
	gint unloaded;
	gdouble before;

	(void)data;
	loaded = 0;
	unloaded = 0;
	overworld = lf_overworld_new_with_clock(f->config, f->hooks, f->assets, f->woods,
	                                        f->maps, f->blocks, f->clock);
	g_signal_connect(overworld, "pixel-loaded", G_CALLBACK(on_pixel), &loaded);
	g_signal_connect(overworld, "pixel-unloaded", G_CALLBACK(on_pixel), &unloaded);

	g_assert_true(lf_overworld_start_at_map_pixel(overworld, DOCKS_X, DOCKS_Y, start, &error));
	g_assert_no_error(error);
	g_assert_cmpint(loaded, ==, 1);
	before = clock_stamp(f->clock);
	lf_overworld_update(overworld, start, 600.0, NULL);
	lf_overworld_load_pending(overworld);
	g_assert_cmpint(loaded, ==, 9);
	g_assert_cmpfloat(clock_stamp(f->clock), ==, before);

	pixels = lf_overworld_list_pixels(overworld);
	g_assert_cmpuint(pixels->len, ==, 9);

	/* a restart announces every pixel it drops */
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 50, 50, NULL, &error));
	g_assert_cmpint(unloaded, ==, 9);

	/* an own clock still runs as in M1 */
	own = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	g_assert_false(lf_overworld_get_clock_shared(own));
	g_assert_true(lf_overworld_get_world_time(own) != f->clock);
}

/*
 * A door in a neighbouring pixel belongs to that pixel's location.
 * Standing in Castle Test, Sentinel Docks' tavern door enters the docks,
 * and a record the docks block does not have does nothing.
 */
static void
test_neighbor_building_door(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfActionSystem) actions = NULL;
	g_autoptr(LfActivation) activation = NULL;
	g_autoptr(LfScene) loose = NULL;
	g_autoptr(GError) error = NULL;
	LfOverworld *overworld;
	LfScene *docks_scene;
	LfSceneObject *door;
	LfSceneObject *missing;
	LfSceneObject *loose_door;
	LfLocation *owner;
	LfActivationResult result;
	LfBuildingKey key;
	gfloat origin[3];
	gfloat centre[3];

	(void)data;
	g_assert_true(lf_world_teleport_map_pixel(f->world, CASTLE_X, CASTLE_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	overworld = lf_world_get_overworld(f->world);
	g_assert_nonnull(overworld);
	docks_scene = lf_overworld_get_pixel_scene(overworld, DOCKS_X, DOCKS_Y);
	g_assert_nonnull(docks_scene);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, CASTLE_NAME);

	origin[0] = 0.0f;
	origin[1] = 0.0f;
	origin[2] = 0.0f;
	centre[0] = 1.0f;
	centre[1] = 1.0f;
	centre[2] = 1.0f;
	memset(&key, 0, sizeof(key));
	key.block_x = 0;
	key.block_y = 0;
	key.record = TAVERN;
	key.door_index = 0;
	door = add_static_door(docks_scene, 9101, origin, centre, &key);
	owner = lf_overworld_get_object_location(overworld, door);
	g_assert_nonnull(owner);
	g_assert_cmpstr(lf_location_get_name(owner), ==, DOCKS_NAME);

	actions = lf_action_system_new(f->hooks, f->world);
	activation = lf_activation_new(f->config, f->hooks, f->world, actions);
	memset(&result, 0, sizeof(result));
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_INTERIOR);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, DOCKS_NAME);

	g_assert_true(lf_world_exit_interior(f->world, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_EXTERIOR);
	/* the way back is the building's pixel, and the exterior restarts there */
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(f->world)), ==, DOCKS_NAME);
	overworld = lf_world_get_overworld(f->world);
	docks_scene = lf_overworld_get_pixel_scene(overworld, DOCKS_X, DOCKS_Y);
	g_assert_nonnull(docks_scene);

	/* the owner's block has no building 99: quiet, and still outside */
	key.record = 99;
	missing = add_static_door(docks_scene, 9102, origin, centre, &key);
	memset(&result, 0, sizeof(result));
	g_assert_true(lf_activation_activate_object(activation, missing, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NOTHING);
	g_assert_cmpint(lf_world_get_space(f->world), ==, LF_SPACE_EXTERIOR);

	loose = lf_scene_new(f->assets, f->hooks);
	key.record = TAVERN;
	loose_door = add_static_door(loose, 9103, origin, centre, &key);
	g_assert_null(lf_overworld_get_object_location(overworld, loose_door));
}

/* the viewer games present no session and have no UI manager */
static void
test_viewer_game(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfGame) game = NULL;

	(void)data;
	scene = lf_scene_new(f->assets, f->hooks);
	game = lf_game_new(f->config, f->hooks, scene, "Viewer");
	g_assert_null(lf_game_get_session(game));
	g_assert_null(lf_game_get_ui(game));
	g_assert_null(lf_game_get_overworld(game));
	g_assert_true(lf_game_get_scene(game) == scene);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/world-spaces/initial", test_initial);
	ADD("/world-spaces/dungeon/start", test_dungeon_start);
	ADD("/world-spaces/dungeon/late-model-collision", test_dungeon_late_model_collision);
	ADD("/world-spaces/dungeon/enter-marker-fallback", test_dungeon_enter_marker_fallback);
	ADD("/world-spaces/dungeon/missing", test_dungeon_missing);
	ADD("/world-spaces/dungeon/exit", test_dungeon_exit);
	ADD("/world-spaces/dungeon/exit-door", test_dungeon_exit_door);
	ADD("/world-spaces/dungeon/to-building", test_dungeon_to_building);
	ADD("/world-spaces/exterior/update", test_exterior_update);
	ADD("/world-spaces/exterior/teleport-arrivals", test_teleport_arrivals);
	ADD("/world-spaces/building/round-trip", test_building_round_trip);
	ADD("/world-spaces/building/door-return", test_building_door_return);
	ADD("/world-spaces/building/failures", test_building_failures);
	ADD("/world-spaces/find-object", test_find_object);
	ADD("/world-spaces/overworld/signals", test_overworld_signals);
	ADD("/world-spaces/building/neighbor-door", test_neighbor_building_door);
	ADD("/world-spaces/game/viewer", test_viewer_game);
	g_test_add("/world-spaces/no-woods", Fixture, NULL, fixture_setup_no_woods, test_no_woods,
	           fixture_teardown);
#undef ADD

	return g_test_run();
}
