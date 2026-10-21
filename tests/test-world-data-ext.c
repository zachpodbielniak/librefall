/*
 * test-world-data-ext.c - world data as Daggerfall Unity's asset packs write it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the real packs (Beautiful Cities, Beautiful Villages, Fishguard,
 * Fixed Desert Architecture, World of Daggerfall) carry that the classic
 * format cannot, on the synthetic ARENA2 of lf_tl_make_world() with
 * world-data files the tests write themselves (no pack data):
 *
 *   - custom flat archives past 511: a flat whose archive has no
 *     TEXTURE.nnn is drawn from a mod's Textures/<archive>_<record>-
 *     <frame>.png, sized from the image as Daggerfall Unity does; one
 *     with no image anywhere is skipped (reported once), not the file;
 *   - record lists past 255 (models, flats, misc models and flats) load
 *     from JSON and YAML, round-trip and build;
 *   - FullSerializer's lenient JSON: missing commas between members and
 *     elements, trailing commas and comments load (logged), strings are
 *     untouched, and text that is still not JSON is ignored as before.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-world.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define EXTERIOR_NAME "Sentinel Docks"

/* a custom archive the synthetic overlay provides images for */
#define CUSTOM_ARCHIVE (10021)
#define CUSTOM_RECORD  (5)
#define CUSTOM_WIDTH   (260)
#define CUSTOM_HEIGHT  (40)

/* the 300 records of the many-records test */
#define MANY (300)

typedef struct {
	gchar        *root;
	gchar        *arena2;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	LfWorldData  *world_data;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;

	f->root = g_dir_make_tmp("lf-world-data-ext-XXXXXX", NULL);
	g_assert_nonnull(f->root);
	f->arena2 = lf_tl_make_world(f->root, NULL);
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
	lf_maps_file_set_world_data(f->maps, f->world_data);
	lf_blocks_file_set_world_data(f->blocks, f->world_data);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;

	lf_maps_file_set_world_data(f->maps, NULL);
	lf_blocks_file_set_world_data(f->blocks, NULL);
	g_clear_object(&f->world_data);
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
}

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
	location = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_nonnull(location);
	return location;
}

/* the block @name as served (the override when one is registered) */
static LfRmbBlock *
served_rmb(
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

/* the name of the middle block of the synthetic town */
static const gchar *
middle_block(Fixture *f)
{
	g_autoptr(LfLocation) location = NULL;
	const gchar * const *grid;
	static gchar name[32];
	guint n;

	location = find_location(f, EXTERIOR_NAME);
	grid = lf_location_get_block_names(location, &n);
	g_assert_cmpuint(n, >=, 2);
	g_strlcpy(name, grid[1], sizeof(name));
	return name;
}

/* the town built from the fixture's archives; its flat count */
static guint
build_town(
	Fixture  *f,
	LfScene **out_scene
){
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;
	guint flats;

	scene = lf_scene_new(f->assets, f->hooks);
	location = find_location(f, EXTERIOR_NAME);
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);
	g_assert_true(lf_location_builder_build(scene, f->blocks, location, &options, &error));
	g_assert_no_error(error);
	flats = lf_scene_get_flat_count(scene);
	if (out_scene != NULL)
		*out_scene = (LfScene *)g_steal_pointer(&scene);
	return flats;
}

/* the middle block dumped as JSON, parsed for editing */
static JsonNode *
dump_middle(
	Fixture *f,
	gchar  **out_text
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(JsonParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;

	block = served_rmb(f, middle_block(f));
	text = lf_world_data_dump_rmb(block, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	parser = json_parser_new();
	g_assert_true(json_parser_load_from_data(parser, text, -1, &error));
	if (out_text != NULL)
		*out_text = g_steal_pointer(&text);
	return json_node_copy(json_parser_get_root(parser));
}

static gchar *
print_json(JsonNode *node)
{
	g_autoptr(JsonGenerator) generator = NULL;

	generator = json_generator_new();
	json_generator_set_pretty(generator, TRUE);
	json_generator_set_root(generator, node);
	return json_generator_to_data(generator, NULL);
}

/* the RmbBlock object of a dumped block */
static JsonObject *
rmb_of(JsonNode *root)
{
	return json_object_get_object_member(json_node_get_object(root), "RmbBlock");
}

/* a flat record object */
static JsonNode *
flat_json(
	gint archive,
	gint record,
	gint x
){
	JsonObject *o;
	JsonNode *node;

	o = json_object_new();
	json_object_set_int_member(o, "Position", 0);
	json_object_set_int_member(o, "XPos", x);
	json_object_set_int_member(o, "YPos", 0);
	json_object_set_int_member(o, "ZPos", -2048);
	json_object_set_int_member(o, "TextureArchive", archive);
	json_object_set_int_member(o, "TextureRecord", record);
	json_object_set_int_member(o, "FactionID", 0);
	json_object_set_int_member(o, "Flags", 0);
	node = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(node, o);
	return node;
}

/* a model record object (the synthetic ARCH3D has model 1000) */
static JsonNode *
model_json(gint x)
{
	JsonObject *o;
	JsonNode *node;

	o = json_object_new();
	json_object_set_string_member(o, "ModelId", "1000");
	json_object_set_int_member(o, "ModelIdNum", 1000);
	json_object_set_int_member(o, "XPos", x);
	json_object_set_int_member(o, "YPos", 0);
	json_object_set_int_member(o, "ZPos", -2048);
	node = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(node, o);
	return node;
}

/* registers @text as the middle block's override */
static gboolean
add_middle(
	Fixture            *f,
	const gchar        *text,
	LfWorldDataFormat   format,
	GError            **error
){
	g_autofree gchar *file = NULL;

	file = lf_world_data_block_file_name(middle_block(f), format);
	return lf_world_data_add_text(f->world_data, file, text, -1, "pack", 1000, error);
}

/* a solid @width x @height PNG at @dir/Textures/@name */
static void
write_png(
	const gchar *dir,
	const gchar *name,
	gint         width,
	gint         height
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *textures = NULL;
	g_autofree gchar *file = NULL;
	GrlColor color;

	textures = g_build_filename(dir, "Textures", NULL);
	g_assert_cmpint(g_mkdir_with_parents(textures, 0700), ==, 0);
	color.r = 200;
	color.g = 120;
	color.b = 40;
	color.a = 255;
	image = grl_image_new_color(width, height, &color);
	file = g_build_filename(textures, name, NULL);
	g_assert_true(grl_image_export(image, file));
}

/* ================================================================== */
/* Custom flat archives                                                */
/* ================================================================== */

static void
test_custom_archive(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *pack = NULL;
	const LfRmbFlatRecord *flats;
	JsonArray *misc;
	gfloat width;
	gfloat height;
	guint classic_flats;
	guint custom_found;
	guint n;
	guint i;

	(void)data;

	classic_flats = build_town(f, NULL);

	/* a pack overlay with two frames of 10021-5 */
	pack = g_build_filename(f->root, "pack", NULL);
	write_png(pack, "10021_5-0.png", CUSTOM_WIDTH, CUSTOM_HEIGHT);
	write_png(pack, "10021_5-1.png", CUSTOM_WIDTH, CUSTOM_HEIGHT);
	lf_vfs_add_overlay(f->vfs, pack, "pack");

	/* three block flats: one drawn, two without an image anywhere */
	root = dump_middle(f, NULL);
	misc = json_object_get_array_member(rmb_of(root), "MiscFlatObjectRecords");
	json_array_add_element(misc, flat_json(CUSTOM_ARCHIVE, CUSTOM_RECORD, 300));
	json_array_add_element(misc, flat_json(CUSTOM_ARCHIVE, 6, 400));
	json_array_add_element(misc, flat_json(1010, 0, 500));
	text = print_json(root);
	g_assert_true(add_middle(f, text, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_assert_no_error(error);

	/* the reader keeps the archives; the classic word cannot hold them */
	served = served_rmb(f, middle_block(f));
	flats = lf_rmb_block_get_misc_flats(served, &n);
	g_assert_cmpuint(n, >=, 3);
	g_assert_cmpint(flats[n - 3].texture_archive, ==, CUSTOM_ARCHIVE);
	g_assert_cmpint(flats[n - 3].texture_record, ==, CUSTOM_RECORD);
	g_assert_cmpuint(flats[n - 3].texture_bitfield, ==, 0);
	g_assert_cmpint(flats[n - 1].texture_archive, ==, 1010);

	/* sized as DFU sizes a texture without a TextureFile: the image
	 * plus (int)(size / 256), here 260 + 1 by 40 + 0 */
	g_assert_true(lf_assets_is_custom_archive(f->assets, CUSTOM_ARCHIVE));
	g_assert_false(lf_assets_is_custom_archive(f->assets, 210));
	g_assert_cmpuint(lf_assets_get_flat_frame_count(f->assets, CUSTOM_ARCHIVE, CUSTOM_RECORD), ==, 2);
	g_assert_true(lf_assets_get_billboard_size(f->assets, CUSTOM_ARCHIVE, CUSTOM_RECORD,
	                                           &width, &height, &error));
	g_assert_no_error(error);
	g_assert_cmpfloat_with_epsilon(width, (gfloat)(CUSTOM_WIDTH + 1) * LF_WORLD_SCALE, 1e-5);
	g_assert_cmpfloat_with_epsilon(height, (gfloat)CUSTOM_HEIGHT * LF_WORLD_SCALE, 1e-5);

	/* built: the drawn one is a flat, the two without images are
	 * skipped (each reported once), the rest of the block stays */
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*custom flat archive 10021 record 6*");
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*custom flat archive 1010 record 0*");
	g_assert_cmpuint(build_town(f, &scene), ==, classic_flats + 1);
	g_test_assert_expected_messages();
	g_assert_cmpuint(lf_assets_get_flat_frame_count(f->assets, 1010, 0), ==, 0);
	custom_found = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;

		lf_scene_get_flat(scene, i, &archive, &record, NULL);
		if (archive == CUSTOM_ARCHIVE && record == CUSTOM_RECORD)
			custom_found++;
	}
	g_assert_cmpuint(custom_found, ==, 1);

	/* a record past the 255 DFU's material keys hold is invalid data */
	g_clear_pointer(&text, g_free);
	g_clear_pointer(&root, json_node_unref);
	root = dump_middle(f, NULL);
	misc = json_object_get_array_member(rmb_of(root), "MiscFlatObjectRecords");
	json_array_add_element(misc, flat_json(CUSTOM_ARCHIVE, 256, 0));
	text = print_json(root);
	g_assert_false(add_middle(f, text, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "TextureRecord"));
	g_clear_error(&error);

	/* and an archive past 65535 too */
	g_clear_pointer(&text, g_free);
	g_clear_pointer(&root, json_node_unref);
	root = dump_middle(f, NULL);
	misc = json_object_get_array_member(rmb_of(root), "MiscFlatObjectRecords");
	json_array_add_element(misc, flat_json(65536, 0, 0));
	text = print_json(root);
	g_assert_false(add_middle(f, text, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "TextureArchive"));
}

/* ================================================================== */
/* Record lists past 255                                               */
/* ================================================================== */

static void
check_many(
	LfRmbBlock *block,
	guint       classic_misc_flats,
	guint       classic_misc_models,
	guint       classic_models
){
	const LfRmbSubRecord *subs;
	guint n;

	g_assert_nonnull(lf_rmb_block_get_misc_flats(block, &n));
	g_assert_cmpuint(n, ==, classic_misc_flats + MANY);
	g_assert_nonnull(lf_rmb_block_get_misc_models(block, &n));
	g_assert_cmpuint(n, ==, classic_misc_models + MANY);
	g_assert_nonnull(lf_rmb_block_get_models(block, 0, LF_RMB_BLOCK_PART_EXTERIOR, &n));
	g_assert_cmpuint(n, ==, classic_models + MANY);
	subs = lf_rmb_block_get_subrecords(block, &n);
	g_assert_cmpuint(n, >, 0);
	g_assert_cmpuint(subs[0].exterior_header.num_3d_object_records, ==, classic_models + MANY);
}

static void
test_many_records(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(LfRmbBlock) classic = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(LfRmbBlock) yaml_block = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *yaml = NULL;
	g_autofree gchar *yaml_again = NULL;
	JsonArray *misc_flats;
	JsonArray *misc_models;
	JsonArray *models;
	JsonObject *exterior;
	guint classic_flats;
	guint classic_misc_flats;
	guint classic_misc_models;
	guint classic_models;
	guint i;

	(void)data;

	classic = served_rmb(f, middle_block(f));
	lf_rmb_block_get_misc_flats(classic, &classic_misc_flats);
	lf_rmb_block_get_misc_models(classic, &classic_misc_models);
	lf_rmb_block_get_models(classic, 0, LF_RMB_BLOCK_PART_EXTERIOR, &classic_models);
	classic_flats = build_town(f, NULL);

	/* 300 more block flats, block models and building models */
	root = dump_middle(f, NULL);
	misc_flats = json_object_get_array_member(rmb_of(root), "MiscFlatObjectRecords");
	misc_models = json_object_get_array_member(rmb_of(root), "Misc3dObjectRecords");
	exterior = json_object_get_object_member(
		json_array_get_object_element(json_object_get_array_member(rmb_of(root), "SubRecords"), 0),
		"Exterior");
	models = json_object_get_array_member(exterior, "Block3dObjectRecords");
	for (i = 0; i < MANY; i++) {
		json_array_add_element(misc_flats, flat_json(210, 1, (gint)(i * 8)));
		json_array_add_element(misc_models, model_json((gint)(i * 8)));
		json_array_add_element(models, model_json((gint)(i * 8)));
	}
	text = print_json(root);
	g_assert_true(add_middle(f, text, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_assert_no_error(error);
	served = served_rmb(f, middle_block(f));
	check_many(served, classic_misc_flats, classic_misc_models, classic_models);

	/* it builds, every flat drawn */
	g_assert_cmpuint(build_town(f, &scene), ==, classic_flats + MANY);

	/* the dump carries them all: JSON and YAML load back the same */
	again = lf_world_data_dump_rmb(served, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	yaml = lf_world_data_dump_rmb(served, 0, LF_WORLD_DATA_FORMAT_YAML, &error);
	g_assert_no_error(error);
	yaml_block = lf_world_data_parse_rmb(yaml, -1, LF_WORLD_DATA_FORMAT_YAML, middle_block(f), &error);
	g_assert_no_error(error);
	g_assert_nonnull(yaml_block);
	check_many(yaml_block, classic_misc_flats, classic_misc_models, classic_models);
	yaml_again = lf_world_data_dump_rmb(yaml_block, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(again, ==, yaml_again);
}

/* ================================================================== */
/* Lenient JSON                                                        */
/* ================================================================== */

/* deletes the first @c at or after @from in @s (which must exist) */
static void
delete_char_after(
	GString     *s,
	const gchar *from,
	gchar        c
){
	const gchar *start;
	const gchar *hit;

	start = strstr(s->str, from);
	g_assert_nonnull(start);
	hit = strchr(start, c);
	g_assert_nonnull(hit);
	g_string_erase(s, hit - s->str, 1);
}

/* inserts @text before the first @c at or after @from in @s */
static void
insert_before(
	GString     *s,
	const gchar *from,
	gchar        c,
	const gchar *text
){
	const gchar *start;
	const gchar *hit;

	start = strstr(s->str, from);
	g_assert_nonnull(start);
	hit = strchr(start, c);
	g_assert_nonnull(hit);
	g_string_insert(s, hit - s->str, text);
}

static void
test_lenient_json(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(LfRmbBlock) served = NULL;
	g_autoptr(LfRmbBlock) named = NULL;
	g_autoptr(GString) lenient = NULL;
	g_autoptr(JsonParser) strict = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *again = NULL;
	g_autofree gchar *expected = NULL;
	JsonArray *names;
	guint i;

	(void)data;

	/* the classic block with a tricky string in OtherNames[0] */
	root = dump_middle(f, NULL);
	names = json_array_new();
	json_array_add_string_element(names, "a // b, /* c */ \"d\",");
	for (i = 1; i < LF_RMB_MAX_SUBRECORDS; i++)
		json_array_add_string_element(names, "");
	json_object_set_array_member(json_object_get_object_member(rmb_of(root), "FldHeader"),
	                             "OtherNames", names);
	original = print_json(root);

	/* what FullSerializer accepts: a member without its comma (the
	 * Fishguard file), an element without one, trailing commas in an
	 * object and an array, line and block comments */
	lenient = g_string_new(original);
	delete_char_after(lenient, "\"Index\"", ',');
	delete_char_after(lenient, "\"BlockDataSizes\"", ',');
	insert_before(lenient, "\"BlockDataSizes\"", ']', ",");
	insert_before(lenient, "\"FldHeader\"", '{', "/* the header */ ");
	g_string_prepend(lenient, "// written by hand\n");
	{
		gchar *end;

		/* a trailing comma before the document's closing brace */
		end = strrchr(lenient->str, '}');
		g_assert_nonnull(end);
		g_string_insert(lenient, end - lenient->str, ",");
	}
	strict = json_parser_new();
	g_assert_false(json_parser_load_from_data(strict, lenient->str, -1, NULL));

	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE,
	                      "*repaired lenient JSON*2 comma(s) inserted, 2 trailing comma(s) dropped, "
	                      "2 comment(s)*");
	g_assert_true(add_middle(f, lenient->str, LF_WORLD_DATA_FORMAT_JSON, &error));
	g_test_assert_expected_messages();
	g_assert_no_error(error);

	/* it is the block the strict text describes, the string intact */
	served = served_rmb(f, middle_block(f));
	g_assert_cmpstr(lf_rmb_block_get_other_name(served, 0), ==, "a // b, /* c */ \"d\",");
	named = lf_world_data_parse_rmb(original, -1, LF_WORLD_DATA_FORMAT_JSON, middle_block(f), &error);
	g_assert_no_error(error);
	expected = lf_world_data_dump_rmb(named, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	again = lf_world_data_dump_rmb(served, 0, LF_WORLD_DATA_FORMAT_JSON, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(again, ==, expected);

	/* text that is still not JSON stays ignored, nothing registered */
	{
		static const gchar * const broken[] = {
			"{ \"RmbBlock\": { \"FldHeader\" { } } }",          /* no colon */
			"{ \"RmbBlock\": { \"SubRecords\": [ 1,, 2 ] } }",  /* empty element */
			"{ \"RmbBlock\": { \"Name\": \"open } }",           /* unterminated string */
			"{ \"RmbBlock\": { } /* never closed",             /* unterminated comment */
			"{ \"RmbBlock\": { \"SubRecords\": [ } }",          /* mismatched */
		};
		g_autofree gchar *file = NULL;

		file = lf_world_data_block_file_name("BROKEN00.RMB", LF_WORLD_DATA_FORMAT_JSON);
		for (i = 0; i < G_N_ELEMENTS(broken); i++) {
			g_autoptr(GError) local = NULL;

			g_assert_false(lf_world_data_add_text(f->world_data, file, broken[i], -1, "bad", 0,
			                                      &local));
			g_assert_error(local, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_assert_nonnull(strstr(local->message, "malformed JSON"));
		}
		g_assert_false(lf_world_data_has_block(f->world_data, "BROKEN00.RMB"));
	}

	/* YAML is never "repaired" */
	g_assert_false(lf_world_data_add_text(f->world_data, "BROKEN01.RMB.yaml", "RmbBlock: [1, 2\n", -1,
	                                      "bad", 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/world-data-ext/custom-archive", test_custom_archive);
	ADD("/world-data-ext/many-records", test_many_records);
	ADD("/world-data-ext/lenient-json", test_lenient_json);

#undef ADD

	return g_test_run();
}
