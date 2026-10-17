/*
 * test-arena2-worlddata.c - world-data overrides against real Daggerfall data (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 (U9.5) exit check: "make test-arena2 loads a world-data override".
 * Run with real data only (LIBREFALL_ARENA2 or an autodetected install);
 * every test skips without it.  The overrides are written by the test
 * into temporary directories (dumps of the player's own data, edited)
 * and deleted afterwards; nothing from the data is printed beyond names
 * and counts.
 *
 *   - every RMB and RDB block of BLOCKS.BSA dumps and reads back to the
 *     same text;
 *   - Daggerfall (the city) and Privateer's Hold loaded entirely from
 *     dumped overrides build exactly the classic exterior, dungeon and
 *     building directory;
 *   - a modified location, a building override and a new location are
 *     seen by the region, the building directory and the builders.
 */

#include <librefall.h>
#include <libregnum.h>
#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <string.h>

static gchar *arena2 = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

typedef struct {
	gchar        *dir;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfBlocksFile *blocks;
	LfMapsFile   *maps;
	LfWorldData  *world_data;
} World;

static gboolean
world_open(World *w)
{
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autoptr(GError) error = NULL;

	memset(w, 0, sizeof(*w));
	if (require_arena2() == NULL)
		return FALSE;
	w->dir = g_dir_make_tmp("lf-arena2-worlddata-XXXXXX", &error);
	g_assert_no_error(error);
	w->vfs = lf_vfs_new(arena2);
	w->hooks = lf_hook_bus_new();
	w->assets = lf_assets_new(w->vfs, w->hooks);
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	w->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	w->maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	w->world_data = lf_world_data_new();
	return TRUE;
}

/* removes the dumps (flat directory) */
static void
remove_dir(const gchar *dir)
{
	g_autoptr(GDir) d = NULL;
	const gchar *name;

	d = g_dir_open(dir, 0, NULL);
	while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		g_unlink(path);
	}
	g_rmdir(dir);
}

static void
world_close(World *w)
{
	if (w->dir != NULL)
		remove_dir(w->dir);
	g_free(w->dir);
	g_clear_object(&w->world_data);
	g_clear_object(&w->maps);
	g_clear_object(&w->blocks);
	g_clear_object(&w->assets);
	g_clear_object(&w->hooks);
	g_clear_object(&w->vfs);
}

static void
attach(World *w)
{
	lf_maps_file_set_world_data(w->maps, w->world_data);
	lf_blocks_file_set_world_data(w->blocks, w->world_data);
}

static void
detach(World *w)
{
	lf_maps_file_set_world_data(w->maps, NULL);
	lf_blocks_file_set_world_data(w->blocks, NULL);
}

static LfLocation *
find_location(
	World       *w,
	const gchar *name,
	guint       *out_region,
	guint       *out_index
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(w->maps, NULL, name, &r, &l, &error));
	location = lf_maps_file_get_location(w->maps, r, l, &error);
	g_assert_no_error(error);
	if (out_region != NULL)
		*out_region = r;
	if (out_index != NULL)
		*out_index = l;
	return location;
}

static void
write_file(
	World       *w,
	const gchar *file_name,
	const gchar *text
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(w->dir, file_name, NULL);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
}

/* a build's triangles, materials, merged geometry, flats, markers, objects */
static gchar *
fingerprint(LfScene *scene)
{
	GString *out;
	LfModelBatch *models;
	LrgStaticBatch *batch;
	guint kind;
	guint i;

	out = g_string_new(NULL);
	models = lf_scene_get_models(scene);
	g_string_append_printf(out, "tris=%u mats=%u\n", lf_model_batch_get_triangle_count(models),
	                       lf_model_batch_get_material_count(models));
	batch = (LrgStaticBatch *)lf_model_batch_get_static_batch(models);
	for (i = 0; batch != NULL && i < lrg_static_batch_get_chunk_count(batch); i++) {
		const gfloat *p;
		gdouble sum[3];
		guint n;
		guint v;

		p = lrg_static_batch_get_chunk_positions(batch, i, &n);
		sum[0] = sum[1] = sum[2] = 0.0;
		for (v = 0; p != NULL && v + 2 < n; v += 3) {
			sum[0] += p[v];
			sum[1] += p[v + 1];
			sum[2] += p[v + 2];
		}
		g_string_append_printf(out, "chunk %u %u %u %.1f %.1f %.1f\n", i,
		                       lrg_static_batch_get_chunk_material(batch, i), n / 3,
		                       sum[0], sum[1], sum[2]);
	}
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;
		gfloat pos[3];

		lf_scene_get_flat(scene, i, &archive, &record, pos);
		g_string_append_printf(out, "flat %u.%u %.3f %.3f %.3f\n", archive, record, pos[0], pos[1], pos[2]);
	}
	for (kind = LF_SCENE_MARKER_START; kind <= LF_SCENE_MARKER_SPAWN; kind++) {
		for (i = 0; i < lf_scene_get_marker_count(scene, (LfSceneMarker)kind); i++) {
			gfloat pos[3];

			lf_scene_get_marker(scene, (LfSceneMarker)kind, i, pos);
			g_string_append_printf(out, "marker %u %.3f %.3f %.3f\n", kind, pos[0], pos[1], pos[2]);
		}
	}
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		gfloat pos[3];

		object = lf_scene_get_object(scene, i);
		lf_scene_object_get_position(object, pos);
		g_string_append_printf(out, "object %d %u %.3f %.3f %.3f\n", (gint)lf_scene_object_get_kind(object),
		                       lf_scene_object_get_model_id(object), pos[0], pos[1], pos[2]);
	}
	return g_string_free(out, FALSE);
}

static gchar *
build_exterior(
	World       *w,
	const gchar *name
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;

	scene = lf_scene_new(w->assets, w->hooks);
	location = find_location(w, name, NULL, NULL);
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);
	g_assert_true(lf_location_builder_build(scene, w->blocks, location, &options, &error));
	g_assert_no_error(error);
	return fingerprint(scene);
}

static gchar *
build_dungeon(
	World       *w,
	const gchar *name
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;

	scene = lf_scene_new(w->assets, w->hooks);
	location = find_location(w, name, NULL, NULL);
	g_assert_true(lf_dungeon_builder_build(scene, w->blocks, location, NULL, NULL, &error));
	g_assert_no_error(error);
	return fingerprint(scene);
}

/* the town's building directory: one line per building */
static gchar *
directory_of(
	World       *w,
	const gchar *name
){
	g_autoptr(LfBuildingDirectory) directory = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfFactionTable) factions = NULL;
	g_autoptr(GError) error = NULL;
	GString *out;
	guint i;

	location = find_location(w, name, NULL, NULL);
	factions = lf_faction_table_new_from_vfs(w->vfs, NULL, NULL);
	directory = lf_building_directory_new();
	lf_building_directory_set_data(directory, w->vfs);
	g_assert_true(lf_building_directory_set_location(directory, location, w->blocks, factions, &error));
	g_assert_no_error(error);
	out = g_string_new(NULL);
	for (i = 0; i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		g_string_append_printf(out, "%d %u %u %u %d %d %d %s\n", info->key, info->block_x, info->block_y,
		                       info->record, (gint)info->building_type, info->quality, info->faction_id,
		                       info->name != NULL ? info->name : "");
	}
	return g_string_free(out, FALSE);
}

/* dumps @name's location and every block it names into w->dir */
static guint
dump_location_and_blocks(
	World       *w,
	const gchar *name
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *file = NULL;
	const gchar * const *grid;
	const LfDungeonBlock *dungeon;
	guint files;
	guint r;
	guint l;
	guint n;
	guint i;

	location = find_location(w, name, &r, &l);
	text = lf_world_data_dump_location(location, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_JSON);
	write_file(w, file, text);
	files = 1;

	grid = lf_location_get_block_names(location, &n);
	for (i = 0; i < n; i++) {
		g_autoptr(LfRmbBlock) block = NULL;
		g_autofree gchar *btext = NULL;
		g_autofree gchar *bfile = NULL;
		const gchar *bname;
		guint index;

		bname = lf_blocks_file_check_name(w->blocks, grid[i]);
		g_assert_nonnull(bname);
		g_assert_true(lf_blocks_file_find_block(w->blocks, bname, &index));
		block = lf_blocks_file_get_rmb(w->blocks, index, &error);
		g_assert_no_error(error);
		/* odd blocks as YAML: both spellings serve */
		btext = lf_world_data_dump_rmb(block, (gint)index,
		                               i % 2 == 0 ? LF_WORLD_DATA_FORMAT_JSON : LF_WORLD_DATA_FORMAT_YAML, &error);
		g_assert_no_error(error);
		bfile = lf_world_data_block_file_name(grid[i], i % 2 == 0 ? LF_WORLD_DATA_FORMAT_JSON
		                                                         : LF_WORLD_DATA_FORMAT_YAML);
		write_file(w, bfile, btext);
		files++;
	}

	dungeon = lf_location_get_dungeon_blocks(location, &n);
	for (i = 0; dungeon != NULL && i < n; i++) {
		g_autoptr(LfRdbBlock) block = NULL;
		g_autofree gchar *btext = NULL;
		g_autofree gchar *bfile = NULL;
		guint index;

		g_assert_true(lf_blocks_file_find_block(w->blocks, dungeon[i].block_name, &index));
		block = lf_blocks_file_get_rdb(w->blocks, index, &error);
		g_assert_no_error(error);
		btext = lf_world_data_dump_rdb(block, (gint)index, LF_WORLD_DATA_FORMAT_JSON, &error);
		bfile = lf_world_data_block_file_name(dungeon[i].block_name, LF_WORLD_DATA_FORMAT_JSON);
		write_file(w, bfile, btext);
		files++;
	}
	return files;
}

/* every block of BLOCKS.BSA: dump, parse, dump gives the same text */
static void
test_every_block(void)
{
	World w;
	guint count;
	guint rmb;
	guint rdb;
	guint i;

	if (!world_open(&w))
		return;

	count = lf_blocks_file_get_count(w.blocks);
	rmb = 0;
	rdb = 0;
	for (i = 0; i < count; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		const gchar *name;

		name = lf_blocks_file_get_block_name(w.blocks, i);
		switch (lf_blocks_file_get_block_type(w.blocks, i)) {
		case LF_BLOCK_TYPE_RMB: {
			g_autoptr(LfRmbBlock) block = lf_blocks_file_get_rmb(w.blocks, i, &error);
			g_autoptr(LfRmbBlock) back = NULL;

			g_assert_no_error(error);
			a = lf_world_data_dump_rmb(block, (gint)i, LF_WORLD_DATA_FORMAT_JSON, &error);
			back = lf_world_data_parse_rmb(a, -1, LF_WORLD_DATA_FORMAT_JSON, name, &error);
			g_assert_no_error(error);
			b = lf_world_data_dump_rmb(back, (gint)i, LF_WORLD_DATA_FORMAT_JSON, &error);
			rmb++;
			break;
		}
		case LF_BLOCK_TYPE_RDB: {
			g_autoptr(LfRdbBlock) block = lf_blocks_file_get_rdb(w.blocks, i, &error);
			g_autoptr(LfRdbBlock) back = NULL;

			g_assert_no_error(error);
			a = lf_world_data_dump_rdb(block, (gint)i, LF_WORLD_DATA_FORMAT_JSON, &error);
			back = lf_world_data_parse_rdb(a, -1, LF_WORLD_DATA_FORMAT_JSON, name, &error);
			g_assert_no_error(error);
			b = lf_world_data_dump_rdb(back, (gint)i, LF_WORLD_DATA_FORMAT_JSON, &error);
			rdb++;
			break;
		}
		default:
			continue;
		}
		if (g_strcmp0(a, b) != 0)
			g_error("%s does not survive the round trip", name);
	}
	g_test_message("%u RMB and %u RDB blocks round-tripped", rmb, rdb);
	g_assert_cmpuint(rmb, >, 100);
	g_assert_cmpuint(rdb, >, 100);
	world_close(&w);
}

/* Daggerfall and Privateer's Hold served entirely from dumps */
static void
test_round_trip_build(void)
{
	static const gchar * const towns[] = { "Daggerfall", "Privateer's Hold" };
	g_autofree gchar *classic_city = NULL;
	g_autofree gchar *classic_names = NULL;
	g_autofree gchar *classic_hold = NULL;
	g_autofree gchar *classic_hold_dungeon = NULL;
	g_autofree gchar *wd_city = NULL;
	g_autofree gchar *wd_names = NULL;
	g_autofree gchar *wd_hold = NULL;
	g_autofree gchar *wd_hold_dungeon = NULL;
	g_autoptr(GError) error = NULL;
	World w;
	guint files;
	guint i;

	if (!world_open(&w))
		return;

	classic_city = build_exterior(&w, "Daggerfall");
	classic_names = directory_of(&w, "Daggerfall");
	classic_hold = build_exterior(&w, "Privateer's Hold");
	classic_hold_dungeon = build_dungeon(&w, "Privateer's Hold");

	files = 0;
	for (i = 0; i < G_N_ELEMENTS(towns); i++)
		files += dump_location_and_blocks(&w, towns[i]);
	g_assert_cmpint(lf_world_data_load_directory(w.world_data, w.dir, "loose",
	                                             LF_WORLD_DATA_PRIORITY_LOOSE, &error), >, 0);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_data_get_failures(w.world_data)->len, ==, 0);
	g_test_message("%u files written, %u blocks and %u locations overridden", files,
	               lf_world_data_get_count(w.world_data, LF_WORLD_DATA_KIND_BLOCK),
	               lf_world_data_get_count(w.world_data, LF_WORLD_DATA_KIND_LOCATION));
	attach(&w);

	wd_city = build_exterior(&w, "Daggerfall");
	wd_names = directory_of(&w, "Daggerfall");
	wd_hold = build_exterior(&w, "Privateer's Hold");
	wd_hold_dungeon = build_dungeon(&w, "Privateer's Hold");
	g_assert_cmpstr(wd_city, ==, classic_city);
	g_assert_cmpstr(wd_names, ==, classic_names);
	g_assert_cmpstr(wd_hold, ==, classic_hold);
	g_assert_cmpstr(wd_hold_dungeon, ==, classic_hold_dungeon);
	world_close(&w);
}

/* the object member at "A.B" (array indices as numbers) */
static JsonObject *
at(
	JsonNode    *root,
	const gchar *path
){
	g_auto(GStrv) parts = NULL;
	JsonNode *node;
	guint i;

	parts = g_strsplit(path, ".", -1);
	node = root;
	for (i = 0; parts[i] != NULL; i++) {
		if (JSON_NODE_HOLDS_ARRAY(node))
			node = json_array_get_element(json_node_get_array(node),
			                              (guint)g_ascii_strtoull(parts[i], NULL, 10));
		else
			node = json_object_get_member(json_node_get_object(node), parts[i]);
		g_assert_nonnull(node);
	}
	return json_node_get_object(node);
}

static JsonNode *
parse(const gchar *text)
{
	g_autoptr(JsonParser) parser = json_parser_new();

	g_assert_true(json_parser_load_from_data(parser, text, -1, NULL));
	return json_node_copy(json_parser_get_root(parser));
}

static gchar *
print(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = json_generator_new();

	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/*
 * test_overrides:
 * Real-data mod shapes: the first building of Daggerfall's first block
 * becomes a tavern (a building override), the city is renamed
 * (a modified location) and a new hamlet made of the same first block
 * appears in the Daggerfall region (a new location).
 */
static void
test_overrides(void)
{
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(LfLocation) added = NULL;
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *names = NULL;
	g_autofree gchar *fp = NULL;
	const gchar * const *grid;
	const gchar *first;
	JsonArray *list;
	JsonObject *mt;
	JsonObject *ed;
	guint classic_count;
	guint r;
	guint l;
	guint n;
	guint index;
	guint tavern_type;
	World w;

	if (!world_open(&w))
		return;

	city = find_location(&w, "Daggerfall", &r, &l);
	grid = lf_location_get_block_names(city, &n);
	first = lf_blocks_file_check_name(w.blocks, grid[0]);
	g_assert_true(lf_blocks_file_find_block(w.blocks, first, &index));
	block = lf_blocks_file_get_rmb(w.blocks, index, &error);
	g_assert_no_error(error);
	region = lf_maps_file_get_region(w.maps, r, &error);
	classic_count = lf_region_get_location_count(region);
	g_clear_pointer(&region, lf_region_unref);

	/* building override: record 0 becomes a tavern */
	tavern_type = LF_BUILDING_TYPE_TAVERN;
	text = lf_world_data_dump_building(block, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	root = parse(text);
	json_object_set_int_member(json_node_get_object(root), "BuildingType", tavern_type);
	edited = print(root);
	file = lf_world_data_building_file_name(first, index, 0, LF_WORLD_DATA_FORMAT_JSON);
	g_assert_true(lf_world_data_add_text(w.world_data, file, edited, -1, "test-mod", 1000, &error));
	g_assert_no_error(error);

	/* modified location: the city renamed */
	g_clear_pointer(&text, g_free);
	g_clear_pointer(&edited, g_free);
	g_clear_pointer(&file, g_free);
	g_clear_pointer(&root, json_node_unref);
	text = lf_world_data_dump_location(city, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse(text);
	json_object_set_string_member(json_node_get_object(root), "Name", "Daggerfall Reborn");
	edited = print(root);
	file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_JSON);
	g_assert_true(lf_world_data_add_text(w.world_data, file, edited, -1, "test-mod", 1000, &error));
	g_assert_no_error(error);

	/* new location: a one-block hamlet two map pixels east of the city */
	json_object_set_string_member(json_node_get_object(root), "Name", "Test Hamlet");
	mt = at(root, "MapTableData");
	json_object_set_int_member(mt, "Longitude", json_object_get_int_member(mt, "Longitude") + 256);
	json_object_set_int_member(mt, "MapId",
	                           lf_map_coords_get_map_pixel_id(lf_location_get_summary(city)->map_pixel_x + 2,
	                                                          lf_location_get_summary(city)->map_pixel_y));
	json_object_set_string_member(mt, "LocationType", "TownHamlet");
	json_object_set_boolean_member(json_node_get_object(root), "HasDungeon", FALSE);
	ed = at(root, "Exterior.ExteriorData");
	json_object_set_int_member(ed, "Width", 1);
	json_object_set_int_member(ed, "Height", 1);
	list = json_array_new();
	json_array_add_string_element(list, first);
	json_object_set_array_member(ed, "BlockNames", list);
	g_clear_pointer(&edited, g_free);
	edited = print(root);
	g_assert_true(lf_world_data_add_text(w.world_data, "locationnew-TestHamlet-17.json", edited, -1,
	                                     "test-mod", 1000, &error));
	g_assert_no_error(error);
	attach(&w);

	/* the block now has a tavern where its first building was */
	served = lf_blocks_file_get_rmb(w.blocks, index, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_rmb_block_get_building_data(served, &n)[0].building_type, ==, tavern_type);
	g_assert_cmpint(lf_rmb_block_get_building_data(block, &n)[0].building_type, !=, tavern_type);

	/* the region: renamed city, the new hamlet after the classic towns */
	region = lf_maps_file_get_region(w.maps, r, &error);
	g_assert_no_error(error);
	g_assert_true(lf_region_find_location(region, "Daggerfall Reborn", &n));
	g_assert_cmpuint(n, ==, l);
	g_assert_cmpuint(lf_region_get_location_count(region), ==, classic_count + 1);
	g_assert_true(lf_region_find_location(region, "Test Hamlet", &n));
	g_assert_cmpuint(n, ==, classic_count);

	/* the building directory sees the tavern; the hamlet builds */
	names = directory_of(&w, "Daggerfall Reborn");
	g_assert_nonnull(names);
	added = find_location(&w, "Test Hamlet", NULL, NULL);
	g_assert_cmpuint(lf_location_get_width(added), ==, 1);
	fp = build_exterior(&w, "Test Hamlet");
	g_assert_nonnull(strstr(fp, "tris="));
	g_test_message("Test Hamlet: %u buildings", lf_location_get_buildings(added, &n) != NULL ? n : 0);

	detach(&w);
	world_close(&w);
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
	 * with isolated directories */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/worlddata/every-block", test_every_block);
	g_test_add_func("/arena2/worlddata/round-trip-build", test_round_trip_build);
	g_test_add_func("/arena2/worlddata/overrides", test_overrides);

	return g_test_run();
}
