/*
 * test-loot-filter-window.c - the loot filter in the loot window and its editor (M21, U21.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on the synthetic world (plus the synthetic M3
 * data) and an LfUiManager without a GPU, as tests/test-ui-windows.c.  The
 * loot window lists what the filter does not hide, the "Show N" button
 * brings the hidden ones back, rows are tinted in their rule's colour, the
 * editor edits the session's filter live, Save writes a profile and the
 * options, and lf.lootfilter works from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#include <math.h>
#include <string.h>

typedef struct {
	LfTsWorld    world;
	gchar       *saves;
	gchar       *profiles;
	LfSession   *session;
	LfUiManager *ui;
} Win;

static void
win_setup(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	t->profiles = g_build_filename(t->world.root, "loot-filters", NULL);
	g_object_set(t->world.config, "saves-dir", t->saves, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_loot_filter_window_set_profile_dir(t->ui, t->profiles);
}

static void
win_teardown(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_free(t->saves);
	g_free(t->profiles);
	lf_ts_world_teardown(&t->world);
}

static LfUiFrame *
frame_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static void
click(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	g_assert_true(lf_ui_frame_is_visible(frame));
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* presses an editor part */
static void
editor(
	Win         *t,
	const gchar *part
){
	if (!lf_ui_loot_filter_window_click(t->ui, part))
		g_error("the editor has no pressable part %s", part);
}

static const gchar *
button_text(
	Win         *t,
	const gchar *name
){
	return lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, name)));
}

static void
new_game(Win *t)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
}

/* a weapon of the synthetic templates; @tier colours it */
static LfItem *
weapon(
	Win        *t,
	gint        group_index,
	LfItemTier  tier
){
	LfItem *item;

	item = lf_item_new_weapon(lf_session_get_item_templates(t->session), group_index, 0, NULL);
	g_assert_nonnull(item);
	lf_item_set_tier(item, tier);
	return item;
}

/* how many remote rows of the loot window are enabled (hold an item) */
static guint
listed(Win *t)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < 16; i++) {
		g_autofree gchar *name = g_strdup_printf("LootWindowRemoteItem%u", i);
		LfUiFrame *frame;

		frame = lf_ui_manager_get_frame(t->ui, name);
		if (frame != NULL && lf_ui_frame_is_visible(frame) && lf_ui_button_get_enabled(LF_UI_BUTTON(frame)))
			count++;
	}
	return count;
}

/* the colour of a row's first border edge, or FALSE when it is not shown */
static gboolean
edge_color(
	Win    *t,
	guint   row,
	gfloat *rgba
){
	g_autofree gchar *name = g_strdup_printf("LootWindowRemoteItem%uEdge0", row);
	LfUiFrame *frame;

	frame = frame_of(t, name);
	if (!lf_ui_frame_is_visible(frame))
		return FALSE;
	return lf_ui_texture_get_color(LF_UI_TEXTURE(frame), rgba);
}

/* a corpse of: an epic blade, a poor one, a quest piece and gold (the list shows four rows) */
static LfContainer *
make_corpse(
	Win     *t,
	guint64  load_id
){
	g_autoptr(LfContainer) corpse = NULL;
	g_autoptr(LfItem) epic = NULL;
	g_autoptr(LfItem) poor = NULL;
	g_autoptr(LfItem) quest = NULL;
	g_autoptr(LfItem) gold = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	LfItemCollection *items;

	corpse = lf_container_new(LF_CONTAINER_KIND_CORPSE, load_id, position);
	lf_container_set_name(corpse, "Orc");
	items = lf_container_get_items(corpse);
	epic = weapon(t, 4, LF_ITEM_TIER_EPIC);
	poor = weapon(t, 5, LF_ITEM_TIER_POOR);
	quest = weapon(t, 6, LF_ITEM_TIER_POOR);
	lf_item_set_quest_uid(quest, 4);
	gold = lf_item_new_gold(lf_session_get_item_templates(t->session), 30);
	lf_item_collection_add(items, epic);
	lf_item_collection_add(items, poor);
	lf_item_collection_add(items, quest);
	lf_item_collection_add(items, gold);
	lf_loot_system_add(lf_session_get_loot(t->session), corpse);
	return lf_loot_system_find(lf_session_get_loot(t->session), load_id);
}

/* a filter hiding the poor, showing the epic in purple, taking nothing */
static void
set_up_filter(LfLootFilter *filter)
{
	g_autoptr(LfLootRule) epic = NULL;
	g_autoptr(LfLootRule) poor = NULL;

	epic = lf_loot_rule_new("Epic", LF_LOOT_ACTION_SHOW);
	lf_loot_rule_set_tier_range(epic, LF_ITEM_TIER_EPIC, -1);
	lf_loot_rule_set_color(epic, TRUE, 0.64f, 0.21f, 0.93f);
	poor = lf_loot_rule_new("Poor", LF_LOOT_ACTION_HIDE);
	lf_loot_rule_set_tier_range(poor, -1, LF_ITEM_TIER_POOR);
	lf_loot_filter_add_rule(filter, epic);
	lf_loot_filter_add_rule(filter, poor);
	lf_loot_filter_set_enabled(filter, TRUE);
}

/* ------------------------------------------------------------------ */
/* the loot window                                                     */
/* ------------------------------------------------------------------ */

static void
test_loot_window(
	Win           *t,
	gconstpointer  data
){
	LfLootFilter *filter;
	LfContainer *corpse;
	gfloat rgba[4];
	gint gold_before;

	(void)data;
	new_game(t);
	filter = lf_loot_system_get_filter(lf_session_get_loot(t->session));
	corpse = make_corpse(t, 91);

	/* classic: all four rows, no hidden button, the editor's button */
	g_assert_true(lf_ui_windows_open_loot(t->ui, corpse));
	g_assert_cmpuint(listed(t), ==, 4);
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "LootWindowHiddenButton")));
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "LootWindowFilterButton")));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);

	/* filtered: the poor sword is hidden (the quest piece and the gold are kept) */
	set_up_filter(filter);
	gold_before = lf_entity_get_gold(LF_ENTITY(lf_session_get_player(t->session)));
	g_assert_true(lf_ui_windows_open_loot(t->ui, corpse));
	g_assert_cmpuint(listed(t), ==, 3);
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "LootWindowHiddenButton")));
	g_assert_cmpstr(button_text(t, "LootWindowHiddenButton"), ==, "Show 1");

	/* the epic blade is the first row, in its rule's colour; the quest piece is not tinted */
	g_assert_true(edge_color(t, 0, rgba));
	g_assert_cmpfloat_with_epsilon(rgba[0], 0.64f, 0.01);
	g_assert_cmpfloat_with_epsilon(rgba[2], 0.93f, 0.01);
	g_assert_false(edge_color(t, 1, rgba));

	/* "show hidden" lists it and turns into "Hide"; again hides it */
	click(t, "LootWindowHiddenButton");
	g_assert_true(lf_loot_filter_get_show_hidden(filter));
	g_assert_cmpuint(listed(t), ==, 4);
	g_assert_cmpstr(button_text(t, "LootWindowHiddenButton"), ==, "Hide");
	click(t, "LootWindowHiddenButton");
	g_assert_cmpuint(listed(t), ==, 3);

	/* clicking a listed item takes it; "take all" (the icon) takes what the filter allows */
	click(t, "LootWindowRemoteItem0");
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(corpse)), ==, 3);
	click(t, "LootWindowRemoteIcon");
	/* the poor sword stays; the quest piece and the gold went */
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(corpse)), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(t->session))), ==, gold_before + 30);
	g_assert_cmpuint(listed(t), ==, 0);
	g_assert_cmpstr(button_text(t, "LootWindowHiddenButton"), ==, "Show 1");

	/* the hidden item is lootable on demand */
	click(t, "LootWindowHiddenButton");
	g_assert_cmpuint(listed(t), ==, 1);
	click(t, "LootWindowRemoteItem0");
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(corpse)), ==, 0);
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);
}

/* opening a container through the session takes the take rules and may leave nothing to show */
static void
test_open_container(
	Win           *t,
	gconstpointer  data
){
	LfLootFilter *filter;
	LfContainer *corpse;
	g_autoptr(LfLootRule) rule = NULL;
	guint carried;

	(void)data;
	new_game(t);
	filter = lf_loot_system_get_filter(lf_session_get_loot(t->session));
	rule = lf_loot_rule_new("Everything", LF_LOOT_ACTION_TAKE);
	lf_loot_filter_add_rule(filter, rule);
	lf_loot_filter_set_enabled(filter, TRUE);
	corpse = make_corpse(t, 92);
	carried = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(t->session))));

	/* everything is taken on opening: the window does not open, the corpse stays empty */
	lf_session_open_container(t->session, corpse);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(corpse)), ==, 0);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(t->session)))),
	                 ==, carried + 3);

	/* with something left the window opens as usual */
	lf_loot_filter_clear_rules(filter);
	set_up_filter(filter);
	corpse = make_corpse(t, 93);
	lf_session_open_container(t->session, corpse);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);
}

/* ------------------------------------------------------------------ */
/* the editor                                                          */
/* ------------------------------------------------------------------ */

static void
test_editor(
	Win           *t,
	gconstpointer  data
){
	g_autofree gchar *row = NULL;
	g_autofree gchar *profile = NULL;
	LfLootFilter *filter;
	LfContainer *corpse;
	LfLootRule *rule;

	(void)data;
	new_game(t);
	filter = lf_loot_system_get_filter(lf_session_get_loot(t->session));
	corpse = make_corpse(t, 94);

	/* closed: no rows, no status; the loot window's Filter button opens it over the window */
	g_assert_null(lf_ui_loot_filter_window_get_status(t->ui));
	g_assert_false(lf_ui_loot_filter_window_click(t->ui, "Preset"));
	g_assert_true(lf_ui_windows_open_loot(t->ui, corpse));
	click(t, "LootWindowFilterButton");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT_FILTER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_null(lf_ui_loot_filter_window_get_row(t->ui, 0));
	g_assert_cmpstr(button_text(t, "LootFilterWindowEnabled"), ==, "Filter: off");

	/* a preset replaces the rules and turns the filter on; the loot window behind follows */
	editor(t, "Preset");    /* hoarder */
	g_assert_true(lf_loot_filter_get_enabled(filter));
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "hoarder");
	g_assert_cmpint(lf_loot_filter_get_default_action(filter), ==, LF_LOOT_ACTION_TAKE);
	g_assert_nonnull(strstr(lf_ui_loot_filter_window_get_status(t->ui), "Hoarder"));
	row = lf_ui_loot_filter_window_get_row(t->ui, 0);
	g_assert_cmpstr(row, ==, "1. Artifacts: artifact");
	g_clear_pointer(&row, g_free);
	editor(t, "Preset");    /* only valuables */
	editor(t, "Preset");    /* rare and better */
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "rare-and-better");
	g_assert_cmpuint(listed(t), ==, 3);    /* the epic blade in its colour, the quest piece and the gold; the rest is hidden */
	editor(t, "Preset");    /* classic: off */
	g_assert_false(lf_loot_filter_get_enabled(filter));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 0);
	g_assert_cmpuint(listed(t), ==, 4);

	/* the switch, the default and the quick rules */
	editor(t, "Enabled");
	g_assert_true(lf_loot_filter_get_enabled(filter));
	g_assert_cmpstr(button_text(t, "LootFilterWindowEnabled"), ==, "Filter: on");
	editor(t, "Default");    /* show -> hide */
	g_assert_cmpint(lf_loot_filter_get_default_action(filter), ==, LF_LOOT_ACTION_HIDE);
	g_assert_cmpstr(button_text(t, "LootFilterWindowDefault"), ==, "Else: hide");
	g_assert_cmpuint(listed(t), ==, 2);    /* the quest piece and the gold are kept */
	editor(t, "Add");    /* the first quick rule: quest items */
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 1);
	editor(t, "Template");
	editor(t, "Template");
	editor(t, "Template");    /* rare and better */
	g_assert_nonnull(strstr(button_text(t, "LootFilterWindowTemplate"), "Rare and better"));
	editor(t, "Add");
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 2);
	row = lf_ui_loot_filter_window_get_row(t->ui, 1);
	g_assert_cmpstr(row, ==, "2. Rare and better: tier >= rare");
	g_clear_pointer(&row, g_free);

	/* the row's buttons: +, -, the action, the switch, order, delete */
	rule = lf_loot_filter_get_rule(filter, 1);
	editor(t, "Row1More");
	g_assert_cmpint(rule->tier_min, ==, LF_ITEM_TIER_EPIC);
	editor(t, "Row1Less");
	editor(t, "Row1Less");
	g_assert_cmpint(rule->tier_min, ==, LF_ITEM_TIER_UNCOMMON);
	editor(t, "Row1Action");
	g_assert_cmpint(rule->action, ==, LF_LOOT_ACTION_HIDE);
	editor(t, "Row1Toggle");
	g_assert_false(rule->enabled);
	row = lf_ui_loot_filter_window_get_row(t->ui, 1);
	g_assert_nonnull(strstr(row, "(off)"));
	g_clear_pointer(&row, g_free);
	editor(t, "Row1Up");
	g_assert_cmpstr(lf_loot_filter_get_rule(filter, 0)->name, ==, "Rare and better");
	g_assert_false(lf_ui_loot_filter_window_click(t->ui, "Row0Up"));    /* nowhere to go */
	editor(t, "Row0Down");
	g_assert_cmpstr(lf_loot_filter_get_rule(filter, 1)->name, ==, "Rare and better");
	editor(t, "Row1Remove");
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 1);
	editor(t, "Row0More");    /* a quest rule has no threshold */
	g_assert_nonnull(strstr(lf_ui_loot_filter_window_get_status(t->ui), "no threshold"));
	g_assert_false(lf_ui_loot_filter_window_click(t->ui, "Row3Toggle"));    /* an empty row */

	/* gaps: a rule with two thresholds moves both, by the Field button ("heavy and cheap": weight and value) */
	{
		guint i;

		for (i = 0; i < 11; i++)
			editor(t, "Template");
		g_assert_nonnull(strstr(button_text(t, "LootFilterWindowTemplate"), "Heavy and cheap"));
		editor(t, "Add");
		rule = lf_loot_filter_get_rule(filter, 1);
		g_assert_cmpfloat(rule->weight_min, ==, 10.0);
		g_assert_cmpfloat(rule->value_max, ==, 50.0);
		editor(t, "Row1More");    /* the main threshold: the first it has, the weight minimum */
		g_assert_cmpfloat(rule->weight_min, ==, 11.0);
		g_assert_cmpfloat(rule->value_max, ==, 50.0);
		g_assert_cmpstr(button_text(t, "LootFilterWindowField"), ==, "- and + move: main threshold");
		editor(t, "Field");    /* tier minimum: the rule has none */
		g_assert_nonnull(strstr(button_text(t, "LootFilterWindowField"), "tier minimum"));
		editor(t, "Row1More");
		g_assert_nonnull(strstr(lf_ui_loot_filter_window_get_status(t->ui), "no tier minimum"));
		for (i = 0; i < 5; i++)
			editor(t, "Field");    /* value minimum .. value maximum */
		g_assert_nonnull(strstr(button_text(t, "LootFilterWindowField"), "value maximum"));
		editor(t, "Row1More");
		g_assert_cmpfloat(rule->weight_min, ==, 11.0);
		g_assert_cmpfloat(rule->value_max, ==, 60.0);
		editor(t, "Row1Less");
		editor(t, "Row1Less");
		g_assert_cmpfloat(rule->value_max, ==, 40.0);
		editor(t, "Field");    /* round to the main threshold */
		g_assert_cmpstr(button_text(t, "LootFilterWindowField"), ==, "- and + move: main threshold");
		editor(t, "Row1Remove");
		g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 1);
	}

	/* save: the profile file and the options (the config knows the profile) */
	lf_loot_filter_set_name(filter, "Corpse Run");
	editor(t, "Save");
	g_assert_nonnull(strstr(lf_ui_loot_filter_window_get_status(t->ui), "Saved as profile"));
	profile = lf_loot_filter_profile_path(t->profiles, "Corpse Run");
	g_assert_true(g_file_test(profile, G_FILE_TEST_IS_REGULAR));
	{
		g_autofree gchar *name = NULL;
		gboolean enabled;

		g_object_get(t->world.config, "loot-filter-profile", &name, "loot-filter-enabled", &enabled, NULL);
		g_assert_cmpstr(name, ==, "Corpse Run");
		g_assert_true(enabled);
	}

	/* profile: loads the next saved one; with a preset replaced meanwhile it comes back */
	lf_loot_filter_apply_preset(filter, "hoarder");
	editor(t, "Profile");
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "Corpse Run");
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 1);

	/* Close leaves the loot window as it was */
	editor(t, "Close");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT_FILTER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);

	/* the editor opens on its own too, and paginates */
	lf_loot_filter_clear_rules(filter);
	{
		guint i;

		for (i = 0; i < 10; i++) {
			g_autoptr(LfLootRule) more = lf_loot_rule_new("Extra", LF_LOOT_ACTION_SHOW);

			lf_loot_filter_add_rule(filter, more);
		}
	}
	g_assert_true(lf_ui_loot_filter_window_open(t->ui));
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "LootFilterWindowPrevious")));
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "LootFilterWindowNext")));
	editor(t, "Next");
	row = lf_ui_loot_filter_window_get_row(t->ui, 1);
	g_assert_cmpstr(row, ==, "10. Extra: everything");
	g_clear_pointer(&row, g_free);
	g_assert_null(lf_ui_loot_filter_window_get_row(t->ui, 2));
	editor(t, "Close");
}

/* ------------------------------------------------------------------ */
/* configuration                                                       */
/* ------------------------------------------------------------------ */

static void
test_config(
	Win           *t,
	gconstpointer  data
){
	LfLootFilter *filter;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;

	(void)data;
	new_game(t);
	filter = lf_loot_system_get_filter(lf_session_get_loot(t->session));

	/* a plain run is the classic game */
	g_assert_false(lf_loot_filter_get_enabled(filter));
	g_assert_cmpuint(lf_loot_filter_get_rule_count(filter), ==, 0);

	/* the options pick a preset and switch the filter on; a bad profile name keeps the classic one */
	g_object_set(t->world.config, "loot-filter-profile", "valuables", "loot-filter-enabled", TRUE, NULL);
	g_assert_true(lf_loot_filter_get_enabled(filter));
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "valuables");
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*loot filter*nothing-like-it*");
	g_object_set(t->world.config, "loot-filter-profile", "nothing-like-it", NULL);
	g_test_assert_expected_messages();
	g_assert_cmpstr(lf_loot_filter_get_name(filter), ==, "classic");
	g_object_set(t->world.config, "loot-filter-enabled", FALSE, NULL);
	g_assert_false(lf_loot_filter_get_enabled(filter));
}

/* ------------------------------------------------------------------ */
/* the script API                                                      */
/* ------------------------------------------------------------------ */

static void
test_lua(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	LfContainer *corpse;
	static const gchar source[] =
		"assert(not lf.lootfilter.enabled())\n"
		"assert(lf.lootfilter.name() == 'classic')\n"
		"lf.lootfilter.set_enabled(true)\n"
		"assert(lf.lootfilter.enabled())\n"
		"assert(lf.lootfilter.add_rule('name: mod rule\\naction: take\\nwhen:\\n  kinds: [weapon]\\n') == 1)\n"
		"assert(lf.lootfilter.add_rule('name: second\\naction: hide\\n') == 2)\n"
		"assert(lf.lootfilter.add_rule('name: mod rule\\naction: leave\\nwhen:\\n  kinds: [weapon]\\n') == 1)\n"
		"assert(lf.lootfilter.rule_count() == 2)\n"
		"assert(lf.lootfilter.rule_name(1) == 'mod rule' and lf.lootfilter.rule_name(2) == 'second')\n"
		"assert(lf.lootfilter.rule_name(3) == nil)\n"
		"assert(not pcall(lf.lootfilter.add_rule, 'action: nope'))\n"
		"assert(not pcall(lf.lootfilter.add_rule, 'name: x\\nwhen:\\n  tier-min: mythic\\n'))\n"
		"assert(lf.lootfilter.rule_count() == 2)\n"
		"assert(lf.lootfilter.move_rule(2, -1))\n"
		"assert(lf.lootfilter.rule_name(1) == 'second')\n"
		"assert(lf.lootfilter.set_rule_enabled(1, false))\n"
		"assert(not lf.lootfilter.set_rule_enabled(9, false))\n"
		"assert(lf.lootfilter.remove_rule(1))\n"
		"assert(not lf.lootfilter.remove_rule(5))\n"
		"local id = lf.items.container_id(0)\n"
		"assert(lf.lootfilter.default_action() == 'show')\n"
		"lf.lootfilter.set_default_action('take')\n"
		"assert(lf.lootfilter.default_action() == 'take')\n"
		"assert(not pcall(lf.lootfilter.set_default_action, 'bury'))\n"
		"local text = lf.lootfilter.to_yaml()\n"
		"assert(string.find(text, 'mod rule', 1, true))\n"
		"assert(lf.lootfilter.load_yaml(text))\n"
		"assert(not pcall(lf.lootfilter.load_yaml, 'version: 9\\n'))\n"
		"assert(lf.lootfilter.preset('hoarder') and lf.lootfilter.name() == 'hoarder')\n"
		"assert(not lf.lootfilter.preset('nothing'))\n"
		"assert(not pcall(lf.lootfilter.load_profile, 'no-such-profile'))\n"
		"assert(lf.lootfilter.load_profile('valuables'))\n"
		"assert(not lf.lootfilter.show_hidden())\n"
		"lf.lootfilter.set_show_hidden(true)\n"
		"assert(lf.lootfilter.show_hidden())\n"
		"lf.lootfilter.set_show_hidden(false)\n"
		"assert(lf.lootfilter.preset('hoarder'))\n"
		"local before = lf.items.count()\n"
		"assert(lf.lootfilter.apply(id) == 4)\n"
		"assert(lf.items.count() == before + 3)\n"
		"assert(not pcall(lf.lootfilter.apply, '123456'))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend");
		return;
	}
	new_game(t);
	corpse = make_corpse(t, 95);
	g_assert_nonnull(corpse);

	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "lootfilter.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Win, NULL, win_setup, func, win_teardown)
	ADD("/loot-filter-window/loot-window", test_loot_window);
	ADD("/loot-filter-window/open-container", test_open_container);
	ADD("/loot-filter-window/editor", test_editor);
	ADD("/loot-filter-window/config", test_config);
	ADD("/loot-filter-window/lua", test_lua);
#undef ADD
	return g_test_run();
}
