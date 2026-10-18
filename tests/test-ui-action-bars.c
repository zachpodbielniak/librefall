/*
 * test-ui-action-bars.c - the action bar HUD and its windows (M8, U8.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * On a UI manager without a skin (the 320x200 canvas) over a started
 * game of the synthetic world: the bars shown, hidden behind windows
 * and raised above the macro window; the buttons' labels, keys and
 * gamepad glyphs; dragging content onto a button, between buttons and
 * off the bars; clicks; Shift and the wheel; the cursor assist; spells
 * and items dragged from the spellbook and the inventory; the macro
 * window (typing, a refused body, Save, Delete, Place); the key binding
 * window (a key cell, a conflict answered, quick-bind mode, Delete,
 * Escape).  No real game data.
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
	LfUiManager  *ui;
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
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-action-bars", TRUE,
	             "debug-unlimited-magicka", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->bars = lf_action_bars_get_for_session(f->session);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* one UI frame: the HUD's update, then the layout */
static void
tick(Fx *f)
{
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
	lf_ui_manager_layout(f->ui, 320, 200);
	lf_ui_manager_update(f->ui, 1.0 / 60.0);
}

static void
learn_balm(Fx *f)
{
	g_autoptr(LfEffectBundleSettings) balm = NULL;
	LfEntity *player;

	player = LF_ENTITY(lf_session_get_player(f->session));
	balm = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(balm, "Balm");
	lf_effect_bundle_settings_add_effect(balm, "Heal-Health", NULL);
	lf_spellbook_clear(lf_entity_get_spellbook(player));
	lf_spellbook_add_spell(lf_entity_get_spellbook(player), balm);
}

static void
slot_centre(
	Fx     *f,
	guint   bar,
	guint   index,
	gfloat *x,
	gfloat *y
){
	LfUiRect rect;

	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, bar, index, &rect));
	*x = rect.x + rect.width * 0.5f;
	*y = rect.y + rect.height * 0.5f;
}

static void
test_hud(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfUiRect a;
	LfUiRect b;
	LfUiFrame *root;
	gfloat x;
	gfloat y;
	guint bar;
	guint index;

	(void)data;
	learn_balm(f);
	g_assert_true(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	g_assert_true(lf_action_bars_place(f->bars, 1, 2, LF_ACTION_SLOT_KIND_ACTION, "rest", &error));
	tick(f);

	/* --- the two default bars: the first lowest, centred --- */
	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 0, 0, &a));
	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 1, 0, &b));
	g_assert_cmpfloat(a.y, >, b.y);
	/* the third bar is not shown ("1,2") */
	g_assert_false(lf_ui_action_bars_get_slot_rect(f->ui, 2, 0, &b));
	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 1, 0, &b));
	g_assert_cmpfloat(a.y, >, b.y);
	g_assert_cmpfloat(a.y + a.height, <=, 200.0f);
	g_assert_cmpfloat(a.x, >, 30.0f);
	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 0, 11, &b));
	g_assert_cmpfloat(b.x + b.width, <, 251.0f);
	g_assert_cmpfloat_with_epsilon((a.x + b.x + b.width) * 0.5f, 160.0f, 0.6f);

	text = lf_ui_action_bars_describe_slot(f->ui, 0, 0);
	g_assert_cmpstr(text, ==, "Balm|1||ready");
	g_clear_pointer(&text, g_free);
	text = lf_ui_action_bars_describe_slot(f->ui, 0, 11);
	g_assert_cmpstr(text, ==, "|=||empty");
	g_clear_pointer(&text, g_free);
	text = lf_ui_action_bars_describe_slot(f->ui, 1, 2);
	g_assert_cmpstr(text, ==, "Rest|||grey");
	g_clear_pointer(&text, g_free);

	/* a cast: the cooldown shade */
	g_assert_true(lf_action_bars_use(f->bars, 0, 0, &error));
	tick(f);
	text = lf_ui_action_bars_describe_slot(f->ui, 0, 0);
	g_assert_cmpstr(text, ==, "Balm|1||cooldown");
	g_clear_pointer(&text, g_free);

	/* --- slot_at, the wheel and the cursor assist --- */
	slot_centre(f, 0, 3, &x, &y);
	g_assert_true(lf_ui_action_bars_slot_at(f->ui, x, y, &bar, &index));
	g_assert_cmpuint(bar, ==, 0);
	g_assert_cmpuint(index, ==, 3);
	g_assert_false(lf_ui_action_bars_slot_at(f->ui, 5.0f, 5.0f, NULL, NULL));
	g_assert_true(lf_ui_action_bars_wheel(f->ui, x, y, -1.0f));
	g_assert_cmpuint(lrg_action_bar_get_page(LRG_ACTION_BAR(lf_action_bars_get_bar(f->bars, 0))), ==, 1);
	g_assert_true(lf_ui_action_bars_wheel(f->ui, x, y, 1.0f));
	g_assert_cmpuint(lrg_action_bar_get_page(LRG_ACTION_BAR(lf_action_bars_get_bar(f->bars, 0))), ==, 0);
	g_assert_false(lf_ui_action_bars_wheel(f->ui, 5.0f, 5.0f, 1.0f));
	{
		gfloat sx;
		gfloat sy;

		g_assert_true(lf_ui_action_bars_assist_pointer(f->ui, x + 4.0f, y - 3.0f, &sx, &sy));
		g_assert_cmpfloat(sx, ==, x);
		g_assert_cmpfloat(sy, ==, y);
		g_assert_false(lf_ui_action_bars_assist_pointer(f->ui, 160.0f, 40.0f, &sx, &sy));
		g_assert_cmpfloat(sx, ==, 160.0f);
	}

	/* --- hidden behind a window, raised above the bars' own --- */
	root = lf_ui_manager_get_frame(f->ui, LF_UI_ACTION_BARS_HUD_NAME);
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	g_assert_false(lf_ui_action_bars_get_slot_rect(f->ui, 0, 0, &a));
	lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_assert_true(lf_ui_action_bars_handle_action(f->ui, "macros"));
	tick(f);
	g_assert_true(lf_ui_action_bars_get_slot_rect(f->ui, 0, 0, &a));
	g_assert_cmpint(lf_ui_frame_get_strata(root), ==, LF_UI_STRATA_FULLSCREEN_DIALOG);
	g_assert_true(lf_ui_action_bars_handle_action(f->ui, "macros"));
	tick(f);
	g_assert_cmpint(lf_ui_frame_get_strata(root), ==, LF_UI_STRATA_LOW);

	/* --- off, nothing shows --- */
	g_object_set(f->world.config, "ui-action-bars", FALSE, NULL);
	tick(f);
	g_assert_false(lf_ui_action_bars_get_slot_rect(f->ui, 0, 0, &a));
	g_assert_null(lf_ui_action_bars_describe_slot(f->ui, 0, 0));
}

static void
test_glyphs(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfInput) input = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfKeyBindings *bindings;

	(void)data;
	bindings = lf_key_bindings_get_for_session(f->session);
	g_assert_true(lf_key_bindings_bind(bindings, "action-bar-1-1", 1, "PadX", LF_BINDING_CONFLICT_KEEP, NULL, &error));
	g_assert_no_error(error);
	input = lf_input_new(f->world.config, NULL);
	lf_ui_action_bars_set_input(f->ui, input);
	tick(f);
	text = lf_ui_action_bars_describe_slot(f->ui, 0, 0);
	g_assert_cmpstr(text, ==, "|1||empty");
	g_clear_pointer(&text, g_free);
	lf_input_set_last_device(input, LF_INPUT_DEVICE_GAMEPAD);
	tick(f);
	text = lf_ui_action_bars_describe_slot(f->ui, 0, 0);
	g_assert_cmpstr(text, ==, "|X||empty");
	g_clear_pointer(&text, g_free);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(f->ui, "HudActionBar1Slot1Glyph")));
	/* a button without a gamepad key keeps its keyboard key */
	text = lf_ui_action_bars_describe_slot(f->ui, 0, 1);
	g_assert_cmpstr(text, ==, "|2||empty");
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(f->ui, "HudActionBar1Slot2Glyph")));
}

static void
test_drag_and_click(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) args = NULL;
	LfUiFrame *row;
	gfloat x;
	gfloat y;

	(void)data;
	learn_balm(f);
	tick(f);

	/* --- content dropped on a button, then moved and dragged off --- */
	g_assert_true(lf_ui_action_bars_pick_up(f->ui, LF_ACTION_SLOT_KIND_SPELL, "Balm"));
	g_assert_true(lf_ui_action_bars_is_carrying(f->ui));
	slot_centre(f, 0, 4, &x, &y);
	g_assert_true(lf_ui_action_bars_drop_at(f->ui, x, y));
	g_assert_false(lf_ui_action_bars_is_carrying(f->ui));
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 4, NULL), ==, "Balm");
	g_assert_true(lf_ui_action_bars_pick_up_slot(f->ui, 0, 4));
	slot_centre(f, 1, 7, &x, &y);
	g_assert_true(lf_ui_action_bars_drop_at(f->ui, x, y));
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 4, NULL));
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 1, 7, NULL), ==, "Balm");
	g_assert_true(lf_ui_action_bars_pick_up_slot(f->ui, 1, 7));
	g_assert_false(lf_ui_action_bars_drop_at(f->ui, 160.0f, 50.0f));
	g_assert_null(lf_action_bars_get_kind(f->bars, 1, 7, NULL));
	g_assert_false(lf_ui_action_bars_pick_up_slot(f->ui, 1, 7));

	/* missing content is refused (the message line says why) */
	g_assert_true(lf_ui_action_bars_pick_up(f->ui, LF_ACTION_SLOT_KIND_SPELL, "Nothing"));
	slot_centre(f, 0, 0, &x, &y);
	g_assert_false(lf_ui_action_bars_drop_at(f->ui, x, y));
	g_assert_null(lf_action_bars_get_kind(f->bars, 0, 0, NULL));

	/* Escape lets carried content go */
	g_assert_true(lf_ui_action_bars_pick_up(f->ui, LF_ACTION_SLOT_KIND_SPELL, "Balm"));
	g_assert_true(lf_ui_windows_handle_action(f->ui, "pause"));
	g_assert_false(lf_ui_action_bars_is_carrying(f->ui));
	g_assert_false(lf_ui_windows_any_open(f->ui));

	/* --- a click uses a button --- */
	g_assert_true(lf_action_bars_place(f->bars, 0, 0, LF_ACTION_SLOT_KIND_SPELL, "Balm", &error));
	tick(f);
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(f->ui, "HudActionBar1Slot1")), 0);
	g_assert_true(lf_spell_cast_is_casting(lf_session_get_spell_cast(f->session)));

	/* --- the spellbook's rows drag their spell --- */
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	tick(f);
	row = lf_ui_manager_get_frame(f->ui, "SpellbookWindowSpell0");
	g_assert_nonnull(row);
	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_ui_frame_run_script(row, LF_UI_SCRIPT_ON_DRAG_START, args);
	g_assert_true(lf_ui_action_bars_is_carrying(f->ui));
	tick(f);
	/* the bars are drop targets above the spellbook while it is carried */
	slot_centre(f, 0, 9, &x, &y);
	lf_hook_event_set_double(args, "x", x);
	lf_hook_event_set_double(args, "y", y);
	lf_ui_frame_run_script(row, LF_UI_SCRIPT_ON_DRAG_STOP, args);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 9, NULL), ==, "Balm");
	lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_SPELLBOOK);

	/* --- the inventory's own rows drag their item (a potion carried) --- */
	{
		g_autoptr(LfItem) potion = NULL;
		g_autoptr(LfRandom) random = NULL;
		LfEntity *player;

		player = LF_ENTITY(lf_session_get_player(f->session));
		random = lf_random_new(3);
		potion = lf_potion_create_random(lf_effect_manager_get_registry(lf_entity_get_effects(player)),
		                                 lf_session_get_item_templates(f->session), random, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_entity_get_items(player), potion);
	}
	g_assert_true(lf_ui_windows_open(f->ui, LF_UI_WINDOW_KIND_INVENTORY));
	tick(f);
	/* potions are on the clothing and misc tab */
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(f->ui, LF_UI_INVENTORY_WINDOW_NAME "TabClothingMisc")), 0);
	tick(f);
	row = lf_ui_manager_get_frame(f->ui, LF_UI_INVENTORY_WINDOW_NAME "LocalItem0");
	g_assert_nonnull(row);
	lf_ui_frame_run_script(row, LF_UI_SCRIPT_ON_DRAG_START, args);
	g_assert_true(lf_ui_action_bars_is_carrying(f->ui));
	tick(f);
	slot_centre(f, 1, 0, &x, &y);
	lf_hook_event_set_double(args, "x", x);
	lf_hook_event_set_double(args, "y", y);
	lf_ui_frame_run_script(row, LF_UI_SCRIPT_ON_DRAG_STOP, args);
	{
		LfActionSlotKind kind;

		g_assert_nonnull(lf_action_bars_get_kind(f->bars, 1, 0, &kind));
		g_assert_cmpint(kind, ==, LF_ACTION_SLOT_KIND_ITEM);
	}
}

static void
test_macro_window(
	Fx            *f,
	gconstpointer  data
){
	LfUserMacroBook *book;
	LfUserMacro *macro;
	gfloat x;
	gfloat y;

	(void)data;
	book = lf_macro_runner_get_book(lf_macro_runner_get_for_session(f->session));
	g_assert_true(lf_ui_action_bars_handle_action(f->ui, "macros"));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_MACROS));
	tick(f);

	/* --- a body that does not parse is not saved --- */
	g_assert_true(lf_ui_macro_window_click(f->ui, "New"));
	g_assert_true(lf_ui_macro_window_type(f->ui, "name", "Mend\n"));
	g_assert_true(lf_ui_macro_window_type(f->ui, "body", "/cast [bad] Heal"));
	g_assert_true(lf_ui_macro_window_click(f->ui, "Save"));
	g_assert_cmpstr(lf_ui_macro_window_get_status(f->ui), ==, "line 1: unknown condition 'bad'");
	g_assert_cmpuint(lf_user_macro_book_get_count(book, LF_USER_MACRO_SCOPE_CHARACTER), ==, 0);

	/* --- typed again (Backspace), saved, the icon picked --- */
	g_assert_true(lf_ui_macro_window_click(f->ui, "Body"));
	{
		guint i;

		for (i = 0; i < 16; i++)
			lf_ui_manager_key(f->ui, "Backspace", TRUE);
	}
	g_assert_true(lf_ui_macro_window_type(f->ui, "body", "/cast [combat] Heal; Light\n/say done"));
	g_assert_true(lf_ui_macro_window_click(f->ui, "Icon"));
	g_assert_true(lf_ui_macro_window_click(f->ui, "Save"));
	g_assert_cmpstr(lf_ui_macro_window_get_status(f->ui), ==, "Saved.");
	macro = lf_user_macro_book_find(book, "Mend");
	g_assert_nonnull(macro);
	g_assert_cmpstr(lf_user_macro_get_body(macro), ==, "/cast [combat] Heal; Light\n/say done");
	g_assert_cmpstr(lf_user_macro_get_icon(macro), ==, "spell:0");
	g_assert_cmpstr(lf_ui_macro_window_get_selected(f->ui), ==, lf_user_macro_get_id(macro));

	/* --- Place: carried, then a click on a button above the window --- */
	g_assert_true(lf_ui_macro_window_click(f->ui, "Place"));
	g_assert_true(lf_ui_action_bars_is_carrying(f->ui));
	tick(f);
	slot_centre(f, 0, 2, &x, &y);
	lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(f->ui, "HudActionBar1Slot3")), 0);
	g_assert_cmpstr(lf_action_bars_get_kind(f->bars, 0, 2, NULL), ==, lf_user_macro_get_id(macro));

	/* --- the account's tab, Delete --- */
	g_assert_true(lf_ui_macro_window_click(f->ui, "Account"));
	g_assert_null(lf_ui_macro_window_get_selected(f->ui));
	g_assert_true(lf_ui_macro_window_select(f->ui, lf_user_macro_get_id(macro)));
	g_assert_true(lf_ui_macro_window_click(f->ui, "Delete"));
	g_assert_cmpstr(lf_ui_macro_window_get_status(f->ui), ==, "Deleted.");
	g_assert_null(lf_user_macro_book_find(book, "Mend"));
	g_assert_false(lf_ui_macro_window_select(f->ui, "c99"));
	g_assert_true(lf_ui_macro_window_click(f->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_MACROS));
	g_assert_false(lf_ui_macro_window_click(f->ui, "Nothing"));
}

static void
test_keybind_window(
	Fx            *f,
	gconstpointer  data
){
	const gchar * const *keys;
	gfloat x;
	gfloat y;

	(void)data;
	g_assert_true(lf_ui_action_bars_handle_action(f->ui, "keybindings"));
	tick(f);
	g_assert_false(lf_ui_keybind_window_is_capturing(f->ui));
	g_assert_true(lf_ui_keybind_window_show_group(f->ui, "action-bars"));
	g_assert_false(lf_ui_keybind_window_show_group(f->ui, "nothing"));

	/* --- a key cell: row 0 is the next page, row 2 the first button --- */
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Row2Key2"));
	g_assert_true(lf_ui_keybind_window_is_capturing(f->ui));
	g_assert_true(lf_ui_keybind_window_key(f->ui, "W"));
	g_assert_nonnull(strstr(lf_ui_keybind_window_get_status(f->ui), "W is bound to Move forward"));
	/* the question waits; Replace answers it */
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Replace"));
	keys = lf_config_get_binding(f->world.config, "action-bar-1-1");
	g_assert_cmpstr(keys[0], ==, "1");
	g_assert_cmpstr(keys[1], ==, "W");
	keys = lf_config_get_binding(f->world.config, "move-forward");
	g_assert_cmpstr(keys[0], ==, "Up");
	g_assert_false(lf_ui_keybind_window_is_capturing(f->ui));
	/* Escape cancels a wait */
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Row3Key1"));
	g_assert_true(lf_ui_keybind_window_key(f->ui, "Escape"));
	g_assert_false(lf_ui_keybind_window_is_capturing(f->ui));
	g_assert_cmpstr(lf_config_get_binding(f->world.config, "action-bar-1-2")[0], ==, "2");

	/* --- quick bind: the bars raised, a key for the button pointed at --- */
	g_assert_true(lf_ui_keybind_window_click(f->ui, "QuickBind"));
	g_assert_true(lf_ui_keybind_window_get_quick_bind(f->ui));
	tick(f);
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(f->ui, "KeyBindWindowPanel")));
	/* keypad 0: a key no action holds (G was one until M13's professions) */
	g_assert_true(lf_ui_keybind_window_key(f->ui, "KP0"));
	g_assert_cmpstr(lf_ui_keybind_window_get_status(f->ui), ==, "Point at an action bar button first.");
	slot_centre(f, 1, 1, &x, &y);
	lf_ui_manager_pointer_move(f->ui, x, y);
	g_assert_true(lf_ui_action_bars_get_hover(f->ui, NULL, NULL));
	g_assert_true(lf_ui_keybind_window_key(f->ui, "KP0"));
	g_assert_cmpstr(lf_config_get_binding(f->world.config, "action-bar-2-2")[0], ==, "KP0");
	/* a taken key asks above the bars; Escape cancels the question */
	g_assert_true(lf_ui_keybind_window_key(f->ui, "Q"));
	tick(f);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(f->ui, "KeyBindWindowQuick")));
	g_assert_true(lf_ui_keybind_window_key(f->ui, "Escape"));
	g_assert_cmpstr(lf_config_get_binding(f->world.config, "recast-spell")[0], ==, "Q");
	g_assert_true(lf_ui_keybind_window_get_quick_bind(f->ui));
	/* Delete clears the button; Escape ends the mode */
	g_assert_true(lf_ui_keybind_window_key(f->ui, "Delete"));
	g_assert_null(lf_config_get_binding(f->world.config, "action-bar-2-2")[0]);
	g_assert_true(lf_ui_keybind_window_key(f->ui, "Escape"));
	g_assert_false(lf_ui_keybind_window_get_quick_bind(f->ui));
	tick(f);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(f->ui, "KeyBindWindowPanel")));
	g_assert_false(lf_ui_keybind_window_key(f->ui, "H"));

	/* --- Unbind the selected row; groups turn round --- */
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Row2"));
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Unbind"));
	g_assert_null(lf_config_get_binding(f->world.config, "action-bar-1-1")[0]);
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Next"));
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Previous"));
	g_assert_true(lf_ui_keybind_window_click(f->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_KEYBINDINGS));
	g_assert_true(lf_ui_keybind_window_set_quick_bind(f->ui, TRUE));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_KEYBINDINGS));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-action-bars/hud", Fx, NULL, fx_setup, test_hud, fx_teardown);
	g_test_add("/ui-action-bars/glyphs", Fx, NULL, fx_setup, test_glyphs, fx_teardown);
	g_test_add("/ui-action-bars/drag-and-click", Fx, NULL, fx_setup, test_drag_and_click, fx_teardown);
	g_test_add("/ui-action-bars/macro-window", Fx, NULL, fx_setup, test_macro_window, fx_teardown);
	g_test_add("/ui-action-bars/keybind-window", Fx, NULL, fx_setup, test_keybind_window, fx_teardown);

	return g_test_run();
}
