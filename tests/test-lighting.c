/*
 * test-lighting.c - LfLighting: light records, rules, drawing (U4.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: synthetic ARENA2 trees (tests/fixtures), isolated dirs.
 *
 *   describe          the light of every flat record and context, RDB
 *                     light reaches (data/tables/lighting.yaml)
 *   zones             castle / special lighting zones of a scene
 *   builders          the lights the dungeon, interior and location
 *                     builders record (positions, merge, castle blocks)
 *   dungeon           ambient, torch, fade and the enhancement scales in
 *                     a dungeon session
 *   torch-items       player-torch-from-items with and without a torch
 *   exterior          noon sun, night moon, city lights, night scale
 *   interior          lit and unlit interiors, day and night
 *   draw-headless     begin/end draw without a context: nothing drawn lit
 *   script            lf.lighting.* from Lua
 *   draw-gpu          last, with a display (hidden window opened there):
 *                     the shader lights a
 *                     model batch through the bound light set, the torch
 *                     lights a face turned to it, disabling draws unlit
 */

#include <librefall.h>
#include <libregnum.h>
#include <raylib.h>

#include <math.h>
#include <string.h>

#include "world/lf-lighting-private.h"
#include "world/lf-sky-private.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define EPS (1e-3f)

/* the numbers of data/tables/lighting.yaml the tests rely on */
#define DUNGEON_AMBIENT    (0.12f)
#define INTERIOR_DAY       (0.18f)
#define AMBIENT_ONLY_DAY   (0.8f)
#define EXTERIOR_NOON      (0.9f)
#define EXTERIOR_NIGHT     (0.25f)
#define EXPOSURE           (0.6f)
#define INTERIOR_RADIUS    (10.0f)
#define CITY_RADIUS        (18.0f)
#define DUNGEON_FLAT_RADIUS (6.0f)
#define RDB_RADIUS_SCALE   (3.0f)

/* the tavern of the session fixture's town (lf_tb_rmb_interior()) */
#define TAVERN (1)

/* ------------------------------------------------------------------ */
/* Helpers                                                              */

/* the named location of @world's maps (asserts) */
static LfLocation *
find_location(
	LfWorld     *world,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), NULL, name, &r, &l,
	                                         &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	return location;
}

/* sets the session clock to @hour:00 of a summer day */
static void
set_hour(
	LfSession *session,
	gint       hour
){
	lf_world_time_set(lf_session_get_world_time(session), 405, 5, 10, hour, 0, 0.0);
	lf_world_time_poll_changes(lf_session_get_world_time(session));
}

/* the session's lighting after one long update (fades finished) */
static LfLighting *
settle(LfSession *session)
{
	LfLighting *lighting;

	lighting = lf_session_get_lighting(session);
	lf_lighting_update(lighting, session, 10.0);
	return lighting;
}

/* asserts every channel of @rgb is @value */
static void
assert_gray(
	const gfloat *rgb,
	gfloat        value
){
	guint k;

	for (k = 0; k < 3; k++)
		g_assert_cmpfloat_with_epsilon(rgb[k], value, EPS);
}

/* ------------------------------------------------------------------ */
/* describe / zones                                                     */

static void
test_describe(void)
{
	LfSceneLight light;

	/* a burning flat: warm, archive 210, its record */
	g_assert_true(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, 0, &light));
	g_assert_cmpint(light.kind, ==, LF_SCENE_LIGHT_KIND_FLAT);
	g_assert_cmpint(light.texture_archive, ==, 210);
	g_assert_cmpint(light.texture_record, ==, 0);
	g_assert_cmpfloat(light.color[0], >=, light.color[1]);
	g_assert_cmpfloat(light.color[1], >=, light.color[2]);
	g_assert_cmpfloat(light.color[2], >, 0.0f);
	g_assert_cmpfloat_with_epsilon(light.radius, INTERIOR_RADIUS, EPS);
	g_assert_cmpfloat_with_epsilon(light.intensity, 1.0f, EPS);

	/* the reach follows the context (DFU's light prefabs) */
	g_assert_true(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_EXTERIOR, 0, &light));
	g_assert_cmpfloat_with_epsilon(light.radius, CITY_RADIUS, EPS);
	g_assert_true(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_DUNGEON, 0, &light));
	g_assert_cmpfloat_with_epsilon(light.radius, DUNGEON_FLAT_RADIUS, EPS);

	/* extinguished chandeliers and lamps give no light */
	g_assert_false(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, 7, &light));
	g_assert_false(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, 10, &light));
	g_assert_false(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, 12, &light));

	/* records beyond the table (and nonsense) burn like a lamp */
	g_assert_true(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, 99, &light));
	g_assert_true(lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR, -3, &light));
	g_assert_cmpfloat(light.color[0], >, 0.0f);

	/* an RDB light: radius x GlobalScale x 3, the dungeon prefab's
	 * intensity, no texture */
	lf_lighting_describe_rdb_light(400, &light);
	g_assert_cmpint(light.kind, ==, LF_SCENE_LIGHT_KIND_MARKER);
	g_assert_cmpint(light.texture_archive, ==, -1);
	g_assert_cmpint(light.texture_record, ==, -1);
	g_assert_cmpfloat_with_epsilon(light.radius, 400.0f * LF_WORLD_SCALE * RDB_RADIUS_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(light.intensity, 0.8f, EPS);

	/* a zero radius never makes an invisible light */
	lf_lighting_describe_rdb_light(0, &light);
	g_assert_cmpfloat_with_epsilon(light.radius, DUNGEON_FLAT_RADIUS, EPS);

	g_assert_cmpfloat(lf_lighting_get_merge_distance(), >, 0.0f);
}

static void
test_zones(void)
{
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfScene) scene = NULL;
	LfLightingZoneKind kind;

	root = g_dir_make_tmp("lf-lighting-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	scene = lf_scene_new(assets, hooks);

	g_assert_false(lf_lighting_scene_find_zone(scene, 0.0f, 0.0f, &kind));

	/* corners may come in any order */
	lf_lighting_scene_add_zone(scene, LF_LIGHTING_ZONE_CASTLE, 10.0f, -10.0f, 0.0f, 0.0f);
	lf_lighting_scene_add_zone(scene, LF_LIGHTING_ZONE_SPECIAL, 20.0f, -5.0f, 30.0f, 5.0f);
	g_assert_true(lf_lighting_scene_find_zone(scene, 5.0f, -5.0f, &kind));
	g_assert_cmpint(kind, ==, LF_LIGHTING_ZONE_CASTLE);
	g_assert_true(lf_lighting_scene_find_zone(scene, 25.0f, 0.0f, &kind));
	g_assert_cmpint(kind, ==, LF_LIGHTING_ZONE_SPECIAL);
	g_assert_true(lf_lighting_scene_find_zone(scene, 25.0f, 0.0f, NULL));
	g_assert_false(lf_lighting_scene_find_zone(scene, 15.0f, 0.0f, &kind));
	g_assert_false(lf_lighting_scene_find_zone(scene, 5.0f, 1.0f, &kind));

	g_clear_object(&scene);
	g_clear_object(&assets);
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* builders                                                             */

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
	LfScene   *scene;
} BuildFixture;

static void
build_setup(
	BuildFixture  *f,
	gconstpointer  data
){
	(void)data;

	f->root = g_dir_make_tmp("lf-lighting-XXXXXX", NULL);
	f->arena2 = lf_td_make_arena2(f->root);
	lf_td_add_interior_data(f->arena2);
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
}

static void
build_teardown(
	BuildFixture  *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->scene);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

/*
 * patch_rdb:
 * lf_tb_rdb() with its light object moved onto the light flat (@merge)
 * and/or its start marker flagged as a castle block (magnitude 1).
 */
static GBytes *
patch_rdb(
	gboolean merge,
	gboolean castle
){
	g_autoptr(GBytes) bytes = NULL;
	guint8 *data;
	gsize size;
	gsize i;
	gboolean moved;
	gboolean flagged;

	bytes = lf_tb_rdb(1000, 0);
	data = (guint8 *)g_bytes_unref_to_data(g_steal_pointer(&bytes), &size);
	moved = !merge;
	flagged = !castle;
	for (i = 0; i + 13 <= size; i++) {
		/* the light object's record: x 16, y 0, z 16, type 2 */
		if (!moved && GUINT32_FROM_LE(*(guint32 *)(data + i)) == 16 &&
		    GUINT32_FROM_LE(*(guint32 *)(data + i + 4)) == 0 &&
		    GUINT32_FROM_LE(*(guint32 *)(data + i + 8)) == 16 && data[i + 12] == 2) {
			*(gint32 *)(data + i) = (gint32)GINT32_TO_LE(0);
			*(gint32 *)(data + i + 4) = (gint32)GINT32_TO_LE(-128);
			*(gint32 *)(data + i + 8) = (gint32)GINT32_TO_LE(0);
			moved = TRUE;
		}
		/* the start marker's flat resource: texture 199.10, flags, magnitude */
		if (!flagged && i + 5 <= size &&
		    data[i] == (guint8)((199 << 7 | 10) & 0xff) &&
		    data[i + 1] == (guint8)((199 << 7 | 10) >> 8)) {
			data[i + 4] = 1;
			flagged = TRUE;
		}
	}
	g_assert_true(moved);
	g_assert_true(flagged);
	return g_bytes_new_take(data, size);
}

/* builds an RDB block at grid (1, 2) into the fixture's scene */
static void
build_rdb(
	BuildFixture *f,
	GBytes       *bytes
){
	g_autoptr(LfRdbBlock) block = NULL;
	g_autoptr(GError) error = NULL;

	block = lf_rdb_block_new_from_bytes(bytes, "TEST.RDB", -1, &error);
	g_assert_no_error(error);
	g_assert_true(lf_dungeon_builder_add_rdb(f->scene, block, 1, 2, TRUE, NULL, NULL, &error));
	g_assert_no_error(error);
}

static void
test_builder_dungeon(
	BuildFixture  *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	const LfSceneLight *marker;
	const LfSceneLight *flat;
	LfLightingZoneKind kind;

	(void)data;

	/* the light object (16, 0, 16) and the light flat (0, -128, 0) stand
	 * 3.2 m apart: two lights, the object's first */
	bytes = lf_tb_rdb(1000, 0);
	build_rdb(f, bytes);
	g_assert_cmpuint(lf_scene_get_light_count(f->scene), ==, 2);

	marker = lf_scene_get_light(f->scene, 0);
	g_assert_cmpint(marker->kind, ==, LF_SCENE_LIGHT_KIND_MARKER);
	g_assert_cmpfloat_with_epsilon(marker->position[0], (2048.0f + 16.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(marker->position[1], 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(marker->position[2], -(4096.0f + 16.0f) * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(marker->radius, 512.0f * LF_WORLD_SCALE * RDB_RADIUS_SCALE, EPS);
	g_assert_cmpuint(marker->load_id, !=, 0);

	flat = lf_scene_get_light(f->scene, 1);
	g_assert_cmpint(flat->kind, ==, LF_SCENE_LIGHT_KIND_FLAT);
	g_assert_cmpint(flat->texture_record, ==, 1);
	g_assert_cmpfloat_with_epsilon(flat->position[0], 2048.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(flat->position[1], 128.0f * LF_WORLD_SCALE, EPS);
	g_assert_cmpfloat_with_epsilon(flat->radius, DUNGEON_FLAT_RADIUS, EPS);
	g_assert_cmpuint(flat->load_id, !=, marker->load_id);

	/* no castle marker: no zone */
	g_assert_false(lf_lighting_scene_find_zone(f->scene, 2048.0f * LF_WORLD_SCALE + 1.0f,
	                                           -4096.0f * LF_WORLD_SCALE - 1.0f, &kind));
}

static void
test_builder_dungeon_merge_castle(
	BuildFixture  *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	LfLightingZoneKind kind;
	gfloat x0;
	gfloat z1;

	(void)data;

	/* the light object on the flat: one source, one light */
	bytes = patch_rdb(TRUE, TRUE);
	build_rdb(f, bytes);
	g_assert_cmpuint(lf_scene_get_light_count(f->scene), ==, 1);
	g_assert_cmpint(lf_scene_get_light(f->scene, 0)->kind, ==, LF_SCENE_LIGHT_KIND_MARKER);

	/* the castle block covers grid (1, 2): X 1..2 sides, Z -3..-2 sides */
	x0 = LF_RDB_SIDE;
	z1 = -2.0f * LF_RDB_SIDE;
	g_assert_true(lf_lighting_scene_find_zone(f->scene, x0 + 1.0f, z1 - 1.0f, &kind));
	g_assert_cmpint(kind, ==, LF_LIGHTING_ZONE_CASTLE);
	g_assert_false(lf_lighting_scene_find_zone(f->scene, x0 - 1.0f, z1 - 1.0f, &kind));
	g_assert_false(lf_lighting_scene_find_zone(f->scene, x0 + 1.0f, z1 + 1.0f, &kind));
}

static void
test_builder_interior(
	BuildFixture  *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	const LfSceneLight *light;
	gfloat marker[3];
	guint k;

	(void)data;

	/* named as DFU's ARMRGL01.RMB, whose bad model filter drops the
	 * fixture's missing model 31000 */
	bytes = lf_tb_rmb_interior(TRUE);
	block = lf_rmb_block_new_from_bytes(bytes, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	g_assert_true(lf_interior_builder_build(f->scene, block, 1, NULL, &error));
	g_assert_no_error(error);

	/* the 210.3 candle: one light where AddLight puts it (the marker) */
	g_assert_cmpuint(lf_scene_get_light_count(f->scene), ==, 1);
	light = lf_scene_get_light(f->scene, 0);
	g_assert_cmpint(light->kind, ==, LF_SCENE_LIGHT_KIND_FLAT);
	g_assert_cmpint(light->texture_record, ==, 3);
	g_assert_cmpfloat_with_epsilon(light->radius, INTERIOR_RADIUS, EPS);
	g_assert_true(lf_scene_get_marker(f->scene, LF_SCENE_MARKER_LIGHT, 0, marker));
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat_with_epsilon(light->position[k], marker[k], EPS);
	g_assert_cmpuint(light->load_id, !=, 0);
}

static void
test_builder_location(
	BuildFixture  *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;
	const LfSceneLight *light;
	gfloat base[3];
	gfloat w;
	gfloat h;
	guint archive;
	guint record;
	guint i;
	gboolean found;

	(void)data;

	bytes = lf_tb_rmb(1000, 0, 0, 0);
	block = lf_rmb_block_new_from_bytes(bytes, "TEST.RMB", &error);
	g_assert_no_error(error);
	lf_build_options_init(&options);
	options.ground = FALSE;
	g_assert_true(lf_location_builder_add_rmb(f->scene, block, 0, 0, &options, &error));
	g_assert_no_error(error);

	/* the 210.1 lamp: a city light on top of its billboard */
	g_assert_cmpuint(lf_scene_get_light_count(f->scene), ==, 1);
	light = lf_scene_get_light(f->scene, 0);
	g_assert_cmpfloat_with_epsilon(light->radius, CITY_RADIUS, EPS);
	found = FALSE;
	for (i = 0; i < lf_scene_get_flat_count(f->scene); i++) {
		g_assert_true(lf_scene_get_flat(f->scene, i, &archive, &record, base));
		if (archive == 210)
			found = TRUE;
		if (archive == 210)
			break;
	}
	g_assert_true(found);
	g_assert_true(lf_assets_get_billboard_size(f->assets, 210, 1, &w, &h, &error));
	g_assert_cmpfloat_with_epsilon(light->position[0], base[0], EPS);
	g_assert_cmpfloat_with_epsilon(light->position[1], base[1] + h, EPS);
	g_assert_cmpfloat_with_epsilon(light->position[2], base[2], EPS);
}

/* ------------------------------------------------------------------ */
/* Session rules                                                        */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
} SessionFixture;

static void
session_setup(
	SessionFixture *f,
	gconstpointer   data
){
	(void)data;

	lf_ts_world_setup(&f->world);
	f->session = lf_ts_world_new_session(&f->world);
}

/* as session_setup(), every town block with building interiors */
static void
session_setup_interiors(
	SessionFixture *f,
	gconstpointer   data
){
	(void)data;

	lf_ts_world_setup(&f->world);
	/* rewrites the same ARENA2 (the winter textures stay) */
	g_free(lf_tl_make_spaces_world(f->world.root));
	f->session = lf_ts_world_new_session(&f->world);
}

static void
session_teardown(
	SessionFixture *f,
	gconstpointer   data
){
	(void)data;

	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* enters the fixture's dungeon */
static void
enter_dungeon(SessionFixture *f)
{
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	castle = find_location(world, LF_TS_DUNGEON_NAME);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
}

static void
test_dungeon(
	SessionFixture *f,
	gconstpointer   data
){
	LfLighting *lighting;
	LfScene *scene;
	gfloat rgb[3];
	gfloat pos[3];
	gfloat feet[3];
	gfloat radius;
	gfloat direction[3];

	(void)data;

	/* before a world: white, no sun, no torch (the unlit M3 look) */
	lighting = settle(f->session);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, 1.0f);
	g_assert_false(lf_lighting_get_sun(lighting, NULL, NULL));
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, 0);

	enter_dungeon(f);
	lighting = settle(f->session);
	scene = lf_world_get_scene(lf_session_get_world(f->session));
	g_assert_nonnull(scene);

	/* DFU's dungeon ambient, no sun */
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, DUNGEON_AMBIENT);
	g_assert_false(lf_lighting_get_sun(lighting, direction, rgb));

	/* the scene's lights, engine space (the scene is not moved) */
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, lf_scene_get_light_count(scene));
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), >, 0);
	g_assert_cmpfloat_with_epsilon(lf_lighting_get_light(lighting, 0)->position[0],
	                               lf_scene_get_light(scene, 0)->position[0], EPS);
	g_assert_null(lf_lighting_get_light(lighting, lf_lighting_get_light_count(lighting)));

	/* the torch burns at the eye with the full reach */
	g_assert_true(lf_lighting_get_torch(lighting, pos, rgb, &radius));
	g_assert_cmpfloat_with_epsilon(radius, LF_LIGHTING_TORCH_RADIUS, EPS);
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat_with_epsilon(pos[0], feet[0], EPS);
	g_assert_cmpfloat_with_epsilon(pos[1], feet[1] + LF_CAMERA_RIG_EYE_HEIGHT, EPS);
	g_assert_cmpfloat(rgb[0], >, 0.0f);

	/* full torch, no window glow underground */
	{
		gfloat window[3];

		g_assert_cmpfloat_with_epsilon(lf_lighting_get_torch_intensity(lighting), 1.0f, 1e-4f);
		lf_lighting_get_window_emission(lighting, window);
		assert_gray(window, 0.0f);
	}

	/* DFU's dungeon fog: exponential 0.005 to black */
	{
		LfFogSettings fog;

		g_assert_true(lf_lighting_get_fog(lighting, &fog));
		g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_EXPONENTIAL);
		g_assert_cmpfloat_with_epsilon(fog.density, 0.005f, 1e-6f);
		assert_gray(fog.rgb, 0.0f);
	}

	/* the ambient scale fades in over DFU's three seconds */
	g_object_set(f->world.config, "enhancements-dungeon-ambient-light-scale", 0.5, NULL);
	lf_lighting_update(lighting, f->session, 1.5);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, DUNGEON_AMBIENT * 0.75f);
	lf_lighting_update(lighting, f->session, 1.5);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, DUNGEON_AMBIENT * 0.5f);

	/* the torch scale shortens the reach; 0 puts it out */
	g_object_set(f->world.config, "enhancements-player-torch-light-scale", 0.5, NULL);
	settle(f->session);
	g_assert_true(lf_lighting_get_torch(lighting, NULL, NULL, &radius));
	g_assert_cmpfloat_with_epsilon(radius, LF_LIGHTING_TORCH_RADIUS * 0.5f, EPS);
	g_object_set(f->world.config, "enhancements-player-torch-light-scale", 0.0, NULL);
	settle(f->session);
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, &radius));
	g_assert_cmpfloat(radius, ==, 0.0f);

	/* the session ticks it too */
	lf_session_step(f->session, 1.0 / 60.0);
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, lf_scene_get_light_count(scene));
}

static void
test_torch_items(
	SessionFixture *f,
	gconstpointer   data
){
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) torch = NULL;
	g_autoptr(LfItem) bandage = NULL;
	g_autoptr(GError) error = NULL;
	LfLighting *lighting;
	LfItemCollection *items;
	gfloat radius;

	(void)data;

	g_assert_nonnull(lf_session_get_player(f->session));
	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	g_object_set(f->world.config, "enhancements-player-torch-from-items", TRUE, NULL);
	enter_dungeon(f);

	/* no light source: dark even in a dungeon */
	lighting = settle(f->session);
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));

	/* a bandage is no light source */
	templates = lf_ti_template_table();
	bandage = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 2, &error);
	g_assert_no_error(error);
	lf_item_collection_add(items, bandage);
	settle(f->session);
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));

	/* a torch (template 247) burns with its reach x the scale */
	torch = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(torch), ==, 247);
	lf_item_collection_add(items, torch);
	g_object_set(f->world.config, "enhancements-player-torch-light-scale", 0.5, NULL);
	settle(f->session);
	g_assert_true(lf_lighting_get_torch(lighting, NULL, NULL, &radius));
	g_assert_cmpfloat_with_epsilon(radius, 8.0f * 0.5f, EPS);

	/* burnt out: dark again */
	lf_item_set_condition(torch, 0);
	settle(f->session);
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));
}

/* teleports to the fixture's town */
static void
go_to_town(SessionFixture *f)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	/* the overworld streams the town in */
	lf_world_update(world, arrival.position, 0.0, NULL);
}

static void
test_exterior(
	SessionFixture *f,
	gconstpointer   data
){
	LfLighting *lighting;
	gfloat rgb[3];
	gfloat direction[3];
	guint city;

	(void)data;

	go_to_town(f);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==,
	                LF_SPACE_EXTERIOR);

	/* noon: the sun shines down, ambient near noon, city lights off */
	set_hour(f->session, 12);
	lighting = settle(f->session);
	g_assert_true(lf_lighting_get_sun(lighting, direction, rgb));
	g_assert_cmpfloat(direction[1], <, -0.9f);
	g_assert_cmpfloat(rgb[0], >, 0.3f);
	lf_lighting_get_ambient(lighting, rgb);
	g_assert_cmpfloat(rgb[0], >, EXTERIOR_NIGHT * EXPOSURE);
	g_assert_cmpfloat(rgb[0], <=, EXTERIOR_NOON * EXPOSURE + EPS);
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, 0);

	/* sunny fog: linear from the eye, in the sky's horizon colour.
	 * Distant terrain is on, so the clear-weather fog stretches to the
	 * horizon ring instead of stopping at the streamed draw distance. */
	{
		LfFogSettings fog;
		LfOverworld *overworld;
		gfloat sky[3];
		gfloat reach;

		overworld = lf_world_get_overworld(lf_session_get_world(f->session));
		reach = lf_overworld_get_view_reach(overworld);
		g_assert_true(lf_lighting_get_fog(lighting, &fog));
		g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_LINEAR);
		g_assert_cmpfloat(fog.start, ==, 0.0f);
		g_assert_cmpfloat_with_epsilon(fog.end, reach, 0.1f);
		g_assert_cmpfloat(reach, >, lf_overworld_get_draw_distance(overworld));
		lf_overworld_get_sky_horizon_color(overworld, sky);
		g_assert_cmpfloat_with_epsilon(fog.rgb[0], sky[0], EPS);
		g_assert_cmpfloat_with_epsilon(fog.rgb[2], sky[2], EPS);

		/* snow (the session's weather): exponential 0.005, grey */
		g_assert_nonnull(lf_session_get_weather(f->session));
		lf_weather_set_weather(lf_session_get_weather(f->session), LF_WEATHER_TYPE_SNOW, NULL);
		settle(f->session);
		g_assert_cmpint(lf_lighting_get_fog_weather(lighting), ==, LF_FOG_WEATHER_SNOW);
		g_assert_true(lf_lighting_get_fog(lighting, &fog));
		g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_EXPONENTIAL);
		assert_gray(fog.rgb, 0.5f);
		lf_weather_set_weather(lf_session_get_weather(f->session), LF_WEATHER_TYPE_SUNNY, NULL);
		settle(f->session);
		g_assert_cmpint(lf_lighting_get_fog_weather(lighting), ==, LF_FOG_WEATHER_SUNNY);
	}

	/* by day the glass shows DFU's day window colour x 0.5 */
	{
		gfloat window[3];

		lf_lighting_get_window_emission(lighting, window);
		g_assert_cmpfloat_with_epsilon(window[0], 0.349f * 0.5f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(window[2], 0.698f * 0.5f, 1e-3f);
	}

	/* midnight: night ambient, the faint moon, the torch, city lights */
	set_hour(f->session, 0);
	settle(f->session);
	{
		gfloat window[3];

		/* lit windows (night colour x 0.8) and a torch at the exposure */
		lf_lighting_get_window_emission(lighting, window);
		g_assert_cmpfloat_with_epsilon(window[0], 0.8f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(window[1], 0.714f * 0.8f, 1e-3f);
		g_assert_cmpfloat_with_epsilon(lf_lighting_get_torch_intensity(lighting),
		                               EXPOSURE, 1e-4f);
	}
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, EXTERIOR_NIGHT * EXPOSURE);
	g_assert_true(lf_lighting_get_sun(lighting, direction, rgb));
	g_assert_cmpfloat(direction[1], <, 0.0f);
	g_assert_cmpfloat(rgb[2], >, rgb[0]);
	g_assert_true(lf_lighting_get_torch(lighting, NULL, NULL, NULL));
	city = lf_lighting_get_light_count(lighting);
	g_assert_cmpuint(city, >, 0);
	g_assert_cmpfloat_with_epsilon(lf_lighting_get_light(lighting, 0)->radius, CITY_RADIUS, EPS);

	/* the night scale dims the night ambient and the moon */
	g_object_set(f->world.config, "enhancements-night-ambient-light-scale", 0.0, NULL);
	settle(f->session);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, 0.0f);
	g_assert_false(lf_lighting_get_sun(lighting, NULL, NULL));
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, city);

	/* morning: the lights go out again */
	set_hour(f->session, 10);
	settle(f->session);
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, 0);
}

/*
 * set_lighting_table:
 * Replaces the built-in "lighting" table with data/tables/lighting.yaml,
 * with candle record 3 put out when @candle_out (flat colours are read
 * when a light is built, so the next build sees it).
 */
static void
set_lighting_table(gboolean candle_out)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	gchar *line;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", "lighting.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	if (candle_out) {
		line = strstr(text, "- candle   # 3 candle");
		g_assert_nonnull(line);
		memcpy(line, "- out     ", strlen("- out     "));
	}
	g_assert_true(lf_tables_load_data(lf_tables_get_default(), "lighting", text, &error));
	g_assert_no_error(error);
}

static void
test_interior(
	SessionFixture *f,
	gconstpointer   data
){
	g_autoptr(LfLocation) town = NULL;
	g_autoptr(GError) error = NULL;
	LfLighting *lighting;
	LfWorld *world;
	gfloat rgb[3];

	(void)data;

	go_to_town(f);
	world = lf_session_get_world(f->session);
	town = find_location(world, LF_TS_TOWN_NAME);
	set_hour(f->session, 12);

	/* the tavern has a candle: DFU's classic interior ambient + its light */
	g_assert_true(lf_world_enter_building(world, town, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	lighting = settle(f->session);
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, 1);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, INTERIOR_DAY);
	g_assert_false(lf_lighting_get_sun(lighting, NULL, NULL));
	g_assert_false(lf_lighting_get_torch(lighting, NULL, NULL, NULL));

	/* at night a little purple */
	set_hour(f->session, 23);
	settle(f->session);
	lf_lighting_get_ambient(lighting, rgb);
	g_assert_cmpfloat_with_epsilon(rgb[0], 0.20f, EPS);
	g_assert_cmpfloat_with_epsilon(rgb[1], 0.18f, EPS);

	/* without a burning light (a table that puts the candle out): DFU's
	 * ambient-lit interior, never black, and the torch */
	set_lighting_table(TRUE);
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(world, town, 0, 0, TAVERN, -1, &error));
	g_assert_no_error(error);
	set_hour(f->session, 12);
	settle(f->session);
	set_lighting_table(FALSE);
	g_assert_cmpuint(lf_lighting_get_light_count(lighting), ==, 0);
	lf_lighting_get_ambient(lighting, rgb);
	assert_gray(rgb, AMBIENT_ONLY_DAY);
	g_assert_true(lf_lighting_get_torch(lighting, NULL, NULL, NULL));
}

/* without a graphics context nothing switches to the shader */
static void
test_draw_headless(
	SessionFixture *f,
	gconstpointer   data
){
	LfLighting *lighting;
	const gfloat eye[3] = { 0.0f, 1.7f, 0.0f };

	(void)data;

	enter_dungeon(f);
	lighting = settle(f->session);
	g_assert_true(lf_lighting_get_enabled(lighting));

	lf_lighting_begin_draw(lighting, eye);
	g_assert_null(lf_lighting_get_draw_shader());
	g_assert_null(lrg_light_set_get_bound());
	lf_lighting_end_draw(lighting);
	lf_lighting_end_draw(lighting);
	lf_lighting_release_gpu(lighting);

	/* the debug switch */
	lf_lighting_set_enabled(lighting, FALSE);
	g_assert_false(lf_lighting_get_enabled(lighting));
	lf_lighting_begin_draw(lighting, eye);
	g_assert_null(lf_lighting_get_draw_shader());
	lf_lighting_end_draw(lighting);
	lf_lighting_set_enabled(lighting, TRUE);
}

/* ------------------------------------------------------------------ */
/* Script API                                                           */

static void
test_script(
	SessionFixture *f,
	gconstpointer   data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LrgScripting *scripting;
	GValue value = G_VALUE_INIT;
	LfLighting *lighting;
	const gchar *source;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	enter_dungeon(f);
	lighting = settle(f->session);

	source =
		"ambient = lf.lighting.ambient()\n"
		"red = lf.lighting.ambient(0)\n"
		"bad_channel = not pcall(lf.lighting.ambient, 3)\n"
		"sun = lf.lighting.sun()\n"
		"sun_red = lf.lighting.sun(0)\n"
		"torch = lf.lighting.torch()\n"
		"radius = lf.lighting.torch_radius()\n"
		"lights = lf.lighting.lights()\n"
		"x0 = lf.lighting.light_x(0)\n"
		"r0 = lf.lighting.light_radius(0)\n"
		"no_light = not pcall(lf.lighting.light_y, lights)\n"
		"no_index = not pcall(lf.lighting.light_z, 'x')\n"
		"was = lf.lighting.enabled()\n"
		"lf.lighting.set_enabled(false)\n"
		"now = lf.lighting.enabled()\n"
		"flat = lf_lighting_lights()\n";
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "lighting.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));

	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define NUMBER(name, expected) G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_cmpfloat_with_epsilon(G_VALUE_HOLDS_DOUBLE(&value) ? g_value_get_double(&value) : \
		                               (gdouble)g_value_get_int64(&value), (expected), EPS); \
		g_value_unset(&value); \
	} G_STMT_END
#define BOOLEAN(name, expected) G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_cmpint(g_value_get_boolean(&value), ==, (expected)); \
		g_value_unset(&value); \
	} G_STMT_END

	NUMBER("ambient", DUNGEON_AMBIENT);
	NUMBER("red", DUNGEON_AMBIENT);
	BOOLEAN("bad_channel", TRUE);
	BOOLEAN("sun", FALSE);
	NUMBER("sun_red", 0.0);
	BOOLEAN("torch", TRUE);
	NUMBER("radius", LF_LIGHTING_TORCH_RADIUS);
	NUMBER("lights", (gdouble)lf_lighting_get_light_count(lighting));
	NUMBER("x0", lf_lighting_get_light(lighting, 0)->position[0]);
	NUMBER("r0", lf_lighting_get_light(lighting, 0)->radius);
	BOOLEAN("no_light", TRUE);
	BOOLEAN("no_index", TRUE);
	BOOLEAN("was", TRUE);
	BOOLEAN("now", FALSE);
	NUMBER("flat", (gdouble)lf_lighting_get_light_count(lighting));
	g_assert_false(lf_lighting_get_enabled(lighting));

#undef NUMBER
#undef BOOLEAN
}

/* ------------------------------------------------------------------ */
/* GPU                                                                  */

static gboolean graphics_available = FALSE;
static GrlWindow *test_window = NULL;

/* the session's runtime directory, before the dirs were isolated (the
 * Wayland socket lives there) */
static gchar *real_runtime_dir = NULL;

/* a hidden window when a display exists */
static gboolean
init_graphics(void)
{
	const gchar *display;
	const gchar *wayland;

	display = g_getenv("DISPLAY");
	wayland = g_getenv("WAYLAND_DISPLAY");
	if ((display == NULL || display[0] == '\0') && (wayland == NULL || wayland[0] == '\0'))
		return FALSE;

	/* the isolated XDG_RUNTIME_DIR hides the Wayland socket: name it by
	 * its full path */
	if (wayland != NULL && wayland[0] != '\0' && !g_path_is_absolute(wayland) &&
	    real_runtime_dir != NULL) {
		g_autofree gchar *socket = NULL;

		socket = g_build_filename(real_runtime_dir, wayland, NULL);
		if (!g_file_test(socket, G_FILE_TEST_EXISTS))
			return FALSE;
		g_setenv("WAYLAND_DISPLAY", socket, TRUE);
	}

	SetTraceLogLevel(LOG_WARNING);
	SetConfigFlags(FLAG_WINDOW_HIDDEN);
	test_window = grl_window_new(8, 8, "lf-lighting-test");
	if (test_window == NULL || !grl_window_is_ready(test_window)) {
		g_clear_object(&test_window);
		return FALSE;
	}
	return TRUE;
}

/* where the GPU test draws: far from the fixture dungeon's own lights */
#define FAR_X (2000.0f)
#define FAR_Z (-2000.0f)

/*
 * render_quad:
 * Draws @batch (model 1000: a 0.25 m square on the ground, facing up)
 * moved to (FAR_X, 0, FAR_Z) through the rlgl matrix stack, as the
 * overworld moves its scenes, seen from straight above into a 16x16
 * target between the lighting's begin and end; returns the centre pixel.
 */
static Color
render_quad(
	LfLighting   *lighting,
	LfModelBatch *batch
){
	RenderTexture2D rt;
	Camera3D camera;
	Image shot;
	Color centre;
	const gfloat eye[3] = { FAR_X + 0.125f, 1.0f, FAR_Z - 0.125f };

	rt = LoadRenderTexture(16, 16);
	memset(&camera, 0, sizeof(camera));
	camera.position = (Vector3){ eye[0], eye[1], eye[2] };
	camera.target = (Vector3){ eye[0], 0.0f, eye[2] };
	camera.up = (Vector3){ 0.0f, 0.0f, -1.0f };
	camera.fovy = 10.0f;
	camera.projection = CAMERA_PERSPECTIVE;

	BeginTextureMode(rt);
	ClearBackground((Color){ 0, 0, 255, 255 });
	BeginMode3D(camera);
	lf_lighting_begin_draw(lighting, eye);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(FAR_X, 0.0f, FAR_Z);
	lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
	grl_rlgl_pop_matrix();
	lf_lighting_end_draw(lighting);
	EndMode3D();
	EndTextureMode();

	shot = LoadImageFromTexture(rt.texture);
	centre = GetImageColor(shot, 8, 8);
	UnloadImage(shot);
	UnloadRenderTexture(rt);
	return centre;
}

static void
test_draw_gpu(
	SessionFixture *f,
	gconstpointer   data
){
	g_autoptr(LfModelBatch) batch = NULL;
	g_autoptr(GError) error = NULL;
	LfLighting *lighting;
	LrgLightSet *bound;
	Color unlit;
	Color dim;
	Color torch;
	const gfloat eye[3] = { 0.0f, 1.7f, 0.0f };
	gfloat feet[3];

	(void)data;
	graphics_available = init_graphics();
	if (!graphics_available) {
		g_test_skip("no display: the lighting shader needs a graphics context");
		return;
	}

	batch = lf_model_batch_new(lf_session_get_assets(f->session));
	g_assert_true(lf_model_batch_add_model(batch, 1000, NULL, 0, &error));
	g_assert_no_error(error);
	g_assert_true(lf_model_batch_upload(batch, &error));
	g_assert_no_error(error);

	/* the dungeon with its torch far away: ambient only */
	enter_dungeon(f);
	feet[0] = -FAR_X;
	feet[1] = 0.0f;
	feet[2] = -FAR_Z;
	lf_session_teleport_player(f->session, feet);
	lighting = settle(f->session);

	/* between begin and end: the shader and the bound light set (scene
	 * lights plus the torch) */
	lf_lighting_begin_draw(lighting, eye);
	g_assert_nonnull(lf_lighting_get_draw_shader());
	bound = lrg_light_set_get_bound();
	g_assert_nonnull(bound);
	g_assert_cmpuint(lrg_light_set_get_point_light_count(bound), ==,
	                 lf_lighting_get_light_count(lighting) + 1);
	g_assert_cmpuint(lrg_light_set_get_active_count(bound), <=, LRG_LIGHT_SET_MAX_ACTIVE);
	lf_lighting_end_draw(lighting);
	g_assert_null(lf_lighting_get_draw_shader());
	g_assert_null(lrg_light_set_get_bound());

	/* disabled: the texture as is */
	lf_lighting_set_enabled(lighting, FALSE);
	unlit = render_quad(lighting, batch);
	lf_lighting_set_enabled(lighting, TRUE);
	g_assert_false(unlit.r == 0 && unlit.g == 0 && unlit.b == 255);
	g_assert_cmpuint((guint)unlit.r + unlit.g + unlit.b, >, 30);

	/* lit by the dungeon ambient alone: about 12 % of it, never black
	 * when the texture is not */
	dim = render_quad(lighting, batch);
	g_test_message("unlit %u %u %u, ambient %u %u %u", unlit.r, unlit.g, unlit.b,
	               dim.r, dim.g, dim.b);
	g_assert_cmpfloat(fabs((gdouble)dim.r - (gdouble)unlit.r * DUNGEON_AMBIENT), <=, 3.0);
	g_assert_cmpfloat(fabs((gdouble)dim.g - (gdouble)unlit.g * DUNGEON_AMBIENT), <=, 3.0);

	/* the torch 1.7 m above the face it lights (normals point out) */
	feet[0] = FAR_X + 0.125f;
	feet[1] = 0.0f;
	feet[2] = FAR_Z - 0.125f;
	lf_session_teleport_player(f->session, feet);
	settle(f->session);
	torch = render_quad(lighting, batch);
	g_test_message("torch %u %u %u", torch.r, torch.g, torch.b);
	g_assert_cmpuint(torch.g, >, dim.g + (unlit.g / 4));

	/* a second release is harmless */
	lf_lighting_release_gpu(lighting);
	lf_lighting_release_gpu(lighting);
}

/* DFU WeatherManager's fog settings per space and weather */
static void
test_fog_settings(void)
{
	LfFogSettings fog;

	lf_lighting_get_fog_settings(LF_SPACE_NONE, LF_FOG_WEATHER_SUNNY, &fog);
	g_assert_false(fog.enabled);

	lf_lighting_get_fog_settings(LF_SPACE_EXTERIOR, LF_FOG_WEATHER_SUNNY, &fog);
	g_assert_true(fog.enabled);
	g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_LINEAR);
	g_assert_cmpfloat(fog.end, ==, 2400.0f);
	g_assert_true(fog.sky_color);
	lf_lighting_get_fog_settings(LF_SPACE_EXTERIOR, LF_FOG_WEATHER_OVERCAST, &fog);
	g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_LINEAR);

	/* rain keeps the sky colour, denser weather turns grey */
	lf_lighting_get_fog_settings(LF_SPACE_EXTERIOR, LF_FOG_WEATHER_RAIN, &fog);
	g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_EXPONENTIAL);
	g_assert_cmpfloat_with_epsilon(fog.density, 0.003f, 1e-6f);
	g_assert_true(fog.sky_color);
	lf_lighting_get_fog_settings(LF_SPACE_EXTERIOR, LF_FOG_WEATHER_SNOW, &fog);
	g_assert_cmpfloat_with_epsilon(fog.density, 0.005f, 1e-6f);
	g_assert_false(fog.sky_color);
	assert_gray(fog.rgb, 0.5f);
	lf_lighting_get_fog_settings(LF_SPACE_EXTERIOR, LF_FOG_WEATHER_HEAVY_FOG, &fog);
	g_assert_cmpfloat_with_epsilon(fog.density, 0.05f, 1e-6f);

	/* interiors and dungeons: black exponential, the weather ignored */
	lf_lighting_get_fog_settings(LF_SPACE_INTERIOR, LF_FOG_WEATHER_SNOW, &fog);
	g_assert_cmpint(fog.type, ==, LRG_FOG_TYPE_EXPONENTIAL);
	g_assert_cmpfloat_with_epsilon(fog.density, 0.001f, 1e-6f);
	assert_gray(fog.rgb, 0.0f);
	g_assert_false(fog.sky_color);
	lf_lighting_get_fog_settings(LF_SPACE_DUNGEON, LF_FOG_WEATHER_RAIN, &fog);
	g_assert_cmpfloat_with_epsilon(fog.density, 0.005f, 1e-6f);

	/* the session weather's fog */
	g_assert_cmpint(lf_lighting_fog_weather_for(LF_WEATHER_TYPE_SUNNY), ==, LF_FOG_WEATHER_SUNNY);
	g_assert_cmpint(lf_lighting_fog_weather_for(LF_WEATHER_TYPE_CLOUDY), ==, LF_FOG_WEATHER_OVERCAST);
	g_assert_cmpint(lf_lighting_fog_weather_for(LF_WEATHER_TYPE_FOG), ==, LF_FOG_WEATHER_HEAVY_FOG);
	g_assert_cmpint(lf_lighting_fog_weather_for(LF_WEATHER_TYPE_THUNDER), ==, LF_FOG_WEATHER_RAIN);
	g_assert_cmpint(lf_lighting_fog_weather_for(LF_WEATHER_TYPE_SNOW), ==, LF_FOG_WEATHER_SNOW);
}

int
main(
	int   argc,
	char *argv[]
){
	gint result;

	real_runtime_dir = g_strdup(g_getenv("XDG_RUNTIME_DIR"));
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/lighting/describe", test_describe);
	g_test_add_func("/lighting/zones", test_zones);
	g_test_add_func("/lighting/fog-settings", test_fog_settings);
	g_test_add("/lighting/builder-dungeon", BuildFixture, NULL,
	           build_setup, test_builder_dungeon, build_teardown);
	g_test_add("/lighting/builder-dungeon-merge-castle", BuildFixture, NULL,
	           build_setup, test_builder_dungeon_merge_castle, build_teardown);
	g_test_add("/lighting/builder-interior", BuildFixture, NULL,
	           build_setup, test_builder_interior, build_teardown);
	g_test_add("/lighting/builder-location", BuildFixture, NULL,
	           build_setup, test_builder_location, build_teardown);
	g_test_add("/lighting/dungeon", SessionFixture, NULL,
	           session_setup, test_dungeon, session_teardown);
	g_test_add("/lighting/torch-items", SessionFixture, NULL,
	           session_setup, test_torch_items, session_teardown);
	g_test_add("/lighting/exterior", SessionFixture, NULL,
	           session_setup, test_exterior, session_teardown);
	g_test_add("/lighting/interior", SessionFixture, NULL,
	           session_setup_interiors, test_interior, session_teardown);
	g_test_add("/lighting/draw-headless", SessionFixture, NULL,
	           session_setup, test_draw_headless, session_teardown);
	g_test_add("/lighting/script", SessionFixture, NULL,
	           session_setup, test_script, session_teardown);
	g_test_add("/lighting/draw-gpu", SessionFixture, NULL,
	           session_setup, test_draw_gpu, session_teardown);

	result = g_test_run();
	g_clear_object(&test_window);
	g_free(real_runtime_dir);
	return result;
}
