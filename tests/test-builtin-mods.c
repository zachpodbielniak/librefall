/*
 * test-builtin-mods.c - the built-in mods of data/mods (U8.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The source tree's data/mods is the bundled search path: every mod
 * there is built in and off by default; mods.builtin-enabled switches
 * them on; each one changes the formula it hooks, its settings change
 * how much; lf_mod_host_set_builtin_enabled() is the Mods page's switch.
 * Hermetic apart from reading the source tree (LF_DEV_PROJECT_DIR).
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-items.h"

static const gchar *const builtin_ids[] = {
	"faster-walking", "sure-lockpicks", "more-gold", "no-fall-damage",
	"bright-dungeons", "loose-encumbrance", "auto-loot", "gear-tiers", "meaner-monsters", NULL
};

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* a host over the source tree's data/mods as the bundled path */
static LfModHost *
bundled_host(
	LfConfig  *config,
	LfHookBus *hooks
){
	g_autofree gchar *tree = NULL;
	LfModHost *host;

	host = lf_mod_host_new(config, hooks, NULL);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	lf_mod_host_add_bundled_search_path(host, tree);
	return host;
}

/* a formula report of @value on @point through the installed bus */
static gint
formula(
	LfHookPoint point,
	gint        value
){
	return lf_formula_hooks_finish_int(lf_formula_hooks_begin(point), value);
}

static void
test_discovery(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) builtin = NULL;
	g_auto(GStrv) paths = NULL;
	g_autofree gchar *tree = NULL;
	guint i;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = bundled_host(config, hooks);

	/* the bundled path is searched last */
	paths = lf_mod_host_get_search_paths(host);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	g_assert_cmpstr(paths[g_strv_length(paths) - 1], ==, tree);

	g_assert_cmpuint(lf_mod_host_discover(host, &error), >=, G_N_ELEMENTS(builtin_ids) - 1);
	g_assert_no_error(error);
	builtin = lf_mod_host_list_builtin(host);
	for (i = 0; builtin_ids[i] != NULL; i++) {
		g_assert_true(g_strv_contains((const gchar * const *)builtin, builtin_ids[i]));
		g_assert_true(lf_mod_host_is_builtin(host, builtin_ids[i]));
		/* off by default */
		g_assert_false(lf_mod_host_is_enabled(host, builtin_ids[i]));
		/* every one has settings, valid ones */
		g_assert_true(lf_mod_settings_has_mod(lf_mod_host_get_settings(host), builtin_ids[i]));
	}
	/* the examples are built in too, and off */
	g_assert_true(lf_mod_host_is_builtin(host, "example-lua"));
	g_assert_false(lf_mod_host_is_enabled(host, "example-lua"));

	/* a plain run loads none of them */
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mod_host_get_loaded_count(host), ==, 0);
	g_assert_false(lf_mod_host_is_builtin(host, "no-such-mod"));
	g_assert_false(lf_mod_host_set_builtin_enabled(host, "no-such-mod", TRUE, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* a user's mod of the same id wins and is not built in */
static void
test_user_shadows(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *manifest = NULL;

	dir = g_build_filename(g_get_user_data_dir(), "librefall", "mods", "more-gold", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	manifest = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(manifest, "id: more-gold\nname: Mine\nversion: \"9\"\ntype: data\n", -1,
	                                  &error));
	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = bundled_host(config, hooks);
	/* libregnum's loader warns about the second one it ignores */
	g_log_set_always_fatal(G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL);
	lf_mod_host_discover(host, &error);
	g_log_set_always_fatal(G_LOG_LEVEL_ERROR | G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING);
	g_assert_no_error(error);
	g_assert_false(lf_mod_host_is_builtin(host, "more-gold"));
	g_assert_true(lf_mod_host_is_enabled(host, "more-gold"));
	g_assert_true(lf_mod_host_is_builtin(host, "faster-walking"));
}

static void
test_formula_mods(void)
{
	static const gchar *const enabled[] = {
		"more-gold", "loose-encumbrance", "sure-lockpicks", "no-fall-damage", "faster-walking", NULL
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_auto(GStrv) option = NULL;
	LfModSettings *settings;
	LfHookEvent *event;
	gint gold;
	guint i;

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	config = lf_config_new();
	g_object_set(config, "mods-builtin-enabled", enabled, NULL);
	hooks = lf_hook_bus_new();
	lf_formula_hooks_install(hooks);
	host = bundled_host(config, hooks);
	lf_mod_host_discover(host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_no_error(error);
	for (i = 0; enabled[i] != NULL; i++)
		g_assert_true(lf_mod_host_is_loaded(host, enabled[i]));
	g_assert_false(lf_mod_host_is_loaded(host, "auto-loot"));
	settings = lf_mod_host_get_settings(host);

	/* more gold: twice by default, then as set */
	g_assert_cmpint(formula(LF_HOOK_FORMULA_GOLD, 100), ==, 200);
	g_assert_true(lf_mod_settings_set_text(settings, "more-gold", "multiplier", "3", &error));
	g_assert_cmpint(formula(LF_HOOK_FORMULA_GOLD, 100), ==, 300);
	/* gold actually found: "J" rolls 50 .. 150 a level */
	templates = lf_ti_template_table();
	generator = lf_ti_loot_generator(templates);
	random = lf_random_new(4);
	items = lf_item_collection_new();
	g_assert_true(lf_loot_generator_generate(generator, "J", 1, random, items, &error));
	gold = lf_item_collection_count_gold(items);
	g_assert_cmpint(gold, >=, 150);
	g_assert_cmpint(gold % 3, ==, 0);

	/* looser encumbrance, sure lock picks, no fall damage */
	g_assert_cmpint(lf_formulas_max_encumbrance(50), ==, 150);
	g_assert_cmpint(lf_crime_exterior_lockpick_chance(10, 20), ==, 100);
	g_assert_cmpint(formula(LF_HOOK_FORMULA_FALL_DAMAGE, 12), ==, 0);
	g_assert_true(lf_mod_settings_set_text(settings, "no-fall-damage", "fraction", "0.5", &error));
	g_assert_cmpint(formula(LF_HOOK_FORMULA_FALL_DAMAGE, 12), ==, 6);

	/* faster walking: 1.5 by default, not while swimming unless set */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_MOVE_SPEED);
	lf_hook_event_set_boolean(event, "swimming", FALSE);
	g_assert_cmpfloat_with_epsilon(lf_formula_hooks_finish_double(event, 4.0), 6.0, 1e-9);
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_MOVE_SPEED);
	lf_hook_event_set_boolean(event, "swimming", TRUE);
	g_assert_cmpfloat_with_epsilon(lf_formula_hooks_finish_double(event, 4.0), 4.0, 1e-9);

	/* the Mods page's switch: off unloads (and rewrites the option), on loads again */
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "more-gold", FALSE, &error));
	g_assert_no_error(error);
	g_assert_false(lf_mod_host_is_loaded(host, "more-gold"));
	g_assert_cmpint(formula(LF_HOOK_FORMULA_GOLD, 100), ==, 100);
	g_object_get(config, "mods-builtin-enabled", &option, NULL);
	g_assert_false(g_strv_contains((const gchar * const *)option, "more-gold"));
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "more-gold", TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_is_loaded(host, "more-gold"));
	/* the setting outlived the reload */
	g_assert_cmpint(formula(LF_HOOK_FORMULA_GOLD, 100), ==, 300);

	g_clear_object(&host);
	lf_formula_hooks_install(NULL);
}

static void
test_bright_dungeons(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	gdouble ambient;
	gdouble torch;

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	config = lf_config_new();
	g_object_get(config, "enhancements-dungeon-ambient-light-scale", &ambient, NULL);
	g_assert_cmpfloat(ambient, ==, 1.0);
	hooks = lf_hook_bus_new();
	host = bundled_host(config, hooks);
	lf_mod_host_discover(host, &error);
	/* switched on after the others loaded: it loads at once */
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "bright-dungeons", TRUE, &error));
	g_assert_no_error(error);
	g_object_get(config, "enhancements-dungeon-ambient-light-scale", &ambient,
	             "enhancements-player-torch-light-scale", &torch, NULL);
	g_assert_cmpfloat(ambient, ==, 2.5);
	g_assert_cmpfloat(torch, ==, 1.5);
	/* a setting change re-applies the options */
	g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(host), "bright-dungeons", "ambient", "3",
	                                       &error));
	g_object_get(config, "enhancements-dungeon-ambient-light-scale", &ambient, NULL);
	g_assert_cmpfloat(ambient, ==, 3.0);
}

/* M11 (U11.1): gear-tiers turns loot.tiers on and follows its settings */
static void
test_gear_tiers(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	gboolean tiers;
	gboolean curses;

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	config = lf_config_new();
	g_object_get(config, "loot-tiers", &tiers, NULL);
	g_assert_false(tiers);
	hooks = lf_hook_bus_new();
	host = bundled_host(config, hooks);
	lf_mod_host_discover(host, &error);
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_false(lf_mod_host_is_loaded(host, "gear-tiers"));
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "gear-tiers", TRUE, &error));
	g_assert_no_error(error);
	g_object_get(config, "loot-tiers", &tiers, "loot-curses", &curses, NULL);
	g_assert_true(tiers);
	g_assert_true(curses);
	g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(host), "gear-tiers", "curses", "false",
	                                       &error));
	g_assert_no_error(error);
	g_object_get(config, "loot-curses", &curses, NULL);
	g_assert_false(curses);
}

/* M11 (U11.2): meaner-monsters turns foes.meaner-monsters on */
static void
test_meaner_monsters(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	gboolean meaner;
	gboolean sizes;

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	config = lf_config_new();
	g_object_get(config, "foes-meaner-monsters", &meaner, NULL);
	g_assert_false(meaner);
	hooks = lf_hook_bus_new();
	host = bundled_host(config, hooks);
	lf_mod_host_discover(host, &error);
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_false(lf_mod_host_is_loaded(host, "meaner-monsters"));
	g_object_get(config, "foes-meaner-monsters", &meaner, NULL);
	g_assert_false(meaner);
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "meaner-monsters", TRUE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_is_loaded(host, "meaner-monsters"));
	g_object_get(config, "foes-meaner-monsters", &meaner, "foes-meaner-sizes", &sizes, NULL);
	g_assert_true(meaner);
	g_assert_true(sizes);
	g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(host), "meaner-monsters", "sizes", "false",
	                                       &error));
	g_assert_no_error(error);
	g_object_get(config, "foes-meaner-sizes", &sizes, NULL);
	g_assert_false(sizes);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/builtin-mods/discovery", test_discovery);
	g_test_add_func("/builtin-mods/user-shadows", test_user_shadows);
	g_test_add_func("/builtin-mods/formula-mods", test_formula_mods);
	g_test_add_func("/builtin-mods/bright-dungeons", test_bright_dungeons);
	g_test_add_func("/builtin-mods/gear-tiers", test_gear_tiers);
	g_test_add_func("/builtin-mods/meaner-monsters", test_meaner_monsters);
	return g_test_run();
}
