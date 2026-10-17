/*
 * test-dungeon-variants.c - dungeon texture tables, smaller layouts and
 *                           classic random enemies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lf-dungeon-variants (Daggerfall Unity DungeonTextureTables,
 * IsMainStoryDungeon, GenerateSmallerDungeon) and the enemy catalog's
 * classic and alternate random enemy choices.  The expected texture
 * tables were worked out independently from DFRandom (next = next *
 * 1103515245 + 12345, (next >> 16) & 0x7FFF) and RandomTextureTableClassic.
 * See docs/world/dungeon-variants.org.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"

/* --- the main story --- */

static void
test_main_story(void)
{
	/* Privateer's Hold, the Mantellan Crux, Direnni Tower */
	g_assert_true(lf_dungeon_is_main_story(187853213));
	g_assert_true(lf_dungeon_is_main_story(1001));
	g_assert_true(lf_dungeon_is_main_story(43196334));
	g_assert_false(lf_dungeon_is_main_story(0));
	g_assert_false(lf_dungeon_is_main_story(187853214));
}

/* --- texture tables --- */

static void
assert_table(
	const gint *table,
	gint a, gint b, gint c, gint d, gint e, gint f
){
	gint expected[6];

	expected[0] = a;
	expected[1] = b;
	expected[2] = c;
	expected[3] = d;
	expected[4] = e;
	expected[5] = f;
	g_assert_cmpmem(table, 6 * sizeof(gint), expected, sizeof(expected));
}

static void
test_classic_tables(void)
{
	gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];

	/* classic's own choice of set (woodlands: set 0) and the climate-based one */
	lf_dungeon_texture_table_classic(1234, LF_CLIMATE_WOODLANDS, FALSE, table);
	assert_table(table, 22, 19, 23, 19, 23, 368);
	lf_dungeon_texture_table_classic(1234, LF_CLIMATE_WOODLANDS, TRUE, table);
	assert_table(table, 322, 319, 323, 319, 323, 368);
	lf_dungeon_texture_table_classic(40000, LF_CLIMATE_DESERT, FALSE, table);
	assert_table(table, 23, 23, 23, 23, 22, 68);
	lf_dungeon_texture_table_classic(7, LF_CLIMATE_MOUNTAIN, TRUE, table);
	assert_table(table, 123, 120, 122, 123, 120, 168);
	/* ocean dungeons count as swamp */
	lf_dungeon_texture_table_classic(55, LF_CLIMATE_OCEAN, FALSE, table);
	assert_table(table, 122, 123, 122, 122, 120, 468);

	/* no climate: the default table */
	lf_dungeon_texture_table_classic(55, -1, FALSE, table);
	g_assert_cmpmem(table, sizeof(table), lf_dungeon_default_texture_table(), sizeof(table));
	lf_dungeon_texture_table_classic(55, 999, TRUE, table);
	g_assert_cmpmem(table, sizeof(table), lf_dungeon_default_texture_table(), sizeof(table));
}

static gboolean
valid_archive(gint archive)
{
	gint set;
	gint offset;

	set = archive / 100;
	offset = archive % 100;
	return (set == 0 || set == 1 || set == 3 || set == 4) &&
	       (offset == 19 || offset == 20 || offset == 22 || offset == 23 || offset == 24 ||
	        offset == 68);
}

static void
test_alternate_tables(void)
{
	gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gint again[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gboolean differ;
	guint32 seed;
	guint i;

	/* every entry a dungeon archive, the last a sewer; the same seed the same table */
	differ = FALSE;
	for (seed = 1; seed < 200; seed++) {
		lf_dungeon_texture_table_alternate(seed, table);
		for (i = 0; i < LF_DUNGEON_TEXTURE_TABLE_LENGTH; i++)
			g_assert_true(valid_archive(table[i]));
		g_assert_cmpint(table[5] % 100, ==, 68);
		lf_dungeon_texture_table_alternate(seed, again);
		g_assert_cmpmem(table, sizeof(table), again, sizeof(again));
		lf_dungeon_texture_table_alternate(seed + 1000, again);
		differ = differ || memcmp(table, again, sizeof(table)) != 0;
	}
	g_assert_true(differ);
}

static void
test_modes(void)
{
	gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gint classic[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gint climate[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	gint random[LF_DUNGEON_TEXTURE_TABLE_LENGTH];
	const gint32 story = 187853213;
	const gint32 other = 123456;

	lf_dungeon_texture_table_classic(1234, LF_CLIMATE_WOODLANDS, FALSE, classic);
	lf_dungeon_texture_table_classic(1234, LF_CLIMATE_WOODLANDS, TRUE, climate);

	/* an ordinary dungeon: classic, by climate, randomized */
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_CLASSIC, other, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	g_assert_cmpmem(table, sizeof(table), classic, sizeof(classic));
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_CLIMATE, other, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	g_assert_cmpmem(table, sizeof(table), climate, sizeof(climate));
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_RANDOM, other, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	lf_dungeon_texture_table_alternate((guint32)other, random);
	g_assert_cmpmem(table, sizeof(table), random, sizeof(random));

	/* the main story stays classic, except in the "-all" modes */
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_CLIMATE, story, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	g_assert_cmpmem(table, sizeof(table), classic, sizeof(classic));
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_RANDOM, story, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	g_assert_cmpmem(table, sizeof(table), classic, sizeof(classic));
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_CLIMATE_ALL, story, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	g_assert_cmpmem(table, sizeof(table), climate, sizeof(climate));
	lf_dungeon_texture_table_for_mode(LF_DUNGEON_TEXTURE_MODE_RANDOM_ALL, story, 1234,
	                                  LF_CLIMATE_WOODLANDS, table);
	lf_dungeon_texture_table_alternate((guint32)story, random);
	g_assert_cmpmem(table, sizeof(table), random, sizeof(random));
}

/* --- smaller dungeons --- */

static const gchar *const block_names[] = {
	"N0000001.RDB", "W0000002.RDB", "S0000003.RDB", "N0000004.RDB",
	"B0000005.RDB", "B0000006.RDB", "B0000007.RDB", "B0000008.RDB",
	"B0000009.RDB", "B0000010.RDB", "M0000011.RDB"
};

static void
fill_blocks(
	LfDungeonBlock *blocks,
	guint           n
){
	guint i;

	for (i = 0; i < n; i++) {
		memset(&blocks[i], 0, sizeof(blocks[i]));
		blocks[i].x = (gint8)(i % 4);
		blocks[i].z = (gint8)(i / 4);
		blocks[i].block_number = (guint16)(i + 1);
		blocks[i].is_starting_block = i == 2;
		blocks[i].block_name = block_names[i];
	}
}

static void
test_smaller(void)
{
	g_autofree LfDungeonBlock *layout = NULL;
	g_autofree LfDungeonBlock *again = NULL;
	LfDungeonBlock blocks[G_N_ELEMENTS(block_names)];
	static const gint8 cells[5][2] = { { 0, 0 }, { 0, -1 }, { -1, 0 }, { 1, 0 }, { 0, 1 } };
	guint n;
	guint i;

	fill_blocks(blocks, G_N_ELEMENTS(blocks));
	layout = lf_dungeon_smaller_layout(blocks, G_N_ELEMENTS(blocks), 4321, &n);
	g_assert_nonnull(layout);
	g_assert_cmpuint(n, ==, LF_DUNGEON_SMALLER_THRESHOLD);
	for (i = 0; i < n; i++) {
		g_assert_cmpint(layout[i].x, ==, cells[i][0]);
		g_assert_cmpint(layout[i].z, ==, cells[i][1]);
		g_assert_cmpint(layout[i].is_starting_block, ==, i == 0);
		/* the centre an interior block, the four around it border blocks */
		g_assert_cmpint(layout[i].block_name[0] == 'B', ==, i > 0);
	}

	/* the same map id cuts the same way */
	again = lf_dungeon_smaller_layout(blocks, G_N_ELEMENTS(blocks), 4321, &n);
	g_assert_nonnull(again);
	for (i = 0; i < n; i++)
		g_assert_cmpstr(again[i].block_name, ==, layout[i].block_name);
	g_clear_pointer(&again, g_free);

	/* the main story, small dungeons and layouts without both kinds stay */
	g_assert_null(lf_dungeon_smaller_layout(blocks, G_N_ELEMENTS(blocks), 1001, &n));
	g_assert_cmpuint(n, ==, 0);
	g_assert_null(lf_dungeon_smaller_layout(blocks, 5, 4321, &n));
	g_assert_null(lf_dungeon_smaller_layout(blocks, 4, 4321, &n));
	fill_blocks(blocks, 4);
	for (i = 0; i < G_N_ELEMENTS(blocks); i++)
		blocks[i].block_name = "N0000001.RDB";
	g_assert_null(lf_dungeon_smaller_layout(blocks, G_N_ELEMENTS(blocks), 4321, &n));
	g_assert_null(lf_dungeon_smaller_layout(NULL, 0, 4321, &n));
}

/* --- classic and alternate random enemies --- */

/* the enemy catalog of the built-in tables (encounters.yaml) */
static LfEnemyCatalog *
make_catalog(void)
{
	g_autoptr(GError) error = NULL;
	LfEnemyCatalog *catalog;

	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(catalog);
	return catalog;
}

static void
test_enemy_slots(void)
{
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	gint dry[LF_ENEMY_CATALOG_CLASSIC_SLOTS];
	gint water[LF_ENEMY_CATALOG_CLASSIC_SLOTS];
	gint dry_again[LF_ENEMY_CATALOG_CLASSIC_SLOTS];
	gint water_again[LF_ENEMY_CATALOG_CLASSIC_SLOTS];
	guint i;

	catalog = make_catalog();

	/* the same dungeon draws the same slots; another dungeon others */
	lf_enemy_catalog_classic_dungeon_slots(catalog, 0, 3, 1234, dry, water);
	lf_enemy_catalog_classic_dungeon_slots(catalog, 0, 3, 1234, dry_again, water_again);
	g_assert_cmpmem(dry, sizeof(dry), dry_again, sizeof(dry_again));
	g_assert_cmpmem(water, sizeof(water), water_again, sizeof(water_again));
	lf_enemy_catalog_classic_dungeon_slots(catalog, 0, 3, 4321, dry_again, water_again);
	g_assert_true(memcmp(dry, dry_again, sizeof(dry)) != 0);
	for (i = 0; i < LF_ENEMY_CATALOG_CLASSIC_SLOTS; i++) {
		g_assert_cmpint(dry[i], >=, 0);
		g_assert_cmpint(water[i], >=, 0);
	}

	/* an unknown dungeon type has no list */
	lf_enemy_catalog_classic_dungeon_slots(catalog, 999, 3, 1234, dry, water);
	g_assert_cmpint(dry[0], ==, -1);
	g_assert_cmpint(dry[255], ==, -1);

	/* the alternate choice: a mobile id of the list, nothing without one */
	random = lf_random_new(9);
	for (i = 0; i < 100; i++)
		g_assert_cmpint(lf_enemy_catalog_pick_alternate(catalog, 0, 1 + (gint)(i % 30), i % 2 == 0,
		                                                random), >=, 0);
	g_assert_cmpint(lf_enemy_catalog_pick_alternate(catalog, 999, 3, FALSE, random), ==, -1);
}

/* --- smaller dungeons in the world: the maps file's layout, pins, saves --- */

/* the fixture's "Castle Test" as the maps file reads it now */
static LfLocation *
castle(LfWorld *world)
{
	g_autoptr(GError) error = NULL;
	LfLocation *location;
	guint region;
	guint index;

	g_assert_true(lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(world), LF_TS_DUNGEON_X,
	                                                      LF_TS_DUNGEON_Y, &region, &index, &error));
	location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(location);
	return location;
}

static guint
castle_blocks(
	LfWorld  *world,
	gboolean *out_replaced
){
	g_autoptr(LfLocation) location = castle(world);
	guint n;

	lf_location_get_dungeon_blocks(location, &n);
	if (out_replaced != NULL)
		*out_replaced = lf_location_get_dungeon_layout_replaced(location);
	return n;
}

static void
test_smaller_world(void)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GVariant) saved = NULL;
	g_autoptr(GError) error = NULL;
	LfTsWorld fixture;
	LfWorld *world;
	gboolean replaced;
	gint region;
	gint index;

	lf_ts_world_setup(&fixture);
	session = lf_ts_world_new_session(&fixture);
	world = lf_session_get_world(session);
	g_assert_nonnull(world);

	/* --- the setting: off the classic 14 blocks, on one block and its border --- */
	g_assert_cmpuint(castle_blocks(world, &replaced), ==, 14);
	g_assert_false(replaced);
	g_object_set(fixture.config, "enhancements-smaller-dungeons", TRUE, NULL);
	g_assert_cmpuint(castle_blocks(world, &replaced), ==, LF_DUNGEON_SMALLER_THRESHOLD);
	g_assert_true(replaced);

	/* --- a quest's pin keeps the layout it was bound in --- */
	location = castle(world);
	region = (gint)lf_location_get_region_index(location);
	index = (gint)lf_location_get_location_index(location);
	lf_world_pin_dungeon_layout(world, 77, region, index);
	g_object_set(fixture.config, "enhancements-smaller-dungeons", FALSE, NULL);
	g_assert_cmpuint(castle_blocks(world, NULL), ==, LF_DUNGEON_SMALLER_THRESHOLD);
	/* a run's first pin stays */
	lf_world_pin_dungeon_layout(world, 77, region, index);
	g_assert_cmpuint(castle_blocks(world, NULL), ==, LF_DUNGEON_SMALLER_THRESHOLD);
	lf_world_unpin_dungeon_layout(world, 77);
	g_assert_cmpuint(castle_blocks(world, NULL), ==, 14);

	/* --- a save in the smaller dungeon, loaded after the setting changed --- */
	g_object_set(fixture.config, "enhancements-smaller-dungeons", TRUE, NULL);
	g_clear_pointer(&location, lf_location_unref);
	location = castle(world);
	g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
	g_assert_no_error(error);
	lf_world_pin_dungeon_layout(world, 78, region, index);
	saved = lf_world_save_state(world);
	g_assert_true(g_variant_lookup(saved, "dungeon-smaller", "b", &replaced));
	g_assert_true(replaced);

	/* the pins come back with the save; the pinned dungeon keeps its layout */
	lf_world_clear_dungeon_layout_pins(world);
	g_object_set(fixture.config, "enhancements-smaller-dungeons", FALSE, NULL);
	g_assert_true(lf_world_restore_state(world, saved, &error));
	g_assert_no_error(error);
	g_assert_false(lf_world_take_dungeon_layout_changed(world));
	g_assert_true(lf_location_get_dungeon_layout_replaced(lf_world_get_location(world)));

	/* a state without pins (a Recall anchor) keeps the current ones: run
	 * 78's pin still holds the smaller layout */
	{
		g_autoptr(GVariant) anchor = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, saved);
		g_variant_dict_remove(&dict, "layout-pins");
		anchor = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_true(lf_world_restore_state(world, anchor, &error));
		g_assert_no_error(error);
		g_assert_false(lf_world_take_dungeon_layout_changed(world));
		g_assert_true(lf_location_get_dungeon_layout_replaced(lf_world_get_location(world)));
		g_assert_cmpuint(castle_blocks(world, NULL), ==, LF_DUNGEON_SMALLER_THRESHOLD);
	}

	/* without the pin the setting decides, and the load reports the change once */
	lf_world_unpin_dungeon_layout(world, 78);
	g_clear_pointer(&saved, g_variant_unref);
	saved = lf_world_save_state(world);
	g_assert_true(lf_world_restore_state(world, saved, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_take_dungeon_layout_changed(world));
	g_assert_false(lf_world_take_dungeon_layout_changed(world));
	g_assert_false(lf_location_get_dungeon_layout_replaced(lf_world_get_location(world)));

	g_clear_object(&session);
	lf_ts_world_teardown(&fixture);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dungeon-variants/main-story", test_main_story);
	g_test_add_func("/dungeon-variants/textures/classic", test_classic_tables);
	g_test_add_func("/dungeon-variants/textures/alternate", test_alternate_tables);
	g_test_add_func("/dungeon-variants/textures/modes", test_modes);
	g_test_add_func("/dungeon-variants/smaller", test_smaller);
	g_test_add_func("/dungeon-variants/smaller/world", test_smaller_world);
	g_test_add_func("/dungeon-variants/enemies", test_enemy_slots);
	return g_test_run();
}
