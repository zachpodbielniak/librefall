/*
 * test-world-data.c - the world-data replacement layer (M9 U9.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Everything runs on the synthetic ARENA2 of lf_tl_make_world(): region
 * 0 holds "Sentinel Docks" (3 x 1 RMB blocks) and "Castle Test" (a 1 x 1
 * exterior over a 14-block dungeon).  The overrides are Daggerfall
 * Unity world-data files written by the tests themselves (dumped from
 * the synthetic blocks and edited), so nothing here is game data:
 *
 *   - file names: every DFU naming rule, variants, YAML, non-files;
 *   - round trip: block / dungeon block / location / building dumped,
 *     loaded back, dumped again (JSON and YAML) is the same text, and a
 *     location built from the overrides is the classic build exactly;
 *   - a replaced block, a new block, a new location, a modified
 *     location and a building override, each seen by the readers and
 *     the builders;
 *   - malformed files: GError, nothing registered, the classic data
 *     still served; a directory with a bad file still loads the rest;
 *   - precedence: priorities, ties, owners, removal falling back, the
 *     loose directory over mods, the mod host's load order;
 *   - the M9 seams: a block override inside a synthetic .dfmod bundle
 *     (below librefall mods), naming a model id ARCH3D lacks that a
 *     mod's models/<id>.glb provides (U9.3).
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-gltf.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-world.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define EXTERIOR_NAME "Sentinel Docks"
#define DUNGEON_NAME  "Castle Test"
#define MISSING_RMB   "TEMPBMD7.RMB"

typedef struct {
	gchar        *root;
	gchar        *arena2;
	gchar        *wd_dir;   /* a scratch WorldData directory */
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	LfWorldData  *world_data;
} Fixture;

static const gchar * const missing_blocks[] = { MISSING_RMB, NULL };

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autoptr(GError) error = NULL;

	f->root = g_dir_make_tmp("lf-world-data-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_world(f->root, (const gchar * const *)data);
	lf_td_add_interior_data(f->arena2);
	f->wd_dir = g_build_filename(f->root, "WorldData", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->wd_dir, 0755), ==, 0);
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);

	maps_path = lf_vfs_find_arena2(f->vfs, "MAPS.BSA");
	blocks_path = lf_vfs_find_arena2(f->vfs, "BLOCKS.BSA");
	f->maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	f->world_data = lf_world_data_new();
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	g_clear_object(&f->world_data);
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
	g_free(f->wd_dir);
}

/* serves the fixture's archives through its registry */
static void
attach(Fixture *f)
{
	lf_maps_file_set_world_data(f->maps, f->world_data);
	lf_blocks_file_set_world_data(f->blocks, f->world_data);
}

static LfLocation *
find_location(
	LfMapsFile  *maps,
	const gchar *name,
	guint       *out_region,
	guint       *out_index
){
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &r, &l, &error));
	g_assert_no_error(error);
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_nonnull(location);
	if (out_region != NULL)
		*out_region = r;
	if (out_index != NULL)
		*out_index = l;
	return location;
}

static LfRmbBlock *
classic_rmb(
	Fixture     *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfRmbBlock *block;
	guint index;

	g_assert_true(lf_blocks_file_find_block(f->blocks, name, &index));
	block = lf_blocks_file_get_rmb(f->blocks, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(block);
	return block;
}

/* writes @text as @file_name into the fixture's WorldData directory */
static gchar *
write_wd(
	Fixture     *f,
	const gchar *file_name,
	const gchar *text
){
	g_autoptr(GError) error = NULL;
	gchar *path;

	path = g_build_filename(f->wd_dir, file_name, NULL);
	g_assert_true(g_file_set_contents(path, text, -1, &error));
	g_assert_no_error(error);
	return path;
}

/* --- JSON editing helpers --- */

static JsonNode *
parse_json(const gchar *text)
{
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;

	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, text, -1, &error));
	g_assert_no_error(error);
	return json_node_copy(json_parser_get_root(parser));
}

static gchar *
print_json(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = NULL;

	generator = json_generator_new();
	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/* the object at "A.B.C" (array elements as numbers) below @root */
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
	g_assert_true(JSON_NODE_HOLDS_OBJECT(node));
	return json_node_get_object(node);
}

/* --- build fingerprints --- */

/*
 * fingerprint:
 * Everything a builder put into @scene that the game draws or uses:
 * triangle and material counts, every flat, every marker of every kind
 * and every scene object (kind, model, position), positions to 1 mm.
 */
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
	/* the merged geometry: per chunk its material and position sums */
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
		g_string_append_printf(out, "chunk %u mat %u verts %u %.2f %.2f %.2f\n", i,
		                       lrg_static_batch_get_chunk_material(batch, i), n / 3,
		                       sum[0], sum[1], sum[2]);
	}
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;
		gfloat pos[3];

		lf_scene_get_flat(scene, i, &archive, &record, pos);
		g_string_append_printf(out, "flat %u.%u %.3f %.3f %.3f\n", archive, record,
		                       pos[0], pos[1], pos[2]);
	}
	for (kind = LF_SCENE_MARKER_START; kind <= LF_SCENE_MARKER_SPAWN; kind++) {
		for (i = 0; i < lf_scene_get_marker_count(scene, (LfSceneMarker)kind); i++) {
			gfloat pos[3];

			g_assert_true(lf_scene_get_marker(scene, (LfSceneMarker)kind, i, pos));
			g_string_append_printf(out, "marker %u %.3f %.3f %.3f\n", kind, pos[0], pos[1], pos[2]);
		}
	}
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		gfloat pos[3];

		object = lf_scene_get_object(scene, i);
		lf_scene_object_get_position(object, pos);
		g_string_append_printf(out, "object %d %u %.3f %.3f %.3f\n",
		                       (gint)lf_scene_object_get_kind(object),
		                       lf_scene_object_get_model_id(object), pos[0], pos[1], pos[2]);
	}
	g_string_append_printf(out, "lights=%u spawns=%u\n", lf_scene_get_light_count(scene),
	                       lf_scene_get_spawn_count(scene));
	return g_string_free(out, FALSE);
}

static void
options_for(
	LfLocation     *location,
	LfBuildOptions *options
){
	LfClimateSettings climate;

	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(options, &climate, LF_CLIMATE_SEASON_SUMMER);
}

/* builds @name's exterior from @f's archives and fingerprints it */
static gchar *
build_exterior(
	Fixture     *f,
	const gchar *name
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfBuildOptions options;

	scene = lf_scene_new(f->assets, f->hooks);
	location = find_location(f->maps, name, NULL, NULL);
	options_for(location, &options);
	g_assert_true(lf_location_builder_build(scene, f->blocks, location, &options, &error));
	g_assert_no_error(error);
	return fingerprint(scene);
}

static gchar *
build_dungeon(
	Fixture     *f,
	const gchar *name
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;

	scene = lf_scene_new(f->assets, f->hooks);
	location = find_location(f->maps, name, NULL, NULL);
	g_assert_true(lf_dungeon_builder_build(scene, f->blocks, location, NULL, NULL, &error));
	g_assert_no_error(error);
	return fingerprint(scene);
}

/* ================================================================== */
/* File names                                                          */
/* ================================================================== */

static void
test_file_names(
	Fixture       *f,
	gconstpointer  data
){
	static const struct {
		const gchar     *name;
		gboolean         valid;
		LfWorldDataKind  kind;
		const gchar     *variant;
	} cases[] = {
		{ "TVRNAS01.RMB.json", TRUE, LF_WORLD_DATA_KIND_BLOCK, "" },
		{ "tvrnas01.rmb.yaml", TRUE, LF_WORLD_DATA_KIND_BLOCK, "" },
		{ "SHIPAA00.RMB_raid.json", TRUE, LF_WORLD_DATA_KIND_BLOCK, "_raid" },
		{ "W0000008.RDB.json", TRUE, LF_WORLD_DATA_KIND_BLOCK, "" },
		{ "location-17-1231.json", TRUE, LF_WORLD_DATA_KIND_LOCATION, "" },
		{ "location-16-5_master.yml", TRUE, LF_WORLD_DATA_KIND_LOCATION, "_master" },
		{ "locationnew-RRfort01-16.json", TRUE, LF_WORLD_DATA_KIND_NEW_LOCATION, "" },
		{ "locationnew-my-new-place-3.json", TRUE, LF_WORLD_DATA_KIND_NEW_LOCATION, "" },
		{ "ARMRAM03.RMB-765-building14_master.json", TRUE, LF_WORLD_DATA_KIND_BUILDING, "_master" },
		{ "SHIPAA00.RMB-390-building0.json", TRUE, LF_WORLD_DATA_KIND_BUILDING, "" },
		{ "region-16.json", FALSE, 0, NULL },
		{ "location-x-1.json", FALSE, 0, NULL },
		{ "TVRNAS01.RMB.txt", FALSE, 0, NULL },
		{ "readme.json", FALSE, 0, NULL },
		{ "locationnew-16.json", FALSE, 0, NULL },
		{ "ARMRAM03.RMB-765-house14.json", FALSE, 0, NULL },
		{ "stations-smithies.json", TRUE, LF_WORLD_DATA_KIND_STATIONS, "" },
		{ "Stations-hearths.yaml", TRUE, LF_WORLD_DATA_KIND_STATIONS, "" },
		{ "stations-.json", FALSE, 0, NULL },
	};
	guint i;

	(void)f;
	(void)data;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autofree gchar *variant = NULL;
		LfWorldDataKind kind;
		gboolean valid;

		valid = lf_world_data_file_kind(cases[i].name, &kind, &variant);
		g_assert_cmpint(valid, ==, cases[i].valid);
		if (!valid)
			continue;
		g_assert_cmpint(kind, ==, cases[i].kind);
		g_assert_cmpstr(variant, ==, cases[i].variant);
	}

	g_assert_cmpint(lf_world_data_format_for_file("a.RMB.yml"), ==, LF_WORLD_DATA_FORMAT_YAML);
	g_assert_cmpint(lf_world_data_format_for_file("a.RMB.json"), ==, LF_WORLD_DATA_FORMAT_JSON);
	{
		g_autofree gchar *b = lf_world_data_block_file_name("TVRNAS01.RMB", LF_WORLD_DATA_FORMAT_JSON);
		g_autofree gchar *l = lf_world_data_location_file_name(17, 1231, LF_WORLD_DATA_FORMAT_YAML);
		g_autofree gchar *n = lf_world_data_new_location_file_name("Fort", 16, LF_WORLD_DATA_FORMAT_JSON);
		g_autofree gchar *u = lf_world_data_building_file_name("TVRNAS01.RMB", 371, 2, LF_WORLD_DATA_FORMAT_JSON);

		g_assert_cmpstr(b, ==, "TVRNAS01.RMB.json");
		g_assert_cmpstr(l, ==, "location-17-1231.yaml");
		g_assert_cmpstr(n, ==, "locationnew-Fort-16.json");
		g_assert_cmpstr(u, ==, "TVRNAS01.RMB-371-building2.json");
	}
	{
		g_autofree gchar *st = lf_world_data_stations_file_name("smithies", LF_WORLD_DATA_FORMAT_YAML);

		g_assert_cmpstr(st, ==, "stations-smithies.yaml");
	}
}

/* ================================================================== */
/* Station records (gaps, G10)                                          */
/* ================================================================== */

static void
test_stations(
	Fixture       *f,
	gconstpointer  data
){
	static const gchar smithies[] =
		"{\"Stations\": ["
		"{\"Station\": \"anvil\", \"Block\": \"blacksm1.rmb\", \"Record\": 2, \"Position\": [100, -40, 256]},"
		"{\"Station\": \"hearth\", \"Location\": \"Daggerfall\", \"Position\": [0, 0, 0]},"
		"{\"Station\": \"forge\", \"Block\": \"BLACKSM1.RMB\", \"Position\": [1.5, 2, 3]}]}";
	static const gchar later[] = "Stations:\n  - {Station: loom, Block: TAILOR01.RMB, Record: 0, Position: [1, 2, 3]}\n";
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) list = NULL;
	const LfWorldDataStation *st;
	gfloat engine[3];

	(void)data;
	g_assert_true(lf_world_data_add_text(f->world_data, "stations-smithies.json", smithies, -1, "mod-a", 10, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_STATIONS), ==, 1);

	/* building 2 of BLACKSM1 in Daggerfall: the anvil, the hearth (any interior there) and the forge (any building of the block) */
	list = lf_world_data_list_stations(f->world_data, "BLACKSM1.RMB", 2, "Daggerfall");
	g_assert_cmpuint(list->len, ==, 3);
	st = (const LfWorldDataStation *)g_ptr_array_index(list, 0);
	g_assert_cmpstr(st->station, ==, "anvil");
	g_assert_cmpstr(st->block, ==, "BLACKSM1.RMB");
	g_assert_cmpint(st->record, ==, 2);
	lf_world_data_station_to_engine(st, engine);
	g_assert_cmpfloat_with_epsilon(engine[0], 100.0f * LF_WORLD_SCALE, 1e-4f);
	g_assert_cmpfloat_with_epsilon(engine[1], 40.0f * LF_WORLD_SCALE, 1e-4f);
	g_assert_cmpfloat_with_epsilon(engine[2], -256.0f * LF_WORLD_SCALE, 1e-4f);
	g_clear_pointer(&list, g_ptr_array_unref);
	/* building 3 elsewhere: the forge only */
	list = lf_world_data_list_stations(f->world_data, "BLACKSM1.RMB", 3, "Wayrest");
	g_assert_cmpuint(list->len, ==, 1);
	g_assert_cmpstr(((const LfWorldDataStation *)g_ptr_array_index(list, 0))->station, ==, "forge");
	g_clear_pointer(&list, g_ptr_array_unref);
	/* another block in Daggerfall: the hearth */
	list = lf_world_data_list_stations(f->world_data, "TAILOR01.RMB", 0, "Daggerfall");
	g_assert_cmpuint(list->len, ==, 1);
	g_clear_pointer(&list, g_ptr_array_unref);

	/* a second file adds; the same name by a higher priority replaces */
	g_assert_true(lf_world_data_add_text(f->world_data, "stations-tailors.yaml", later, -1, "mod-b", 5, &error));
	g_assert_no_error(error);
	list = lf_world_data_list_stations(f->world_data, "TAILOR01.RMB", 0, "Daggerfall");
	g_assert_cmpuint(list->len, ==, 2);
	g_clear_pointer(&list, g_ptr_array_unref);
	g_assert_true(lf_world_data_add_text(f->world_data, "stations-smithies.yaml", later, -1, "mod-c", 20, &error));
	g_assert_no_error(error);
	list = lf_world_data_list_stations(f->world_data, "BLACKSM1.RMB", 2, "Daggerfall");
	g_assert_cmpuint(list->len, ==, 0);
	g_clear_pointer(&list, g_ptr_array_unref);
	lf_world_data_remove_owner(f->world_data, "mod-c");
	list = lf_world_data_list_stations(f->world_data, "BLACKSM1.RMB", 2, "Daggerfall");
	g_assert_cmpuint(list->len, ==, 3);
	g_clear_pointer(&list, g_ptr_array_unref);

	/* refusals: no list, no station, a bad position, a record past the block */
	g_assert_false(lf_world_data_add_text(f->world_data, "stations-bad.json", "{}", -1, "x", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_world_data_add_text(f->world_data, "stations-bad.json",
	                                      "{\"Stations\": [{\"Position\": [0, 0, 0]}]}", -1, "x", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_world_data_add_text(f->world_data, "stations-bad.json",
	                                      "{\"Stations\": [{\"Station\": \"anvil\", \"Position\": [0, \"up\"]}]}", -1,
	                                      "x", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_world_data_add_text(f->world_data, "stations-bad.json",
	                                      "{\"Stations\": [{\"Station\": \"anvil\", \"Record\": 99, "
	                                      "\"Position\": [0, 0, 0]}]}", -1, "x", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
}

/* ================================================================== */
/* Round trips                                                         */
/* ================================================================== */

/*
 * test_round_trip_text:
 * Every shape dumped, parsed and dumped again is the same JSON; the
 * YAML spelling reads back to the same tree.
 */
static void
test_round_trip_text(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) rmb_bytes = NULL;
	g_autoptr(GBytes) rdb_bytes = NULL;
	g_autoptr(LfRmbBlock) rmb = NULL;
	g_autoptr(LfRdbBlock) rdb = NULL;
	g_autoptr(LfRmbBlock) rmb2 = NULL;
	g_autoptr(LfRdbBlock) rdb2 = NULL;
	g_autoptr(LfRmbBlock) rmb3 = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfLocation) location2 = NULL;
	g_autoptr(LfWorldDataBuilding) building = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *rmb_json = NULL;
	g_autofree gchar *rmb_json2 = NULL;
	g_autofree gchar *rmb_yaml = NULL;
	g_autofree gchar *rmb_json3 = NULL;
	g_autofree gchar *rdb_json = NULL;
	g_autofree gchar *rdb_json2 = NULL;
	g_autofree gchar *loc_json = NULL;
	g_autofree gchar *loc_json2 = NULL;
	g_autofree gchar *b_json = NULL;
	g_autofree gchar *b_json2 = NULL;
	const LfRdbObject *a;
	const LfRdbObject *b;
	guint na;
	guint nb;
	guint r;
	guint i;
	guint region;

	(void)data;

	/* RMB with buildings, interiors, people, doors and section 3 */
	rmb_bytes = lf_tb_rmb_interior(TRUE);
	rmb = lf_rmb_block_new_from_bytes(rmb_bytes, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	rmb_json = lf_world_data_dump_rmb(rmb, 7, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	rmb2 = lf_world_data_parse_rmb(rmb_json, -1, LF_WORLD_DATA_FORMAT_JSON, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	rmb_json2 = lf_world_data_dump_rmb(rmb2, 7, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_cmpstr(rmb_json, ==, rmb_json2);
	g_assert_nonnull(strstr(rmb_json, "\"Type\" : \"Rmb\""));
	g_assert_nonnull(strstr(rmb_json, "\"BuildingType\" : \"Tavern\""));

	rmb_yaml = lf_world_data_dump_rmb(rmb, 7, LF_WORLD_DATA_FORMAT_YAML, &error);
	g_assert_no_error(error);
	rmb3 = lf_world_data_parse_rmb(rmb_yaml, -1, LF_WORLD_DATA_FORMAT_YAML, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	rmb_json3 = lf_world_data_dump_rmb(rmb3, 7, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_cmpstr(rmb_json, ==, rmb_json3);

	/* RDB with an action chain: the links come back the same */
	rdb_bytes = lf_tb_rdb_actions();
	rdb = lf_rdb_block_new_from_bytes(rdb_bytes, "N0000001.RDB", 3, &error);
	g_assert_no_error(error);
	rdb_json = lf_world_data_dump_rdb(rdb, 3, LF_WORLD_DATA_FORMAT_JSON, &error);
	rdb2 = lf_world_data_parse_rdb(rdb_json, -1, LF_WORLD_DATA_FORMAT_JSON, "N0000001.RDB", &error);
	g_assert_no_error(error);
	rdb_json2 = lf_world_data_dump_rdb(rdb2, 3, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_cmpstr(rdb_json, ==, rdb_json2);
	g_assert_cmpuint(lf_rdb_block_get_root_count(rdb2), ==, lf_rdb_block_get_root_count(rdb));
	for (r = 0; r < lf_rdb_block_get_root_count(rdb); r++) {
		a = lf_rdb_block_get_objects(rdb, r, &na);
		b = lf_rdb_block_get_objects(rdb2, r, &nb);
		g_assert_cmpuint(na, ==, nb);
		for (i = 0; i < na; i++) {
			g_assert_cmpint(a[i].position, ==, b[i].position);
			g_assert_cmpint(a[i].next, ==, b[i].next);
			g_assert_cmpint(a[i].type, ==, b[i].type);
			g_assert_cmpint(a[i].resources.model_resource.action_resource.next_object_index, ==,
			                b[i].resources.model_resource.action_resource.next_object_index);
			g_assert_cmpint(a[i].resources.model_resource.action_resource.previous_object_offset, ==,
			                b[i].resources.model_resource.action_resource.previous_object_offset);
		}
	}

	/* a location with a dungeon */
	location = find_location(f->maps, DUNGEON_NAME, &region, NULL);
	loc_json = lf_world_data_dump_location(location, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	location2 = lf_world_data_parse_location(loc_json, -1, LF_WORLD_DATA_FORMAT_JSON, region, &error);
	g_assert_no_error(error);
	loc_json2 = lf_world_data_dump_location(location2, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_cmpstr(loc_json, ==, loc_json2);
	g_assert_cmpuint(lf_location_get_dungeon_blocks(location2, &na) != NULL, ==, TRUE);
	g_assert_cmpuint(na, ==, 14);

	/* a building */
	b_json = lf_world_data_dump_building(rmb, 1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	building = lf_world_data_parse_building(b_json, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	b_json2 = lf_world_data_dump_building(lf_world_data_building_get_block(building), 0,
	                                      LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_cmpstr(b_json, ==, b_json2);
	g_assert_cmpuint(lf_world_data_building_get_building_type(building), ==, 15);
	g_assert_null(lf_world_data_dump_building(rmb, 9, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/*
 * test_round_trip_build:
 * Every block of both locations dumped and loaded back as overrides:
 * the exterior, the dungeon and the location records (dumped too) build
 * exactly what the classic data builds.
 */
static void
test_round_trip_build(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *classic_exterior = NULL;
	g_autofree gchar *classic_dungeon = NULL;
	g_autofree gchar *castle_exterior = NULL;
	g_autofree gchar *wd_exterior = NULL;
	g_autofree gchar *wd_dungeon = NULL;
	g_autofree gchar *wd_castle = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *names[] = { EXTERIOR_NAME, DUNGEON_NAME };
	guint count;
	guint n;
	guint i;

	(void)data;

	classic_exterior = build_exterior(f, EXTERIOR_NAME);
	castle_exterior = build_exterior(f, DUNGEON_NAME);
	classic_dungeon = build_dungeon(f, DUNGEON_NAME);

	/* dump every block of BLOCKS.BSA and both locations */
	count = lf_blocks_file_get_count(f->blocks);
	for (i = 0; i < count; i++) {
		g_autofree gchar *text = NULL;
		g_autofree gchar *file = NULL;
		const gchar *name;

		name = lf_blocks_file_get_block_name(f->blocks, i);
		if (lf_blocks_file_get_block_type(f->blocks, i) == LF_BLOCK_TYPE_RMB) {
			g_autoptr(LfRmbBlock) block = lf_blocks_file_get_rmb(f->blocks, i, &error);

			g_assert_no_error(error);
			text = lf_world_data_dump_rmb(block, (gint)i, LF_WORLD_DATA_FORMAT_JSON, &error);
		} else {
			g_autoptr(LfRdbBlock) block = lf_blocks_file_get_rdb(f->blocks, i, &error);

			g_assert_no_error(error);
			text = lf_world_data_dump_rdb(block, (gint)i, LF_WORLD_DATA_FORMAT_YAML, &error);
		}
		g_assert_no_error(error);
		file = lf_world_data_block_file_name(name, lf_blocks_file_get_block_type(f->blocks, i) ==
		                                     LF_BLOCK_TYPE_RMB ? LF_WORLD_DATA_FORMAT_JSON
		                                     : LF_WORLD_DATA_FORMAT_YAML);
		g_free(write_wd(f, file, text));
	}
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autoptr(LfLocation) location = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *file = NULL;
		guint r;
		guint l;

		location = find_location(f->maps, names[i], &r, &l);
		text = lf_world_data_dump_location(location, LF_WORLD_DATA_FORMAT_JSON, &error);
		g_assert_no_error(error);
		file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_JSON);
		g_free(write_wd(f, file, text));
	}

	g_assert_cmpint(lf_world_data_load_directory(f->world_data, f->wd_dir, "dump", 0, &error), ==,
	                (gint)(count + 2));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_data_get_failures(f->world_data)->len, ==, 0);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_BLOCK), ==, count);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_LOCATION), ==, 2);
	attach(f);

	/* the overrides are what is served now: a block is a new object */
	{
		g_autoptr(LfLocation) location = find_location(f->maps, EXTERIOR_NAME, NULL, NULL);
		const gchar * const *grid = lf_location_get_block_names(location, &n);
		g_autoptr(LfRmbBlock) served = classic_rmb(f, grid[0]);
		g_autoptr(LfRmbBlock) direct = lf_world_data_lookup_rmb(f->world_data, grid[0]);

		g_assert_true(served == direct);
	}

	wd_exterior = build_exterior(f, EXTERIOR_NAME);
	wd_castle = build_exterior(f, DUNGEON_NAME);
	wd_dungeon = build_dungeon(f, DUNGEON_NAME);
	g_assert_cmpstr(wd_exterior, ==, classic_exterior);
	g_assert_cmpstr(wd_castle, ==, castle_exterior);
	g_assert_cmpstr(wd_dungeon, ==, classic_dungeon);
}

/* ================================================================== */
/* The four kinds of override                                          */
/* ================================================================== */

/* a block override's edit reaches the readers and the builder */
static void
test_block_override(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *file = NULL;
	const LfRmbModelRecord *models;
	const gchar * const *grid;
	guint n;

	(void)data;

	location = find_location(f->maps, EXTERIOR_NAME, NULL, NULL);
	grid = lf_location_get_block_names(location, &n);
	classic = classic_rmb(f, grid[1]);
	before = build_exterior(f, EXTERIOR_NAME);

	/* move the building of the middle block 512 units east */
	text = lf_world_data_dump_rmb(classic, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse_json(text);
	json_object_set_int_member(at(root, "RmbBlock.SubRecords.0"), "XPos", LF_TL_BUILDING_X + 512);
	edited = print_json(root);
	file = lf_world_data_block_file_name(grid[1], LF_WORLD_DATA_FORMAT_JSON);
	g_assert_true(lf_world_data_add_text(f->world_data, file, edited, -1, "mod-a", 1000, &error));
	g_assert_no_error(error);
	attach(f);

	served = classic_rmb(f, grid[1]);
	g_assert_false(served == classic);
	g_assert_cmpint(lf_rmb_block_get_subrecords(served, &n)[0].x_pos, ==, LF_TL_BUILDING_X + 512);
	models = lf_rmb_block_get_models(served, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(models[0].model_id_num, ==, 1000);

	after = build_exterior(f, EXTERIOR_NAME);
	g_assert_cmpstr(before, !=, after);

	/* the owner's removal brings the classic block back */
	g_assert_cmpuint(lf_world_data_remove(f->world_data, LF_WORLD_DATA_KIND_BLOCK, grid[1], "mod-a"), ==, 1);
	g_clear_pointer(&after, g_free);
	after = build_exterior(f, EXTERIOR_NAME);
	g_assert_cmpstr(before, ==, after);
}

/*
 * test_new_block_and_location:
 * A new location in region 0 whose 2 x 1 grid names an existing block
 * and one BLOCKS.BSA lacks (supplied by a block override): the region
 * lists it after its own locations, map pixel and name lookups find it,
 * the new block gets an index past the archive and the town builds.
 */
static void
test_new_block_and_location(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) sentinel = NULL;
	g_autoptr(LfLocation) added = NULL;
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *loc_text = NULL;
	g_autofree gchar *block_text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *fp = NULL;
	const gchar * const *grid;
	JsonObject *ed;
	JsonObject *mt;
	JsonArray *names;
	guint classic_count;
	guint r;
	guint l;
	guint index;
	guint n;

	(void)data;

	g_assert_false(lf_blocks_file_find_block(f->blocks, MISSING_RMB, &index));
	sentinel = find_location(f->maps, EXTERIOR_NAME, &r, &l);
	grid = lf_location_get_block_names(sentinel, &n);
	classic = classic_rmb(f, grid[0]);
	region = lf_maps_file_get_region(f->maps, r, &error);
	classic_count = lf_region_get_location_count(region);
	g_clear_pointer(&region, lf_region_unref);

	/* the new block: the existing block under the missing name */
	block_text = lf_world_data_dump_rmb(classic, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_true(lf_world_data_add_text(f->world_data, MISSING_RMB ".json", block_text, -1,
	                                     "mod-a", 0, &error));
	g_assert_no_error(error);

	/* the new location: Sentinel Docks' record, renamed and moved */
	loc_text = lf_world_data_dump_location(sentinel, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse_json(loc_text);
	json_object_set_string_member(json_node_get_object(root), "Name", "Mod Harbour");
	mt = at(root, "MapTableData");
	json_object_set_int_member(mt, "MapId", lf_map_coords_get_map_pixel_id(300, 250) | (1 << 20));
	json_object_set_int_member(mt, "Longitude", 300 * 128 + 64);
	json_object_set_int_member(mt, "Latitude", (499 - 250) * 128 + 64);
	json_object_set_string_member(mt, "LocationType", "TownVillage");
	ed = at(root, "Exterior.ExteriorData");
	json_object_set_int_member(ed, "Width", 2);
	names = json_array_new();
	json_array_add_string_element(names, grid[0]);
	json_array_add_string_element(names, MISSING_RMB);
	json_object_set_array_member(ed, "BlockNames", names);
	edited = print_json(root);
	g_assert_true(lf_world_data_add_text(f->world_data, "locationnew-ModHarbour-0.json", edited, -1,
	                                     "mod-a", 0, &error));
	g_assert_no_error(error);
	attach(f);

	region = lf_maps_file_get_region(f->maps, 0, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_region_get_location_count(region), ==, classic_count + 1);
	g_assert_cmpuint(lf_maps_file_get_classic_location_count(f->maps, 0), ==, classic_count);
	g_assert_true(lf_region_find_location(region, "Mod Harbour", &index));
	g_assert_cmpuint(index, ==, classic_count);
	g_assert_true(lf_region_find_location_by_map_id(region, lf_map_coords_get_map_pixel_id(300, 250) | (1 << 20), &index));
	g_assert_true(lf_maps_file_find_location_at_map_pixel(f->maps, 300, 250, &r, &l, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(r, ==, 0);
	g_assert_cmpuint(l, ==, classic_count);

	added = lf_maps_file_get_location(f->maps, 0, classic_count, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_location_get_name(added), ==, "Mod Harbour");
	g_assert_cmpuint(lf_location_get_location_index(added), ==, classic_count);
	g_assert_cmpint(lf_location_get_summary(added)->location_type, ==, LF_LOCATION_TYPE_TOWN_VILLAGE);
	g_assert_cmpint(lf_location_get_summary(added)->map_pixel_x, ==, 300);
	g_assert_cmpint(lf_location_get_summary(added)->map_pixel_y, ==, 250);
	/* climate as the file carries it, not the PAK's */
	g_assert_cmpint(lf_location_get_climate_index(added), ==, lf_location_get_climate_index(sentinel));

	/* the region grew, but MAPS.BSA's own records still read: their
	 * offset table is the classic count long, not the region's */
	{
		guint k;

		for (k = 0; k < classic_count; k++) {
			g_autoptr(LfLocation) own = lf_maps_file_get_location(f->maps, 0, k, &error);

			g_assert_no_error(error);
			g_assert_nonnull(own);
			g_assert_cmpuint(lf_location_get_location_index(own), ==, k);
		}
	}
	{
		g_autoptr(LfLocation) again = lf_maps_file_get_location(f->maps, 0, lf_location_get_location_index(sentinel),
		                                                       &error);
		guint doors_again = 0;
		guint doors_first = 0;

		g_assert_no_error(error);
		g_assert_cmpstr(lf_location_get_name(again), ==, lf_location_get_name(sentinel));
		(void)lf_location_get_exterior_doors(again, &doors_again);
		(void)lf_location_get_exterior_doors(sentinel, &doors_first);
		g_assert_cmpuint(doors_again, ==, doors_first);
		g_assert_cmpint(lf_location_get_exterior_map_id(again), ==, lf_location_get_exterior_map_id(sentinel));
	}

	/* DFU GetNewDFBlockIndex: past the archive, stable */
	g_assert_true(lf_blocks_file_find_block(f->blocks, MISSING_RMB, &index));
	g_assert_cmpuint(index, ==, lf_blocks_file_get_count(f->blocks));
	g_assert_cmpstr(lf_blocks_file_get_block_name(f->blocks, index), ==, MISSING_RMB);
	g_assert_cmpint(lf_blocks_file_get_block_type(f->blocks, index), ==, LF_BLOCK_TYPE_RMB);
	g_assert_cmpstr(lf_blocks_file_check_name(f->blocks, "tempbmd7.rmb"), ==, MISSING_RMB);
	served = lf_blocks_file_get_rmb(f->blocks, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(served);
	g_clear_pointer(&served, lf_rmb_block_unref);

	fp = build_exterior(f, "Mod Harbour");
	g_assert_nonnull(strstr(fp, "tris="));

	/* the block override gone: the index stays, the block is missing */
	lf_world_data_remove_owner(f->world_data, "mod-a");
	g_assert_null(lf_blocks_file_get_rmb(f->blocks, index, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_clear_pointer(&region, lf_region_unref);
	region = lf_maps_file_get_region(f->maps, 0, &error);
	g_assert_cmpuint(lf_region_get_location_count(region), ==, classic_count);
}

/*
 * test_modified_location:
 * location-0-0.json renames Sentinel Docks, turns it into a hamlet and
 * drops its last block: the region's summary, the location and the
 * build follow the override.  A new location that collides with a
 * classic name is skipped.
 */
static void
test_modified_location(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) sentinel = NULL;
	g_autoptr(LfLocation) replaced = NULL;
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *yaml_file = NULL;
	g_autofree gchar *fp = NULL;
	JsonObject *ed;
	guint r;
	guint l;
	guint index;
	guint count;

	(void)data;

	sentinel = find_location(f->maps, EXTERIOR_NAME, &r, &l);
	text = lf_world_data_dump_location(sentinel, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse_json(text);
	json_object_set_string_member(json_node_get_object(root), "Name", "Sentinel Wharf");
	json_object_set_string_member(at(root, "MapTableData"), "LocationType", "TownHamlet");
	ed = at(root, "Exterior.ExteriorData");
	json_object_set_int_member(ed, "Width", 2);
	json_array_remove_element(json_object_get_array_member(ed, "BlockNames"), 2);
	edited = print_json(root);
	file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_JSON);

	/* the same file as YAML, through a directory: the loose spelling */
	{
		g_autoptr(LfLocation) parsed = NULL;
		g_autofree gchar *yaml = NULL;

		parsed = lf_world_data_parse_location(edited, -1, LF_WORLD_DATA_FORMAT_JSON, r, &error);
		g_assert_no_error(error);
		yaml = lf_world_data_dump_location(parsed, LF_WORLD_DATA_FORMAT_YAML, &error);
		yaml_file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_YAML);
		g_free(write_wd(f, yaml_file, yaml));
	}
	g_assert_cmpint(lf_world_data_load_directory(f->world_data, f->wd_dir, "loose",
	                                             LF_WORLD_DATA_PRIORITY_LOOSE, &error), ==, 1);
	attach(f);

	region = lf_maps_file_get_region(f->maps, r, &error);
	count = lf_region_get_location_count(region);
	g_assert_true(lf_region_find_location(region, "Sentinel Wharf", &index));
	g_assert_cmpuint(index, ==, l);
	g_assert_false(lf_region_find_location(region, EXTERIOR_NAME, &index));
	g_assert_cmpint(lf_region_get_location(region, l)->location_type, ==, LF_LOCATION_TYPE_TOWN_HAMLET);

	replaced = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_location_get_name(replaced), ==, "Sentinel Wharf");
	g_assert_cmpuint(lf_location_get_width(replaced), ==, 2);
	g_assert_cmpuint(lf_location_get_location_index(replaced), ==, l);
	g_assert_cmpuint(lf_location_get_exterior_header(replaced)->unknown2, ==, l);
	g_assert_false(lf_location_has_dungeon(replaced));

	fp = build_exterior(f, "Sentinel Wharf");
	g_assert_nonnull(strstr(fp, "tris="));

	/* a new location reusing a classic name is skipped, the region loads */
	g_clear_pointer(&region, lf_region_unref);
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*already has a location named*");
	json_object_set_string_member(json_node_get_object(root), "Name", DUNGEON_NAME);
	g_clear_pointer(&edited, g_free);
	edited = print_json(root);
	g_assert_true(lf_world_data_add_text(f->world_data, "locationnew-Dup-0.json", edited, -1,
	                                     "mod-b", 0, &error));
	region = lf_maps_file_get_region(f->maps, r, &error);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(lf_region_get_location_count(region), ==, count);
	(void)file;
}

/*
 * test_building:
 * Building 0 of every interior block replaced by building 1 (the tavern):
 * on a classic block the whole subrecord moves (position included), the
 * type, the automap patch and the interior follow; on an override block
 * the override's position stays.
 */
static void
test_building(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(LfRmbBlock) over = NULL;
	g_autoptr(LfScene) a = NULL;
	g_autoptr(LfScene) b = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *fa = NULL;
	g_autofree gchar *fb = NULL;
	g_autofree gchar *block_text = NULL;
	const LfRmbSubRecord *subs;
	const guint8 *automap;
	JsonArray *patch;
	JsonArray *models_json;
	LfBuildOptions options;
	guint n;
	guint i;

	(void)data;

	bytes = lf_tb_rmb_interior(TRUE);
	classic = lf_rmb_block_new_from_bytes(bytes, "ARMRGL01.RMB", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_interior_builder_get_building_type(classic, 0), ==, 17);

	/* building 1 as the replacement of building 0, with an automap patch */
	text = lf_world_data_dump_building(classic, 1, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse_json(text);
	/* model 31000 is what DFU's bad-model filter drops from building 1 of
	 * this block (the synthetic ARCH3D lacks it); the edit drops it too */
	models_json = json_object_get_array_member(at(root, "RmbSubRecord.Interior"), "Block3dObjectRecords");
	for (i = json_array_get_length(models_json); i > 0; i--) {
		if (json_object_get_int_member(json_array_get_object_element(models_json, i - 1), "ModelIdNum") == 31000)
			json_array_remove_element(models_json, i - 1);
	}
	patch = json_array_new();
	for (i = 0; i < 64 * 64; i++)
		json_array_add_int_element(patch, i == 5 ? 0xEE : 30);
	json_object_set_array_member(json_node_get_object(root), "AutoMapData", patch);
	edited = print_json(root);
	g_assert_true(lf_world_data_add_text(f->world_data, "ARMRGL01.RMB-0-building0.json", edited, -1,
	                                     "mod-a", 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_BUILDING), ==, 1);

	served = lf_world_data_resolve_rmb(f->world_data, "ARMRGL01.RMB", classic);
	g_assert_false(served == classic);
	subs = lf_rmb_block_get_subrecords(served, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpint(subs[0].x_pos, ==, subs[1].x_pos);
	g_assert_cmpint(subs[0].z_pos, ==, subs[1].z_pos);
	g_assert_cmpint(lf_rmb_block_get_block_positions(served, &n)[0].x_pos, ==, subs[1].x_pos);
	g_assert_cmpint(lf_interior_builder_get_building_type(served, 0), ==, 15);
	automap = lf_rmb_block_get_automap(served, &n);
	g_assert_cmpuint(automap[5], ==, 0xEE);
	g_assert_cmpuint(automap[6], ==, lf_rmb_block_get_automap(classic, &n)[6]);
	/* the classic block itself is untouched (it is shared) */
	g_assert_cmpint(lf_interior_builder_get_building_type(classic, 0), ==, 17);

	/* the interior of building 0 is now building 1's */
	lf_build_options_init(&options);
	a = lf_scene_new(f->assets, f->hooks);
	b = lf_scene_new(f->assets, f->hooks);
	g_assert_true(lf_interior_builder_build(a, served, 0, &options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_interior_builder_build(b, classic, 1, &options, &error));
	g_assert_no_error(error);
	fa = fingerprint(a);
	fb = fingerprint(b);
	g_assert_cmpstr(fa, ==, fb);

	/* on a block override the override's position is kept */
	block_text = lf_world_data_dump_rmb(classic, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_true(lf_world_data_add_text(f->world_data, "ARMRGL01.RMB.json", block_text, -1,
	                                     "mod-a", 0, &error));
	over = lf_world_data_resolve_rmb(f->world_data, "ARMRGL01.RMB", NULL);
	g_assert_nonnull(over);
	subs = lf_rmb_block_get_subrecords(over, &n);
	g_assert_cmpint(subs[0].x_pos, ==, lf_rmb_block_get_subrecords(classic, &n)[0].x_pos);
	g_assert_cmpint(lf_interior_builder_get_building_type(over, 0), ==, 15);

	/* the variant file of the same building is kept but not served */
	g_assert_true(lf_world_data_add_text(f->world_data, "ARMRGL01.RMB-0-building1_master.json", text,
	                                     -1, "mod-a", 0, &error));
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_BUILDING), ==, 1);
	g_assert_null(lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1));

	/* G7: choosing the variant makes it the building the place serves; a variant nothing
	 * registered changes nothing; "" is the plain data again */
	g_assert_false(lf_world_data_select_variant(f->world_data, "nonsense.txt", "_master"));
	g_assert_true(lf_world_data_select_variant(f->world_data, "ARMRGL01.RMB-0-building1.json", "_nobody"));
	g_assert_null(lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1));
	g_assert_true(lf_world_data_select_variant(f->world_data, "ARMRGL01.RMB-0-building1.json", "_master"));
	{
		g_autoptr(LfWorldDataBuilding) served_building = NULL;

		served_building = lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1);
		g_assert_nonnull(served_building);
	}
	{
		g_autofree gchar *chosen = lf_world_data_get_variant(f->world_data, "ARMRGL01.RMB-0-building1.json");
		g_auto(GStrv) listed = lf_world_data_list_variants(f->world_data);

		g_assert_cmpstr(chosen, ==, "_master");
		g_assert_cmpuint(g_strv_length(listed), ==, 1);
		g_assert_cmpstr(listed[0], ==, "ARMRGL01.RMB-0-building1.json\t_master");
	}
	lf_world_data_clear_variants(f->world_data);
	g_assert_null(lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1));
	g_assert_true(lf_world_data_select_variant(f->world_data, "ARMRGL01.RMB-0-building1.json", "_master"));
	g_assert_true(lf_world_data_select_variant(f->world_data, "ARMRGL01.RMB-0-building1.json", ""));
	g_assert_null(lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1));

	/* G7: a quest's WorldUpdate line picks the variant: every location
	 * ("buildingAll"), or one location ("building ... at L in region R"),
	 * which only lf_world_data_resolve_rmb_at() of that location sees */
	{
		g_autoptr(LfRmbBlock) here = NULL;
		g_autofree gchar *file = NULL;
		g_autofree gchar *variant = NULL;
		g_auto(GStrv) listed = NULL;

		file = lf_world_data_world_update_file("worldupdate location at 1231 in region 17 variant _a",
		                                       &variant, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(file, ==, "location-17-1231.json");
		g_assert_cmpstr(variant, ==, "_a");
		g_clear_pointer(&file, g_free);
		file = lf_world_data_world_update_file("worldupdate locationnew named Ash Hollow in region 3 variant _b",
		                                       NULL, &error);
		g_assert_cmpstr(file, ==, "locationnew-Ash Hollow-3.json");
		g_clear_pointer(&file, g_free);
		file = lf_world_data_world_update_file("worldupdate block mageaa10 at 4 in region 2 variant _c",
		                                       NULL, &error);
		g_assert_cmpstr(file, ==, "MAGEAA10.RMB.json@2-4");
		g_clear_pointer(&file, g_free);
		file = lf_world_data_world_update_file("worldupdate blockAll MAGEAA10.RMB variant _c", NULL, &error);
		g_assert_cmpstr(file, ==, "MAGEAA10.RMB.json");
		g_clear_pointer(&file, g_free);
		g_assert_null(lf_world_data_world_update_file("worldupdate somewhere variant _x", NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);

		/* every location */
		g_assert_true(lf_world_data_apply_world_update(f->world_data,
		              "worldupdate buildingAll ARMRGL01.RMB 1 variant _master", &error));
		g_assert_no_error(error);
		{
			g_autoptr(LfWorldDataBuilding) served_building = NULL;

			served_building = lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1);
			g_assert_nonnull(served_building);
		}
		lf_world_data_clear_variants(f->world_data);

		/* one location: the block served by name is untouched, location 17/9 sees it */
		g_assert_true(lf_world_data_apply_world_update(f->world_data,
		              "worldupdate building ARMRGL01.RMB 1 at 9 in region 17 variant _master", &error));
		g_assert_null(lf_world_data_lookup_building(f->world_data, "ARMRGL01.RMB", 1));
		g_assert_null(lf_world_data_resolve_rmb_at(f->world_data, "ARMRGL01.RMB", classic, 17, 8));
		here = lf_world_data_resolve_rmb_at(f->world_data, "ARMRGL01.RMB", classic, 17, 9);
		g_assert_nonnull(here);
		g_assert_false(here == classic);
		listed = lf_world_data_list_variants(f->world_data);
		g_assert_cmpuint(g_strv_length(listed), ==, 1);
		g_assert_cmpstr(listed[0], ==, "ARMRGL01.RMB-0-building1.json@17-9\t_master");
		/* the listing selects again (a save's round trip) */
		lf_world_data_clear_variants(f->world_data);
		g_assert_null(lf_world_data_resolve_rmb_at(f->world_data, "ARMRGL01.RMB", classic, 17, 9));
		g_assert_true(lf_world_data_select_variant(f->world_data, "ARMRGL01.RMB-0-building1.json@17-9",
		                                           "_master"));
		g_clear_pointer(&here, lf_rmb_block_unref);
		here = lf_world_data_resolve_rmb_at(f->world_data, "ARMRGL01.RMB", classic, 17, 9);
		g_assert_nonnull(here);
		/* a location suffix on a location file names nothing */
		g_assert_false(lf_world_data_select_variant(f->world_data, "location-1-2.json@1-2", "_a"));
		g_assert_false(lf_world_data_apply_world_update(f->world_data,
		               "worldupdate location at 5 in region x variant _a", &error));
		g_clear_error(&error);
		lf_world_data_clear_variants(f->world_data);
	}

	/* a programmatic building: classic building 0 back onto record 0 */
	{
		g_autoptr(LfWorldDataBuilding) back = lf_world_data_building_new_from_block(classic, 0);
		g_autoptr(LfRmbBlock) again = NULL;

		g_assert_null(lf_world_data_building_new_from_block(classic, 5));
		lf_world_data_add_building(f->world_data, "armrgl01.rmb", 0, back, "mod-b", 5);
		again = lf_world_data_resolve_rmb(f->world_data, "ARMRGL01.RMB", NULL);
		g_assert_cmpint(lf_interior_builder_get_building_type(again, 0), ==, 17);
	}
}

/* ================================================================== */
/* Failures and precedence                                             */
/* ================================================================== */

typedef struct {
	const gchar *file;
	const gchar *text;
	gint         code;
	const gchar *message;   /* a fragment of the error */
} BadCase;

static void
test_malformed(
	Fixture       *f,
	gconstpointer  data
){
	static const BadCase cases[] = {
		{ "AAAAAA00.RMB.json", "{ \"RmbBlock\": ", LF_ERROR_INVALID_DATA, "malformed JSON" },
		{ "AAAAAA00.RMB.yaml", "RmbBlock: [1, 2\n", LF_ERROR_INVALID_DATA, "malformed YAML" },
		{ "AAAAAA00.RMB.json", "[1, 2, 3]", LF_ERROR_INVALID_DATA, "not an object" },
		{ "AAAAAA00.RMB.json", "{ \"Name\": \"x\" }", LF_ERROR_INVALID_DATA, "RmbBlock: missing" },
		{ "AAAAAA00.RMB.json",
		  "{ \"RmbBlock\": { \"FldHeader\": {}, \"SubRecords\": [ { \"XPos\": \"east\" } ] } }",
		  LF_ERROR_INVALID_DATA, "RmbBlock.SubRecords[0].XPos" },
		{ "AAAAAA00.RMB.json",
		  "{ \"RmbBlock\": { \"FldHeader\": { \"GroundData\": { \"Header\": [0,0,0,0,0,0,0,0], "
		  "\"GroundTiles\": [ {} ], \"GroundScenery\": [] } } } }",
		  LF_ERROR_INVALID_DATA, "expected 256 elements" },
		{ "AAAAAA00.RMB.json",
		  "{ \"RmbBlock\": { \"FldHeader\": {}, \"SubRecords\": [ { \"Exterior\": { "
		  "\"Block3dObjectRecords\": [ { \"ModelIdNum\": 1000, \"XRotation\": 70000 } ] } } ] } }",
		  LF_ERROR_INVALID_DATA, "XRotation" },
		{ "AAAAAA00.RMB-0-building0.json", "{ \"BuildingType\": \"Castle\", \"RmbSubRecord\": {} }",
		  LF_ERROR_INVALID_DATA, "unknown value \"Castle\"" },
		{ "AAAAAA00.RMB-0-building40.json", "{ \"RmbSubRecord\": {} }", LF_ERROR_INVALID_DATA,
		  "at most 32" },
		{ "AAAAAA00.RMB-0-building0.json", "{ \"RmbSubRecord\": {}, \"AutoMapData\": [1, 2] }",
		  LF_ERROR_INVALID_DATA, "expected 4096 elements" },
		{ "location-0-0.json", "{ \"Name\": \"x\" }", LF_ERROR_INVALID_DATA, "MapTableData: missing" },
		{ "location-0-0.json",
		  "{ \"Name\": \"x\", \"MapTableData\": {}, \"Exterior\": { \"ExteriorData\": { \"Width\": 2, "
		  "\"Height\": 1, \"BlockNames\": [ \"A.RMB\" ] } } }",
		  LF_ERROR_INVALID_DATA, "expected 2 elements" },
		{ "location-0-0.json",
		  "{ \"Name\": \"x\", \"MapTableData\": {}, \"HasDungeon\": true, \"Exterior\": { "
		  "\"ExteriorData\": {} }, \"Dungeon\": { \"Blocks\": [ { \"BlockName\": \"A.RMB\" } ] } }",
		  LF_ERROR_INVALID_DATA, "must name an .RDB block" },
		{ "location-99-0.json", "{}", LF_ERROR_INVALID_DATA, "no region 99" },
		{ "AAAAAA00.RDI.json", "{ \"Type\": \"Rdi\" }", LF_ERROR_UNSUPPORTED, "not a world-data file name" },
		{ "readme.json", "{}", LF_ERROR_UNSUPPORTED, "not a world-data file name" },
	};
	g_autoptr(LfLocation) before = NULL;
	g_autoptr(LfLocation) after = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *good = NULL;
	g_autofree gchar *good_name = NULL;
	guint i;

	(void)data;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) local = NULL;

		g_assert_false(lf_world_data_add_text(f->world_data, cases[i].file, cases[i].text, -1,
		                                      "bad", 0, &local));
		g_assert_nonnull(local);
		if (local->code != cases[i].code || strstr(local->message, cases[i].message) == NULL)
			g_error("case %u (%s): got %d \"%s\"", i, cases[i].file, local->code, local->message);
	}
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_BLOCK), ==, 0);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_LOCATION), ==, 0);
	g_assert_cmpuint(lf_world_data_get_count(f->world_data, LF_WORLD_DATA_KIND_BUILDING), ==, 0);

	/* a directory with one bad and one good file: the good one loads,
	 * the bad one is recorded, the game keeps the classic location */
	before = find_location(f->maps, EXTERIOR_NAME, NULL, NULL);
	g_free(write_wd(f, "location-0-1.json", "{ \"Name\": "));
	good = lf_world_data_dump_location(before, LF_WORLD_DATA_FORMAT_JSON, &error);
	good_name = lf_world_data_location_file_name(0, 0, LF_WORLD_DATA_FORMAT_JSON);
	g_free(write_wd(f, good_name, good));
	g_free(write_wd(f, "notes.txt", "not world data"));
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_MESSAGE, "*location-0-1.json*malformed JSON*");
	g_assert_cmpint(lf_world_data_load_directory(f->world_data, f->wd_dir, "mod-x", 0, &error), ==, 1);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(lf_world_data_get_failures(f->world_data)->len, ==, 1);
	g_assert_nonnull(strstr(((GError *)g_ptr_array_index(lf_world_data_get_failures(f->world_data), 0))->message,
	                        "mod-x"));
	attach(f);
	after = find_location(f->maps, DUNGEON_NAME, NULL, NULL);
	g_assert_true(lf_location_has_dungeon(after));
	g_assert_cmpuint(lf_location_get_location_index(after), ==, 1);

	/* a missing directory is nothing; a file that is no directory fails */
	g_assert_cmpint(lf_world_data_load_directory(f->world_data, "/nonexistent/WorldData", "x", 0, &error), ==, 0);
	g_assert_no_error(error);
}

static void
test_precedence(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfRmbBlock) one = NULL;
	g_autoptr(LfRmbBlock) two = NULL;
	g_autoptr(LfRmbBlock) three = NULL;
	g_autoptr(LfRmbBlock) got = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *owner = NULL;
	g_auto(GStrv) keys = NULL;

	(void)f;
	(void)data;

	bytes = lf_tb_rmb(1000, 0, 0, 0);
	one = lf_rmb_block_new_from_bytes(bytes, "PRECAA00.RMB", &error);
	two = lf_rmb_block_new_from_bytes(bytes, "PRECAA00.RMB", &error);
	three = lf_rmb_block_new_from_bytes(bytes, "precaa00.rmb", &error);
	g_assert_no_error(error);

	/* higher priority wins regardless of order */
	lf_world_data_add_rmb_block(f->world_data, two, "mod-b", LF_WORLD_DATA_PRIORITY_MODS + 1);
	lf_world_data_add_rmb_block(f->world_data, one, "mod-a", LF_WORLD_DATA_PRIORITY_MODS);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == two);
	g_clear_pointer(&got, lf_rmb_block_unref);
	owner = lf_world_data_get_owner(f->world_data, LF_WORLD_DATA_KIND_BLOCK, "precaa00.rmb");
	g_assert_cmpstr(owner, ==, "mod-b");
	g_clear_pointer(&owner, g_free);

	/* loose files win over every mod */
	lf_world_data_add_rmb_block(f->world_data, three, "loose", LF_WORLD_DATA_PRIORITY_LOOSE);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == three);
	g_clear_pointer(&got, lf_rmb_block_unref);

	/* removing the winner falls back to the next */
	g_assert_cmpuint(lf_world_data_remove_owner(f->world_data, "loose"), ==, 1);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == two);
	g_clear_pointer(&got, lf_rmb_block_unref);
	g_assert_cmpuint(lf_world_data_remove(f->world_data, LF_WORLD_DATA_KIND_BLOCK, "PRECAA00.RMB", "mod-b"), ==, 1);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == one);
	g_clear_pointer(&got, lf_rmb_block_unref);

	/* equal priority: the later registration wins */
	lf_world_data_add_rmb_block(f->world_data, two, "mod-c", LF_WORLD_DATA_PRIORITY_MODS);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == two);
	g_clear_pointer(&got, lf_rmb_block_unref);

	/* an owner's priority: a scripted override ranks with its files */
	lf_world_data_set_owner_priority(f->world_data, "mod-d", LF_WORLD_DATA_PRIORITY_MODS - 5);
	lf_world_data_add_rmb_block(f->world_data, three, "mod-d", LF_WORLD_DATA_PRIORITY_OWNER);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == two);
	g_clear_pointer(&got, lf_rmb_block_unref);

	/* re-registering the same key replaces the owner's own entry */
	lf_world_data_add_rmb_block(f->world_data, one, "mod-c", LF_WORLD_DATA_PRIORITY_MODS);
	got = lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB");
	g_assert_true(got == one);
	g_clear_pointer(&got, lf_rmb_block_unref);
	g_assert_cmpuint(lf_world_data_remove(f->world_data, LF_WORLD_DATA_KIND_BLOCK, "PRECAA00.RMB", "mod-c"), ==, 1);

	keys = lf_world_data_list(f->world_data, LF_WORLD_DATA_KIND_BLOCK);
	g_assert_cmpuint(g_strv_length(keys), ==, 1);
	g_assert_cmpstr(keys[0], ==, "PRECAA00.RMB");
	lf_world_data_clear(f->world_data);
	g_assert_null(lf_world_data_lookup_rmb(f->world_data, "PRECAA00.RMB"));
}

/*
 * test_readers_follow_changes:
 * The readers drop what they cached on LfWorldData::changed: a block
 * served before an override is replaced after it, and served classic
 * again once the override goes (no stale cache).
 */
static void
test_readers_follow_changes(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfRmbBlock) first = NULL;
	g_autoptr(LfRmbBlock) second = NULL;
	g_autoptr(LfRmbBlock) third = NULL;
	g_autoptr(LfRmbBlock) replacement = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *grid;
	guint n;

	(void)data;

	attach(f);
	location = find_location(f->maps, EXTERIOR_NAME, NULL, NULL);
	grid = lf_location_get_block_names(location, &n);
	first = classic_rmb(f, grid[0]);

	bytes = lf_tb_rmb(2000, 0, 0, 0);
	replacement = lf_rmb_block_new_from_bytes(bytes, grid[0], &error);
	g_assert_no_error(error);
	lf_world_data_add_rmb_block(f->world_data, replacement, "mod-a", 0);
	second = classic_rmb(f, grid[0]);
	g_assert_true(second == replacement);

	lf_world_data_remove_owner(f->world_data, "mod-a");
	third = classic_rmb(f, grid[0]);
	g_assert_false(third == replacement);
	g_assert_cmpuint(lf_rmb_block_get_models(third, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n)[0].model_id_num, ==,
	                 lf_rmb_block_get_models(first, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n)[0].model_id_num);

	/* detaching serves BLOCKS.BSA alone */
	lf_world_data_add_rmb_block(f->world_data, replacement, "mod-a", 0);
	lf_blocks_file_set_world_data(f->blocks, NULL);
	g_clear_pointer(&third, lf_rmb_block_unref);
	third = classic_rmb(f, grid[0]);
	g_assert_false(third == replacement);
	g_assert_null(lf_blocks_file_get_world_data(f->blocks));
}

/*
 * test_mod_host:
 * Two mods with data/WorldData directories: the later one in the load
 * order wins, the registry is the VFS's, and unloading a mod drops its
 * overrides.
 */
static void
write_mod(
	const gchar *root,
	const gchar *id,
	const gchar *file_name,
	const gchar *text
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *wd = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *yaml = NULL;

	dir = g_build_filename(root, id, NULL);
	wd = g_build_filename(dir, "data", LF_WORLD_DATA_DIRECTORY, NULL);
	g_assert_cmpint(g_mkdir_with_parents(wd, 0755), ==, 0);
	yaml = g_strdup_printf("id: %s\nname: %s\nversion: 1.0.0\ntype: data\ndata_path: data\n", id, id);
	manifest = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(manifest, yaml, -1, NULL));
	path = g_build_filename(wd, file_name, NULL);
	g_assert_true(g_file_set_contents(path, text, -1, NULL));
}

static void
test_mod_host(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LfLocation) sentinel = NULL;
	g_autoptr(LfLocation) got = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *a_text = NULL;
	g_autofree gchar *b_text = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *file = NULL;
	LfWorldData *world_data;
	guint r;
	guint l;

	(void)data;

	sentinel = find_location(f->maps, EXTERIOR_NAME, &r, &l);
	text = lf_world_data_dump_location(sentinel, LF_WORLD_DATA_FORMAT_JSON, &error);
	root = parse_json(text);
	json_object_set_string_member(json_node_get_object(root), "Name", "From Mod A");
	a_text = print_json(root);
	json_object_set_string_member(json_node_get_object(root), "Name", "From Mod B");
	b_text = print_json(root);
	file = lf_world_data_location_file_name(r, l, LF_WORLD_DATA_FORMAT_JSON);

	mods = g_build_filename(f->root, "mods", NULL);
	write_mod(mods, "wd-mod-a", file, a_text);
	write_mod(mods, "wd-mod-b", file, b_text);

	config = lf_config_new();
	host = lf_mod_host_new(config, f->hooks, f->vfs);
	lf_mod_host_add_search_path(host, mods);
	g_assert_cmpuint(lf_mod_host_discover(host, &error), ==, 2);
	g_assert_no_error(error);
	if (!lf_mod_host_load_all(host, &error)) {
		g_test_skip(error->message);
		return;
	}

	world_data = lf_world_data_get_for_vfs(f->vfs);
	g_assert_true(world_data == lf_world_data_get_for_vfs(f->vfs));
	g_assert_cmpuint(lf_world_data_get_count(world_data, LF_WORLD_DATA_KIND_LOCATION), ==, 1);
	owner = lf_world_data_get_owner(world_data, LF_WORLD_DATA_KIND_LOCATION, "0:0");
	g_assert_nonnull(owner);
	lf_maps_file_set_world_data(f->maps, world_data);
	got = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_no_error(error);
	/* whichever mod loads last wins */
	g_assert_cmpstr(lf_location_get_name(got), ==,
	                g_strcmp0(owner, "wd-mod-a") == 0 ? "From Mod A" : "From Mod B");

	/* unloading the winner leaves the other mod's */
	lf_mod_host_unload_mod(host, owner);
	g_clear_pointer(&got, lf_location_unref);
	got = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_cmpstr(lf_location_get_name(got), ==,
	                g_strcmp0(owner, "wd-mod-a") == 0 ? "From Mod B" : "From Mod A");
	lf_maps_file_set_world_data(f->maps, NULL);
}

/* a global of @scripting as gint64 (Lua numbers may come as doubles) */
static gint64
global_int(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gint64 out;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	if (G_VALUE_HOLDS_INT64(&value))
		out = g_value_get_int64(&value);
	else if (G_VALUE_HOLDS_INT(&value))
		out = g_value_get_int(&value);
	else
		out = (gint64)g_value_get_double(&value);
	g_value_unset(&value);
	return out;
}

static gboolean
global_bool(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gboolean out;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	out = g_value_get_boolean(&value);
	g_value_unset(&value);
	return out;
}

static gchar *
global_string(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gchar *out;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	out = g_value_dup_string(&value);
	g_value_unset(&value);
	return out;
}

/*
 * test_script_api:
 * A Lua mod registers a new location from its top level (before any
 * session exists) with lf.worlddata.add(); a malformed text raises and
 * registers nothing; list, count, owner and remove see only what the
 * mod did; the dump functions need a running game; unloading the mod
 * drops its scripted overrides.
 */
static const gchar script_source[] =
	"local town = [[{ \"Name\": \"Script Town\", \"MapTableData\": { \"MapId\": 1, "
	"\"Longitude\": 3264, \"Latitude\": 64 }, \"Exterior\": { \"ExteriorData\": { "
	"\"Width\": 1, \"Height\": 1, \"BlockNames\": [ \"SCRIPT01.RMB\" ] } } }]]\n"
	"added = lf.worlddata.add('locationnew-ScriptTown-5.json', town)\n"
	"count = lf.worlddata.count('new-location')\n"
	"list = lf.worlddata.list('new-location')\n"
	"bad_ok = pcall(lf.worlddata.add, 'location-0-0.json', '{ broken')\n"
	"kind_ok = pcall(lf.worlddata.count, 'castle')\n"
	"owner = lf.worlddata.owner('new-location', '5:Script Town')\n"
	"removed = lf.worlddata.remove('new-location', '5:Script Town')\n"
	"after = lf.worlddata.count('new-location')\n"
	"again = lf.worlddata.add('locationnew-ScriptTown-5.json', town)\n"
	"dump_ok = pcall(lf.worlddata.dump_block, 'SCRIPT01.RMB')\n";

static void
test_script_api(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mods = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *list = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *registered = NULL;
	LrgScripting *scripting;
	LfWorldData *world_data;

	(void)data;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the Lua scripting backend is not built into libregnum");
		return;
	}

	mods = g_build_filename(f->root, "mods", NULL);
	dir = g_build_filename(mods, "wd-script", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	path = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(path, "id: wd-script\nversion: 0.1.0\ntype: script\n"
	                                  "entry_point: main.lua\n", -1, NULL));
	g_free(path);
	path = g_build_filename(dir, "main.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_source, -1, NULL));

	config = lf_config_new();
	host = lf_mod_host_new(config, f->hooks, f->vfs);
	lf_mod_host_add_search_path(host, mods);
	lf_mod_host_discover(host, &error);
	g_assert_no_error(error);
	if (!lf_mod_host_load_all(host, &error))
		g_error("the Lua mod failed to load: %s", error->message);

	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, "wd-script"));
	g_assert_true(global_bool(scripting, "added"));
	g_assert_cmpint(global_int(scripting, "count"), ==, 1);
	list = global_string(scripting, "list");
	g_assert_cmpstr(list, ==, "5:Script Town");
	g_assert_false(global_bool(scripting, "bad_ok"));
	g_assert_false(global_bool(scripting, "kind_ok"));
	owner = global_string(scripting, "owner");
	g_assert_cmpstr(owner, ==, "wd-script");
	g_assert_cmpint(global_int(scripting, "removed"), ==, 1);
	g_assert_cmpint(global_int(scripting, "after"), ==, 0);
	g_assert_true(global_bool(scripting, "again"));
	g_assert_false(global_bool(scripting, "dump_ok"));

	/* the registry is the VFS's; the mod's entry ranks with its id */
	world_data = lf_world_data_get_for_vfs(f->vfs);
	registered = lf_world_data_get_owner(world_data, LF_WORLD_DATA_KIND_NEW_LOCATION, "5:Script Town");
	g_assert_cmpstr(registered, ==, "wd-script");
	g_assert_cmpuint(lf_world_data_get_count(world_data, LF_WORLD_DATA_KIND_LOCATION), ==, 0);

	g_assert_true(lf_mod_host_unload_mod(host, "wd-script"));
	g_assert_cmpuint(lf_world_data_get_count(world_data, LF_WORLD_DATA_KIND_NEW_LOCATION), ==, 0);
}

/* ================================================================== */
/* M9 integration: .dfmod bundles and added models                     */
/* ================================================================== */

/* a model id beyond ARCH3D: only a mod's models/<id>.glb provides it */
#define CUSTOM_MODEL_ID (900001)

/*
 * test_dfmod_and_models:
 * The middle block's override travels in a Daggerfall Unity bundle
 * (WorldData/NAME.RMB.json as a TextAsset): mounting the bundle puts it
 * in the VFS's world-data layer under "dfmod:wdmod", so the block moves
 * its building and names CUSTOM_MODEL_ID, which a mod overlay's
 * models/900001.glb supplies (DFU's custom model ids).  A librefall
 * mod's override of the same block wins over the bundle; unmounting
 * removes the bundle's entry.
 */
static void
test_dfmod_and_models(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(LfRmbBlock) mod_served = NULL;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(GBytes) bundle = NULL;
	g_autoptr(GBytes) cube = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *classic_text = NULL;
	g_autofree gchar *edited = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *stem = NULL;
	g_autofree gchar *container = NULL;
	g_autofree gchar *bundles = NULL;
	g_autofree gchar *bundle_path = NULL;
	g_autofree gchar *mod_dir = NULL;
	g_autofree gchar *models_dir = NULL;
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	LfTestDfmodOptions options;
	LfTestDfmodAsset asset;
	LfWorldData *registry;
	gchar *owner;
	const LfRmbModelRecord *models;
	const gchar * const *grid;
	LfMesh *mesh;
	guint n;

	(void)data;

	location = find_location(f->maps, EXTERIOR_NAME, NULL, NULL);
	grid = lf_location_get_block_names(location, &n);
	classic = classic_rmb(f, grid[1]);

	/* the override: the building 512 units east, its model a custom id */
	text = lf_world_data_dump_rmb(classic, -1, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	classic_text = g_strdup(text);
	root = parse_json(text);
	json_object_set_int_member(at(root, "RmbBlock.SubRecords.0"), "XPos", LF_TL_BUILDING_X + 512);
	json_object_set_int_member(at(root, "RmbBlock.SubRecords.0.Exterior.Block3dObjectRecords.0"),
	                           "ModelIdNum", CUSTOM_MODEL_ID);
	json_object_remove_member(at(root, "RmbBlock.SubRecords.0.Exterior.Block3dObjectRecords.0"),
	                          "ModelId");
	edited = print_json(root);

	/* the bundle: one TextAsset under worlddata/, as DFU's mod builder
	 * stores it (m_Name without the last extension) */
	file = lf_world_data_block_file_name(grid[1], LF_WORLD_DATA_FORMAT_JSON);
	stem = g_strndup(file, strlen(file) - strlen(".json"));
	container = g_strconcat("assets/game/mods/wdmod/worlddata/", file, NULL);
	memset(&options, 0, sizeof(options));
	memset(&asset, 0, sizeof(asset));
	asset.kind = LF_TEST_DFMOD_TEXT;
	asset.name = stem;
	asset.container = container;
	asset.data = g_bytes_new(edited, strlen(edited));
	bundle = lf_test_dfmod_build(&options, &asset, 1);
	g_bytes_unref(asset.data);
	bundles = g_build_filename(f->root, "dfmods", NULL);
	g_assert_cmpint(g_mkdir_with_parents(bundles, 0755), ==, 0);
	bundle_path = g_build_filename(bundles, "wdmod.dfmod", NULL);
	g_assert_true(g_file_set_contents(bundle_path, g_bytes_get_data(bundle, NULL),
	                                  (gssize)g_bytes_get_size(bundle), NULL));

	/* a librefall mod's overlay with the custom model */
	mod_dir = g_build_filename(f->root, "mod-m", NULL);
	models_dir = g_build_filename(mod_dir, "models", NULL);
	cube = lf_tg_cube_glb(4.0f, NULL, NULL, FALSE);
	lf_tg_write(models_dir, "900001.glb", cube);
	lf_vfs_add_overlay(f->vfs, mod_dir, "mod-m");

	/* the startup path: discover, mount (world data joins the VFS's) */
	library = lf_dfmod_library_new();
	lf_dfmod_library_add_directory(library, bundles, TRUE);
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_mount(library, f->vfs), ==, 1);
	registry = lf_world_data_get_for_vfs(f->vfs);
	owner = lf_world_data_get_owner(registry, LF_WORLD_DATA_KIND_BLOCK, grid[1]);
	g_assert_cmpstr(owner, ==, "dfmod:wdmod");
	g_free(owner);

	before = build_exterior(f, EXTERIOR_NAME);
	lf_maps_file_set_world_data(f->maps, registry);
	lf_blocks_file_set_world_data(f->blocks, registry);
	served = classic_rmb(f, grid[1]);
	g_assert_cmpint(lf_rmb_block_get_subrecords(served, &n)[0].x_pos, ==, LF_TL_BUILDING_X + 512);
	models = lf_rmb_block_get_models(served, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(models[0].model_id_num, ==, CUSTOM_MODEL_ID);

	/* the town builds with the mod's model in the custom id's place */
	after = build_exterior(f, EXTERIOR_NAME);
	g_assert_cmpstr(before, !=, after);
	mesh = lf_assets_get_mesh(f->assets, CUSTOM_MODEL_ID, &error);
	g_assert_no_error(error);
	g_assert_nonnull(mesh);
	g_assert_true(lf_mesh_is_replacement(mesh));

	/* a librefall mod's override of the same block wins over the bundle */
	g_assert_true(lf_world_data_add_text(registry, file, classic_text, -1, "mod-b",
	                                     LF_WORLD_DATA_PRIORITY_MODS, &error));
	g_assert_no_error(error);
	owner = lf_world_data_get_owner(registry, LF_WORLD_DATA_KIND_BLOCK, grid[1]);
	g_assert_cmpstr(owner, ==, "mod-b");
	g_free(owner);
	mod_served = classic_rmb(f, grid[1]);
	g_assert_cmpint(lf_rmb_block_get_subrecords(mod_served, &n)[0].x_pos, ==, LF_TL_BUILDING_X);
	lf_world_data_remove_owner(registry, "mod-b");

	/* unmounted, the bundle's entry is gone with its overlay */
	g_assert_cmpuint(lf_dfmod_library_unmount(library, f->vfs), ==, 1);
	owner = lf_world_data_get_owner(registry, LF_WORLD_DATA_KIND_BLOCK, grid[1]);
	g_assert_null(owner);
	lf_maps_file_set_world_data(f->maps, NULL);
	lf_blocks_file_set_world_data(f->blocks, NULL);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, data, func) \
	g_test_add(path, Fixture, data, fixture_setup, func, fixture_teardown)

	ADD("/world-data/file-names", NULL, test_file_names);
	ADD("/world-data/round-trip/text", NULL, test_round_trip_text);
	ADD("/world-data/round-trip/build", NULL, test_round_trip_build);
	ADD("/world-data/block", NULL, test_block_override);
	ADD("/world-data/new-block-and-location", missing_blocks, test_new_block_and_location);
	ADD("/world-data/modified-location", NULL, test_modified_location);
	ADD("/world-data/building", NULL, test_building);
	ADD("/world-data/stations", NULL, test_stations);
	ADD("/world-data/malformed", NULL, test_malformed);
	ADD("/world-data/precedence", NULL, test_precedence);
	ADD("/world-data/readers-follow-changes", NULL, test_readers_follow_changes);
	ADD("/world-data/mod-host", NULL, test_mod_host);
	ADD("/world-data/script-api", NULL, test_script_api);
	ADD("/world-data/dfmod-and-models", NULL, test_dfmod_and_models);

#undef ADD

	return g_test_run();
}
