/*
 * test-nameplates.c - plates over characters' heads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the V cycle, the ui.nameplates option, and who is collected.
 * No window and no game data.  The frames are tests/test-ui-hud-pieces.c.
 */

#include <librefall.h>

#include <string.h>

/* an enemy the manager keeps; the caller owns the returned reference */
static LfEnemy *
add_enemy(
	LfEntityManager *manager,
	const gchar     *name,
	gfloat           x,
	gfloat           z,
	gint             health,
	gboolean         hostile,
	gboolean         defender,
	LfMobileTeam     team
){
	g_autoptr(LfEnemy) enemy = NULL;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	feet[0] = x;
	feet[1] = 0.0f;
	feet[2] = z;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), name);
	lf_entity_set_max_health(LF_ENTITY(enemy), 40);
	lf_entity_set_health(LF_ENTITY(enemy), health);
	lf_enemy_set_hostile(enemy, hostile);
	lf_enemy_set_defender(enemy, defender);
	lf_entity_set_team(LF_ENTITY(enemy), team);
	lf_entity_manager_add(manager, LF_ENTITY(enemy));
	return (LfEnemy *)g_steal_pointer(&enemy);
}

static const LfNameplate *
find_named(
	const LfNameplate *plates,
	guint              count,
	const gchar       *name
){
	guint i;

	for (i = 0; i < count; i++)
		if (g_strcmp0(plates[i].name, name) == 0)
			return &plates[i];
	return NULL;
}

static void
test_cycle_and_option(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	LfNameplateMode mode;

	g_assert_cmpint(lf_nameplate_mode_next(LF_NAMEPLATE_MODE_OFF), ==, LF_NAMEPLATE_MODE_ENEMIES);
	g_assert_cmpint(lf_nameplate_mode_next(LF_NAMEPLATE_MODE_ENEMIES), ==, LF_NAMEPLATE_MODE_ALL);
	g_assert_cmpint(lf_nameplate_mode_next(LF_NAMEPLATE_MODE_ALL), ==, LF_NAMEPLATE_MODE_OFF);

	config = lf_config_new();
	g_object_get(config, "ui-nameplates", &mode, NULL);
	g_assert_cmpint(mode, ==, LF_NAMEPLATE_MODE_OFF);
	g_assert_cmpstr(lf_config_get_binding(config, "nameplates")[0], ==, "V");
	g_assert_null(lf_config_get_binding(config, "travel-map")[0]);

	/* a configuration saved when the travel map was V must not keep that key */
	g_assert_true(lf_config_load_yaml_data(config, "input:\n  travel-map: [\"V\"]\n", -1, &error));
	g_assert_no_error(error);
	g_assert_null(lf_config_get_binding(config, "travel-map")[0]);
	g_assert_cmpstr(lf_config_get_binding(config, "nameplates")[0], ==, "V");
	g_assert_true(lf_config_load_yaml_data(config, "input:\n  travel-map: v\n", -1, &error));
	g_assert_no_error(error);
	g_assert_null(lf_config_get_binding(config, "travel-map")[0]);
	g_assert_true(lf_config_load_yaml_data(config, "input:\n  travel-map: [\"K\"]\n", -1, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_config_get_binding(config, "travel-map")[0], ==, "K");

	g_assert_true(lf_config_set_from_string(config, "ui.nameplates", "enemies", &error));
	g_assert_no_error(error);
	g_object_get(config, "ui-nameplates", &mode, NULL);
	g_assert_cmpint(mode, ==, LF_NAMEPLATE_MODE_ENEMIES);
	g_assert_true(lf_config_set_from_string(config, "ui.nameplates", "all", &error));
	g_assert_no_error(error);
	g_object_get(config, "ui-nameplates", &mode, NULL);
	g_assert_cmpint(mode, ==, LF_NAMEPLATE_MODE_ALL);
	g_assert_true(lf_config_set_from_string(config, "ui.nameplates", "off", &error));
	g_assert_no_error(error);
	g_assert_false(lf_config_set_from_string(config, "ui.nameplates", "yellow", &error));
	g_assert_nonnull(error);
}

static void
test_collect(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) entities = NULL;
	g_autoptr(LfNpcManager) npcs = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfPlayer) extra = NULL;
	g_autoptr(LfEnemy) corpse = NULL;
	g_autoptr(LfNpc) person = NULL;
	g_autoptr(LfNpc) dead_person = NULL;
	LfNameplate plates[LF_NAMEPLATES_MAX];
	const LfNameplate *plate;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat at[3] = { 3.0f, 0.0f, 0.0f };
	guint count;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	random = lf_random_new(7);
	entities = lf_entity_manager_new(config, hooks, NULL, NULL, random);
	npcs = lf_npc_manager_new(config, hooks, random);
	player = lf_player_new("Me", NULL);
	lf_entity_manager_set_player(entities, player);

	/* a second player in the list is still the player: no plate */
	extra = lf_player_new("Hero", NULL);
	lf_entity_set_load_id(LF_ENTITY(extra), 99);
	lf_entity_set_position(LF_ENTITY(extra), origin);
	lf_entity_manager_add(entities, LF_ENTITY(extra));

	g_object_unref(add_enemy(entities, "Rat", 5.0f, 0.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY));
	g_object_unref(add_enemy(entities, "Wounded", 6.0f, 0.0f, 10, TRUE, FALSE, LF_MOBILE_TEAM_VERMIN));
	g_object_unref(add_enemy(entities, "Ally", 4.0f, 0.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ALLY));
	g_object_unref(add_enemy(entities, "Guard", 7.0f, 0.0f, 40, TRUE, TRUE, LF_MOBILE_TEAM_CITY_WATCH));
	g_object_unref(add_enemy(entities, "Passive", 8.0f, 0.0f, 40, FALSE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY));
	corpse = add_enemy(entities, "Corpse", 2.0f, 0.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY);
	lf_entity_die(LF_ENTITY(corpse), NULL);
	g_object_unref(add_enemy(entities, "Far", 50.0f, 0.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY));

	person = lf_npc_new(LF_NPC_KIND_STATIC, 7);
	lf_npc_set_name(person, "Mara");
	lf_npc_set_position(person, at);
	lf_npc_manager_add(npcs, person);
	dead_person = lf_npc_new(LF_NPC_KIND_STATIC, 8);
	lf_npc_set_name(dead_person, "Ghost");
	lf_npc_set_position(dead_person, at);
	lf_npc_kill(dead_person);
	lf_npc_manager_add(npcs, dead_person);

	/* off, and an empty cap, collect nothing */
	count = lf_nameplates_collect(entities, npcs, origin, LF_NAMEPLATE_MODE_OFF, plates,
	                              LF_NAMEPLATES_MAX);
	g_assert_cmpuint(count, ==, 0);
	g_assert_cmpuint(lf_nameplates_collect(entities, npcs, origin, LF_NAMEPLATE_MODE_ENEMIES,
	                                       NULL, 0), ==, 0);
	g_assert_cmpuint(lf_nameplates_collect(NULL, NULL, origin, LF_NAMEPLATE_MODE_ALL, plates,
	                                       LF_NAMEPLATES_MAX), ==, 0);

	/* enemies: the two hostiles in range, nearest first */
	count = lf_nameplates_collect(entities, npcs, origin, LF_NAMEPLATE_MODE_ENEMIES, plates,
	                              LF_NAMEPLATES_MAX);
	g_assert_cmpuint(count, ==, 2);
	g_assert_cmpstr(plates[0].name, ==, "Rat");
	g_assert_true(plates[0].hostile);
	g_assert_cmpfloat_with_epsilon(plates[0].health, 1.0f, 0.001f);
	plate = find_named(plates, count, "Wounded");
	g_assert_nonnull(plate);
	g_assert_cmpfloat_with_epsilon(plate->health, 0.25f, 0.001f);
	g_assert_null(find_named(plates, count, "Ally"));
	g_assert_null(find_named(plates, count, "Guard"));
	g_assert_null(find_named(plates, count, "Passive"));
	g_assert_null(find_named(plates, count, "Corpse"));
	g_assert_null(find_named(plates, count, "Far"));
	g_assert_null(find_named(plates, count, "Mara"));
	g_assert_null(find_named(plates, count, "Hero"));
	g_assert_null(find_named(plates, count, "Me"));
	lf_nameplates_clear(plates, count);

	/* all: hostiles, the ally, the guard and the living person */
	count = lf_nameplates_collect(entities, npcs, origin, LF_NAMEPLATE_MODE_ALL, plates,
	                              LF_NAMEPLATES_MAX);
	g_assert_cmpuint(count, ==, 5);
	plate = find_named(plates, count, "Rat");
	g_assert_nonnull(plate);
	g_assert_true(plate->hostile);
	plate = find_named(plates, count, "Ally");
	g_assert_nonnull(plate);
	g_assert_false(plate->hostile);
	plate = find_named(plates, count, "Guard");
	g_assert_nonnull(plate);
	g_assert_false(plate->hostile);
	plate = find_named(plates, count, "Mara");
	g_assert_nonnull(plate);
	g_assert_cmpfloat(plate->health, <, 0.0f);
	g_assert_false(plate->hostile);
	g_assert_null(find_named(plates, count, "Passive"));
	g_assert_null(find_named(plates, count, "Ghost"));
	g_assert_null(find_named(plates, count, "Hero"));
	/* nearest of the five is Mara at 3 m */
	g_assert_cmpstr(plates[0].name, ==, "Mara");
	lf_nameplates_clear(plates, count);

	/* the cap keeps the nearer hostile */
	g_object_unref(add_enemy(entities, "Near", 1.0f, 0.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY));
	g_object_unref(add_enemy(entities, "Farther", 0.0f, 20.0f, 40, TRUE, FALSE, LF_MOBILE_TEAM_PLAYER_ENEMY));
	count = lf_nameplates_collect(entities, npcs, origin, LF_NAMEPLATE_MODE_ENEMIES, plates, 1);
	g_assert_cmpuint(count, ==, 1);
	g_assert_cmpstr(plates[0].name, ==, "Near");
	lf_nameplates_clear(plates, count);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/nameplates/cycle-and-option", test_cycle_and_option);
	g_test_add_func("/nameplates/collect", test_collect);
	return g_test_run();
}
