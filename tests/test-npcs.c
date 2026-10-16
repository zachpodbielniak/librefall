/*
 * test-npcs.c - static NPCs, townsfolk, the city navigation grid and the
 *               city watch (U6.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every case runs on synthetic data (lf-test-m6's people
 * blocks on the session fixture, an invented FACTION.TXT, NAMEGEN.DAT
 * and FLATS.CFG).  The rules ported from Daggerfall Unity are checked
 * directly (lf-npc-private.h); the manager is checked through a real
 * LfSession entering an interior, a town and a dungeon, with the
 * society unit's faction table answering (faction names and services).
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "entity/lf-npc-private.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

/* ------------------------------------------------------------------ */
/* the rules                                                           */
/* ------------------------------------------------------------------ */

static void
test_rules_flats(void)
{
	/* RDBLayout.NPCFlatArchives */
	g_assert_true(lf_npc_is_people_archive(182));
	g_assert_true(lf_npc_is_people_archive(334));
	g_assert_true(lf_npc_is_people_archive(175));
	g_assert_false(lf_npc_is_people_archive(210));
	g_assert_false(lf_npc_is_people_archive(186));

	/* TextureReader.IsChildNPCTexture */
	g_assert_true(lf_npc_is_child_texture(182, 4));
	g_assert_true(lf_npc_is_child_texture(357, 8));
	g_assert_true(lf_npc_is_child_texture(186, 54));
	g_assert_false(lf_npc_is_child_texture(182, 2));
	g_assert_false(lf_npc_is_child_texture(400, 3));

	/* StaticNPC.GetPositionHash: x ^ y << 2 ^ z >> 2 */
	g_assert_cmpint(lf_npc_position_hash(1, 2, 16), ==, 1 ^ (2 << 2) ^ (16 >> 2));
	g_assert_cmpint(lf_npc_position_hash(0, 0, 0), ==, 0);

	/* name seed: position ^ (building key + location index), key 0 outside */
	g_assert_cmpint(lf_npc_name_seed(1000, 5, 3), ==, 1000 ^ 8);
	g_assert_cmpint(lf_npc_name_seed(1000, LF_BUILDING_KEY_NONE, 3), ==, 1000 ^ 3);

	/* genders */
	g_assert_cmpint(lf_npc_gender_from_flags(32), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_gender_from_flags(0), ==, LF_MOBILE_GENDER_MALE);
	g_assert_cmpint(lf_npc_gender_from_flats_cfg("2", LF_MOBILE_GENDER_MALE), ==,
	                LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_gender_from_flats_cfg("?2", LF_MOBILE_GENDER_MALE), ==,
	                LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_gender_from_flats_cfg("1", LF_MOBILE_GENDER_FEMALE), ==,
	                LF_MOBILE_GENDER_MALE);
	g_assert_cmpint(lf_npc_gender_from_flats_cfg(NULL, LF_MOBILE_GENDER_FEMALE), ==,
	                LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_gender_from_flats_cfg("", LF_MOBILE_GENDER_MALE), ==,
	                LF_MOBILE_GENDER_MALE);
}

static void
test_rules_races(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) file = NULL;
	g_autoptr(GError) error = NULL;
	LfFactionData nordic;

	g_assert_cmpint(lf_npc_race_from_faction_race(0), ==, LF_RACE_NORD);
	g_assert_cmpint(lf_npc_race_from_faction_race(2), ==, LF_RACE_REDGUARD);
	g_assert_cmpint(lf_npc_race_from_faction_race(3), ==, LF_RACE_BRETON);
	g_assert_cmpint(lf_npc_race_from_faction_race(7), ==, LF_RACE_DARK_ELF);
	g_assert_cmpint(lf_npc_race_from_faction_race(-1), ==, LF_RACE_NONE);
	g_assert_cmpint(lf_npc_race_from_faction_race(18), ==, LF_RACE_NONE);

	/* MapsFile.RegionRaces: the Iliac Bay's regions are Breton or Redguard */
	g_assert_cmpint(lf_npc_region_race(-1), ==, LF_RACE_BRETON);
	g_assert_cmpint(lf_npc_region_race(9999), ==, LF_RACE_BRETON);
	g_assert_true(lf_npc_region_race(0) == LF_RACE_BRETON || lf_npc_region_race(0) == LF_RACE_REDGUARD);
	g_assert_cmpint(lf_npc_region_name_bank(-1), ==, LF_NAME_BANK_BRETON);
	g_assert_cmpint(lf_npc_region_name_bank(0) == LF_NAME_BANK_REDGUARD, ==,
	                lf_npc_region_race(0) == LF_RACE_REDGUARD);

	/* a faction with a race wins over the region; none falls back */
	bytes = lf_tm6_faction_txt();
	file = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	/* a faction without a race line reads as race 0, Nord (as Daggerfall Unity) */
	g_assert_cmpint(lf_npc_race_for_faction(lf_faction_file_lookup(file, LF_TM6_FACTION_LORD), -1),
	                ==, LF_RACE_NORD);
	g_assert_cmpint(lf_npc_race_for_faction(NULL, -1), ==, LF_RACE_BRETON);
	memset(&nordic, 0, sizeof(nordic));
	nordic.id = 999;
	nordic.race = 0;
	g_assert_cmpint(lf_npc_race_for_faction(&nordic, -1), ==, LF_RACE_NORD);
	/* faction 0 is nobody: the region decides */
	nordic.id = 0;
	g_assert_cmpint(lf_npc_race_for_faction(&nordic, -1), ==, LF_RACE_BRETON);
}

static void
test_rules_service(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfFactionFile) file = NULL;
	g_autoptr(GError) error = NULL;
	const LfFactionData *merchants;
	const LfFactionData *swords;
	const LfFactionData *temple;
	const LfFactionData *lord;
	LfFactionData coven;
	LfFactionData divine;
	LfFactionData spymaster;

	bytes = lf_tm6_faction_txt();
	file = lf_faction_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	merchants = lf_faction_file_lookup(file, LF_TM6_FACTION_MERCHANTS);
	swords = lf_faction_file_lookup(file, LF_TM6_FACTION_SWORDS);
	temple = lf_faction_file_lookup(file, LF_TM6_FACTION_TEMPLE);
	lord = lf_faction_file_lookup(file, LF_TM6_FACTION_LORD);

	/* nobody and an individual talk */
	g_assert_cmpint(lf_npc_default_service(NULL, FALSE, LF_BUILDING_TYPE_TAVERN, NULL), ==,
	                LF_NPC_SERVICE_TALK);
	g_assert_cmpint(lf_npc_default_service(lord, FALSE, LF_BUILDING_TYPE_PALACE, NULL), ==,
	                LF_NPC_SERVICE_TALK);

	/* merchants by their building */
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, LF_BUILDING_TYPE_GENERAL_STORE, NULL),
	                ==, LF_NPC_SERVICE_MERCHANT);
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, LF_BUILDING_TYPE_WEAPON_SMITH, NULL),
	                ==, LF_NPC_SERVICE_MERCHANT);
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, LF_BUILDING_TYPE_BANK, NULL), ==,
	                LF_NPC_SERVICE_BANK);
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, LF_BUILDING_TYPE_TAVERN, NULL), ==,
	                LF_NPC_SERVICE_TAVERN);
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, LF_BUILDING_TYPE_HOUSE1, NULL), ==,
	                LF_NPC_SERVICE_TALK);
	g_assert_cmpint(lf_npc_default_service(merchants, FALSE, -1, NULL), ==, LF_NPC_SERVICE_TALK);

	/* guild members serve, in their hall or anywhere */
	g_assert_cmpint(lf_npc_default_service(swords, TRUE, LF_BUILDING_TYPE_GUILD_HALL, swords), ==,
	                LF_NPC_SERVICE_GUILD);
	g_assert_cmpint(lf_npc_default_service(swords, TRUE, -1, NULL), ==, LF_NPC_SERVICE_GUILD);
	g_assert_cmpint(lf_npc_default_service(swords, FALSE, LF_BUILDING_TYPE_GUILD_HALL, swords), ==,
	                LF_NPC_SERVICE_TALK);

	/* a holy order member outside a divine temple only talks */
	g_assert_cmpint(lf_npc_default_service(temple, TRUE, -1, NULL), ==, LF_NPC_SERVICE_TALK);
	memset(&divine, 0, sizeof(divine));
	divine.id = 21;
	divine.ggroup = LF_GUILD_GROUP_NONE;
	g_assert_cmpint(lf_npc_default_service(temple, TRUE, LF_BUILDING_TYPE_TEMPLE, &divine), ==,
	                LF_NPC_SERVICE_GUILD);
	g_assert_cmpint(lf_npc_default_service(temple, TRUE, LF_BUILDING_TYPE_TEMPLE, temple), ==,
	                LF_NPC_SERVICE_GUILD);

	/* the spymaster talks outside a faction building */
	memset(&spymaster, 0, sizeof(spymaster));
	spymaster.id = LF_NPC_FACTION_TG_SPYMASTER;
	spymaster.ggroup = LF_GUILD_GROUP_GENERAL_POPULACE;
	g_assert_cmpint(lf_npc_default_service(&spymaster, TRUE, LF_BUILDING_TYPE_TAVERN, NULL), ==,
	                LF_NPC_SERVICE_TALK);
	g_assert_cmpint(lf_npc_default_service(&spymaster, TRUE, LF_BUILDING_TYPE_HOUSE2, lord), ==,
	                LF_NPC_SERVICE_GUILD);

	/* a witches coven */
	memset(&coven, 0, sizeof(coven));
	coven.id = 999;
	coven.type = LF_FACTION_TYPE_WITCHES_COVEN;
	coven.ggroup = LF_GUILD_GROUP_WITCHES;
	g_assert_cmpint(lf_npc_default_service(&coven, FALSE, -1, NULL), ==, LF_NPC_SERVICE_GUILD);

	/* shops and divines */
	g_assert_true(lf_npc_building_is_shop(LF_BUILDING_TYPE_ALCHEMIST));
	g_assert_true(lf_npc_building_is_shop(LF_BUILDING_TYPE_FURNITURE_STORE));
	g_assert_false(lf_npc_building_is_shop(LF_BUILDING_TYPE_TAVERN));
	g_assert_false(lf_npc_building_is_shop(LF_BUILDING_TYPE_LIBRARY));
	g_assert_true(lf_npc_faction_is_divine(35));
	g_assert_false(lf_npc_faction_is_divine(LF_TM6_FACTION_TEMPLE));
}

static void
test_rules_hidden(void)
{
	/* open buildings keep their people */
	g_assert_false(lf_npc_people_hidden(LF_BUILDING_TYPE_GENERAL_STORE, TRUE, FALSE, FALSE, 0));
	/* closed shops do not */
	g_assert_true(lf_npc_people_hidden(LF_BUILDING_TYPE_GENERAL_STORE, FALSE, FALSE, FALSE, 0));
	/* closed non-shops up to House4 */
	g_assert_true(lf_npc_people_hidden(LF_BUILDING_TYPE_TEMPLE, FALSE, FALSE, FALSE, 0));
	g_assert_true(lf_npc_people_hidden(LF_BUILDING_TYPE_HOUSE4, FALSE, FALSE, FALSE, 0));
	/* ... except a hall open at any hour and a member's thieves house */
	g_assert_false(lf_npc_people_hidden(LF_BUILDING_TYPE_GUILD_HALL, FALSE, TRUE, FALSE, 202));
	g_assert_true(lf_npc_people_hidden(LF_BUILDING_TYPE_GUILD_HALL, FALSE, FALSE, FALSE, 202));
	g_assert_false(lf_npc_people_hidden(LF_BUILDING_TYPE_HOUSE2, FALSE, FALSE, TRUE, 207));
	g_assert_true(lf_npc_people_hidden(LF_BUILDING_TYPE_HOUSE2, FALSE, FALSE, TRUE, 0));
	/* beyond House4 nothing closes */
	g_assert_false(lf_npc_people_hidden(LF_BUILDING_TYPE_HOUSE5, FALSE, FALSE, FALSE, 0));
	g_assert_false(lf_npc_people_hidden(LF_BUILDING_TYPE_SHIP, FALSE, FALSE, FALSE, 0));
}

static void
test_rules_mobile(void)
{
	const gfloat person[3] = { 0.0f, 0.0f, 0.0f };
	gfloat viewer[3];
	gboolean flip;
	gint record;
	gint o;

	/* MobilePersonBillboard and MobilePersonNPC tables */
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_BRETON, LF_MOBILE_GENDER_MALE, 2, FALSE), ==, 391);
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_REDGUARD, LF_MOBILE_GENDER_FEMALE, 0, FALSE), ==, 395);
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 3, FALSE), ==, 452);
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_DARK_ELF, LF_MOBILE_GENDER_MALE, 0, FALSE), ==, 385);
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_NORD, LF_MOBILE_GENDER_MALE, 1, TRUE), ==,
	                LF_NPC_GUARD_ARCHIVE);
	g_assert_cmpint(lf_npc_mobile_archive(LF_RACE_BRETON, LF_MOBILE_GENDER_MALE, 99, FALSE), ==, 394);
	g_assert_cmpint(lf_npc_mobile_face(LF_RACE_REDGUARD, LF_MOBILE_GENDER_MALE, 1, 5), ==, 317);
	g_assert_cmpint(lf_npc_mobile_face(LF_RACE_NORD, LF_MOBILE_GENDER_FEMALE, 1, 0), ==, 0);
	g_assert_cmpint(lf_npc_mobile_face(LF_RACE_BRETON, LF_MOBILE_GENDER_FEMALE, 2, 23), ==, 47);
	g_assert_cmpint(lf_npc_mobile_display_race(LF_RACE_KHAJIIT), ==, LF_RACE_BRETON);
	g_assert_cmpint(lf_npc_mobile_display_race(LF_RACE_NORD), ==, LF_RACE_NORD);
	g_assert_cmpint(lf_npc_mobile_population_race(0), ==, LF_RACE_NORD);
	g_assert_cmpint(lf_npc_mobile_population_race(2), ==, LF_RACE_REDGUARD);
	g_assert_cmpint(lf_npc_mobile_population_race(3), ==, LF_RACE_BRETON);
	g_assert_cmpint(lf_npc_mobile_population_race(5), ==, LF_RACE_BRETON);

	/* the walk records: five, three of them mirrored */
	lf_npc_mobile_view(0, &record, &flip);
	g_assert_cmpint(record, ==, 0);
	g_assert_false(flip);
	lf_npc_mobile_view(4, &record, &flip);
	g_assert_cmpint(record, ==, 4);
	g_assert_false(flip);
	lf_npc_mobile_view(6, &record, &flip);
	g_assert_cmpint(record, ==, 2);
	g_assert_true(flip);
	lf_npc_mobile_view(-1, &record, &flip);
	g_assert_cmpint(record, ==, 1);
	g_assert_true(flip);

	/* the person faces +Z (yaw 0): seen from the front, the back, the sides */
	viewer[0] = 0.0f;
	viewer[1] = 1.7f;
	viewer[2] = 5.0f;
	g_assert_cmpint(lf_npc_view_orientation(person, 0.0f, viewer), ==, 0);
	viewer[2] = -5.0f;
	g_assert_cmpint(lf_npc_view_orientation(person, 0.0f, viewer), ==, 4);
	viewer[0] = 5.0f;
	viewer[2] = 0.0f;
	o = lf_npc_view_orientation(person, 0.0f, viewer);
	g_assert_true(o == 2 || o == 6);
	viewer[0] = -5.0f;
	g_assert_cmpint(lf_npc_view_orientation(person, 0.0f, viewer), ==, (o + 4) % 8);
	/* turning the person with the viewer keeps the view */
	viewer[0] = 0.0f;
	viewer[2] = 5.0f;
	g_assert_cmpint(lf_npc_view_orientation(person, 180.0f, viewer), ==, 4);
}

/* ------------------------------------------------------------------ */
/* the navigation grid                                                 */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld     world;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	LfLocation   *docks;
} NavFixture;

static void
nav_setup(NavFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	guint r;
	guint l;

	lf_ts_world_setup(&f->world);
	lf_tm6_add_people_data(f->world.arena2);
	maps_path = g_build_filename(f->world.arena2, "MAPS.BSA", NULL);
	blocks_path = g_build_filename(f->world.arena2, "BLOCKS.BSA", NULL);
	f->maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(f->maps, NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	f->docks = lf_maps_file_get_location(f->maps, r, l, &error);
	g_assert_no_error(error);
}

static void
nav_teardown(NavFixture *f)
{
	g_clear_pointer(&f->docks, lf_location_unref);
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	lf_ts_world_teardown(&f->world);
}

static gboolean
ground_seven(
	gfloat    x,
	gfloat    z,
	gfloat   *height,
	gpointer  user_data
){
	(void)x;
	(void)z;
	(void)user_data;
	*height = 7.0f;
	return TRUE;
}

static void
test_navigation(void)
{
	NavFixture f;
	g_autoptr(LfCityNavigation) nav = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat origin[3] = { 10.0f, 2.0f, -5.0f };
	const gfloat shift[3] = { 100.0f, 0.0f, -50.0f };
	gfloat p[3];
	gfloat back[3];
	guint width;
	guint height;
	gint x;
	gint y;
	guint i;

	nav_setup(&f);
	nav = lf_city_navigation_new(f.docks, f.blocks, origin, &error);
	g_assert_no_error(error);
	g_assert_nonnull(nav);

	/* --- 3 x 1 blocks of 64 x 64 cells --- */
	lf_city_navigation_get_size(nav, &width, &height);
	g_assert_cmpuint(width, ==, 3 * LF_CITY_NAVIGATION_TILES_PER_BLOCK);
	g_assert_cmpuint(height, ==, LF_CITY_NAVIGATION_TILES_PER_BLOCK);
	g_assert_cmpuint(lf_city_navigation_get_block_count(nav), ==, 3);

	/* --- weights: water up north, the building square, roads elsewhere --- */
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 5, 2), ==, 0);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 5, 10), ==, 15);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 20, 20), ==, 0);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 128 + LF_TM6_PEOPLE_BLOCKED_MAX, 20), ==, 0);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 128 + LF_TM6_PEOPLE_BLOCKED_MAX + 1, 20), ==, 15);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, -1, 10), ==, 0);
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 0, (gint)height), ==, 0);

	/* --- cells and engine positions: row 0 is the northern edge --- */
	lf_city_navigation_cell_to_world(nav, 0, (gint)height - 1, p);
	g_assert_cmpfloat_with_epsilon(p[0], origin[0] + LF_CITY_NAVIGATION_TILE_SIDE / 2.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(p[2], origin[2] - LF_CITY_NAVIGATION_TILE_SIDE / 2.0f, 1e-4);
	g_assert_cmpfloat(p[1], ==, origin[1]);
	lf_city_navigation_cell_to_world(nav, 0, 0, p);
	g_assert_true(p[2] < origin[2] - (gfloat)(height - 1) * LF_CITY_NAVIGATION_TILE_SIDE);
	for (i = 0; i < 4; i++) {
		gint cx;
		gint cy;

		cx = (gint)(i * 47u) % (gint)width;
		cy = (gint)(i * 13u) % (gint)height;
		lf_city_navigation_cell_to_world(nav, cx, cy, p);
		g_assert_true(lf_city_navigation_world_to_cell(nav, p, &x, &y));
		g_assert_cmpint(x, ==, cx);
		g_assert_cmpint(y, ==, cy);
	}
	p[0] = origin[0] - 1.0f;
	p[2] = origin[2] - 1.0f;
	g_assert_false(lf_city_navigation_world_to_cell(nav, p, &x, &y));
	p[0] = origin[0] + 1.0f;
	p[2] = origin[2] + 0.5f;
	g_assert_false(lf_city_navigation_world_to_cell(nav, p, &x, &y));

	/* the ground function lifts cells */
	lf_city_navigation_set_ground_func(nav, ground_seven, NULL);
	lf_city_navigation_cell_to_world(nav, 4, 40, p);
	g_assert_cmpfloat(p[1], ==, 7.0f);
	lf_city_navigation_set_ground_func(nav, NULL, NULL);

	/* --- occupied cells --- */
	g_assert_false(lf_city_navigation_is_occupied(nav, 5, 10));
	lf_city_navigation_set_occupied(nav, 5, 10, TRUE);
	g_assert_true(lf_city_navigation_is_occupied(nav, 5, 10));
	g_assert_cmpuint(lf_city_navigation_get_weight(nav, 5, 10), ==, 15);
	lf_city_navigation_set_occupied(nav, 5, 10, FALSE);
	g_assert_false(lf_city_navigation_is_occupied(nav, 5, 10));
	lf_city_navigation_set_occupied(nav, -3, 900, TRUE);
	g_assert_false(lf_city_navigation_is_occupied(nav, -3, 900));

	/* --- spawn cells are walkable, free and within the ring --- */
	random = lf_random_new(42);
	lf_city_navigation_cell_to_world(nav, 96, 40, p);
	for (i = 0; i < 50; i++) {
		gfloat at[3];
		gfloat d;

		g_assert_true(lf_city_navigation_find_spawn_cell(nav, random, p, 5.0f, 30.0f, &x, &y));
		g_assert_cmpuint(lf_city_navigation_get_weight(nav, x, y), >, 0);
		g_assert_false(lf_city_navigation_is_occupied(nav, x, y));
		lf_city_navigation_cell_to_world(nav, x, y, at);
		d = sqrtf((at[0] - p[0]) * (at[0] - p[0]) + (at[2] - p[2]) * (at[2] - p[2]));
		g_assert_cmpfloat(d, <, 30.0f + 2.0f * LF_CITY_NAVIGATION_TILE_SIDE);
		g_assert_cmpfloat(d, >, 5.0f - 2.0f * LF_CITY_NAVIGATION_TILE_SIDE);
	}
	/* far off the town nothing is found */
	back[0] = p[0] + 10000.0f;
	back[1] = p[1];
	back[2] = p[2];
	g_assert_false(lf_city_navigation_find_spawn_cell(nav, random, back, 0.0f, 10.0f, &x, &y));

	/* --- the floating origin moves the grid --- */
	lf_city_navigation_cell_to_world(nav, 7, 9, p);
	lf_city_navigation_translate(nav, shift);
	lf_city_navigation_cell_to_world(nav, 7, 9, back);
	g_assert_cmpfloat_with_epsilon(back[0], p[0] + shift[0], 1e-4);
	g_assert_cmpfloat_with_epsilon(back[2], p[2] + shift[2], 1e-4);
	lf_city_navigation_get_origin(nav, p);
	g_assert_cmpfloat_with_epsilon(p[0], origin[0] + shift[0], 1e-4);

	nav_teardown(&f);
}

static void
test_navigation_errors(void)
{
	NavFixture f;
	g_autoptr(LfBlocksFile) empty = NULL;
	g_autoptr(GBytes) bsa = NULL;
	g_autoptr(GBytes) rdb = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	const gchar *names[1] = { "OTHER.RDB" };
	GBytes *records[1];
	LfCityNavigation *nav;

	nav_setup(&f);

	/* a town whose blocks are not in BLOCKS.BSA */
	rdb = lf_tm6_people_rdb();
	records[0] = rdb;
	bsa = lf_tw_bsa_names(1, names, records);
	empty = lf_blocks_file_new_from_bytes(bsa, &error);
	g_assert_no_error(error);
	nav = lf_city_navigation_new(f.docks, empty, origin, &error);
	g_assert_null(nav);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	nav_teardown(&f);
}

/*
 * A walled town keeps its people inside: a 64 x 64 grid of road (weight
 * 15) with a closed wall ring at cells 8 and 55 (the gate drawn on the
 * automap, as Daggerfall's) loses the land outside the ring; with a gap
 * in the ring (an open town) every cell stays, and so does a town whose
 * middle has no walkable cell.
 */
#define WALL_SIDE (64u)

static void
make_ring(
	guint8   *grid,
	gboolean  gap
){
	guint x;
	guint y;

	for (y = 0; y < WALL_SIDE; y++) {
		for (x = 0; x < WALL_SIDE; x++) {
			gboolean wall;

			wall = (x == 8 || x == 55 || y == 8 || y == 55) && x >= 8 && x <= 55 && y >= 8 &&
			       y <= 55;
			/* a three-cell gap in the eastern wall */
			if (gap && x == 55 && y >= 30 && y <= 32)
				wall = FALSE;
			grid[y * WALL_SIDE + x] = wall ? 0 : (guint8)(15u << 4);
		}
	}
}

static void
test_navigation_walls(void)
{
	guint8 grid[WALL_SIDE * WALL_SIDE];
	guint outside;
	guint i;

	/* --- walled: the ring's outside is blocked, its inside kept --- */
	make_ring(grid, FALSE);
	outside = WALL_SIDE * WALL_SIDE - 48u * 48u;
	g_assert_cmpuint(lf_city_navigation_keep_inside_walls(grid, WALL_SIDE, WALL_SIDE), ==, outside);
	g_assert_cmpuint(grid[0], ==, 0);
	g_assert_cmpuint(grid[30 * WALL_SIDE + 60], ==, 0);
	g_assert_cmpuint(grid[30 * WALL_SIDE + 30], ==, 15u << 4);
	g_assert_cmpuint(grid[9 * WALL_SIDE + 9], ==, 15u << 4);
	/* again: nothing outside is left to block */
	g_assert_cmpuint(lf_city_navigation_keep_inside_walls(grid, WALL_SIDE, WALL_SIDE), ==, 0);

	/* --- a gate gap: the streets run out, an open town keeps all --- */
	make_ring(grid, TRUE);
	g_assert_cmpuint(lf_city_navigation_keep_inside_walls(grid, WALL_SIDE, WALL_SIDE), ==, 0);
	g_assert_cmpuint(grid[0], ==, 15u << 4);

	/* --- nothing walkable in the middle: no judgement, no change --- */
	for (i = 0; i < WALL_SIDE * WALL_SIDE; i++) {
		guint x;
		guint y;

		x = i % WALL_SIDE;
		y = i / WALL_SIDE;
		grid[i] = x >= 16 && x < 48 && y >= 16 && y < 48 ? 0 : (guint8)(15u << 4);
	}
	g_assert_cmpuint(lf_city_navigation_keep_inside_walls(grid, WALL_SIDE, WALL_SIDE), ==, 0);
	/* too small to tell */
	g_assert_cmpuint(lf_city_navigation_keep_inside_walls(grid, 3, 3), ==, 0);
}

/* ------------------------------------------------------------------ */
/* the walker                                                          */
/* ------------------------------------------------------------------ */

static void
test_walker(void)
{
	NavFixture f;
	g_autoptr(LfCityNavigation) nav = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(LfMobileNpc) walker = NULL;
	g_autoptr(GError) error = NULL;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat start[3];
	gfloat p[3];
	gfloat far_away;
	guint moves;
	guint arrivals;
	guint i;
	gint x;
	gint y;
	gint tx;
	gint ty;

	nav_setup(&f);
	nav = lf_city_navigation_new(f.docks, f.blocks, origin, &error);
	g_assert_no_error(error);
	random = lf_random_new(7);

	npc = lf_npc_new(LF_NPC_KIND_MOBILE, 1);
	lf_city_navigation_cell_to_world(nav, 100, 40, start);
	lf_npc_set_position(npc, start);
	walker = lf_mobile_npc_new(npc, 100, 40);
	g_assert_true(lf_mobile_npc_get_npc(walker) == npc);
	g_assert_false(lf_mobile_npc_is_walking(walker));
	g_assert_cmpint(lf_mobile_npc_get_state(walker), ==, LF_MOBILE_NPC_STATE_SEEKING);

	/* --- 30 seconds of walking: only walkable tiles, the target held --- */
	arrivals = 0;
	moves = 0;
	for (i = 0; i < 1800; i++) {
		guint before;

		before = lf_mobile_npc_get_move_count(walker);
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
		if (lf_mobile_npc_is_walking(walker)) {
			moves++;
			lf_mobile_npc_get_target_cell(walker, &tx, &ty);
			g_assert_cmpuint(lf_city_navigation_get_weight(nav, tx, ty), >, 0);
			g_assert_true(lf_city_navigation_is_occupied(nav, tx, ty));
		}
		if (lf_mobile_npc_get_move_count(walker) != before) {
			arrivals++;
			lf_mobile_npc_get_cell(walker, &x, &y);
			lf_npc_get_position(npc, p);
			g_assert_true(lf_city_navigation_world_to_cell(nav, p, &tx, &ty));
			g_assert_cmpint(tx, ==, x);
			g_assert_cmpint(ty, ==, y);
			g_assert_cmpuint(lf_city_navigation_get_weight(nav, x, y), >, 0);
		}
	}
	g_assert_cmpuint(moves, >, 0);
	/* 1.3 m/s over 1.6 m tiles: about 24 tiles in 30 s */
	g_assert_cmpuint(arrivals, >, 10);
	g_assert_cmpuint(arrivals, <, 40);
	g_assert_cmpuint(lf_mobile_npc_get_move_count(walker), ==, arrivals);
	g_assert_cmpfloat(lf_mobile_npc_get_anim_time(walker), >, 29.0f);
	{
		gfloat yaw;

		yaw = lf_mobile_npc_get_yaw(walker);
		g_assert_true(yaw == 0.0f || yaw == 90.0f || yaw == 180.0f || yaw == 270.0f);
	}

	/* --- a still player close by stops it; moving on, it walks again --- */
	lf_npc_get_position(npc, p);
	lf_mobile_npc_set_surroundings(walker, p, TRUE, NULL);
	lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	g_assert_cmpint(lf_mobile_npc_get_state(walker), ==, LF_MOBILE_NPC_STATE_IDLE);
	g_assert_false(lf_mobile_npc_is_walking(walker));
	lf_npc_get_position(npc, start);
	for (i = 0; i < 60; i++)
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	lf_npc_get_position(npc, p);
	g_assert_cmpmem(p, sizeof(p), start, sizeof(start));
	lf_mobile_npc_set_surroundings(walker, p, FALSE, NULL);
	for (i = 0; i < 120; i++)
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	g_assert_cmpint(lf_mobile_npc_get_state(walker), !=, LF_MOBILE_NPC_STATE_IDLE);

	/* --- a crime: it runs away from the spot --- */
	lf_mobile_npc_set_surroundings(walker, NULL, FALSE, NULL);
	lf_npc_get_position(npc, start);
	lf_mobile_npc_flee(walker, start, 6.0f);
	g_assert_true(lf_mobile_npc_is_fleeing(walker));
	for (i = 0; i < 300; i++)
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	lf_npc_get_position(npc, p);
	far_away = sqrtf((p[0] - start[0]) * (p[0] - start[0]) + (p[2] - start[2]) * (p[2] - start[2]));
	g_assert_cmpfloat(far_away, >, 4.0f);
	for (i = 0; i < 120; i++)
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	g_assert_false(lf_mobile_npc_is_fleeing(walker));

	/* --- the floating origin moves its target too, release frees tiles --- */
	{
		const gfloat shift[3] = { 5.0f, 0.0f, 5.0f };

		lf_mobile_npc_translate(walker, shift);
		lf_mobile_npc_get_cell(walker, &x, &y);
		lf_mobile_npc_release(walker, nav);
		g_assert_false(lf_city_navigation_is_occupied(nav, x, y));
	}

	/* the dead do not walk */
	lf_npc_get_position(npc, start);
	lf_npc_kill(npc);
	for (i = 0; i < 60; i++)
		lf_mobile_npc_update(walker, nav, random, 1.0f / 60.0f);
	lf_npc_get_position(npc, p);
	g_assert_cmpmem(p, sizeof(p), start, sizeof(start));

	nav_teardown(&f);
}

/* ------------------------------------------------------------------ */
/* the manager in a session                                            */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfLocation *docks;
	LfLocation *castle;
	guint       added;
	guint       removed;
	guint       clicked;
	guint       activated;
	gboolean    consume;
} SessionFixture;

static void
on_added(
	LfNpcManager *npcs,
	LfNpc        *npc,
	gpointer      user_data
){
	(void)npcs;
	(void)npc;
	((SessionFixture *)user_data)->added++;
}

static void
on_removed(
	LfNpcManager *npcs,
	LfNpc        *npc,
	gpointer      user_data
){
	(void)npcs;
	(void)npc;
	((SessionFixture *)user_data)->removed++;
}

static void
on_activated(
	LfNpcManager *npcs,
	LfNpc        *npc,
	LfNpcService  service,
	gpointer      user_data
){
	(void)npcs;
	(void)npc;
	(void)service;
	((SessionFixture *)user_data)->activated++;
}

static gboolean
on_clicked(
	LfHookEvent *event,
	gpointer     user_data
){
	SessionFixture *f;

	f = (SessionFixture *)user_data;
	f->clicked++;
	g_assert_true(lf_hook_event_has_field(event, "load-id"));
	g_assert_true(LF_IS_NPC(lf_hook_event_get_subject(event)));
	return f->consume;
}

static void
session_setup(SessionFixture *f)
{
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	guint r;
	guint l;

	memset(f, 0, sizeof(*f));
	lf_ts_world_setup(&f->world);
	lf_tm6_add_people_data(f->world.arena2);
	f->session = lf_ts_world_new_session(&f->world);
	maps = lf_world_get_maps(lf_session_get_world(f->session));
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_TOWN_NAME, &r, &l, &error));
	f->docks = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, NULL, LF_TS_DUNGEON_NAME, &r, &l, &error));
	f->castle = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	g_signal_connect(lf_session_get_npcs(f->session), "npc-added", G_CALLBACK(on_added), f);
	g_signal_connect(lf_session_get_npcs(f->session), "npc-removed", G_CALLBACK(on_removed), f);
	g_signal_connect(lf_session_get_npcs(f->session), "npc-activated", G_CALLBACK(on_activated), f);
	lf_hook_bus_connect(f->world.hooks, LF_HOOK_NPC_CLICKED, on_clicked, f, NULL, 0);
}

static void
session_teardown(SessionFixture *f)
{
	g_clear_pointer(&f->docks, lf_location_unref);
	g_clear_pointer(&f->castle, lf_location_unref);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* the person of @faction in the active space (the first), NULL for none */
static LfNpc *
find_faction(
	LfNpcManager *npcs,
	gint          faction
){
	guint i;

	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (lf_npc_get_faction_id(npc) == faction)
			return npc;
	}
	return NULL;
}

/* the society unit's faction table knows the fixture's lord */
static gboolean
factions_known(LfSession *session)
{
	return lf_faction_table_get_faction(lf_session_get_factions(session), LF_TM6_FACTION_LORD) != NULL;
}

/* the hour of the session's clock (and the day kept) */
static void
set_hour(
	LfSession *session,
	gint       hour
){
	LfWorldTime *clock;

	clock = lf_session_get_world_time(session);
	lf_world_time_set(clock, (gint)lf_world_time_get_year(clock), (gint)lf_world_time_get_month(clock),
	                  (gint)lf_world_time_get_day(clock), hour, 0, 0.0);
}

static void
enter_store(SessionFixture *f)
{
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_world_teleport_map_pixel(lf_session_get_world(f->session), LF_TS_TOWN_X,
	                                          LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_building(lf_session_get_world(f->session), f->docks, 0, 0,
	                                      LF_TM6_PEOPLE_STORE, -1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_INTERIOR);
}

static void
test_session_interior(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfNpcManager *npcs;
	LfNpc *merchant;
	LfNpc *woman;
	LfNpc *picked;
	LfScene *scene;
	LfActivationResult result;
	gfloat p[3];
	gfloat flat[3];
	gfloat eye[3];
	gfloat distance;
	gint archive;
	gint record;
	guint index;
	guint a;
	guint r;
	guint64 merchant_id;
	gint key;

	session_setup(&f);
	npcs = lf_session_get_npcs(f.session);
	set_hour(f.session, 12);
	enter_store(&f);

	/* --- the two people of the store --- */
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 2);
	g_assert_null(lf_npc_manager_get_navigation(npcs));
	key = lf_building_directory_make_key(0, 0, LF_TM6_PEOPLE_STORE);
	merchant = lf_npc_manager_find_in_building(npcs, key, LF_TM6_FACTION_MERCHANTS);
	g_assert_nonnull(merchant);
	woman = find_faction(npcs, 0);
	g_assert_nonnull(woman);
	g_assert_true(lf_npc_manager_find_in_building(npcs, key, 0) != NULL);

	g_assert_cmpint(lf_npc_get_kind(merchant), ==, LF_NPC_KIND_STATIC);
	g_assert_cmpint(lf_npc_get_building_key(merchant), ==, key);
	g_assert_cmpint(lf_npc_get_gender(merchant), ==, LF_MOBILE_GENDER_MALE);
	g_assert_cmpint(lf_npc_get_gender(woman), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_true(lf_npc_get_flat(merchant, &archive, &record));
	g_assert_cmpint(archive, ==, 182);
	g_assert_cmpint(record, ==, 2);
	/* FLATS.CFG portraits: 182.2 has face 9, 182.3 none */
	g_assert_cmpint(lf_npc_get_face(merchant), ==, 9);
	g_assert_cmpint(lf_npc_get_face(woman), ==, -1);
	/* NAMEGEN names, the same for the same seed */
	g_assert_nonnull(lf_npc_get_name(merchant));
	g_assert_nonnull(lf_npc_get_name(woman));
	g_assert_cmpstr(lf_npc_get_name(merchant), !=, lf_npc_get_name(woman));
	merchant_id = lf_npc_get_load_id(merchant);
	g_assert_cmpuint(merchant_id, !=, lf_npc_get_load_id(woman));
	/* a merchant trades in a store (the faction table knows the merchants) */
	g_assert_true(factions_known(f.session));
	g_assert_cmpint(lf_npc_get_service(merchant), ==, LF_NPC_SERVICE_MERCHANT);
	g_assert_cmpint(lf_npc_get_service(woman), ==, LF_NPC_SERVICE_TALK);

	/* --- each stands on its own scene billboard --- */
	scene = lf_world_get_scene(lf_session_get_world(f.session));
	g_assert_true(lf_npc_manager_get_flat_index(npcs, merchant, &index));
	g_assert_true(lf_scene_get_flat(scene, index, &a, &r, flat));
	g_assert_cmpuint(a, ==, 182);
	g_assert_cmpuint(r, ==, 2);
	lf_npc_get_position(merchant, p);
	g_assert_cmpmem(p, sizeof(p), flat, sizeof(flat));
	g_assert_cmpfloat_with_epsilon(p[0], 400.0f * LF_WORLD_SCALE, 1e-4);
	g_assert_cmpfloat_with_epsilon(p[2], -300.0f * LF_WORLD_SCALE, 1e-4);

	/* --- picking: the billboard in front, within reach --- */
	eye[0] = p[0];
	eye[1] = p[1] + 0.4f;
	eye[2] = p[2] - 1.5f;
	{
		const gfloat ahead[3] = { 0.0f, 0.0f, 1.0f };
		const gfloat aside[3] = { 1.0f, 0.0f, 0.0f };

		picked = lf_npc_manager_pick(npcs, eye, ahead, LF_NPC_REACH, &distance);
		g_assert_true(picked == merchant);
		g_assert_cmpfloat(distance, >, 1.0f);
		g_assert_cmpfloat(distance, <, 1.5f);
		g_assert_null(lf_npc_manager_pick(npcs, eye, ahead, 1.0f, NULL));
		g_assert_null(lf_npc_manager_pick(npcs, eye, aside, LF_NPC_REACH, NULL));
	}

	/* --- the activation: eye level, looking down at the billboard --- */
	{
		LfActivation *activation;
		gfloat feet[3];
		gfloat pitch;

		feet[0] = p[0];
		feet[1] = p[1];
		feet[2] = p[2] - 1.5f;
		lf_session_teleport_player(f.session, feet);
		lf_player_motor_get_eye_position(lf_session_get_player_motor(f.session), eye);
		pitch = -atan2f(eye[1] - (p[1] + 0.3f), 1.5f) * 180.0f / (gfloat)G_PI;
		lf_session_set_player_look(f.session, 0.0f, pitch);
		activation = lf_session_get_activation(f.session);
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_TALK);
		g_assert_true(lf_session_activate(f.session, &result, &error));
		g_assert_no_error(error);
		g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_NPC);
		g_assert_cmpuint(result.object_load_id, ==, merchant_id);
		g_assert_cmpuint(f.clicked, ==, 1);
		g_assert_cmpuint(f.activated, ==, 1);
		/* info names the person, a consumed click does nothing else */
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_INFO);
		g_assert_true(lf_session_activate(f.session, &result, &error));
		g_assert_cmpuint(f.clicked, ==, 2);
		g_assert_cmpuint(f.activated, ==, 1);
		f.consume = TRUE;
		lf_activation_set_mode(activation, LF_ACTIVATION_MODE_TALK);
		g_assert_true(lf_session_activate(f.session, &result, &error));
		g_assert_cmpuint(f.clicked, ==, 3);
		g_assert_cmpuint(f.activated, ==, 1);
		f.consume = FALSE;
		/* steal: townsfolk are pickpocketed (the crime system); a static
		 * person, as in DFU's StaticNPCClick, offers its service */
		g_assert_true(lf_npc_manager_click(npcs, f.session, merchant, LF_ACTIVATION_MODE_STEAL, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(f.activated, ==, 2);
	}

	/* --- a killed person leaves, its billboard hidden, remembered --- */
	f.removed = 0;
	lf_npc_kill(merchant);
	lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 1);
	g_assert_cmpuint(f.removed, ==, 1);
	g_assert_false(lf_scene_get_flat_visible(scene, index));
	g_assert_null(lf_npc_manager_find(npcs, merchant_id));
	state = lf_npc_manager_save_state(npcs);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	{
		g_autoptr(GVariant) dead = NULL;
		const guint64 *ids;
		gsize n;

		dead = g_variant_lookup_value(state, "dead", G_VARIANT_TYPE("at"));
		g_assert_nonnull(dead);
		ids = (const guint64 *)g_variant_get_fixed_array(dead, &n, sizeof(guint64));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(ids[0], ==, merchant_id);
	}

	/* coming back: still dead */
	g_assert_true(lf_world_exit_interior(lf_session_get_world(f.session), &error));
	g_assert_no_error(error);
	enter_store(&f);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 1);
	g_assert_null(lf_npc_manager_find(npcs, merchant_id));

	/* a save without the dead brings the person back on the next visit */
	{
		g_autoptr(GVariant) fresh = NULL;
		GVariantBuilder builder;

		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
		fresh = g_variant_ref_sink(g_variant_builder_end(&builder));
		g_assert_true(lf_npc_manager_restore_state(npcs, fresh, &error));
		g_assert_no_error(error);
		lf_npc_manager_place(npcs, f.session);
		g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 2);
		g_assert_nonnull(lf_npc_manager_find(npcs, merchant_id));
	}

	/* and the saved state kills it again at once */
	g_assert_true(lf_npc_manager_restore_state(npcs, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 1);

	session_teardown(&f);
}

static void
test_session_state_errors(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) before = NULL;
	g_autoptr(GVariant) after = NULL;
	LfNpcManager *npcs;
	GVariantBuilder builder;
	GVariantBuilder persons;
	GVariant *bad;

	session_setup(&f);
	npcs = lf_session_get_npcs(f.session);
	before = lf_npc_manager_save_state(npcs);

	/* not a dictionary */
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_npc_manager_restore_state(npcs, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* no version, a newer version */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_npc_manager_restore_state(npcs, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_NPC_MANAGER_STATE_VERSION + 1));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_npc_manager_restore_state(npcs, bad, &error));
	g_clear_error(&error);
	g_variant_unref(bad);

	/* the dead of the wrong type */
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
	g_variant_builder_add(&builder, "{sv}", "dead", g_variant_new_string("everyone"));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_npc_manager_restore_state(npcs, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* a quest person without its quest */
	g_variant_builder_init(&persons, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_open(&persons, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&persons, "{sv}", "load-id", g_variant_new_uint64(5));
	g_variant_builder_add(&persons, "{sv}", "space", g_variant_new_string("exterior"));
	g_variant_builder_close(&persons);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(1));
	g_variant_builder_add(&builder, "{sv}", "quest-persons", g_variant_builder_end(&persons));
	bad = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_npc_manager_restore_state(npcs, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_variant_unref(bad);

	/* nothing changed */
	after = lf_npc_manager_save_state(npcs);
	g_assert_true(g_variant_equal(before, after));

	session_teardown(&f);
}

static void
test_session_quest_persons(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfNpc) person = NULL;
	g_autoptr(LfNpc) stranger = NULL;
	LfNpcManager *npcs;
	LfNpc *back;
	const gfloat where[3] = { 1.0f, 0.0f, -2.0f };
	gfloat p[3];
	guint64 uid;
	guint resource;

	session_setup(&f);
	npcs = lf_session_get_npcs(f.session);
	set_hour(f.session, 12);
	enter_store(&f);

	/* a quest's person stands in the store */
	person = lf_npc_new(LF_NPC_KIND_STATIC, G_GUINT64_CONSTANT(0x51000001));
	lf_npc_set_name(person, "Invented Questor");
	lf_npc_set_faction_id(person, LF_TM6_FACTION_LORD);
	lf_npc_set_appearance(person, LF_RACE_REDGUARD, LF_MOBILE_GENDER_FEMALE, 182, 1, 7);
	lf_npc_set_position(person, where);
	lf_npc_set_building_key(person, lf_building_directory_make_key(0, 0, LF_TM6_PEOPLE_STORE));
	lf_npc_set_quest_person(person, 77, 3);
	lf_npc_manager_add(npcs, person);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 3);

	/* a script's person without a quest is not kept */
	stranger = lf_npc_new(LF_NPC_KIND_STATIC, 99);
	lf_npc_manager_add(npcs, stranger);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 4);

	/* the quest person comes back on the next visit, the stranger not */
	g_assert_true(lf_world_exit_interior(lf_session_get_world(f.session), &error));
	g_assert_no_error(error);
	g_assert_null(lf_npc_manager_find(npcs, lf_npc_get_load_id(person)));
	enter_store(&f);
	g_assert_true(lf_npc_manager_find(npcs, lf_npc_get_load_id(person)) == person);
	g_assert_null(lf_npc_manager_find(npcs, 99));
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 3);

	/* saved and restored as a fresh record */
	state = lf_npc_manager_save_state(npcs);
	g_assert_true(lf_npc_manager_remove(npcs, person));
	g_assert_null(lf_npc_manager_find(npcs, lf_npc_get_load_id(person)));
	g_assert_true(lf_npc_manager_restore_state(npcs, state, &error));
	g_assert_no_error(error);
	back = lf_npc_manager_find(npcs, lf_npc_get_load_id(person));
	g_assert_nonnull(back);
	g_assert_true(back != person);
	g_assert_cmpstr(lf_npc_get_name(back), ==, "Invented Questor");
	g_assert_cmpint(lf_npc_get_faction_id(back), ==, LF_TM6_FACTION_LORD);
	g_assert_cmpint(lf_npc_get_race(back), ==, LF_RACE_REDGUARD);
	g_assert_cmpint(lf_npc_get_gender(back), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_get_face(back), ==, 7);
	g_assert_cmpint(lf_npc_get_building_key(back), ==, lf_npc_get_building_key(person));
	lf_npc_get_position(back, p);
	g_assert_cmpmem(p, sizeof(p), where, sizeof(where));
	g_assert_true(lf_npc_get_quest_person(back, &uid, &resource));
	g_assert_cmpuint(uid, ==, 77);
	g_assert_cmpuint(resource, ==, 3);

	/* the quest re-placing its person replaces the restored copy */
	f.removed = 0;
	lf_npc_manager_add(npcs, person);
	g_assert_true(lf_npc_manager_find(npcs, lf_npc_get_load_id(person)) == person);
	g_assert_cmpuint(f.removed, ==, 1);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 3);

	/* outside, the quest person is elsewhere */
	g_assert_true(lf_world_exit_interior(lf_session_get_world(f.session), &error));
	g_assert_null(lf_npc_manager_find(npcs, lf_npc_get_load_id(person)));

	session_teardown(&f);
}

/*
 * The city watch answers a crime (DFU PlayerEntity.SpawnCityGuard): with
 * enemy data, a witnessed theft in town brings guards that know the
 * player at once, walk up through the town and, the player of good
 * name, arrest them.  Before, they stood idle where they appeared.
 */
static void
test_session_watch(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfCrimeSystem *law;
	LfWorld *world;
	LfArrivalPoint arrival;
	guint guards;
	guint arrested;
	guint i;

	memset(&f, 0, sizeof(f));
	lf_ts_world_setup(&f.world);
	lf_tm6_add_people_data(f.world.arena2);
	lf_tm_add_m3_data(f.world.arena2);
	f.session = lf_ts_world_new_session(&f.world);
	set_hour(f.session, 10);
	world = lf_session_get_world(f.session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f.session, arrival.position);
	g_assert_true(lf_session_run_headless(f.session, 5, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_npc_manager_get_navigation(lf_session_get_npcs(f.session)));
	entities = lf_session_get_entities(f.session);
	g_assert_nonnull(lf_enemy_catalog_lookup(lf_entity_manager_get_catalog(entities),
	                                         LF_NPC_CITY_WATCH_MOBILE_ID));

	/* --- a witnessed theft: the watch comes and knows the player --- */
	law = lf_session_get_crime(f.session);
	lf_crime_system_attach(law, f.session);
	lf_crime_system_change_legal_reputation(law, lf_crime_get_player_region(f.session), 50, "test");
	lf_crime_system_commit(law, f.session, LF_CRIME_THEFT, TRUE);
	guards = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *e;

		e = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(e) || lf_enemy_get_mobile_id(LF_ENEMY(e)) != LF_NPC_CITY_WATCH_MOBILE_ID)
			continue;
		guards++;
		g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(e))) ==
		              LF_ENTITY(lf_session_get_player(f.session)));
	}
	g_assert_cmpuint(guards, >=, 2);

	/* --- they walk up and take the player in: no script arrest --- */
	arrested = 0;
	for (i = 0; i < 60 * 60 && !lf_crime_system_is_arrested(law); i++) {
		g_assert_true(lf_session_run_headless(f.session, 1, &error));
		g_assert_no_error(error);
	}
	if (lf_crime_system_is_arrested(law))
		arrested = 1;
	g_assert_cmpuint(arrested, ==, 1);
	g_test_message("arrested after %u ticks by %u guards", i, guards);
	session_teardown(&f);
}

static void
test_session_town(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	LfNpc *lord;
	LfWorld *world;
	gfloat feet[3];
	guint statics;
	guint walking;
	guint i;
	guint spawned_peak;

	session_setup(&f);
	npcs = lf_session_get_npcs(f.session);
	world = lf_session_get_world(f.session);
	set_hour(f.session, 10);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_npc_manager_update(npcs, f.session, 0.0);

	/* --- the exterior people of the three blocks --- */
	statics = 0;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		guint index;

		npc = lf_npc_manager_get_npc(npcs, i);
		g_assert_cmpint(lf_npc_get_kind(npc), ==, LF_NPC_KIND_STATIC);
		g_assert_cmpint(lf_npc_get_building_key(npc), ==, LF_BUILDING_KEY_NONE);
		g_assert_true(lf_npc_manager_get_flat_index(npcs, npc, &index));
		g_assert_nonnull(lf_npc_get_name(npc));
		statics++;
	}
	g_assert_cmpuint(statics, ==, 6);
	lord = find_faction(npcs, LF_TM6_FACTION_LORD);
	g_assert_nonnull(lord);
	/* FLATS.CFG: 182.1 is a woman with portrait 7 */
	g_assert_cmpint(lf_npc_get_gender(lord), ==, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_npc_get_face(lord), ==, 7);
	g_assert_true(factions_known(f.session));
	g_assert_cmpstr(lf_npc_get_name(lord), ==, "Lord Fixture");

	/* --- the town's grid and population --- */
	g_assert_nonnull(lf_npc_manager_get_navigation(npcs));
	g_assert_cmpuint(lf_npc_manager_get_max_population(npcs), ==, LF_NPC_POPULATION_PER_16_BLOCKS);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), ==, 0);

	/* --- by day the townsfolk come and walk; the player looks away from
	 * the town (south), so they may appear close by --- */
	lf_session_set_player_look(f.session, 0.0f, 0.0f);
	for (i = 0; i < 1200; i++)
		lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), >, 0);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), <=, LF_NPC_POPULATION_PER_16_BLOCKS);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 6 + lf_npc_manager_get_mobile_count(npcs));
	walking = 0;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		LfMobileNpc *walker;
		gint archive;

		npc = lf_npc_manager_get_npc(npcs, i);
		walker = lf_npc_manager_get_walker(npcs, npc);
		if (walker == NULL)
			continue;
		g_assert_true(lf_npc_get_kind(npc) == LF_NPC_KIND_MOBILE ||
		              lf_npc_get_kind(npc) == LF_NPC_KIND_GUARD);
		g_assert_cmpint(lf_npc_get_service(npc), ==, LF_NPC_SERVICE_TALK);
		g_assert_true(lf_npc_get_flat(npc, &archive, NULL));
		g_assert_true(archive == LF_NPC_GUARD_ARCHIVE || (archive >= 381 && archive <= 456));
		g_assert_nonnull(lf_npc_get_name(npc));
		g_assert_cmpint(lf_npc_get_face(npc), >=, 0);
		if (lf_mobile_npc_get_move_count(walker) > 0)
			walking++;
	}
	g_assert_cmpuint(walking, >, 0);
	spawned_peak = lf_npc_manager_get_mobile_count(npcs);

	/* --- the floating origin moves everyone --- */
	{
		const gfloat shift[3] = { 32.0f, 0.0f, -16.0f };
		const gfloat unshift[3] = { -32.0f, 0.0f, 16.0f };
		gfloat before[3];
		gfloat after[3];

		lf_npc_get_position(lord, before);
		lf_npc_manager_translate(npcs, shift);
		lf_npc_get_position(lord, after);
		g_assert_cmpfloat_with_epsilon(after[0], before[0] + 32.0f, 1e-3);
		g_assert_cmpfloat_with_epsilon(after[2], before[2] - 16.0f, 1e-3);
		lf_npc_manager_translate(npcs, unshift);
	}

	/* --- the city watch: from enemy data, or refused without it --- */
	{
		LfEntityManager *entities;
		guint spawned;

		entities = lf_session_get_entities(f.session);
		spawned = lf_npc_manager_spawn_guards(npcs, f.session, 2, &error);
		if (entities != NULL && lf_entity_manager_get_catalog(entities) != NULL &&
		    lf_enemy_catalog_lookup(lf_entity_manager_get_catalog(entities),
		                            LF_NPC_CITY_WATCH_MOBILE_ID) != NULL) {
			guint guards;

			g_assert_no_error(error);
			g_assert_cmpuint(spawned, ==, 2);
			guards = 0;
			for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
				LfEntity *e;

				e = lf_entity_manager_get_entity(entities, i);
				if (LF_IS_ENEMY(e) && lf_enemy_get_mobile_id(LF_ENEMY(e)) == LF_NPC_CITY_WATCH_MOBILE_ID) {
					g_assert_true(lf_enemy_is_hostile(LF_ENEMY(e)));
					/* answering a crime, the watch knows the player at once */
					g_assert_true(lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(e))) ==
					              LF_ENTITY(lf_session_get_player(f.session)));
					guards++;
				}
			}
			g_assert_cmpuint(guards, ==, 2);
			g_test_message("the city watch came: %u guards", guards);
		} else {
			g_assert_cmpuint(spawned, ==, 0);
			g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
			g_clear_error(&error);
		}
		g_clear_error(&error);
	}

	/* --- a crime nearby: the townsfolk flee --- */
	{
		g_autoptr(LfHookEvent) crime = NULL;
		guint fleeing;

		crime = lf_hook_event_new(LF_HOOK_CRIME_COMMITTED);
		lf_hook_event_set_string(crime, "crime", "assault");
		lf_hook_bus_emit(f.world.hooks, crime);
		fleeing = 0;
		for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
			LfMobileNpc *walker;

			walker = lf_npc_manager_get_walker(npcs, lf_npc_manager_get_npc(npcs, i));
			if (walker != NULL && lf_mobile_npc_is_fleeing(walker))
				fleeing++;
		}
		g_assert_cmpuint(fleeing, >, 0);
	}

	/* --- at night nobody new comes; far off, the townsfolk go --- */
	set_hour(f.session, 23);
	for (i = 0; i < 600; i++)
		lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), <=, spawned_peak);
	lf_npc_manager_place(npcs, f.session);
	for (i = 0; i < 600; i++)
		lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), ==, 0);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 6);

	/* --- a killed static person is remembered --- */
	lord = find_faction(npcs, LF_TM6_FACTION_LORD);
	g_assert_nonnull(lord);
	lf_npc_kill(lord);
	lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 5);
	lf_npc_manager_place(npcs, f.session);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 5);

	/* --- the wilderness: nobody, no grid --- */
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_EMPTY_X, LF_TS_EMPTY_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_npc_manager_update(npcs, f.session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, 0);
	g_assert_null(lf_npc_manager_get_navigation(npcs));
	lf_session_get_player_position(f.session, feet);
	g_assert_cmpuint(lf_npc_manager_spawn_guards(npcs, f.session, 1, &error), ==, 0);
	if (error != NULL)
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);

	session_teardown(&f);
}

static void
test_session_dungeon(void)
{
	SessionFixture f;
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	LfScene *scene;
	guint i;
	guint blocks;

	session_setup(&f);
	npcs = lf_session_get_npcs(f.session);
	g_assert_true(lf_world_enter_dungeon(lf_session_get_world(f.session), f.castle, FALSE, &error));
	g_assert_no_error(error);
	scene = lf_world_get_scene(lf_session_get_world(f.session));

	/* one person per RDB block of the castle's dungeon */
	lf_location_get_dungeon_blocks(f.castle, &blocks);
	g_assert_cmpuint(blocks, >, 0);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), ==, blocks);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		gfloat p[3];
		gfloat flat[3];
		guint index;

		npc = lf_npc_manager_get_npc(npcs, i);
		g_assert_cmpint(lf_npc_get_kind(npc), ==, LF_NPC_KIND_STATIC);
		g_assert_cmpint(lf_npc_get_faction_id(npc), ==, LF_TM6_FACTION_LORD);
		g_assert_cmpint(lf_npc_get_gender(npc), ==, LF_MOBILE_GENDER_FEMALE);
		g_assert_cmpint(lf_npc_get_building_key(npc), ==, LF_BUILDING_KEY_NONE);
		g_assert_true(lf_npc_manager_get_flat_index(npcs, npc, &index));
		g_assert_true(lf_scene_get_flat(scene, index, NULL, NULL, flat));
		lf_npc_get_position(npc, p);
		g_assert_cmpmem(p, sizeof(p), flat, sizeof(flat));
	}
	/* no townsfolk underground and no watch */
	g_assert_null(lf_npc_manager_get_navigation(npcs));
	g_assert_cmpuint(lf_npc_manager_spawn_guards(npcs, f.session, 1, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);

	session_teardown(&f);
}

/* the npc module through the binary: a new game starts in the castle */
static const gchar npc_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then lf.log('npcs: ' .. what) ; ok = false end\n"
	"end\n"
	"function on_tick(ev)\n"
	"  local n = lf.npc.count()\n"
	"  check(n > 0, 'people in the dungeon')\n"
	"  local id = lf.npc.id(0)\n"
	"  check(id ~= nil, 'an id')\n"
	"  check(lf.npc.kind(id) == 'static', 'kind')\n"
	"  check(lf.npc.faction(id) == 206, 'faction')\n"
	"  check(lf.npc.building(id) == -1, 'building')\n"
	"  check(lf.npc.race(id) ~= nil, 'race')\n"
	"  check(lf.npc.distance(id) >= 0, 'distance')\n"
	"  check(lf.npc.mobile_count() == 0, 'no townsfolk')\n"
	"  check(lf.npc.max_population() == 0, 'no town')\n"
	"  lf.npc.refresh()\n"
	"  check(lf.npc.count() == n, 'refresh')\n"
	"  check(lf.npc.kill(id) == true, 'kill')\n"
	"  check(pcall(lf.npc.spawn_guards, 2) == false, 'no watch underground')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script_module(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "20",
	                        "--start-cell", "101,200", "--start-in-dungeon", "--script", NULL,
	                        NULL };

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("libregnum was built without Lua");
		return;
	}
	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm6_add_people_data(world.arena2);
	script = g_build_filename(world.root, "npcs.lua", NULL);
	g_assert_true(g_file_set_contents(script, npc_script, -1, NULL));
	args[9] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/npcs/rules/flats", test_rules_flats);
	g_test_add_func("/npcs/rules/races", test_rules_races);
	g_test_add_func("/npcs/rules/service", test_rules_service);
	g_test_add_func("/npcs/rules/hidden", test_rules_hidden);
	g_test_add_func("/npcs/rules/mobile", test_rules_mobile);
	g_test_add_func("/npcs/navigation/grid", test_navigation);
	g_test_add_func("/npcs/navigation/errors", test_navigation_errors);
	g_test_add_func("/npcs/navigation/walls", test_navigation_walls);
	g_test_add_func("/npcs/session/watch", test_session_watch);
	g_test_add_func("/npcs/walker", test_walker);
	g_test_add_func("/npcs/session/interior", test_session_interior);
	g_test_add_func("/npcs/session/state-errors", test_session_state_errors);
	g_test_add_func("/npcs/session/quest-persons", test_session_quest_persons);
	g_test_add_func("/npcs/session/town", test_session_town);
	g_test_add_func("/npcs/session/dungeon", test_session_dungeon);
	g_test_add_func("/npcs/script", test_script_module);
	return g_test_run();
}
