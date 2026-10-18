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
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#include <math.h>

static const gchar *const builtin_ids[] = {
	"faster-walking", "sure-lockpicks", "more-gold", "no-fall-damage",
	"bright-dungeons", "loose-encumbrance", "auto-loot", "gear-tiers", "meaner-monsters",
	"roleplay-realism", "unleveled-loot", "physical-combat", "dfo-balance", "tooltip-extras", NULL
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


/* =========================================================================
 * M11 (U11.3): the rule mods
 * ========================================================================= */

/* the custom templates: registered past FALL.EXE's, copying their base */
static void
test_custom_items(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) axe = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfItem) loaded = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfTables) broken = NULL;
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *name = NULL;
	const gchar *cover;
	gint base_group_index;
	gint group_index;

	table = lf_ti_template_table();
	g_assert_false(lf_item_template_table_is_custom(table, 513));
	g_assert_cmpint(lf_item_template_table_add_custom_items(table, lf_tables_get_default(), &error), ==, 9);
	g_assert_no_error(error);
	/* a second call adds nothing */
	g_assert_cmpint(lf_item_template_table_add_custom_items(table, lf_tables_get_default(), &error), ==, 9);
	ids = lf_item_template_table_list_custom(table);
	g_assert_cmpuint(g_strv_length(ids), ==, 9);
	g_assert_cmpstr(ids[0], ==, "woodsmans-axe");

	/* the axe is a one-handed battle axe with its own name and numbers */
	g_assert_true(lf_item_template_table_is_custom(table, 513));
	g_assert_cmpint(lf_item_template_table_get_base(table, 513), ==, 127);
	g_assert_cmpint(lf_item_template_table_get_base(table, 127), ==, 127);
	g_assert_cmpint(lf_item_template_table_get_base(table, 400), ==, -1);
	g_assert_cmpint(lf_item_template_table_get_group(table, 513, &group_index), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_template_table_get_group(table, 127, &base_group_index), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(group_index, ==, base_group_index);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 513), ==,
	                lf_item_template_table_get_equip_slot(table, 127));
	g_assert_cmpint(lf_item_template_table_get_skill(table, 513), ==, LF_SKILL_AXE);
	g_assert_cmpstr(lf_item_template_table_get_template(table, 513)->name, ==, "Woodsman's Axe");
	g_assert_cmpfloat(lf_item_template_table_get_template(table, 513)->base_weight, ==, 3.0);
	/* the classic layout still names the base: loot never rolls the axe */
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_WEAPONS, base_group_index), ==, 127);
	/* the gap is blank */
	g_assert_cmpint(lf_item_template_table_get_group(table, 400, NULL), ==, LF_ITEM_GROUP_NONE);
	g_assert_cmpint(lf_formulas_weapon_template_min_damage(513), ==, 2);
	g_assert_cmpint(lf_formulas_weapon_template_max_damage(514), ==, 10);
	g_assert_cmpint(lf_formulas_weapon_template_skill(514), ==, LF_SKILL_BLUNT_WEAPON);

	/* built, named, saved and loaded as any weapon */
	random = lf_random_new(9);
	axe = lf_item_builder_create_weapon(table, 513, 1, LF_MOBILE_GENDER_MALE, random, &error);
	g_assert_no_error(error);
	g_assert_nonnull(axe);
	name = lf_item_get_name(axe);
	g_assert_nonnull(strstr(name, "Woodsman's Axe"));
	state = lf_item_save_state(axe);
	loaded = lf_item_new_from_state(table, state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(loaded), ==, 513);

	/* the ring shirt is chain on the chest */
	g_assert_cmpint(lf_item_template_table_find_custom(table, "ring-shirt", &cover), ==, 515);
	g_assert_cmpstr(cover, ==, "chain");
	g_assert_cmpint(lf_item_template_table_find_custom(table, "no-such-piece", NULL), ==, -1);
	shirt = lf_item_builder_create_armor(table, 515, 0x0100, LF_MOBILE_GENDER_MALE, random, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_equip_slot(shirt), ==, LF_EQUIP_SLOT_CHEST_ARMOR);

	/* a malformed table adds nothing */
	{
		g_autoptr(LfItemTemplateTable) fresh = NULL;

		broken = lf_tables_new();
		g_assert_true(lf_tables_load_data(broken, "custom-items",
		                                    "provenance: {source: test, license: test}\n"
		                                    "data:\n  custom-items:\n"
		                                    "    600: {id: a, name: A, base: 127, weight: 1, price: 1,"
		                                    " hit-points: 10, enchantment-points: 0}\n"
		                                    "    601: {id: a, name: B, base: 127, weight: 1, price: 1,"
		                                    " hit-points: 10, enchantment-points: 0}\n", &error));
		g_assert_no_error(error);
		fresh = lf_ti_template_table();
		g_assert_cmpint(lf_item_template_table_add_custom_items(fresh, broken, &error), ==, -1);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_assert_false(lf_item_template_table_is_custom(fresh, 600));
		g_assert_null(lf_item_template_table_get_template(fresh, 600));
		g_clear_object(&broken);
		broken = lf_tables_new();
		g_assert_true(lf_tables_load_data(broken, "custom-items",
		                                    "provenance: {source: test, license: test}\n"
		                                    "data:\n  custom-items:\n"
		                                    "    7: {id: low, name: Low, base: 127, weight: 1, price: 1,"
		                                    " hit-points: 10, enchantment-points: 0}\n", &error));
		g_assert_cmpint(lf_item_template_table_add_custom_items(fresh, broken, &error), ==, -1);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* a session over the synthetic world with the rule mods @enabled */
typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfModHost *host;
	LfEnemy   *target;   /* the player's target in beast_hit() */
} RulesFx;

static gboolean
rules_setup(
	RulesFx            *f,
	const gchar *const *enabled
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *tree = NULL;

	memset(f, 0, sizeof(*f));
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return FALSE;
	}
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "mods-builtin-enabled", enabled, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	lf_mod_host_add_bundled_search_path(f->host, tree);
	lf_mod_host_set_session(f->host, f->session);
	lf_mod_host_discover(f->host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	return TRUE;
}

static void
rules_teardown(RulesFx *f)
{
	if (f->session == NULL)
		return;
	g_clear_object(&f->host);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* a probe on a formula: forces "value" (when set >= 0) or records it */
typedef struct {
	gdouble set;
	gdouble seen;
	gint    armor;
	guint   calls;
} Probe;

static gboolean
probe_value(
	LfHookEvent *event,
	gpointer     user_data
){
	Probe *probe;

	probe = (Probe *)user_data;
	probe->calls++;
	if (probe->set >= 0.0)
		lf_hook_event_set_double(event, "value", probe->set);
	probe->seen = lf_hook_event_get_double(event, "value", -1.0);
	probe->armor = (gint)lf_hook_event_get_int(event, "armor", -1);
	return FALSE;
}

static LfEntity *
rules_player(RulesFx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/* an enemy two metres east of the player */
static LfEnemy *
rules_spawn(
	RulesFx *f,
	gint     mobile_id
){
	g_autoptr(GError) error = NULL;
	LfEnemy *enemy;
	gfloat feet[3];

	lf_entity_get_position(rules_player(f), feet);
	feet[0] += 2.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), mobile_id, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	return enemy;
}

/* Roleplay & Realism: archery, weapon materials, encumbrance, climbing,
 * bandaging and the new items, each through its real formula */
static void
test_roleplay_realism(void)
{
	static const gchar *const enabled[] = { "roleplay-realism", NULL };
	RulesFx f;
	g_autoptr(LfItem) bow = NULL;
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(LfItem) bandage = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplateTable *templates;
	LfAttackResult result;
	LfEnemy *enemy;
	LfEntity *player;
	LfHookBus *hooks;
	LfModSettings *settings;
	LfHookEvent *event;
	Probe before = { -1.0, 0.0, 0, 0 };
	Probe after = { -1.0, 0.0, 0, 0 };
	Probe force = { 80.0, 0.0, 0, 0 };
	Probe dealt = { -1.0, 0.0, 0, 0 };
	gint speed;
	gint fatigue;
	gint health;
	gint i;

	if (!rules_setup(&f, enabled))
		return;
	g_assert_true(lf_mod_host_is_loaded(f.host, "roleplay-realism"));
	hooks = f.world.hooks;
	settings = lf_mod_host_get_settings(f.host);
	templates = lf_session_get_item_templates(f.session);
	g_assert_nonnull(templates);
	player = rules_player(&f);
	enemy = rules_spawn(&f, 0);

	/* --- weapon materials: an ebony blade's to-hit share x3, not x10 --- */
	lf_hook_bus_connect_full(hooks, LF_HOOK_FORMULA_TO_HIT, "test", probe_value, &before, NULL, -5000);
	lf_hook_bus_connect_full(hooks, LF_HOOK_FORMULA_TO_HIT, "test", probe_value, &after, NULL, 5000);
	blade = lf_item_builder_create_weapon(templates, 120, 7, LF_MOBILE_GENDER_MALE,
	                                      lf_session_get_random(f.session), &error);
	g_assert_no_error(error);
	lf_formulas_calculate_attack(player, LF_ENTITY(enemy), blade, LF_SWING_DIRECTION_DOWN, FALSE, 0.1f,
	                             lf_session_get_random(f.session), &result);
	g_assert_cmpuint(after.calls, ==, 1);
	g_assert_cmpfloat_with_epsilon(after.seen, before.seen - lf_formulas_weapon_to_hit(7) +
	                               lf_formulas_weapon_to_hit(7) * 0.3, 1e-6);
	/* switched off: the classic chance */
	g_assert_true(lf_mod_settings_set_text(settings, "roleplay-realism", "weapon-materials", "false", &error));
	lf_formulas_calculate_attack(player, LF_ENTITY(enemy), blade, LF_SWING_DIRECTION_DOWN, FALSE, 0.1f,
	                             lf_session_get_random(f.session), &result);
	g_assert_cmpfloat(after.seen, ==, before.seen);

	/* --- archery: a quick draw misses more and hurts less --- */
	lf_hook_bus_connect_full(hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, "test", probe_value, &force, NULL, -5000);
	lf_hook_bus_connect_full(hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, "test", probe_value, &dealt, NULL, 5000);
	bow = lf_item_builder_create_weapon(templates, 129, 0, LF_MOBILE_GENDER_MALE,
	                                    lf_session_get_random(f.session), &error);
	g_assert_no_error(error);
	lf_formulas_calculate_attack(player, LF_ENTITY(enemy), bow, LF_SWING_DIRECTION_DOWN, FALSE, 0.1f,
	                             lf_session_get_random(f.session), &result);
	g_assert_cmpfloat(after.seen, ==, before.seen - 40.0);
	g_assert_cmpfloat(dealt.seen, ==, 10.0);   /* 80 x 100 / 800 */
	/* a steady draw: +10 to hit, the whole damage */
	lf_formulas_calculate_attack(player, LF_ENTITY(enemy), bow, LF_SWING_DIRECTION_DOWN, FALSE, 1.5f,
	                             lf_session_get_random(f.session), &result);
	g_assert_cmpfloat(after.seen, ==, before.seen + 10.0);
	g_assert_cmpfloat(dealt.seen, ==, 80.0);
	/* held too long: a quarter */
	lf_formulas_calculate_attack(player, LF_ENTITY(enemy), bow, LF_SWING_DIRECTION_DOWN, FALSE, 9.5f,
	                             lf_session_get_random(f.session), &result);
	g_assert_cmpfloat(dealt.seen, ==, 20.0);
	lf_hook_bus_disconnect_owner(hooks, "test");

	/* --- encumbrance: twice the weight carried slows and tires --- */
	speed = lf_entity_get_attribute(player, LF_ATTRIBUTE_SPEED);
	for (i = 0; i < 400 && lf_item_collection_get_weight(lf_entity_get_items(player)) <=
	                       (gdouble)lf_formulas_max_encumbrance(lf_entity_get_attribute(player,
	                                                                                     LF_ATTRIBUTE_STRENGTH));
	     i++) {
		g_autoptr(LfItem) heavy = NULL;

		heavy = lf_item_builder_create_weapon(templates, 122, 0, LF_MOBILE_GENDER_MALE,
		                                      lf_session_get_random(f.session), &error);
		lf_item_collection_add(lf_entity_get_items(player), heavy);
	}
	fatigue = lf_entity_get_fatigue(player);
	lf_effect_manager_magic_round(lf_entity_get_effects(player));
	event = lf_hook_event_new(LF_HOOK_MAGIC_ROUND);
	lf_hook_bus_emit(hooks, event);
	g_object_unref(event);
	/* the effects fold the round's direct modifiers in at their update */
	lf_effect_manager_update(lf_entity_get_effects(player), 0.0);
	/* twice the excess over three quarters: of the permanent Speed and in fatigue */
	{
		gdouble share;
		gdouble over;

		share = MIN(lf_item_collection_get_weight(lf_entity_get_items(player)) /
		            (gdouble)lf_formulas_max_encumbrance(lf_entity_get_permanent_attribute(player,
		                                                                                   LF_ATTRIBUTE_STRENGTH)),
		            1.2);
		over = (share - 0.75) * 2.0;
		g_assert_cmpfloat(over, >, 0.0);
		g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_SPEED), ==,
		                speed - MIN(speed - 2, (gint)floor(lf_entity_get_permanent_attribute(player,
		                                                                                     LF_ATTRIBUTE_SPEED) * over)));
		g_assert_cmpint(lf_entity_get_fatigue(player), ==, fatigue - MIN(fatigue - 100, (gint)floor(over * 100.0)));
	}
	/* the next round clears it when the mod is off */
	g_assert_true(lf_mod_settings_set_text(settings, "roleplay-realism", "encumbrance", "false", &error));
	lf_effect_manager_magic_round(lf_entity_get_effects(player));
	event = lf_hook_event_new(LF_HOOK_MAGIC_ROUND);
	lf_hook_bus_emit(hooks, event);
	g_object_unref(event);
	lf_effect_manager_update(lf_entity_get_effects(player), 0.0);
	g_assert_cmpint(lf_entity_get_attribute(player, LF_ATTRIBUTE_SPEED), ==, speed);
	lf_item_collection_clear(lf_entity_get_items(player));

	/* --- climbing: never with a weapon in hand --- */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_CLIMB);
	g_assert_nonnull(event);
	g_assert_cmpint(lf_formula_hooks_finish_int(event, 70), ==, 70);
	sword = lf_item_builder_create_weapon(templates, 120, 0, LF_MOBILE_GENDER_MALE,
	                                      lf_session_get_random(f.session), &error);
	lf_item_collection_add(lf_entity_get_items(player), sword);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), sword, NULL), ==,
	                LF_EQUIP_SLOT_RIGHT_HAND);
	lf_player_set_weapon_ready(LF_PLAYER(player), TRUE);
	g_assert_cmpint(lf_formula_hooks_finish_int(lf_formula_hooks_begin(LF_HOOK_FORMULA_CLIMB), 70), ==, 0);
	lf_player_set_weapon_ready(LF_PLAYER(player), FALSE);
	g_assert_cmpint(lf_formula_hooks_finish_int(lf_formula_hooks_begin(LF_HOOK_FORMULA_CLIMB), 70), ==, 70);

	/* --- bandaging: Medical / 3 back, one bandage off the stack --- */
	bandage = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2,
	                      lf_item_template_table_get_group(templates, 249, &i) == LF_ITEM_GROUP_USELESS_ITEMS2
	                      ? i : 0, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(bandage), ==, 249);
	lf_item_set_stack_count(bandage, 3);
	lf_item_collection_add(lf_entity_get_items(player), bandage);
	lf_entity_set_skill(player, LF_SKILL_MEDICAL, 45);
	health = lf_entity_get_max_health(player) - 30;
	lf_entity_set_health(player, health);
	g_assert_cmpstr(lf_player_actions_use_item(f.session, bandage, &error), ==, "mod");
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_health(player), ==,
	                health + MIN(15, (gint)(lf_entity_get_max_health(player) * 0.4)));
	g_assert_cmpint(lf_item_get_stack_count(bandage), ==, 2);
	/* off: the classic "cannot use" */
	g_assert_true(lf_mod_settings_set_text(settings, "roleplay-realism", "bandaging", "false", &error));
	g_assert_null(lf_player_actions_use_item(f.session, bandage, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- the new items turn up in a pile at the chance set --- */
	g_assert_true(lf_mod_settings_set_text(settings, "roleplay-realism", "item-chance", "100", &error));
	{
		g_autoptr(LfContainer) pile = NULL;
		g_autoptr(LfHookEvent) loot = NULL;
		gfloat position[3] = { 0.0f, 0.0f, 0.0f };
		gboolean found;
		guint k;

		pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 901, position);
		loot = lf_hook_event_new(LF_HOOK_LOOT_GENERATED);
		lf_hook_event_set_subject(loot, G_OBJECT(pile));
		lf_hook_event_set_string(loot, "kind", "random-treasure");
		lf_hook_event_set_int(loot, "mobile-id", -1);
		lf_hook_bus_emit(hooks, loot);
		found = FALSE;
		for (k = 0; k < lf_item_collection_get_count(lf_container_get_items(pile)); k++)
			found = found || lf_item_template_table_is_custom(templates,
			        lf_item_get_template_index(lf_item_collection_get_item(lf_container_get_items(pile), k)));
		g_assert_true(found);
	}
	rules_teardown(&f);
}

/* Unleveled Loot: the material no longer follows the level */
static void
test_unleveled_loot(void)
{
	static const gchar *const enabled[] = { "unleveled-loot", NULL };
	RulesFx f;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	LfModSettings *settings;
	gdouble low;
	gdouble high;
	gdouble classic_low;
	gdouble classic_high;
	guint iron;
	gint i;

	if (!rules_setup(&f, enabled))
		return;
	settings = lf_mod_host_get_settings(f.host);
	random = lf_random_new(21);
	/* the classic roll first, for the contrast */
	lf_formula_hooks_install(NULL);
	classic_low = 0.0;
	classic_high = 0.0;
	for (i = 0; i < 2000; i++) {
		classic_low += lf_formulas_random_weapon_material(1, random);
		classic_high += lf_formulas_random_weapon_material(30, random);
	}
	lf_formula_hooks_install(f.world.hooks);
	low = 0.0;
	high = 0.0;
	for (i = 0; i < 2000; i++) {
		low += lf_formulas_random_weapon_material(1, random);
		high += lf_formulas_random_weapon_material(30, random);
	}
	/* classic: level 30 rolls far better metal; unleveled: the same odds */
	g_assert_cmpfloat(classic_high / 2000.0, >, classic_low / 2000.0 + 1.0);
	g_assert_cmpfloat(fabs(high - low) / 2000.0, <, 0.15);
	/* armour: leather, chain or plate, whatever the level */
	for (i = 0; i < 200; i++) {
		gint armor;

		armor = lf_formulas_random_armor_material(40, random);
		g_assert_true(armor == 0 || armor == 0x0100 || (armor >= 0x0200 && armor < 0x020a));
	}
	/* the swap: no iron ever drops */
	g_assert_true(lf_mod_settings_set_text(settings, "unleveled-loot", "switch-from", "iron", &error));
	g_assert_true(lf_mod_settings_set_text(settings, "unleveled-loot", "switch-to", "silver", &error));
	g_assert_no_error(error);
	iron = 0;
	for (i = 0; i < 500; i++)
		iron += lf_formulas_random_weapon_material(1, random) == 0 ? 1 : 0;
	g_assert_cmpuint(iron, ==, 0);
	rules_teardown(&f);
}

/* the physical combat overhaul: armour soaks instead of dodging */
/* a beast's attack (or the player's when @enemy is NULL) until one lands */
static void
beast_hit(
	RulesFx        *f,
	LfEnemy        *enemy,
	LfEntity       *player,
	LfAttackResult *result
){
	guint tries;

	for (tries = 0; tries < 200; tries++) {
		if (enemy != NULL)
			lf_formulas_calculate_attack(LF_ENTITY(enemy), player, NULL, LF_SWING_DIRECTION_NONE, FALSE, 0.0f,
			                             lf_session_get_random(f->session), result);
		else
			lf_formulas_calculate_attack(player, LF_ENTITY(f->target), NULL, LF_SWING_DIRECTION_DOWN, FALSE,
			                             0.0f, lf_session_get_random(f->session), result);
		if (result->hit)
			return;
	}
	g_assert_not_reached();
}

static void
test_physical_combat(void)
{
	static const gchar *const enabled[] = { "physical-combat", NULL };
	RulesFx f;
	g_autoptr(GError) error = NULL;
	LfAttackResult result;
	LfEnemy *enemy;
	LfEntity *player;
	Probe sure = { 100.0, 0.0, 0, 0 };
	Probe force = { 100.0, 0.0, 0, 0 };
	Probe dealt = { -1.0, 0.0, 0, 0 };
	gint part;

	if (!rules_setup(&f, enabled))
		return;
	player = rules_player(&f);
	enemy = rules_spawn(&f, 0);
	f.target = enemy;
	/* every part at 40: an armour bonus of 60 */
	for (part = 0; part < LF_BODY_PART_COUNT; part++)
		lf_entity_set_armor_value(player, (LfBodyPart)part, 40);

	/* the player's armour no longer counts against being hit; a beast's does */
	g_assert_cmpint(lf_formulas_armor_to_hit(player, LF_BODY_PART_CHEST), ==, 100);
	g_assert_cmpint(lf_formulas_armor_to_hit(LF_ENTITY(enemy), LF_BODY_PART_CHEST), ==,
	                lf_entity_get_armor_value(LF_ENTITY(enemy), LF_BODY_PART_CHEST));

	/* a beast's 100 against the player: 60 x 0.5 hundredths soaked -> 70 */
	lf_hook_bus_connect(f.world.hooks, LF_HOOK_FORMULA_TO_HIT, probe_value, &sure, NULL, 5000);
	lf_hook_bus_connect(f.world.hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, probe_value, &force, NULL, -5000);
	lf_hook_bus_connect(f.world.hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, probe_value, &dealt, NULL, 5000);
	beast_hit(&f, enemy, player, &result);
	g_assert_true(result.hit);
	g_assert_cmpint(force.armor, ==, 40);
	g_assert_cmpfloat(dealt.seen, ==, 70.0);
	g_assert_cmpint(result.damage, ==, 70);
	/* the most soaked: 0.75 by default */
	for (part = 0; part < LF_BODY_PART_COUNT; part++)
		lf_entity_set_armor_value(player, (LfBodyPart)part, -100);
	beast_hit(&f, enemy, player, &result);
	g_assert_cmpint(result.damage, ==, 25);
	/* the player's blow on a beast: its hide soaks nothing */
	beast_hit(&f, NULL, player, &result);
	g_assert_cmpint(result.damage, ==, 100);
	/* a setting change applies at the next blow */
	g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(f.host), "physical-combat", "max-soak", "0.5",
	                                       &error));
	beast_hit(&f, enemy, player, &result);
	g_assert_cmpint(result.damage, ==, 50);
	rules_teardown(&f);
}

/* records the maximum health of the entity just spawned */
typedef struct {
	gint  max_health;
	guint calls;
} Spawned;

static gboolean
spawned_health(
	LfHookEvent *event,
	gpointer     user_data
){
	Spawned *spawned;

	spawned = (Spawned *)user_data;
	spawned->calls++;
	spawned->max_health = lf_entity_get_max_health(LF_ENTITY(lf_hook_event_get_subject(event)));
	return FALSE;
}

/* DFO's balance: the place's threat and no kill from full health */
static void
test_dfo_balance(void)
{
	static const gint tier[] = { 9, 9, 6, 5, 15, 4, 4, 13, 14, 10, 7, 6, 5, 8, 18, 11, 18, 5, 3 };
	static const gchar *const enabled[] = { "dfo-balance", NULL };
	RulesFx f;
	g_autoptr(GError) error = NULL;
	LfEnemy *mage;
	LfEnemy *rat;
	LfEntity *player;
	LfLocation *location;
	gdouble veteran;
	gint type;
	gint applied;

	if (!rules_setup(&f, enabled))
		return;
	player = rules_player(&f);

	/* --- full guard: one blow from full health leaves 1 --- */
	rat = rules_spawn(&f, 0);
	lf_entity_set_health(player, lf_entity_get_max_health(player));
	applied = lf_entity_damage(player, 9999, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rat));
	g_assert_cmpint(lf_entity_get_health(player), ==, 1);
	g_assert_cmpint(applied, ==, lf_entity_get_max_health(player) - 1);
	/* the next blow kills as it always has (not from full health) */
	lf_entity_set_health(player, lf_entity_get_max_health(player) - 1);
	lf_entity_damage(player, 9999, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rat));
	g_assert_true(lf_entity_is_dead(player) || lf_entity_get_health(player) <= 0);
	/* a fall is no blow */
	lf_entity_set_health(player, lf_entity_get_max_health(player));

	/* --- the place: a class foe spawned here takes the place's health --- */
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f.session)), ==, LF_SPACE_DUNGEON);
	location = lf_world_get_location(lf_session_get_world(f.session));
	type = (gint)lf_location_get_summary(location)->dungeon_type;
	g_assert_cmpint(type, >=, 0);
	g_assert_cmpint(type, <, (gint)G_N_ELEMENTS(tier));
	veteran = CLAMP((tier[type] - 4) / 14.0, 0.0, 1.0);
	g_assert_cmpfloat(veteran, >, 0.0);
	{
		Spawned before = { 0, 0 };

		/* the health it was spawned with, before the mod's handler */
		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_ENTITY_SPAWNED, "test", spawned_health, &before, NULL, -5000);
		mage = rules_spawn(&f, 128);
		g_assert_cmpuint(before.calls, ==, 1);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==,
		                (gint)floor(before.max_health * (1.0 + veteran) + 0.5));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(mage)), ==, lf_entity_get_max_health(LF_ENTITY(mage)));
		/* with the rule off the next one stands as spawned */
		g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(f.host), "dfo-balance", "place-threat",
		                                       "false", &error));
		mage = rules_spawn(&f, 128);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==, before.max_health);
		g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(f.host), "dfo-balance", "place-threat",
		                                       "true", &error));
		/* a rat stays a rat: its level is under the share's floor */
		rat = rules_spawn(&f, 0);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(rat)), ==, before.max_health);
		lf_hook_bus_disconnect_owner(f.world.hooks, "test");
	}
	/* its blows: a quarter of the veteran more damage, ten of it to hit */
	{
		Probe force = { 100.0, 0.0, 0, 0 };
		Probe dealt = { -1.0, 0.0, 0, 0 };
		Probe aim = { 50.0, 0.0, 0, 0 };
		Probe aimed = { -1.0, 0.0, 0, 0 };
		LfAttackResult result;

		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_FORMULA_TO_HIT, "test", probe_value, &aim, NULL, -5000);
		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_FORMULA_TO_HIT, "test", probe_value, &aimed, NULL, 5000);
		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, "test", probe_value, &force, NULL,
		                         -5000);
		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_FORMULA_ATTACK_DAMAGE, "test", probe_value, &dealt, NULL,
		                         5000);
		lf_entity_set_health(player, lf_entity_get_max_health(player));
		beast_hit(&f, mage, player, &result);
		g_assert_cmpuint(aimed.calls, >=, 1);
		g_assert_cmpfloat(aimed.seen, ==, 50.0 + floor(10.0 * veteran + 0.5));
		g_assert_cmpfloat(dealt.seen, ==, floor(100.0 * (1.0 + 0.25 * veteran) + 0.5));
		lf_hook_bus_disconnect_owner(f.world.hooks, "test");
	}
	/* --- M11 integration (U11.6): the Master Skills floor.  With the
	 * softcap (U11.4) the player's best skill past 100 sets a floor under
	 * the place's veteran: a skill at 200 is a whole veteran --- */
	{
		Spawned before = { 0, 0 };

		lf_hook_bus_connect_full(f.world.hooks, LF_HOOK_ENTITY_SPAWNED, "test", spawned_health, &before, NULL, -5000);
		/* softcap off: a skill cannot pass 100, the place decides */
		lf_entity_set_skill(player, LF_SKILL_LONG_BLADE, 100);
		mage = rules_spawn(&f, 128);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==,
		                (gint)floor(before.max_health * (1.0 + veteran) + 0.5));
		g_object_set(f.world.config, "progression-softcap", TRUE, NULL);
		g_assert_true(lf_player_get_softcap(LF_PLAYER(player)));
		/* at 150 half a veteran, more than the ruined castle's 2/14 */
		lf_entity_set_skill(player, LF_SKILL_LONG_BLADE, 150);
		mage = rules_spawn(&f, 128);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==,
		                (gint)floor(before.max_health * 1.5 + 0.5));
		/* at the hard cap a whole one; a rat still stays a rat */
		lf_entity_set_skill(player, LF_SKILL_LONG_BLADE, 200);
		mage = rules_spawn(&f, 128);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==, before.max_health * 2);
		rat = rules_spawn(&f, 0);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(rat)), ==, before.max_health);
		/* the setting off: the place alone again */
		g_assert_true(lf_mod_settings_set_text(lf_mod_host_get_settings(f.host), "dfo-balance", "mastery-threat",
		                                       "false", &error));
		g_assert_no_error(error);
		mage = rules_spawn(&f, 128);
		g_assert_cmpint(lf_entity_get_max_health(LF_ENTITY(mage)), ==,
		                (gint)floor(before.max_health * (1.0 + veteran) + 0.5));
		lf_hook_bus_disconnect_owner(f.world.hooks, "test");
	}
	rules_teardown(&f);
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
	g_test_add_func("/builtin-mods/custom-items", test_custom_items);
	g_test_add_func("/builtin-mods/roleplay-realism", test_roleplay_realism);
	g_test_add_func("/builtin-mods/unleveled-loot", test_unleveled_loot);
	g_test_add_func("/builtin-mods/physical-combat", test_physical_combat);
	g_test_add_func("/builtin-mods/dfo-balance", test_dfo_balance);
	return g_test_run();
}
