/*
 * test-action-bars.c - action bars, equipment sets, key bindings (M8, U8.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On a started game of the synthetic world: slots of every kind (a
 * spell, a potion, an equipment set, a macro, an input action) placed,
 * described and used; usability (spell points), counts (bottles), the
 * cast's recovery as the spell cooldown, missing content, the keys of
 * the first bar and its pages, the action-used veto, moves across bars,
 * the save round trip and the refusals of broken states.  Then the
 * binding catalogue: groups and labels, conflicts and every policy
 * written back to the configuration, mod actions, labels and gamepad
 * glyphs, and LfInput's triggered presses and last device.  No real
 * game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LfActionBars *bars;
	LfEntity     *player;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-action-bars", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->bars = lf_action_bars_get_for_session(f->session);
	g_assert_nonnull(f->bars);
	f->player = LF_ENTITY(lf_session_get_player(f->session));
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static void
frames(
	Fx    *f,
	guint  n
){
	guint i;

	for (i = 0; i < n; i++)
		lf_session_step(f->session, 1.0 / 60.0);
}

/* a caster spell in the player's book */
static void
learn_balm(Fx *f)
{
	g_autoptr(LfEffectBundleSettings) balm = NULL;

	balm = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(balm, "Balm");
	lf_effect_bundle_settings_add_effect(balm, "Heal-Health", NULL);
	lf_spellbook_add_spell(lf_entity_get_spellbook(f->player), balm);
}

static LrgActionSlotState
state_of(
	Fx    *f,
	guint  bar,
	guint  index
){
	LrgActionSlotState state;

	lf_action_bars_query(f->bars, bar, index, &state);
	return state;
}

static void
test_spell_slot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	g_autofree gchar *icon = NULL;
	LrgActionSlotState state;
	LfActionSlotKind kind;
	guint i;

	(void)data;
	learn_balm(f);
	g_assert_false(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "Fireball", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "balm", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 0, &kind), ==, "Balm");
	g_assert_cmpint(kind, ==, LF_ACTION_SLOT_KIND_SPELL);
	label = lf_action_bars_describe(f->bars, 0, 0, &icon);
	g_assert_cmpstr(label, ==, "Balm");
	g_assert_true(g_str_has_prefix(icon, "spell:"));

	/* not enough spell points: grey */
	g_object_set(f->world.config, "debug-unlimited-magicka", FALSE, NULL);
	lf_entity_set_magicka(f->player, 0);
	state = state_of(f, 0, 0);
	g_assert_true(state.available);
	g_assert_false(state.usable);
	g_assert_false(lf_action_bars_use(f->bars, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* with the points: the cast, then its recovery */
	g_object_set(f->world.config, "debug-unlimited-magicka", TRUE, NULL);
	g_assert_true(state_of(f, 0, 0).usable);
	g_assert_true(lf_action_bars_use(f->bars, 0, 0, &error));
	g_assert_no_error(error);
	state = state_of(f, 0, 0);
	g_assert_false(state.usable);
	g_assert_cmpfloat(state.cooldown_remaining, >, 0.0);
	g_assert_cmpfloat_with_epsilon(state.cooldown_duration, LF_PLAYER_ACTIONS_CAST_SECONDS, 1e-9);
	g_assert_cmpfloat(lrg_action_slot_state_get_cooldown_fraction(&state), >, 0.9);
	g_assert_false(lf_action_bars_use(f->bars, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	for (i = 0; i < 120 && !state_of(f, 0, 0).usable; i++)
		frames(f, 1);
	g_assert_true(state_of(f, 0, 0).usable);
	g_assert_cmpfloat(lf_action_bars_get_cooldown(f->bars, "spell", NULL), ==, 0.0);

	/* a spell forgotten: the kept label, unusable */
	lf_spellbook_clear(lf_entity_get_spellbook(f->player));
	state = state_of(f, 0, 0);
	g_assert_false(state.available);
	g_clear_pointer(&label, g_free);
	label = lf_action_bars_describe(f->bars, 0, 0, NULL);
	g_assert_cmpstr(label, ==, "Balm");
	g_assert_false(lf_action_bars_use(f->bars, 0, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_item_slot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *uid = NULL;
	LrgActionSlotState state;

	(void)data;
	random = lf_random_new(3);
	potion = lf_potion_create_random(lf_effect_manager_get_registry(lf_entity_get_effects(f->player)),
	                                 lf_session_get_item_templates(f->session), random, &error);
	g_assert_no_error(error);
	lf_item_set_stack_count(potion, 2);
	lf_item_collection_add(lf_entity_get_items(f->player), potion);
	uid = g_strdup_printf("#%" G_GUINT64_FORMAT, lf_item_get_uid(potion));
	g_assert_true(lf_action_bars_place(f->bars, 1, 4, LF_ACTION_SLOT_KIND_ITEM, uid, &error));
	g_assert_no_error(error);
	state = state_of(f, 1, 4);
	g_assert_true(state.usable);
	g_assert_cmpint(state.count, ==, 2);
	g_assert_true(lf_action_bars_use(f->bars, 1, 4, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(f, 1, 4).count, ==, 1);
	g_assert_true(lf_action_bars_use(f->bars, 1, 4, &error));
	g_assert_no_error(error);
	state = state_of(f, 1, 4);
	g_assert_false(state.available);
	g_assert_cmpint(state.count, ==, 0);
	g_assert_false(lf_action_bars_use(f->bars, 1, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_action_bars_place(f->bars, 0, 1, LF_ACTION_SLOT_KIND_ITEM, "999999", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_equipment_sets(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(LfEquipmentSets) copy = lf_equipment_sets_new();
	LfEquipmentSets *sets;
	LfEquipmentSet *set;
	LfEquipTable *table;
	LfItem *worn;
	gint slot;
	guint equipped;
	guint missing;

	(void)data;
	sets = lf_action_bars_get_equipment_sets(f->bars);
	table = lf_entity_get_equipment(f->player);
	worn = NULL;
	for (slot = 0; slot < LF_EQUIP_SLOT_COUNT && worn == NULL; slot++)
		worn = lf_equip_table_get_item(table, (LfEquipSlot)slot);
	/* the quick character starts dressed (asserted, so the case runs) */
	g_assert_nonnull(worn);
	set = lf_equipment_sets_save_current(sets, f->player, " Travel ", "spell:2", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_equipment_set_get_name(set), ==, "Travel");
	g_assert_cmpuint(lf_equipment_set_get_count(set), >, 0);
	g_assert_null(lf_equipment_sets_save_current(sets, f->player, "", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_equipment_sets_is_worn(sets, "travel", f->player));

	g_assert_true(lf_action_bars_place(f->bars, 0, 2, LF_ACTION_SLOT_KIND_EQUIPMENT_SET, "TRAVEL", &error));
	g_assert_no_error(error);
	g_assert_true(state_of(f, 0, 2).active);
	lf_equip_table_unequip(table, worn);
	g_assert_false(state_of(f, 0, 2).active);
	g_assert_true(lf_action_bars_use(f->bars, 0, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_equip_table_get_slot(table, worn), !=, LF_EQUIP_SLOT_NONE);
	g_assert_true(state_of(f, 0, 2).active);
	g_assert_true(lf_equipment_sets_equip(sets, "Travel", f->player, &equipped, &missing, &error));
	g_assert_cmpuint(equipped, ==, 0);
	g_assert_cmpuint(missing, ==, 0);

	/* rename, the state round trip, refusals */
	g_assert_true(lf_equipment_sets_rename(sets, "Travel", "Road", &error));
	g_assert_no_error(error);
	g_assert_null(lf_equipment_sets_find(sets, "Travel"));
	state = lf_equipment_sets_save_state(sets);
	g_assert_true(lf_equipment_sets_restore_state(copy, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_equipment_set_get_count(lf_equipment_sets_find(copy, "road")), ==,
	                 lf_equipment_set_get_count(lf_equipment_sets_find(sets, "road")));
	bad = g_variant_ref_sink(g_variant_new_parsed("[('A', '', [(99, uint64 1)])]"));
	g_assert_false(lf_equipment_sets_restore_state(copy, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_nonnull(lf_equipment_sets_find(copy, "road"));
	g_assert_false(lf_equipment_sets_equip(sets, "nothing", f->player, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_true(lf_equipment_sets_remove(sets, "road"));
	g_assert_false(state_of(f, 0, 2).available);
}

static void
test_macro_and_action_slots(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfInput) input = NULL;
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	LfUserMacro *macro;
	guint i;

	(void)data;
	runner = lf_macro_runner_get_for_session(f->session);
	macro = lf_user_macro_book_create(lf_macro_runner_get_book(runner), LF_USER_MACRO_SCOPE_CHARACTER, "Wait",
	                                  "spell:9", "/wait 10", NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_action_bars_place(f->bars, 0, 5, LF_ACTION_SLOT_KIND_MACRO, "wait", &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 5, NULL), ==, lf_user_macro_get_id(macro));
	g_assert_false(state_of(f, 0, 5).active);

	/* its key starts it, the key again stops it (other keys stop it too) */
	g_assert_true(lf_action_bars_handle_action(f->bars, "action-bar-1-6"));
	frames(f, 2);
	g_assert_true(state_of(f, 0, 5).active);
	g_assert_cmpuint(lf_macro_runner_cancel_on_input(runner, "action-bar-1-6"), ==, 0);
	g_assert_true(lf_action_bars_handle_action(f->bars, "action-bar-1-6"));
	frames(f, 2);
	g_assert_false(state_of(f, 0, 5).active);

	/* an action: needs the game's input; then it is pressed next poll */
	g_assert_true(lf_action_bars_place(f->bars, 0, 6, LF_ACTION_SLOT_KIND_ACTION, "jump", &error));
	g_assert_no_error(error);
	g_assert_false(state_of(f, 0, 6).usable);
	g_assert_false(lf_action_bars_use(f->bars, 0, 6, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_action_bars_place(f->bars, 0, 7, LF_ACTION_SLOT_KIND_ACTION, "action-bar-1-1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	input = lf_input_new(f->world.config, NULL);
	lf_input_set_reader(input, NULL, NULL, NULL);
	lf_action_bars_set_input(f->bars, input);
	g_assert_true(state_of(f, 0, 6).usable);
	g_assert_true(lf_action_bars_use(f->bars, 0, 6, &error));
	g_assert_no_error(error);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "jump"));
	lf_input_poll(input);
	g_assert_false(lf_input_was_pressed(input, "jump"));

	/* bars beyond ui.action-bar-count ignore their keys; disabled bars all */
	g_object_set(f->world.config, "ui-action-bar-count", 1, NULL);
	g_assert_false(lf_action_bars_handle_action(f->bars, "action-bar-2-1"));
	g_assert_false(lf_action_bars_is_shown(f->bars, 1));
	g_assert_true(lf_action_bars_is_shown(f->bars, 0));
	g_object_set(f->world.config, "ui-action-bars", FALSE, NULL);
	g_assert_false(lf_action_bars_handle_action(f->bars, "action-bar-1-6"));
	g_assert_false(lf_action_bars_is_shown(f->bars, 0));
	(void)i;
}

static gboolean
deny_spells(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "spell") == 0)
		lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	return FALSE;
}

static void
test_pages_moves_and_veto(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LrgActionBar *main_bar;
	guint bar;
	guint index;

	(void)data;
	learn_balm(f);
	g_object_set(f->world.config, "ui-action-bar-pages", 3, "debug-unlimited-magicka", TRUE, NULL);
	main_bar = LRG_ACTION_BAR(lf_action_bars_get_bar(f->bars, 0));
	g_assert_true(lf_action_bars_handle_action(f->bars, "action-bar-page-next"));
	g_assert_cmpuint(lrg_action_bar_get_page(main_bar), ==, 1);
	g_assert_true(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_action_bars_turn_page(f->bars, 0, TRUE), ==, 2);
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 0, NULL));
	/* three pages: the next wraps to the first, the previous to the last */
	g_assert_cmpuint(lf_action_bars_turn_page(f->bars, 0, TRUE), ==, 0);
	g_assert_cmpuint(lf_action_bars_turn_page(f->bars, 0, FALSE), ==, 2);
	g_assert_true(lf_action_bars_handle_action(f->bars, "action-bar-page-previous"));
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 0, NULL), ==, "Balm");

	/* across bars, swapping */
	g_assert_true(lf_action_bars_move(f->bars, 0, 0, 3, 11));
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 0, NULL));
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 3, 11, NULL), ==, "Balm");
	g_assert_false(lf_action_bars_move(f->bars, 0, 0, 9, 0));
	g_assert_true(lf_action_bars_clear_slot(f->bars, 3, 11));
	g_assert_false(lf_action_bars_clear_slot(f->bars, 3, 11));

	/* a mod denies spells */
	g_assert_true(lf_action_bars_place(f->bars, 2, 0, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	lf_hook_bus_connect_full(lf_session_get_hooks(f->session), LF_HOOK_ACTION_USED, "test", deny_spells, NULL,
	                         NULL, 0);
	g_assert_false(lf_action_bars_use(f->bars, 2, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_spell_cast_is_casting(lf_session_get_spell_cast(f->session)));

	/* names of the slots' actions */
	g_assert_true(lf_action_bars_parse_action_name("action-bar-6-12", &bar, &index));
	g_assert_cmpuint(bar, ==, 5);
	g_assert_cmpuint(index, ==, 11);
	g_assert_false(lf_action_bars_parse_action_name("action-bar-7-1", NULL, NULL));
	g_assert_false(lf_action_bars_parse_action_name("action-bar-1-13", NULL, NULL));
	g_assert_false(lf_action_bars_parse_action_name("action-bar-1", NULL, NULL));
	g_assert_false(lf_action_bars_use(f->bars, 5, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_save_round_trip(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) bad = NULL;
	LfSaveGame *save;
	LrgActionBar *main_bar;

	(void)data;
	learn_balm(f);
	save = lf_session_get_save_game(f->session);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_ACTION_BARS_SAVE_SECTION), ==, 1);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_EQUIPMENT_SETS_SAVE_SECTION), ==, 1);
	main_bar = LRG_ACTION_BAR(lf_action_bars_get_bar(f->bars, 0));
	g_assert_true(lf_action_bars_place(f->bars, 0, 3, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	lrg_action_bar_set_page(main_bar, 1);
	g_assert_true(lf_action_bars_place(f->bars, 0, 9, LF_ACTION_SLOT_KIND_ACTION, "rest", &error));
	g_assert_nonnull(lf_equipment_sets_save_current(lf_action_bars_get_equipment_sets(f->bars), f->player,
	                                                "Kit", NULL, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_save(save, "bars", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);

	lf_hook_bus_emit_simple(lf_session_get_hooks(f->session), LF_HOOK_NEW_GAME);
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 3, NULL));
	g_assert_cmpuint(lf_equipment_sets_get_count(lf_action_bars_get_equipment_sets(f->bars)), ==, 0);
	g_assert_true(lf_save_game_load(save, "bars", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lrg_action_bar_get_page(main_bar), ==, 1);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 9, NULL), ==, "rest");
	lrg_action_bar_set_page(main_bar, 0);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 3, NULL), ==, "Balm");
	g_assert_nonnull(lf_equipment_sets_find(lf_action_bars_get_equipment_sets(f->bars), "kit"));

	/* broken states change nothing */
	bad = g_variant_ref_sink(g_variant_new_parsed(
		"[(uint32 12, uint32 1, uint32 0, true, [(uint32 0, uint32 40, ('spell', 'x', '', ''))])]"));
	g_assert_false(lf_action_bars_restore_state(f->bars, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 3, NULL), ==, "Balm");
	g_clear_pointer(&bad, g_variant_unref);
	bad = g_variant_ref_sink(g_variant_new_string("bars"));
	g_assert_false(lf_action_bars_restore_state(f->bars, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* a save of format 2 without the U8.3 sections loads with empty bars */
static void
test_old_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *fixture = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *text = NULL;
	gsize length;
	LfSaveGame *save;

	(void)data;
	learn_balm(f);
	g_assert_true(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	save = lf_session_get_save_game(f->session);
	fixture = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", "v2", "wren.yaml", NULL);
	g_assert_true(g_file_get_contents(fixture, &text, &length, &error));
	target = g_build_filename(lf_save_game_get_directory(save), "wren.yaml", NULL);
	g_assert_cmpint(g_mkdir_with_parents(lf_save_game_get_directory(save), 0700), ==, 0);
	g_assert_true(g_file_set_contents(target, text, (gssize)length, &error));
	g_assert_true(lf_save_game_load(save, "wren", &error));
	g_assert_no_error(error);
	/* the sections were not there: what a new character has */
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 0, NULL));
	g_assert_cmpuint(lf_equipment_sets_get_count(lf_action_bars_get_equipment_sets(f->bars)), ==, 0);
}

/* ------------------------------------------------------------------ */
/* the key bindings                                                     */
/* ------------------------------------------------------------------ */

static void
test_key_bindings(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfKeyBindings) bindings = NULL;
	g_auto(GStrv) groups = NULL;
	g_auto(GStrv) bar_actions = NULL;
	g_auto(GStrv) conflicts = NULL;
	g_auto(GStrv) taken = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const fish_keys[] = { "1", "Pause", NULL };
	const gchar * const *keys;

	bindings = lf_key_bindings_new(config);
	groups = lf_key_bindings_get_groups(bindings);
	g_assert_cmpstr(groups[0], ==, "movement");
	g_assert_true(g_strv_contains((const gchar * const *)groups, "action-bars"));
	g_assert_cmpstr(lf_key_bindings_get_group_label(bindings, "action-bars"), ==, "Action bars");
	bar_actions = lf_key_bindings_get_actions(bindings, "action-bars");
	g_assert_cmpuint(g_strv_length(bar_actions), ==, 2 + LF_ACTION_BARS_MAX * LF_ACTION_BAR_SLOTS);
	g_assert_cmpstr(lf_key_bindings_get_label(bindings, "action-bar-2-3"), ==, "Bar 2, button 3");
	g_assert_cmpstr(lf_key_bindings_get_keys(bindings, "action-bar-1-11")[0], ==, "Minus");
	g_assert_null(lf_key_bindings_get_keys(bindings, "action-bar-2-1")[0]);

	/* the item maker (a debug station) shares = with the twelfth button */
	taken = lf_key_bindings_find_conflicts(bindings, "Equal", NULL);
	g_assert_true(g_strv_contains((const gchar * const *)taken, "item-maker"));
	g_assert_true(g_strv_contains((const gchar * const *)taken, "action-bar-1-12"));

	/* refuse, then replace: written to the configuration */
	g_assert_false(lf_key_bindings_bind(bindings, "action-bar-2-1", 0, "W", LF_BINDING_CONFLICT_REFUSE,
	                                    &conflicts, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpstr(conflicts[0], ==, "move-forward");
	g_clear_pointer(&conflicts, g_strfreev);
	g_assert_true(lf_key_bindings_bind(bindings, "action-bar-2-1", 0, "W", LF_BINDING_CONFLICT_REPLACE,
	                                   &conflicts, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_config_get_binding(config, "action-bar-2-1")[0], ==, "W");
	keys = lf_config_get_binding(config, "move-forward");
	g_assert_cmpstr(keys[0], ==, "Up");
	g_assert_null(keys[1]);
	g_clear_pointer(&conflicts, g_strfreev);

	/* swap: the jump key gets the slot's old key */
	g_assert_true(lf_key_bindings_bind(bindings, "action-bar-2-1", 0, "Space", LF_BINDING_CONFLICT_SWAP,
	                                   NULL, &error));
	g_assert_cmpstr(lf_config_get_binding(config, "jump")[0], ==, "W");
	g_assert_false(lf_key_bindings_bind(bindings, "jump", 0, "NoSuchKey", LF_BINDING_CONFLICT_KEEP, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_key_bindings_bind(bindings, "nothing", 0, "K", LF_BINDING_CONFLICT_KEEP, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the options window rebinds behind the catalogue's back: it follows */
	{
		static const gchar *const f9[] = { "F9", NULL };

		lf_config_set_binding(config, "rest", f9);
		g_assert_cmpstr(lf_key_bindings_get_keys(bindings, "rest")[0], ==, "F9");
	}

	/* a mod's action: taken defaults left out, removed with the mod */
	g_assert_true(lf_key_bindings_register_action(bindings, "fishing.cast", "Cast a line", "fishing", fish_keys,
	                                              &error));
	g_assert_no_error(error);
	g_assert_cmpstr(lf_key_bindings_get_keys(bindings, "fishing.cast")[0], ==, "Pause");
	g_assert_null(lf_key_bindings_get_keys(bindings, "fishing.cast")[1]);
	g_assert_cmpstr(lf_config_get_binding(config, "fishing.cast")[0], ==, "Pause");
	g_assert_false(lf_key_bindings_register_action(bindings, "fishing.cast", NULL, "fishing", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_false(lf_key_bindings_register_action(bindings, "bad id", NULL, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_key_bindings_remove_owner(bindings, "fishing"), ==, 1);
	g_assert_null(lf_key_bindings_get_label(bindings, "fishing.cast"));
	g_assert_true(lf_key_bindings_unbind(bindings, "jump", NULL));
	g_assert_null(lf_config_get_binding(config, "jump")[0]);
}

static void
test_key_labels(void)
{
	static const struct {
		const gchar *key;
		const gchar *label;
	} labels[] = {
		{ "1", "1" }, { "q", "Q" }, { "Minus", "-" }, { "Equal", "=" }, { "LeftShift", "Sh" },
		{ "F5", "F5" }, { "KP7", "K7" }, { "MouseLeft", "M1" }, { "PadA", "A" }, { "PadLB", "LB" },
		{ "PadUp", "DU" }, { "PadRightStickLeft", "RSL" }
	};
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfKeyBindings) bindings = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(labels); i++) {
		g_autofree gchar *label = lf_key_bindings_key_label(labels[i].key);

		g_assert_cmpstr(label, ==, labels[i].label);
	}
	g_assert_true(lf_key_bindings_key_is_gamepad("PadB"));
	g_assert_false(lf_key_bindings_key_is_gamepad("B"));
	bindings = lf_key_bindings_new(config);
	g_assert_cmpstr(lf_key_bindings_get_key_for_device(bindings, "ui-back", TRUE), ==, "PadB");
	g_assert_null(lf_key_bindings_get_key_for_device(bindings, "ui-back", FALSE));
	g_assert_cmpstr(lf_key_bindings_get_key_for_device(bindings, "move-forward", FALSE), ==, "W");
}

/* the fake keyboard of the input tests: PadA held, nothing else */
static gboolean
pad_reader(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	(void)user_data;
	return device == LF_INPUT_DEVICE_GAMEPAD && code == GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN;
}

static void
test_input_trigger(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;

	input = lf_input_new(config, NULL);
	lf_input_set_reader(input, pad_reader, NULL, NULL);
	g_assert_cmpint(lf_input_get_last_device(input), ==, LF_INPUT_DEVICE_KEY);
	g_assert_false(lf_input_trigger(input, "no-such-action"));
	g_assert_true(lf_input_trigger(input, "rest"));
	g_assert_true(lf_input_has_action(input, "action-bar-1-1"));
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "rest"));
	g_assert_false(lf_input_is_down(input, "rest"));
	/* PadA (ui-click) went down: the gamepad is the device now */
	g_assert_true(lf_input_was_pressed(input, "ui-click"));
	g_assert_cmpint(lf_input_get_last_device(input), ==, LF_INPUT_DEVICE_GAMEPAD);
	lf_input_poll(input);
	g_assert_false(lf_input_was_pressed(input, "rest"));
	lf_input_set_last_device(input, LF_INPUT_DEVICE_KEY);
	g_assert_cmpint(lf_input_get_last_device(input), ==, LF_INPUT_DEVICE_KEY);
}

static void
test_hook_points(void)
{
	g_assert_cmpint(LF_HOOK_ACTION_USED, ==, LF_HOOK_QUEST_HERALD + 1);
	g_assert_cmpint(LF_HOOK_MACRO_FINISHED, ==, LF_HOOK_ACTION_USED + 1);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_ACTION_USED), ==, "action-used");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_MACRO_FINISHED), ==, "macro-finished");
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ACTION_USED), ==, LF_HOOK_REDUCTION_DECISION);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_MACRO_FINISHED), ==, LF_HOOK_REDUCTION_BROADCAST);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_ACTION_SLOT_KIND, LF_ACTION_SLOT_KIND_EQUIPMENT_SET), ==,
	                "equipment-set");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_KEYBINDINGS), ==, "keybindings");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/action-bars/spell", Fx, NULL, fx_setup, test_spell_slot, fx_teardown);
	g_test_add("/action-bars/item", Fx, NULL, fx_setup, test_item_slot, fx_teardown);
	g_test_add("/action-bars/equipment-sets", Fx, NULL, fx_setup, test_equipment_sets, fx_teardown);
	g_test_add("/action-bars/macro-and-action", Fx, NULL, fx_setup, test_macro_and_action_slots, fx_teardown);
	g_test_add("/action-bars/pages-moves-veto", Fx, NULL, fx_setup, test_pages_moves_and_veto, fx_teardown);
	g_test_add("/action-bars/save", Fx, NULL, fx_setup, test_save_round_trip, fx_teardown);
	g_test_add("/action-bars/old-save", Fx, NULL, fx_setup, test_old_save, fx_teardown);
	g_test_add_func("/action-bars/key-bindings", test_key_bindings);
	g_test_add_func("/action-bars/key-labels", test_key_labels);
	g_test_add_func("/action-bars/input-trigger", test_input_trigger);
	g_test_add_func("/action-bars/hook-points", test_hook_points);

	return g_test_run();
}
