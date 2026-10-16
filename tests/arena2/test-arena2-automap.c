/*
 * test-arena2-automap.c - the automaps against real Daggerfall data (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3).  Run with real data only (LIBREFALL_ARENA2 or
 * an autodetected install); every test skips without it.  Checks:
 * Privateer's Hold builds an automap geometry whose triangles are the
 * scene's collision plus its doors and platforms, the start reveals the
 * floor under the player and the entrance, reveal-all and the save
 * state round-trip; the Daggerfall exterior lays out every block with
 * every building class coloured; every town of the Daggerfall region
 * lays out; the window art (AMAP00I0.IMG, the 3D grid button picture
 * AMAP01I0.IMG, TOWN00I0.IMG)
 * decodes at its classic size.  Nothing from the data is printed beyond
 * counts.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

static gchar *
data_path(const gchar *name)
{
	return lf_fs_find_child_ci(arena2, name);
}

typedef struct {
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfBlocksFile *blocks;
	LfMapsFile   *maps;
} World;

static gboolean
world_open(World *w)
{
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autoptr(GError) error = NULL;

	if (require_arena2() == NULL)
		return FALSE;
	w->vfs = lf_vfs_new(arena2);
	w->hooks = lf_hook_bus_new();
	w->assets = lf_assets_new(w->vfs, w->hooks);
	blocks_path = data_path("BLOCKS.BSA");
	maps_path = data_path("MAPS.BSA");
	w->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	w->maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	return TRUE;
}

static void
world_close(World *w)
{
	g_clear_object(&w->maps);
	g_clear_object(&w->blocks);
	g_clear_object(&w->assets);
	g_clear_object(&w->hooks);
	g_clear_object(&w->vfs);
}

static LfLocation *
find_location(
	World       *w,
	const gchar *region,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(w->maps, region, name, &r, &l, &error));
	location = lf_maps_file_get_location(w->maps, r, l, &error);
	g_assert_no_error(error);
	return location;
}

/* the collision triangles of the scene's action models and doors */
static guint
object_triangles(LfScene *scene)
{
	guint total;
	guint i;

	total = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		LfSceneObjectKind kind;
		LfCollisionGeometry *collision;

		object = lf_scene_get_object(scene, i);
		kind = lf_scene_object_get_kind(object);
		collision = lf_scene_object_get_collision(object);
		if ((kind == LF_SCENE_OBJECT_KIND_ACTION || kind == LF_SCENE_OBJECT_KIND_DOOR) &&
		    collision != NULL)
			total += lf_collision_geometry_get_triangle_count(collision);
	}
	return total;
}

/*
 * Privateer's Hold: the geometry, the opening reveal, the entrance,
 * reveal-all and persistence.
 */
static void
test_privateers_hold(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	g_autoptr(LfAutomap) loaded = NULL;
	g_autoptr(LfCollisionWorld) collision = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GTimer) timer = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat start[3];
	gfloat eye[3];
	gboolean discovered;
	guint segment;
	guint floors;
	guint walls;
	guint doors;
	guint revealed;
	guint after_turn;
	guint n;
	guint i;
	const guint8 *surfaces;
	gdouble build_seconds;

	if (!world_open(&w))
		return;
	location = find_location(&w, NULL, "Privateer's Hold");
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);
	scene = lf_scene_new(w.assets, w.hooks);
	g_assert_true(lf_dungeon_builder_build(scene, w.blocks, location, NULL, &options, &error));
	g_assert_no_error(error);

	/* --- geometry: the collision sink plus the objects --- */
	timer = g_timer_new();
	geometry = lf_automap_geometry_new_from_scene(scene);
	build_seconds = g_timer_elapsed(timer, NULL);
	g_assert_cmpuint(lf_automap_geometry_get_triangle_count(geometry), ==,
	                 lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(scene)) +
	                 object_triangles(scene));
	g_assert_cmpuint(lf_automap_geometry_get_segment_count(geometry), >, 50);
	surfaces = lf_automap_geometry_get_surfaces(geometry, &n);
	floors = 0;
	walls = 0;
	doors = 0;
	for (i = 0; i < n; i++) {
		if (surfaces[i] == LF_AUTOMAP_SURFACE_FLOOR)
			floors++;
		else if (surfaces[i] == LF_AUTOMAP_SURFACE_WALL)
			walls++;
		else if (surfaces[i] == LF_AUTOMAP_SURFACE_DOOR)
			doors++;
	}
	g_assert_cmpuint(floors, >, 0);
	g_assert_cmpuint(walls, >, 0);
	g_assert_cmpuint(doors, >, 0);
	g_test_message("Privateer's Hold automap: %u triangles (%u floor, %u wall, %u door), "
	               "%u segments, built in %.3f s", n, floors, walls, doors,
	               lf_automap_geometry_get_segment_count(geometry), build_seconds);
	g_assert_cmpfloat(build_seconds, <, 5.0);

	/* --- the opening: standing at the start --- */
	g_assert_true(lf_scene_get_start(scene, start));
	g_assert_true(lf_automap_geometry_raycast(geometry, start, down, 10.0f, &segment, NULL));

	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, lf_scene_get_collision_geometry(scene),
	                                            &error));
	g_assert_no_error(error);

	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:test", geometry, start);
	memcpy(eye, start, sizeof(eye));
	g_assert_cmpuint(lf_automap_scan(automap, eye, 0.0f, 0.0f, collision), >, 0);
	g_assert_true(lf_automap_is_revealed(automap, segment));
	g_assert_true(lf_automap_get_entrance(automap, NULL, &discovered));
	g_assert_true(discovered);
	revealed = lf_automap_get_revealed_count(automap);
	for (i = 1; i < 8; i++)
		lf_automap_scan(automap, eye, (gfloat)i * 45.0f, 0.0f, collision);
	after_turn = lf_automap_get_revealed_count(automap);
	g_assert_cmpuint(after_turn, >=, revealed);
	g_test_message("Privateer's Hold: %u segments revealed from the start, %u after a turn",
	               revealed, after_turn);
	/* a turn on the spot never shows the whole dungeon */
	g_assert_cmpuint(after_turn, <, lf_automap_geometry_get_segment_count(geometry) / 2u);

	/* --- reveal all, save, load --- */
	state = lf_automap_save_state(automap);
	loaded = lf_automap_new();
	g_assert_true(lf_automap_restore_state(loaded, state, &error));
	g_assert_no_error(error);
	lf_automap_set_space(loaded, "dungeon:test", geometry, NULL);
	g_assert_cmpuint(lf_automap_get_revealed_count(loaded), ==, after_turn);
	lf_automap_reveal_all(loaded);
	g_assert_cmpuint(lf_automap_get_revealed_count(loaded), ==,
	                 lf_automap_geometry_get_segment_count(geometry));
	g_variant_unref(g_steal_pointer(&state));
	state = lf_automap_save_state(loaded);
	g_test_message("Privateer's Hold: save state %" G_GSIZE_FORMAT " bytes",
	               g_variant_get_size(state));

	world_close(&w);
}

/* counts the layout pixels of each DFU colour class */
static void
count_classes(
	GBytes *pixels,
	guint  *temples,
	guint  *shops,
	guint  *taverns,
	guint  *houses,
	guint  *unknown
){
	const guint8 *p;
	gsize size;
	gsize i;

	p = (const guint8 *)g_bytes_get_data(pixels, &size);
	*temples = 0;
	*shops = 0;
	*taverns = 0;
	*houses = 0;
	*unknown = 0;
	for (i = 0; i + 4 <= size; i += 4) {
		if (p[i + 3] == 0)
			continue;
		if (p[i] == 69 && p[i + 1] == 125)
			(*temples)++;
		else if (p[i] == 190 && p[i + 1] == 85)
			(*shops)++;
		else if (p[i] == 85 && p[i + 1] == 117)
			(*taverns)++;
		else if (p[i] == 69 && p[i + 1] == 60)
			(*houses)++;
		else
			(*unknown)++;
	}
}

/* the city of Daggerfall: every block, every class */
static void
test_daggerfall_exterior(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfExteriorAutomap) town = NULL;
	g_autoptr(GBytes) pixels = NULL;
	g_autoptr(GError) error = NULL;
	guint width;
	guint height;
	guint image_w;
	guint image_h;
	guint temples;
	guint shops;
	guint taverns;
	guint houses;
	guint unknown;
	guint labels;
	guint i;

	if (!world_open(&w))
		return;
	location = find_location(&w, "Daggerfall", "Daggerfall");
	town = lf_exterior_automap_new_for_location(w.blocks, location, &error);
	g_assert_no_error(error);
	lf_exterior_automap_get_size(town, &width, &height);
	g_assert_cmpuint(width, ==, lf_location_get_width(location));
	g_assert_cmpuint(height, ==, lf_location_get_height(location));
	g_assert_cmpuint(lf_exterior_automap_get_block_count(town), ==, width * height);
	lf_exterior_automap_get_image_size(town, &image_w, &image_h);
	g_assert_cmpuint(image_w, ==, width * 64u);
	g_assert_cmpuint(image_h, ==, height * 64u);

	pixels = lf_exterior_automap_render(town, FALSE);
	count_classes(pixels, &temples, &shops, &taverns, &houses, &unknown);
	g_test_message("Daggerfall: %ux%u blocks, %u buildings; pixels temple %u shop %u tavern %u "
	               "house %u other %u", width, height,
	               lf_exterior_automap_get_building_count(town), temples, shops, taverns, houses,
	               unknown);
	g_assert_cmpuint(temples, >, 0);
	g_assert_cmpuint(shops, >, 0);
	g_assert_cmpuint(taverns, >, 0);
	g_assert_cmpuint(houses, >, 0);
	g_assert_cmpuint(lf_exterior_automap_get_building_count(town), >, 100);

	/* every building plate is on the layout; public ones are labelled */
	labels = 0;
	for (i = 0; i < lf_exterior_automap_get_building_count(town); i++) {
		const LfExteriorAutomapBuilding *b;
		g_autofree gchar *label = NULL;

		b = lf_exterior_automap_get_building(town, i);
		g_assert_cmpfloat(b->x, >=, 0.0f);
		g_assert_cmpfloat(b->x, <=, (gfloat)image_w);
		g_assert_cmpfloat(b->y, >=, 0.0f);
		g_assert_cmpfloat(b->y, <=, (gfloat)image_h);
		label = lf_exterior_automap_get_building_label(town, i);
		if (label != NULL)
			labels++;
	}
	g_assert_cmpuint(labels, >, 10);
	g_test_message("Daggerfall: %u name plates", labels);
	world_close(&w);
}

/* every town of the Daggerfall region lays out */
static void
test_region_towns(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(GError) error = NULL;
	guint index;
	guint count;
	guint towns;
	guint l;

	if (!world_open(&w))
		return;
	index = lf_maps_file_get_region_index("Daggerfall");
	region = lf_maps_file_get_region(w.maps, index, &error);
	g_assert_no_error(error);
	count = lf_region_get_location_count(region);
	towns = 0;
	for (l = 0; l < count; l++) {
		g_autoptr(LfLocation) location = NULL;
		g_autoptr(LfExteriorAutomap) town = NULL;

		location = lf_maps_file_get_location(w.maps, index, l, &error);
		g_assert_no_error(error);
		if (lf_location_get_width(location) == 0 || lf_location_get_height(location) == 0)
			continue;
		town = lf_exterior_automap_new_for_location(w.blocks, location, &error);
		if (town == NULL)
			g_error("%s: %s", lf_location_get_name(location), error->message);
		g_assert_cmpuint(lf_exterior_automap_get_block_count(town), ==,
		                 lf_location_get_width(location) * lf_location_get_height(location));
		towns++;
	}
	g_test_message("Daggerfall region: %u of %u locations laid out", towns, count);
	g_assert_cmpuint(towns, >, 100);
	world_close(&w);
}

/* the window art decodes at the classic sizes */
static void
test_art(void)
{
	static const struct {
		const gchar *name;
		guint        width;
		guint        height;
	} art[] = {
		{ "AMAP00I0.IMG", 320, 200 },
		{ "AMAP01I0.IMG", 27, 19 },
		{ "TOWN00I0.IMG", 320, 10 }
	};
	guint i;

	if (require_arena2() == NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfImgFile) img = NULL;
		g_autoptr(GError) error = NULL;

		path = data_path(art[i].name);
		g_assert_nonnull(path);
		img = lf_img_file_new_from_file(path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_img_file_get_width(img), ==, art[i].width);
		g_assert_cmpuint(lf_img_file_get_height(img), ==, art[i].height);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the install is found first (the user's HOME); then every test runs
	 * with isolated directories, so saves and autosaves never reach the
	 * user's own */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/automap/privateers-hold", test_privateers_hold);
	g_test_add_func("/arena2/automap/daggerfall-exterior", test_daggerfall_exterior);
	g_test_add_func("/arena2/automap/daggerfall-region", test_region_towns);
	g_test_add_func("/arena2/automap/art", test_art);

	return g_test_run();
}
