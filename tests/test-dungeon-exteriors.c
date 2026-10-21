/*
 * test-dungeon-exteriors.c - matched dungeon exteriors (M23 U23.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The synthetic world is lf_tl_make_world().  ARCH3D holds model 1000
 * (every location's own block) and model 4242 (the blocks the matched
 * rule may pick).  BLOCKS.BSA keeps those location blocks and adds the
 * vanilla names the rule searches for.  A placement of 4242 is a block
 * the rule chose; a placement of 1000 is the block the map stored.
 */

#include <librefall.h>
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define MODEL_CLASSIC  (1000)
#define MODEL_MATCHED  (4242)
#define GROUND_ARCHIVE (302)
#define GROUND_FOREIGN (5)
#define GROUND_GRASS   (8)

/* which extra blocks rewrite_blocks() adds */
#define BLOCK_CAST_L (1)
#define BLOCK_CAST_A (2)
#define BLOCK_DUNG   (4)
#define BLOCK_ALL    (BLOCK_CAST_L | BLOCK_CAST_A | BLOCK_DUNG)

typedef struct {
	gchar     *root;
	gchar     *arena2;
	LfVfs     *vfs;
	LfHookBus *hooks;
	LfAssets  *assets;
	LfScene   *scene;
} Fixture;

static void
write_bytes(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	gsize n;
	const gchar *data;

	path = g_build_filename(dir, name, NULL);
	data = (const gchar *)g_bytes_get_data(bytes, &n);
	g_assert_true(g_file_set_contents(path, data, (gssize)n, &error));
	g_assert_no_error(error);
}

static void
add_block(
	GPtrArray   *names,
	GPtrArray   *records,
	const gchar *name,
	GBytes      *bytes
){
	guint i;

	for (i = 0; i < names->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(names, i), name) == 0) {
			g_bytes_unref(bytes);
			return;
		}
	}
	g_ptr_array_add(names, g_strdup(name));
	g_ptr_array_add(records, bytes);
}

/* location exteriors as model 1000, plus the vanilla names @flags names */
static void
rewrite_blocks(
	const gchar *arena2,
	gint         flags
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GBytes) blocks = NULL;
	g_autoptr(GError) error = NULL;
	guint region_index;
	guint n_regions;

	path = g_build_filename(arena2, "MAPS.BSA", NULL);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	n_regions = lf_maps_file_get_region_count(maps);
	for (region_index = 0; region_index < n_regions; region_index++) {
		g_autoptr(LfRegion) region = NULL;
		guint count;
		guint location_index;

		region = lf_maps_file_get_region(maps, region_index, &error);
		g_assert_no_error(error);
		count = lf_region_get_location_count(region);
		for (location_index = 0; location_index < count; location_index++) {
			g_autoptr(LfLocation) location = NULL;
			const gchar * const *grid;
			guint n;
			guint i;

			location = lf_maps_file_get_location(maps, region_index, location_index, &error);
			g_assert_no_error(error);
			grid = lf_location_get_block_names(location, &n);
			for (i = 0; i < n; i++) {
				add_block(names, records, grid[i],
				          lf_tb_rmb(MODEL_CLASSIC, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0));
			}
		}
	}
	if (flags & BLOCK_CAST_L)
		add_block(names, records, "CASTDL00.RMB",
		          lf_tb_rmb(MODEL_MATCHED, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0));
	if (flags & BLOCK_CAST_A)
		add_block(names, records, "CASTDA00.RMB",
		          lf_tb_rmb(MODEL_MATCHED, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0));
	if (flags & BLOCK_DUNG)
		add_block(names, records, "DUNGDL00.RMB",
		          lf_tb_rmb(MODEL_MATCHED, LF_TL_BUILDING_X, LF_TL_BUILDING_Z, 0));
	blocks = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata,
	                         (GBytes * const *)records->pdata);
	write_bytes(arena2, "BLOCKS.BSA", blocks);
}

static void
rewrite_arch(const gchar *arena2)
{
	g_autoptr(GBytes) classic = NULL;
	g_autoptr(GBytes) matched = NULL;
	g_autoptr(GBytes) archive = NULL;
	guint32 ids[2];
	GBytes *models[2];

	classic = lf_td_quad_model(210, 1, 8, 4);
	matched = lf_td_quad_model(210, 1, 8, 4);
	ids[0] = MODEL_CLASSIC;
	ids[1] = MODEL_MATCHED;
	models[0] = classic;
	models[1] = matched;
	archive = lf_tw_bsa_numbers(2, ids, models);
	write_bytes(arena2, "ARCH3D.BSA", archive);
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	f->root = g_dir_make_tmp("lf-exteriors-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_world(f->root, NULL);
	rewrite_arch(f->arena2);
	rewrite_blocks(f->arena2, GPOINTER_TO_INT(data));
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	f->scene = lf_scene_new(f->assets, f->hooks);
}

static void
fixture_teardown(
	Fixture       *f,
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

static LfMapsFile *
open_maps(Fixture *f)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	path = g_build_filename(f->arena2, "MAPS.BSA", NULL);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	return maps;
}

static LfBlocksFile *
open_blocks(Fixture *f)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfBlocksFile *blocks;

	path = g_build_filename(f->arena2, "BLOCKS.BSA", NULL);
	blocks = lf_blocks_file_new_from_file(path, &error);
	g_assert_no_error(error);
	return blocks;
}

static LfLocation *
find_named(
	LfMapsFile  *maps,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint region;
	guint index;

	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &region, &index, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	return location;
}

static void
options_for(
	LfLocation     *location,
	LfBuildOptions *options,
	LfDungeonExteriorMode mode,
	gboolean        from_ship
){
	LfClimateSettings climate;

	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(options, &climate, LF_CLIMATE_SEASON_SUMMER);
	options->exterior_mode = mode;
	options->from_ship = from_ship;
}

static gboolean
placed(
	LfScene *scene,
	guint32  model
){
	guint n;
	guint i;

	n = lf_scene_get_placement_count(scene);
	for (i = 0; i < n; i++) {
		guint32 id;

		if (lf_scene_get_placement(scene, i, &id, NULL, NULL) && id == model)
			return TRUE;
	}
	return FALSE;
}

static gboolean
ground_record(
	LfScene *scene,
	guint    record
){
	LfModelBatch *models;
	guint n;
	guint i;

	models = lf_scene_get_models(scene);
	n = lf_model_batch_get_material_count(models);
	for (i = 0; i < n; i++) {
		guint archive;
		guint got;

		g_assert_true(lf_model_batch_get_material_texture(models, i, &archive, &got));
		if (archive == GROUND_ARCHIVE && got == record)
			return TRUE;
	}
	return FALSE;
}

/* Castle Test's record, edited, loaded as a new location the builder can draw */
static LfLocation *
location_edited(
	Fixture     *f,
	const gchar *base_name,
	const gchar *name,
	gint         map_id,
	gint         longitude,
	gint         latitude,
	const gchar *dungeon_type,
	gboolean     has_dungeon
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) base = NULL;
	g_autoptr(LfWorldData) world_data = NULL;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *dumped = NULL;
	g_autofree gchar *text = NULL;
	JsonObject *root;
	JsonObject *table;
	LfLocation *location;

	maps = open_maps(f);
	base = find_named(maps, base_name);
	dumped = lf_world_data_dump_location(base, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, dumped, -1, &error));
	g_assert_no_error(error);
	root = json_node_get_object(json_parser_get_root(parser));
	json_object_set_string_member(root, "Name", name);
	table = json_object_get_object_member(root, "MapTableData");
	g_assert_nonnull(table);
	json_object_set_int_member(table, "MapId", map_id);
	json_object_set_int_member(table, "Longitude", longitude);
	json_object_set_int_member(table, "Latitude", latitude);
	if (dungeon_type != NULL)
		json_object_set_string_member(table, "DungeonType", dungeon_type);
	json_object_set_boolean_member(root, "HasDungeon", has_dungeon);
	text = json_to_string(json_parser_get_root(parser), TRUE);
	world_data = lf_world_data_new();
	g_assert_true(lf_world_data_add_text(world_data, "locationnew-Edited-0.json", text, -1,
	                                     "test", 0, &error));
	g_assert_no_error(error);
	list = lf_world_data_get_new_locations(world_data, 0);
	g_assert_cmpuint(list->len, >=, 1);
	location = lf_location_ref((LfLocation *)g_ptr_array_index(list, 0));
	return location;
}

static void
build_location(
	Fixture       *f,
	LfBlocksFile  *blocks,
	LfLocation    *location,
	LfDungeonExteriorMode mode,
	gboolean       from_ship
){
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;

	options_for(location, &options, mode, from_ship);
	g_assert_true(lf_location_builder_build(f->scene, blocks, location, &options, &error));
	g_assert_no_error(error);
}

static void
test_castle_matched(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *preferred = NULL;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_named(maps, "Castle Test");
	preferred = lf_dungeon_exterior_preferred_name(location, LF_CLIMATE_BASE_TEMPERATE);
	g_assert_cmpstr(preferred, ==, "CASTDL00.RMB");
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_MATCHED));
	g_assert_false(placed(f->scene, MODEL_CLASSIC));
	g_assert_true(ground_record(f->scene, GROUND_FOREIGN));
	g_assert_false(ground_record(f->scene, GROUND_GRASS));
}

static void
test_castle_classic(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_named(maps, "Castle Test");
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_CLASSIC, FALSE);
	g_assert_true(placed(f->scene, MODEL_CLASSIC));
	g_assert_false(placed(f->scene, MODEL_MATCHED));
	g_assert_true(ground_record(f->scene, GROUND_FOREIGN));
}

static void
test_cave(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *preferred = NULL;

	(void)data;

	blocks = open_blocks(f);
	location = location_edited(f, "Castle Test", "Scarp Cave", 42, 0, 0, "NaturalCave", TRUE);
	preferred = lf_dungeon_exterior_preferred_name(location, LF_CLIMATE_BASE_TEMPERATE);
	g_assert_cmpstr(preferred, ==, "DUNGDL00.RMB");
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_MATCHED));
	g_assert_false(placed(f->scene, MODEL_CLASSIC));
}

static void
test_foreign_ground(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_named(maps, "Castle Test");
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_MATCHED));
	g_assert_false(placed(f->scene, MODEL_CLASSIC));
	g_assert_true(ground_record(f->scene, GROUND_GRASS));
	g_assert_false(ground_record(f->scene, GROUND_FOREIGN));
}

static void
test_privateer_name(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	gchar *replacement;
	LfDungeonExteriorChoice choice;

	(void)data;

	blocks = open_blocks(f);
	location = location_edited(f, "Castle Test", "Privateer's Hold", 1, 0, 0, NULL, TRUE);
	replacement = NULL;
	choice = lf_dungeon_exteriors_select(location, blocks, NULL, LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                     LF_CLIMATE_BASE_TEMPERATE, FALSE, 0, 0, &replacement);
	g_assert_cmpint(choice, ==, LF_DUNGEON_EXTERIOR_KEEP);
	g_assert_null(replacement);
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_CLASSIC));
	g_assert_false(placed(f->scene, MODEL_MATCHED));
}

static void
test_privateer_ids(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) by_id = NULL;
	g_autoptr(LfLocation) by_pixel = NULL;
	gint longitude;
	gint latitude;
	gchar *replacement;

	(void)data;

	blocks = open_blocks(f);
	by_id = location_edited(f, "Castle Test", "South Watch", 187853213, 0, 0, NULL, TRUE);
	replacement = NULL;
	g_assert_cmpint(lf_dungeon_exteriors_select(by_id, blocks, NULL, LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, FALSE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_KEEP);
	g_assert_null(replacement);

	lf_map_coords_map_pixel_to_longitude_latitude(109, 158, &longitude, &latitude);
	by_pixel = location_edited(f, "Castle Test", "South Watch", 7, longitude, latitude, NULL, TRUE);
	g_assert_cmpint(lf_location_get_summary(by_pixel)->map_pixel_x, ==, 109);
	g_assert_cmpint(lf_location_get_summary(by_pixel)->map_pixel_y, ==, 158);
	g_assert_cmpint(lf_dungeon_exteriors_select(by_pixel, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, FALSE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_KEEP);
}

static void
test_crux_from_ship(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfExteriorAutomap) automap = NULL;
	g_autoptr(GError) error = NULL;
	LfModelBatch *models;
	gchar *replacement;

	(void)data;

	blocks = open_blocks(f);
	location = location_edited(f, "Sentinel Docks", "Mantellan Crux", 1001, 0, 0, NULL, FALSE);
	/* the dumped town is wider than one block; hide still draws none of them */
	replacement = NULL;
	g_assert_cmpint(lf_dungeon_exteriors_select(location, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, TRUE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_HIDE);
	g_free(replacement);
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, TRUE);
	models = lf_scene_get_models(f->scene);
	g_assert_cmpuint(lf_model_batch_get_triangle_count(models), ==, 0);
	g_assert_cmpuint(lf_scene_get_placement_count(f->scene), ==, 0);

	automap = lf_exterior_automap_new_matched(blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                          LF_CLIMATE_BASE_TEMPERATE, TRUE, &error);
	g_assert_no_error(error);
	g_assert_nonnull(automap);
	g_assert_cmpuint(lf_exterior_automap_get_building_count(automap), ==, 0);
}

static void
test_crux_select_cases(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) by_name = NULL;
	g_autoptr(LfLocation) by_site = NULL;
	g_autoptr(LfLocation) ashore = NULL;
	gchar *replacement;

	(void)data;

	blocks = open_blocks(f);
	by_name = location_edited(f, "Sentinel Docks", "The Mantellan Crux Gate", 1001, 0, 0, NULL, FALSE);
	replacement = NULL;
	g_assert_cmpint(lf_dungeon_exteriors_select(by_name, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, TRUE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_HIDE);

	/* classic does not hide it, ship or not */
	g_assert_cmpint(lf_dungeon_exteriors_select(by_name, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_CLASSIC,
	                                            LF_CLIMATE_BASE_TEMPERATE, TRUE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_KEEP);

	by_site = location_edited(f, "Sentinel Docks", "A Clearing", 50000, 0, 0, NULL, FALSE);
	g_assert_cmpint(lf_dungeon_exteriors_select(by_site, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, TRUE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_HIDE);

	ashore = location_edited(f, "Sentinel Docks", "Mantellan Crux", 1001, 0, 0, NULL, FALSE);
	g_assert_cmpint(lf_dungeon_exteriors_select(ashore, blocks, NULL,
	                                            LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, FALSE, 0, 0, &replacement),
	                ==, LF_DUNGEON_EXTERIOR_KEEP);
}

static void
test_block_override_wins(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfWorldData) world_data = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *file = NULL;
	const gchar *block_name;
	guint index;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_named(maps, "Castle Test");
	block_name = lf_location_get_block_name(location, 0, 0);
	g_assert_nonnull(block_name);
	g_assert_true(lf_blocks_file_find_block(blocks, block_name, &index));
	classic = lf_blocks_file_get_rmb(blocks, index, &error);
	g_assert_no_error(error);
	text = lf_world_data_dump_rmb(classic, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	file = g_strdup_printf("%s.json", block_name);
	world_data = lf_world_data_new();
	g_assert_true(lf_world_data_add_text(world_data, file, text, -1, "fde",
	                                     LF_WORLD_DATA_PRIORITY_DFMOD, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_data_has_block(world_data, block_name));
	lf_blocks_file_set_world_data(blocks, world_data);

	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_CLASSIC));
	g_assert_false(placed(f->scene, MODEL_MATCHED));
}

static void
test_automap_matched(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfExteriorAutomap) matched = NULL;
	g_autoptr(LfExteriorAutomap) classic = NULL;
	g_autoptr(GError) error = NULL;
	const LfExteriorAutomapBuilding *building;

	(void)data;

	maps = open_maps(f);
	blocks = open_blocks(f);
	location = find_named(maps, "Castle Test");
	matched = lf_exterior_automap_new_matched(blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                          LF_CLIMATE_BASE_TEMPERATE, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_exterior_automap_get_building_count(matched), >=, 1);
	building = lf_exterior_automap_get_building(matched, 0);
	g_assert_nonnull(building);
	g_assert_cmpuint(building->model_id, ==, MODEL_MATCHED);

	classic = lf_exterior_automap_new_for_location(blocks, location, &error);
	g_assert_no_error(error);
	building = lf_exterior_automap_get_building(classic, 0);
	g_assert_nonnull(building);
	g_assert_cmpuint(building->model_id, ==, MODEL_CLASSIC);
}

static void
test_ruined_castle_name(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *preferred = NULL;

	(void)data;

	location = location_edited(f, "Castle Test", "Ruined Castle", 9, 0, 0, "VampireHaunt", TRUE);
	preferred = lf_dungeon_exterior_preferred_name(location, LF_CLIMATE_BASE_TEMPERATE);
	g_assert_cmpstr(preferred, ==, "CASTDL00.RMB");
}

/* a city with a castle dungeon under it keeps its own streets */
static void
test_city_keeps_blocks(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) base = NULL;
	g_autoptr(LfWorldData) world_data = NULL;
	g_autoptr(GPtrArray) list = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *dumped = NULL;
	g_autofree gchar *text = NULL;
	JsonObject *root;
	JsonObject *table;
	gchar *name;

	(void)data;

	blocks = open_blocks(f);
	maps = open_maps(f);
	base = find_named(maps, "Castle Test");
	dumped = lf_world_data_dump_location(base, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, dumped, -1, &error));
	g_assert_no_error(error);
	root = json_node_get_object(json_parser_get_root(parser));
	json_object_set_string_member(root, "Name", "Castle Town");
	table = json_object_get_object_member(root, "MapTableData");
	json_object_set_int_member(table, "MapId", 77);
	json_object_set_string_member(table, "LocationType", "TownCity");
	json_object_set_boolean_member(root, "HasDungeon", TRUE);
	text = json_to_string(json_parser_get_root(parser), TRUE);
	world_data = lf_world_data_new();
	g_assert_true(lf_world_data_add_text(world_data, "locationnew-Town-0.json", text, -1, "test", 0, &error));
	g_assert_no_error(error);
	list = lf_world_data_get_new_locations(world_data, 0);
	g_assert_cmpuint(list->len, >=, 1);
	location = lf_location_ref((LfLocation *)g_ptr_array_index(list, 0));
	g_assert_cmpint(lf_location_get_summary(location)->location_type, ==, LF_LOCATION_TYPE_TOWN_CITY);
	g_assert_true(lf_location_has_dungeon(location));

	name = NULL;
	g_assert_cmpint(lf_dungeon_exteriors_select(location, blocks, NULL, LF_DUNGEON_EXTERIOR_MODE_MATCHED,
	                                            LF_CLIMATE_BASE_TEMPERATE, FALSE, 0, 0, &name),
	                ==, LF_DUNGEON_EXTERIOR_KEEP);
	g_assert_null(name);
	build_location(f, blocks, location, LF_DUNGEON_EXTERIOR_MODE_MATCHED, FALSE);
	g_assert_true(placed(f->scene, MODEL_CLASSIC));
	g_assert_false(placed(f->scene, MODEL_MATCHED));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, flags, func) \
	g_test_add(path, Fixture, GINT_TO_POINTER(flags), fixture_setup, func, fixture_teardown)

	ADD("/dungeon-exteriors/castle-matched", BLOCK_ALL, test_castle_matched);
	ADD("/dungeon-exteriors/castle-classic", BLOCK_ALL, test_castle_classic);
	ADD("/dungeon-exteriors/cave", BLOCK_ALL, test_cave);
	ADD("/dungeon-exteriors/foreign-ground", BLOCK_CAST_A, test_foreign_ground);
	ADD("/dungeon-exteriors/privateer-name", BLOCK_ALL, test_privateer_name);
	ADD("/dungeon-exteriors/privateer-ids", BLOCK_ALL, test_privateer_ids);
	ADD("/dungeon-exteriors/crux-from-ship", BLOCK_ALL, test_crux_from_ship);
	ADD("/dungeon-exteriors/crux-select", BLOCK_ALL, test_crux_select_cases);
	ADD("/dungeon-exteriors/block-override", BLOCK_ALL, test_block_override_wins);
	ADD("/dungeon-exteriors/automap", BLOCK_ALL, test_automap_matched);
	ADD("/dungeon-exteriors/ruined-castle-name", BLOCK_ALL, test_ruined_castle_name);
	ADD("/dungeon-exteriors/city-keeps-blocks", BLOCK_ALL, test_city_keeps_blocks);
#undef ADD
	return g_test_run();
}
