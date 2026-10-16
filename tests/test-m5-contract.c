/*
 * test-m5-contract.c - the stable parts of the M5 contract
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks what every M5 unit codes against and must never drift: hook
 * nicks, numbering and reductions, the new enums and window kinds, the
 * configuration keys and bindings, the session's magic objects (the
 * registry with SPELLS.STD from the user's data, the spell caster, the
 * effect managers knowing the session), starting spells in a new game,
 * the windows' roots, actions and the crafting gate, the item magic
 * properties and their save state, the lf.magic script module in a
 * headless run, and the shared fixtures.  The framework's behaviour is
 * tested in test-magic.c; unit behaviour in the units' own files, so
 * nothing here asserts LF_ERROR_NOT_IMPLEMENTED.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

/* --- hooks --- */

static void
test_hook_nicks_and_reductions(void)
{
	static const struct {
		LfHookPoint      point;
		const gchar     *nick;
		LfHookReduction  reduction;
	} expected[] = {
		{ LF_HOOK_SPELL_CAST, "spell-cast", LF_HOOK_REDUCTION_DECISION },
		{ LF_HOOK_SPELL_HIT, "spell-hit", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_EFFECT_STARTED, "effect-started", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_EFFECT_ENDED, "effect-ended", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_EFFECT_ROUND, "effect-round", LF_HOOK_REDUCTION_BROADCAST },
		{ LF_HOOK_MAGIC_ROUND, "magic-round", LF_HOOK_REDUCTION_BROADCAST },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(expected); i++) {
		gint value;

		g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)expected[i].point), ==,
		                expected[i].nick);
		g_assert_true(lf_enum_from_nick(LF_TYPE_HOOK_POINT, expected[i].nick, &value));
		g_assert_cmpint(value, ==, (gint)expected[i].point);
		g_assert_cmpint(lf_hook_point_get_reduction(expected[i].point), ==,
		                expected[i].reduction);
	}

	/* append-only numbering: M5 points follow video-finished */
	g_assert_cmpint(LF_HOOK_SPELL_CAST, ==, LF_HOOK_VIDEO_FINISHED + 1);
	g_assert_cmpint(LF_HOOK_MAGIC_ROUND + 1, ==, LF_HOOK_QUEST_STARTED);
}

/* --- enums --- */

static void
check_nick(
	GType        type,
	gint         value,
	const gchar *nick
){
	gint parsed;

	g_assert_cmpstr(lf_enum_to_nick(type, value), ==, nick);
	g_assert_true(lf_enum_from_nick(type, nick, &parsed));
	g_assert_cmpint(parsed, ==, value);
}

static void
test_enum_nicks(void)
{
	/* targets and elements are DFU's bit values */
	check_nick(LF_TYPE_EFFECT_TARGET, LF_EFFECT_TARGET_CASTER, "caster");
	check_nick(LF_TYPE_EFFECT_TARGET, LF_EFFECT_TARGET_SINGLE_AT_RANGE, "target-at-range");
	check_nick(LF_TYPE_EFFECT_TARGET, LF_EFFECT_TARGET_AREA_AT_RANGE, "area-at-range");
	g_assert_cmpint(LF_EFFECT_TARGET_AREA_AT_RANGE, ==, 16);
	g_assert_cmpuint(LF_EFFECT_TARGETS_ALL, ==, 31);
	check_nick(LF_TYPE_EFFECT_ELEMENT, LF_EFFECT_ELEMENT_SHOCK, "shock");
	g_assert_cmpint(LF_EFFECT_ELEMENT_MAGIC, ==, 16);
	check_nick(LF_TYPE_RESIST_ELEMENT, LF_RESIST_ELEMENT_DISEASE_OR_POISON, "disease-or-poison");
	check_nick(LF_TYPE_BUNDLE_TYPE, LF_BUNDLE_TYPE_HELD_MAGIC_ITEM, "held-magic-item");
	check_nick(LF_TYPE_MAGIC_STATION, LF_MAGIC_STATION_POTION_MAKER, "potion-maker");
	check_nick(LF_TYPE_PAYLOAD_FLAGS, LF_PAYLOAD_FLAGS_STRIKES, "strikes");
	check_nick(LF_TYPE_ENTITY_EFFECT_FLAGS, LF_ENTITY_EFFECT_FLAGS_SILENCED, "silenced");
	check_nick(LF_TYPE_CONCEALMENT, LF_CONCEALMENT_SHADE_TRUE, "shade-true");
	check_nick(LF_TYPE_EFFECT_MODIFIER, LF_EFFECT_MODIFIER_MAX_MAGICKA, "max-magicka");
	/* the classic numbers enemies and items use */
	check_nick(LF_TYPE_DISEASE, LF_DISEASE_WITCHES_POX, "witches-pox");
	g_assert_cmpint(LF_DISEASE_WIZARD_FEVER, ==, 16);
	check_nick(LF_TYPE_POISON, LF_POISON_NUX_VOMICA, "nux-vomica");
	g_assert_cmpint(LF_POISON_AEGROTAT, ==, 139);
	check_nick(LF_TYPE_LYCANTHROPY, LF_LYCANTHROPY_WEREBOAR, "wereboar");
	check_nick(LF_TYPE_ENCHANTMENT_TYPE, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED, "cast-when-used");
	g_assert_cmpint(LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT, ==, 26);
	check_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_SPELLBOOK, "spellbook");
	check_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM, "use-magic-item");
	g_assert_cmpint(LF_UI_WINDOW_KIND_SPELLBOOK, ==, LF_UI_WINDOW_KIND_OPTIONS + 1);
}

/* --- configuration --- */

static void
test_config(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autofree gchar *spells = NULL;
	g_autofree gchar *yaml = NULL;
	const gchar * const *keys;
	gboolean lighting;
	gboolean unlimited;
	gboolean anywhere;

	config = lf_config_new();
	g_object_get(config, "magic-spells-path", &spells, "enhancements-spell-lighting", &lighting,
	             "debug-unlimited-magicka", &unlimited, "debug-spellmaker-anywhere", &anywhere,
	             NULL);
	g_assert_null(spells);
	g_assert_true(lighting);
	g_assert_false(unlimited);
	g_assert_false(anywhere);

	/* the new section and keys reach the YAML output */
	yaml = lf_config_to_yaml(config);
	g_assert_nonnull(strstr(yaml, "\nmagic:\n"));
	g_assert_nonnull(strstr(yaml, "spells-path"));
	g_assert_nonnull(strstr(yaml, "spellmaker-anywhere"));

	keys = lf_config_get_binding(config, "cast-spell");
	g_assert_nonnull(keys);
	g_assert_cmpstr(keys[0], ==, "Backspace");
	keys = lf_config_get_binding(config, "spellbook");
	g_assert_cmpstr(keys[0], ==, "B");
	keys = lf_config_get_binding(config, "recast-spell");
	g_assert_cmpstr(keys[0], ==, "Q");
	keys = lf_config_get_binding(config, "abort-spell");
	g_assert_cmpstr(keys[0], ==, "X");
	keys = lf_config_get_binding(config, "use-magic-item");
	g_assert_cmpstr(keys[0], ==, "U");
	g_assert_cmpstr(keys[1], ==, "N");
}

/* --- session --- */

static void
test_session_objects(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfMagic *magic;
	LfPlayer *player;

	lf_ts_world_setup(&world);
	lf_tm5_add_m5_data(world.arena2);
	session = lf_ts_world_new_session(&world);

	magic = lf_session_get_magic(session);
	g_assert_true(LF_IS_MAGIC(magic));
	g_assert_true(LF_IS_SPELL_CAST(lf_session_get_spell_cast(session)));
	g_assert_nonnull(lf_magic_get_spells(magic));
	g_assert_cmpuint(lf_spells_std_get_count(lf_magic_get_spells(magic)), ==, LF_TM5_SPELL_COUNT);
	g_assert_nonnull(lf_magic_get_magic_def(magic));
	g_assert_cmpuint(lf_magic_def_get_count(lf_magic_get_magic_def(magic)), ==,
	                 LF_TM5_MAGIC_COUNT);
	g_assert_true(lf_effect_registry_has_key(lf_magic_get_registry(magic),
	                                         LF_EFFECT_KEY_DAMAGE_HEALTH));
	g_assert_nonnull(lf_effect_registry_get_classic_spell(lf_magic_get_registry(magic),
	                                                      LF_TM5_SPELL_BALM));

	/* the player's effects reach the session's registry */
	player = lf_session_get_player(session);
	g_assert_true(lf_effect_manager_get_session(lf_entity_get_effects(LF_ENTITY(player))) ==
	              session);
	g_assert_true(lf_effect_manager_get_registry(lf_entity_get_effects(LF_ENTITY(player))) ==
	              lf_magic_get_registry(magic));
	g_assert_true(lf_effect_manager_get_random(lf_entity_get_effects(LF_ENTITY(player))) ==
	              lf_session_get_random(session));

	/* ticks and explicit rounds run */
	lf_session_step(session, 1.0 / 60.0);
	lf_magic_run_rounds(magic, session, 3);
	g_assert_cmpuint(lf_magic_get_rounds(magic), >=, 3);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* a missing SPELLS.STD degrades: no standard spells, no failure */
static void
test_session_without_spells(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	g_assert_null(lf_magic_get_spells(lf_session_get_magic(session)));
	g_assert_null(lf_magic_get_magic_def(lf_session_get_magic(session)));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_new_game_starting_spells(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellbook *book;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_add_m5_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new();
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	/* the quick-start Spellsword knows the convertible starting spell */
	book = lf_entity_get_spellbook(LF_ENTITY(lf_session_get_player(session)));
	g_assert_cmpuint(lf_spellbook_get_count(book), ==, 1);
	g_assert_cmpint(lf_spellbook_find_standard(book, LF_TM5_SPELL_SPARK), ==, 0);
	g_assert_cmpstr(lf_spellbook_get_spell(book, 0)->name, ==, "Invented Spark");

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- windows --- */

static void
test_windows_installed(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);

	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_SPELLBOOK_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_SPELLMAKER_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_POTION_MAKER_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_ITEM_MAKER_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(ui, LF_UI_ACTIVE_EFFECTS_NAME));

	/* the actions toggle their windows */
	g_assert_true(lf_ui_windows_handle_action(ui, "cast-spell"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_true(lf_ui_windows_handle_action(ui, "spellbook"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_true(lf_ui_windows_handle_action(ui, "use-magic-item"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM));
	g_assert_true(lf_ui_windows_handle_action(ui, "use-magic-item"));
	g_assert_false(lf_ui_windows_any_open(ui));

	/* the crafting stations are gated until M6 */
	g_assert_false(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_false(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	g_object_set(world.config, "debug-spellmaker-anywhere", TRUE, NULL);
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_POTION_MAKER));

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* --- items --- */

static void
test_item_magic_state(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(LfItem) back = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	const gchar *key;
	const gchar *param;

	templates = lf_ti_template_table();
	ring = lf_item_new(templates, LF_ITEM_GROUP_WEAPONS, 0, &error);
	g_assert_no_error(error);
	g_assert_false(lf_item_is_enchanted(ring));
	g_assert_true(lf_item_is_identified(ring));
	g_assert_cmpint(lf_item_get_artifact(ring), ==, -1);
	g_assert_cmpint(lf_item_get_poison(ring), ==, LF_POISON_NONE);

	lf_item_add_custom_enchantment(ring, "Custom-Glow", "bright");
	lf_item_set_custom_name(ring, "Invented Blade");
	lf_item_set_enchantment_points(ring, 300);
	lf_item_set_poison(ring, LF_POISON_ARSENIC);
	lf_item_set_artifact(ring, 1);
	lf_item_set_trapped_soul(ring, 3);
	lf_item_set_identified(ring, FALSE);
	lf_item_set_time_effects_rerolled(ring, 1234);
	g_assert_true(lf_item_is_enchanted(ring));
	g_assert_true(lf_item_is_artifact(ring));
	name = lf_item_get_name(ring);
	g_assert_cmpstr(name, ==, "Invented Blade");

	state = lf_item_save_state(ring);
	back = lf_item_new_from_state(templates, state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_get_custom_enchantment_count(back), ==, 1);
	g_assert_true(lf_item_get_custom_enchantment(back, 0, &key, &param));
	g_assert_cmpstr(key, ==, "Custom-Glow");
	g_assert_cmpstr(param, ==, "bright");
	g_assert_cmpstr(lf_item_get_custom_name(back), ==, "Invented Blade");
	g_assert_cmpint(lf_item_get_enchantment_points(back), ==, 300);
	g_assert_cmpint(lf_item_get_poison(back), ==, LF_POISON_ARSENIC);
	g_assert_cmpint(lf_item_get_artifact(back), ==, 1);
	g_assert_cmpint(lf_item_get_trapped_soul(back), ==, 3);
	g_assert_false(lf_item_is_identified(back));
	g_assert_cmpuint(lf_item_get_time_effects_rerolled(back), ==, 1234);
	lf_item_clear_enchantments(back);
	g_assert_false(lf_item_is_enchanted(back));
}

/* --- headless script --- */

static const gchar magic_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then print('m5 check failed: ' .. what); ok = false end\n"
	"end\n"
	"lf.test.watch('effect-started')\n"
	"lf.test.watch('spell-cast')\n"
	"local done = false\n"
	"function on_tick(ev)\n"
	"  if done then return end\n"
	"  done = true\n"
	"  check(lf.magic.spell_count() == 1, 'starting spell')\n"
	"  check(lf.magic.spell_name(0) == 'Invented Spark', 'spell name')\n"
	"  check(lf.magic.learn(97) == 1, 'learn')\n"
	/* the fixture Balm: Heal-Health 3-3 + 2-2 per 1 on the caster */
	"  check(string.match(lf.magic.spell_effect('Invented Balm', 0), '^Heal%-Health,caster,') ~= nil,\n"
	"        'spell effect key and target')\n"
	"  check(string.match(lf.magic.spell_effect(1, 0), ',3,3,2,2,1$') ~= nil, 'spell effect magnitude')\n"
	"  check(lf.magic.spell_effect(1, 1) == nil, 'one effect')\n"
	"  check(not pcall(lf.magic.spell_effect, 'No Such Spell', 0), 'unknown spell raises')\n"
	"  check(lf.magic.cast('Invented Balm'), 'cast')\n"
	"  check(lf.magic.has_effect('Heal-Health'), 'effect')\n"
	"  check(string.find(lf.magic.active_effects(), 'Heal-Health', 1, true) ~= nil, 'list')\n"
	"  check(lf.test.count('spell-cast') == 1, 'spell-cast hook')\n"
	/* the player's Passive-Specials (U5.2c) starts too */
	"  check(lf.test.count('effect-started') >= 1, 'effect-started hook')\n"
	"  check(lf.magic.register_effect('Script-Glow', 'Glow', '', 'duration,caster'), 'register')\n"
	"  check(lf.magic.ready_spell() == nil, 'nothing ready')\n"
	"  lf.magic.run_rounds(2)\n"
	"  check(not lf.magic.has_effect('Heal-Health'), 'expired')\n"
	"  if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_headless_magic_script(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--unlimited-magicka",
	                        "--frames", "50", "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_add_m5_data(world.arena2);
	script = g_build_filename(world.root, "m5.lua", NULL);
	g_assert_true(g_file_set_contents(script, magic_script, -1, NULL));
	args[7] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

/* --- fixtures --- */

static void
test_fixtures(void)
{
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GBytes) magic_bytes = NULL;
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(GError) error = NULL;
	const LfSpellRecord *spark;
	const LfMagicItemTemplate *ring;

	spells = lf_tm5_spells();
	g_assert_cmpuint(lf_spells_std_get_count(spells), ==, LF_TM5_SPELL_COUNT);
	spark = lf_spells_std_lookup(spells, LF_TM5_SPELL_SPARK);
	g_assert_nonnull(spark);
	g_assert_cmpstr(spark->name, ==, "Invented Spark");
	g_assert_cmpuint(spark->element, ==, 3);
	g_assert_cmpuint(spark->range_type, ==, 2);
	g_assert_cmpint(spark->effects[0].type, ==, 4);
	g_assert_cmpint(spark->effects[0].subtype, ==, 0);
	g_assert_cmpint(spark->effects[1].type, ==, -1);
	g_assert_cmpuint(spark->effects[0].magnitude_base_low, ==, 5);
	g_assert_cmpuint(spark->effects[0].magnitude_level_high, ==, 1);
	g_assert_cmpint(lf_spells_std_lookup(spells, LF_TM5_SPELL_BALM)->effects[0].subtype, ==, 8);

	magic_bytes = lf_tm5_magic_def();
	magic = lf_magic_def_new_from_bytes(magic_bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_magic_def_get_count(magic), ==, LF_TM5_MAGIC_COUNT);
	ring = lf_magic_def_get_template(magic, LF_TM5_MAGIC_RING);
	g_assert_cmpstr(ring->name, ==, "Invented Ring");
	g_assert_cmpint(ring->enchantment_types[0], ==, LF_ENCHANTMENT_TYPE_CAST_WHEN_USED);
	g_assert_cmpint(ring->enchantment_params[0], ==, LF_TM5_SPELL_BALM);
	g_assert_cmpint(ring->enchantment_types[1], ==, -1);
	g_assert_cmpuint(lf_magic_def_get_template(magic, LF_TM5_MAGIC_RELIC)->type, ==,
	                 LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS1);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m5-contract/hooks/nicks-and-reductions", test_hook_nicks_and_reductions);
	g_test_add_func("/m5-contract/enums/nicks", test_enum_nicks);
	g_test_add_func("/m5-contract/config/keys-and-bindings", test_config);
	g_test_add_func("/m5-contract/session/objects", test_session_objects);
	g_test_add_func("/m5-contract/session/without-spells", test_session_without_spells);
	g_test_add_func("/m5-contract/new-game/starting-spells", test_new_game_starting_spells);
	g_test_add_func("/m5-contract/windows/installed", test_windows_installed);
	g_test_add_func("/m5-contract/items/magic-state", test_item_magic_state);
	g_test_add_func("/m5-contract/cli/magic-script", test_headless_magic_script);
	g_test_add_func("/m5-contract/fixtures/readers", test_fixtures);
	return g_test_run();
}
