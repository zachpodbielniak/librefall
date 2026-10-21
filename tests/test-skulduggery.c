/*
 * test-skulduggery.c - thief rules off keep the classic formulas
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is checked: with the option off, interior lockpicking still
 * changes with level and matches the classic function; pickpocket and
 * stealth never used level, off or on, and off matches the classic
 * functions. On, the same skill and attributes at two levels are equal,
 * armour and a crouch move stealth, and a heavy item lowers pickpocket.
 * The fence lists five tools only when the option is on, and a buy is
 * not marked stolen. A container take with the option off still moves
 * the item. An explicit roll of 100 misses and 1 hits; the take itself
 * is not rolled here, because the chance never drops below 5.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-session.h"
#include "economy/lf-economy-private.h"

static void
start_game(
	LfSession *session,
	LfConfig  *config
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
}

static LfSession *
open_session(LfTsWorld *world)
{
	g_autoptr(GError) error = NULL;
	LfSession *session;

	g_object_set(world->config, "debug-fixed-dt", 0.0, "law-services-anywhere", TRUE, NULL);
	session = lf_session_new(world->config, world->hooks, world->vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);
	return session;
}

static gboolean
inventory_has(
	LfEntity    *player,
	const gchar *want
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(player);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		g_autofree gchar *name = NULL;

		name = lf_item_get_name(lf_item_collection_get_item(items, i));
		if (g_strcmp0(name, want) == 0)
			return TRUE;
	}
	return FALSE;
}

/* off matches classic; only the interior formula uses level */
static void
test_formulas_off(void)
{
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(10, 4, 30, NULL), ==,
	                lf_crime_interior_lockpick_chance(10, 4, 30));
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(10, 4, 30, NULL), ==, 60);
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(1, 19, 0, NULL), ==, 5);
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(1, 4, 30, NULL), !=,
	                lf_crime_interior_lockpick_resolved(10, 4, 30, NULL));
	g_assert_cmpint(lf_crime_exterior_lockpick_resolved(4, 30, NULL), ==,
	                lf_crime_exterior_lockpick_chance(4, 30));
	g_assert_cmpint(lf_crime_pickpocket_resolved(0, NULL), ==, lf_crime_pickpocket_chance(0));
	g_assert_cmpint(lf_crime_pickpocket_resolved(50, NULL), ==, 50);
	g_assert_cmpint(lf_crime_stealth_chance(1024, 10), ==, 20);
	g_assert_cmpint(lf_crime_stealth_resolved(1024, 10, NULL), ==, 20);
}

/* on ignores level; weights, armour, crouch and weight move the chance */
static void
test_formulas_on(void)
{
	LfCrimeSkillContext ctx;
	gint plain;
	gint heavy;
	gint armoured;
	gint mastered;
	gint crouched;

	memset(&ctx, 0, sizeof(ctx));
	ctx.on = TRUE;
	ctx.agility = 40;
	ctx.intelligence = 40;
	ctx.luck = 40;
	ctx.speed = 40;
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(1, 4, 30, &ctx), ==,
	                lf_crime_interior_lockpick_resolved(15, 4, 30, &ctx));
	g_assert_cmpint(lf_crime_interior_lockpick_resolved(1, 4, 30, &ctx), !=,
	                lf_crime_interior_lockpick_chance(1, 4, 30));
	plain = lf_crime_pickpocket_resolved(40, &ctx);
	ctx.item_weight = 100;
	heavy = lf_crime_pickpocket_resolved(40, &ctx);
	g_assert_cmpint(heavy, <, plain);
	ctx.item_weight = 0;
	ctx.armor_pieces = 4;
	armoured = lf_crime_stealth_resolved(1024, 40, &ctx);
	ctx.mastered = TRUE;
	mastered = lf_crime_stealth_resolved(1024, 40, &ctx);
	g_assert_cmpint(mastered, >, armoured);
	ctx.crouched = TRUE;
	crouched = lf_crime_stealth_resolved(1024, 40, &ctx);
	g_assert_cmpint(crouched, >, mastered);
	g_assert_cmpint(lf_crime_house_loot_count(4, 50), ==, 3);
	g_assert_cmpint(lf_crime_house_loot_count(0, 0), ==, 0);
	g_assert_cmpint(lf_crime_house_loot_count(20, 100), ==, 8);
	g_assert_cmpint(lf_crime_night_shop_distance(), ==, 512);
}

static void
test_session_paths(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) chest = NULL;
	g_autoptr(LfItem) tool = NULL;
	g_autoptr(LfItem) kept = NULL;
	g_autoptr(LfItemCollection) house = NULL;
	LfCrimeSkillContext ctx;
	LfEntity *player;
	LfLaw *law;
	LfLootSystem *loot;
	gint gold;
	gint skill;
	gint luck;
	gint keep;
	gfloat feet[3];

	lf_ts_world_setup(&world);
	session = open_session(&world);
	start_game(session, world.config);
	player = LF_ENTITY(lf_session_get_player(session));
	g_assert_nonnull(player);
	lf_entity_set_gold(player, 500);

	g_assert_false(lf_thief_gear_option_on(session));
	g_assert_false(lf_thief_gear_should_train_stealth(session, FALSE, TRUE));
	g_assert_false(lf_thief_gear_should_train_stealth(session, TRUE, FALSE));
	g_assert_true(lf_thief_gear_should_train_stealth(session, TRUE, TRUE));
	lf_thief_gear_fill_context(session, player, &ctx);
	g_assert_false(ctx.on);

	law = lf_law_get_for_session(session);
	g_assert_nonnull(law);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 0);
	g_assert_false(lf_law_buy_fenced(law, session, 0, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);

	tool = lf_thief_gear_make(LF_THIEF_GEAR_LOCKPICKS, &error);
	g_assert_no_error(error);
	g_assert_nonnull(tool);
	g_assert_true(lf_thief_gear_container_allowed(player, tool, 100));
	lf_session_get_player_position(session, feet);
	chest = lf_container_new(LF_CONTAINER_KIND_HOUSE_CONTAINER, 9101, feet);
	lf_item_collection_add(lf_container_get_items(chest), tool);
	loot = lf_session_get_loot(session);
	lf_loot_system_add(loot, chest);
	g_assert_true(lf_loot_system_take(loot, chest, tool));
	g_assert_true(inventory_has(player, lf_thief_gear_name(LF_THIEF_GEAR_LOCKPICKS)));

	g_object_set(world.config, "rules-skulduggery", TRUE, NULL);
	g_assert_true(lf_thief_gear_option_on(session));
	g_assert_true(lf_thief_gear_should_train_stealth(session, TRUE, FALSE));
	lf_thief_gear_fill_context(session, player, &ctx);
	g_assert_true(ctx.on);
	skill = lf_entity_get_skill(player, LF_SKILL_STEALTH);
	g_assert_cmpint(lf_thief_gear_stealth_chance(player, 1024, skill), ==,
	                lf_crime_stealth_resolved(1024, skill, &ctx));
	kept = lf_thief_gear_make(LF_THIEF_GEAR_PEBBLES, &error);
	g_assert_no_error(error);
	g_assert_false(lf_thief_gear_container_allowed(player, kept, 100));
	g_assert_true(lf_thief_gear_container_allowed(player, kept, 1));
	{
		g_autoptr(LfContainer) drop = NULL;

		/* the loot system keeps its own ref; this one is the caller's */
		drop = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, 9102, feet);
		lf_item_collection_add(lf_container_get_items(drop), kept);
		lf_loot_system_add(loot, drop);
		/* a quest drop is not a house container: the option must not roll it away */
		g_assert_true(lf_loot_system_take(loot, drop, kept));
		g_assert_true(inventory_has(player, lf_thief_gear_name(LF_THIEF_GEAR_PEBBLES)));
	}

	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, LF_THIEF_GEAR_COUNT);
	gold = lf_entity_get_gold(player);
	g_assert_true(lf_law_buy_fenced(law, session, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(player), ==, gold - lf_thief_gear_price(LF_THIEF_GEAR_LOCKPICKS));
	g_assert_true(inventory_has(player, "Lockpicks"));
	{
		LfItem *bought;
		guint i;

		bought = NULL;
		for (i = 0; i < lf_item_collection_get_count(lf_entity_get_items(player)); i++) {
			g_autofree gchar *name = NULL;

			name = lf_item_get_name(lf_item_collection_get_item(lf_entity_get_items(player), i));
			if (g_strcmp0(name, "Lockpicks") == 0)
				bought = lf_item_collection_get_item(lf_entity_get_items(player), i);
		}
		g_assert_nonnull(bought);
		g_assert_false(lf_law_is_stolen(law, bought));
	}

	house = lf_item_collection_new();
	lf_economy_stock_house_container(session, lf_session_get_random(session), house,
	                                 LF_BUILDING_TYPE_HOUSE4, 0);
	luck = lf_entity_get_attribute(player, LF_ATTRIBUTE_LUCK);
	keep = lf_crime_house_loot_count(4, luck);
	g_assert_cmpuint(lf_item_collection_get_count(house), <=, (guint)MAX(keep, 0));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/skulduggery/formulas-off", test_formulas_off);
	g_test_add_func("/skulduggery/formulas-on", test_formulas_on);
	g_test_add_func("/skulduggery/session", test_session_paths);
	return g_test_run();
}
