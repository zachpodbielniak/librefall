/*
 * test-controller.c - M21 (U21.1): controllers, the one-click setup, the
 * pad's glyphs, rumble and the Steam Deck layout
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: libregnum's LrgInputMock stands in for the pad (name, USB ids
 * and buttons), the user's configuration lives in the isolated XDG
 * directories GTest makes.  Covers per-family detection through
 * LfController, the preset (every pad binding, keyboard bindings left
 * alone, no button twice, per family, clearing, saving), the glyphs the
 * prompts and the action bars show, the chord bindings and the window
 * mode of LfInput, the offer through the message box, the look curve and
 * invert, rumble's soft failures and the Deck's handheld layout.  The
 * window navigation has its own binary (test-ui-nav).
 */

#include "librefall.h"
#include "controller/lf-controller-private.h"

#include <glib/gstdio.h>
#include <string.h>
#include <math.h>

#include "game/lf-controls-private.h"
#include "fixtures/lf-test-session.h"

/* a reader that holds nothing: only injected inputs count */
static gboolean
nothing_held(
	LfInputDevice  device,
	gint           code,
	gpointer       user_data
){
	(void)device;
	(void)code;
	(void)user_data;
	return FALSE;
}

/* whether @keys (NULL-terminated, may be NULL) holds @key */
static gboolean
holds(
	const gchar * const *keys,
	const gchar         *key
){
	guint i;

	for (i = 0; keys != NULL && keys[i] != NULL; i++)
		if (g_ascii_strcasecmp(keys[i], key) == 0)
			return TRUE;
	return FALSE;
}

/* the non-pad keys of an action, joined */
static gchar *
keyboard_keys(
	LfConfig    *config,
	const gchar *action
){
	const gchar * const *keys;
	GString *text;
	guint i;

	text = g_string_new(NULL);
	keys = lf_config_get_binding(config, action);
	for (i = 0; keys != NULL && keys[i] != NULL; i++) {
		if (lf_key_bindings_key_is_gamepad(keys[i]))
			continue;
		g_string_append(text, keys[i]);
		g_string_append_c(text, ',');
	}
	return g_string_free(text, FALSE);
}

/* ------------------------------------------------------------------ */
/* the watch                                                            */

typedef struct {
	guint               changes;
	guint               connects;
	LfControllerFamily last_new;
} Seen;

static void
on_family_changed(
	LfController        *controller,
	LfControllerFamily  old_family,
	LfControllerFamily  new_family,
	gpointer             user_data
){
	Seen *seen;

	(void)controller;
	(void)old_family;
	seen = (Seen *)user_data;
	seen->changes++;
	seen->last_new = new_family;
}

static void
on_connected(
	LfController        *controller,
	LfControllerFamily  family,
	gpointer             user_data
){
	(void)controller;
	(void)family;
	((Seen *)user_data)->connects++;
}


/* the controller profile the configuration names (the call is transfer full) */
static void
assert_profile(
	LfConfig    *config,
	const gchar *expected
){
	g_autofree gchar *profile = lf_controller_get_profile(config);

	g_assert_cmpstr(profile, ==, expected);
}

static void
test_watch_families(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	Seen seen = { 0 };
	static const struct {
		const gchar         *name;
		guint16              vendor;
		guint16              product;
		LfControllerFamily  family;
	} pads[] = {
		{ "Microsoft X-Box 360 pad", 0x045e, 0x028e, LF_CONTROLLER_FAMILY_XBOX_360 },
		{ "Xbox One Controller", 0x045e, 0x02ea, LF_CONTROLLER_FAMILY_XBOX_ONE },
		{ "Xbox Wireless Controller", 0x045e, 0x0b13, LF_CONTROLLER_FAMILY_XBOX_SERIES },
		{ "Sony Computer Entertainment Wireless Controller", 0x054c, 0x09cc, LF_CONTROLLER_FAMILY_DUALSHOCK4 },
		{ "Sony Interactive Entertainment DualSense Wireless Controller", 0x054c, 0x0ce6, LF_CONTROLLER_FAMILY_DUALSENSE },
		{ "Sony Interactive Entertainment DualSense Edge Wireless Controller", 0x054c, 0x0df2, LF_CONTROLLER_FAMILY_DUALSENSE_EDGE },
		{ "Nintendo Switch Pro Controller", 0x057e, 0x2009, LF_CONTROLLER_FAMILY_SWITCH_PRO },
		{ "Steam Deck", 0x28de, 0x1205, LF_CONTROLLER_FAMILY_STEAM_DECK },
		{ "Steam Frame Controller", 0x28de, 0x9999, LF_CONTROLLER_FAMILY_STEAM_FRAME },
		{ "Some Gizmo", 0, 0, LF_CONTROLLER_FAMILY_GENERIC }
	};
	guint i;

	controller = lf_controller_new(config, G_OBJECT(mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), FALSE);
	g_signal_connect(controller, "family-changed", G_CALLBACK(on_family_changed), &seen);
	g_signal_connect(controller, "connected", G_CALLBACK(on_connected), &seen);

	/* nothing connected */
	g_assert_false(lf_controller_poll(controller));
	g_assert_false(lf_controller_is_connected(controller));
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_UNKNOWN);

	for (i = 0; i < G_N_ELEMENTS(pads); i++) {
		/* a pad appears (and is removed after, so "connected" fires each time) */
		lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
		lrg_input_mock_set_gamepad_name(mock, 0, pads[i].name);
		if (pads[i].vendor != 0)
			lrg_input_mock_set_gamepad_ids(mock, 0, pads[i].vendor, pads[i].product);
		else
			lrg_input_mock_reset(mock), lrg_input_mock_set_gamepad_available(mock, 0, TRUE),
			lrg_input_mock_set_gamepad_name(mock, 0, pads[i].name);
		g_assert_true(lf_controller_poll(controller));
		g_assert_cmpint(lf_controller_get_family(controller), ==, pads[i].family);
		g_assert_true(lf_controller_is_connected(controller));
		g_assert_cmpstr(lf_controller_get_name(controller), ==, pads[i].name);

		lrg_input_mock_reset(mock);
		g_assert_true(lf_controller_poll(controller));
		g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_UNKNOWN);
	}
	g_assert_cmpuint(seen.connects, ==, G_N_ELEMENTS(pads));
	g_assert_cmpuint(seen.changes, ==, 2 * G_N_ELEMENTS(pads));
}

static void
test_watch_override_and_test_pad(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	Seen seen = { 0 };

	controller = lf_controller_new(config, G_OBJECT(mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), FALSE);
	g_signal_connect(controller, "connected", G_CALLBACK(on_connected), &seen);
	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Xbox One Controller");
	lf_controller_poll(controller);
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_XBOX_ONE);

	/* controller.family forces a family; "auto" detects again; junk detects */
	g_object_set(config, "controller-family", "dualsense", NULL);
	g_assert_true(lf_controller_poll(controller));
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_DUALSENSE);
	g_object_set(config, "controller-family", "auto", NULL);
	g_assert_true(lf_controller_poll(controller));
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_XBOX_ONE);
	g_object_set(config, "controller-family", "no-such-pad", NULL);
	lf_controller_poll(controller);
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_XBOX_ONE);

	/* a made-up pad (window scripts) replaces the input's, and goes away */
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_STEAM_FRAME, TRUE);
	lf_controller_poll(controller);
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_STEAM_FRAME);
	g_assert_true(lf_controller_is_connected(controller));
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_STEAM_FRAME, FALSE);
	lf_controller_poll(controller);
	g_assert_false(lf_controller_is_connected(controller));
	lf_controller_clear_test_pad(controller);
	lf_controller_poll(controller);
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_XBOX_ONE);

	/* the Deck: the host flag makes the virtual pad the Deck's */
	lrg_input_mock_set_gamepad_name(mock, 0, "Microsoft X-Box 360 pad 0");
	lrg_input_mock_set_gamepad_ids(mock, 0, 0x28de, 0x11ff);
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), TRUE);
	lf_controller_poll(controller);
	g_assert_cmpint(lf_controller_get_family(controller), ==, LF_CONTROLLER_FAMILY_STEAM_DECK);
	g_assert_true(lf_controller_is_steam_deck(controller));
}

/* ------------------------------------------------------------------ */
/* the preset                                                           */

static void
test_preset_applies_pad_only(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before_jump = NULL;
	g_autofree gchar *before_attack = NULL;
	g_autofree gchar *before_inventory = NULL;
	g_autofree gchar *profile = NULL;
	const gchar * const *actions;
	gboolean enabled;
	guint i;

	before_jump = keyboard_keys(config, "jump");
	before_attack = keyboard_keys(config, "attack");
	before_inventory = keyboard_keys(config, "inventory");
	assert_profile(config, NULL);

	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_DUALSENSE, FALSE, &error));
	g_assert_no_error(error);

	/* the keyboard's and the mouse's keys did not change */
	{
		g_autofree gchar *after_jump = keyboard_keys(config, "jump");
		g_autofree gchar *after_attack = keyboard_keys(config, "attack");
		g_autofree gchar *after_inventory = keyboard_keys(config, "inventory");

		g_assert_cmpstr(after_jump, ==, before_jump);
		g_assert_cmpstr(after_attack, ==, before_attack);
		g_assert_cmpstr(after_inventory, ==, before_inventory);
	}

	/* the pad's: movement of the body, combat, windows, bars */
	g_assert_true(holds(lf_config_get_binding(config, "jump"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(config, "crouch"), "PadB"));
	g_assert_true(holds(lf_config_get_binding(config, "activate"), "PadX"));
	g_assert_true(holds(lf_config_get_binding(config, "attack"), "PadRT"));
	g_assert_true(holds(lf_config_get_binding(config, "cast-spell"), "PadLT"));
	g_assert_true(holds(lf_config_get_binding(config, "inventory"), "PadUp"));
	g_assert_true(holds(lf_config_get_binding(config, "quest-journal"), "PadRight"));
	g_assert_true(holds(lf_config_get_binding(config, "automap"), "PadDown"));
	g_assert_true(holds(lf_config_get_binding(config, "pause"), "PadStart"));
	g_assert_true(holds(lf_config_get_binding(config, "action-bar-1-1"), "PadLB+PadA"));
	g_assert_true(holds(lf_config_get_binding(config, "action-bar-1-8"), "PadLB+PadLeft"));
	g_assert_true(holds(lf_config_get_binding(config, "action-bar-1-12"), "PadRB+PadY"));
	g_assert_true(holds(lf_config_get_binding(config, "action-bar-page-next"), "PadRB+PadRight"));
	g_assert_true(holds(lf_config_get_binding(config, "action-bar-page-previous"), "PadRB+PadLeft"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-nav-up"), "PadUp"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-tab-next"), "PadRB"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-click"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-back"), "PadB"));

	/* the profile is recorded and the pad turned on */
	profile = lf_controller_get_profile(config);
	g_assert_cmpstr(profile, ==, "dualsense");
	g_object_get(config, "controls-enable-controller", &enabled, NULL);
	g_assert_true(enabled);
	g_object_get(config, "controller-vibration", &enabled, NULL);
	g_assert_true(enabled);
	g_object_get(config, "controller-offered", &enabled, NULL);
	g_assert_true(enabled);

	/* every preset action got at least one pad key, all of them valid names */
	actions = lf_controller_preset_get_actions();
	for (i = 0; actions[i] != NULL; i++) {
		const gchar * const *keys;
		gboolean pad;
		guint k;

		keys = lf_config_get_binding(config, actions[i]);
		pad = FALSE;
		for (k = 0; keys != NULL && keys[k] != NULL; k++) {
			LfInputDevice device;
			gint code;
			gint mod;

			if (!lf_key_bindings_key_is_gamepad(keys[k]))
				continue;
			pad = TRUE;
			g_assert_true(lf_input_parse_binding(keys[k], &device, &code, &mod));
		}
		g_assert_true(pad);
	}
}

/* no pad key is bound to two actions after the preset, whatever was there */
static void
test_preset_no_button_twice(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) names = NULL;
	GHashTable *seen;
	static const gchar *const own[] = { "PadX", NULL };
	guint i;

	/* the player had bound PadX to something the preset does not use */
	lf_config_set_binding(config, "macros", own);
	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_XBOX_SERIES, FALSE, &error));
	g_assert_false(holds(lf_config_get_binding(config, "macros"), "PadX"));

	seen = g_hash_table_new(g_str_hash, g_str_equal);
	names = lf_config_list_actions(config);
	for (i = 0; names[i] != NULL; i++) {
		const gchar * const *keys;
		guint k;

		keys = lf_config_get_binding(config, names[i]);
		for (k = 0; keys != NULL && keys[k] != NULL; k++) {
			gpointer owner;

			if (!lf_key_bindings_key_is_gamepad(keys[k]))
				continue;
			/* the window navigation and the plain stick-free buttons are
			 * shared with the pointer actions on purpose: ui-nav-up and
			 * inventory are both PadUp (the window mode silences one) */
			owner = g_hash_table_lookup(seen, keys[k]);
			if (owner != NULL && !g_str_has_prefix(names[i], "ui-") &&
			    !g_str_has_prefix((const gchar *)owner, "ui-"))
				g_error("%s and %s both bind %s", names[i], (const gchar *)owner, keys[k]);
			if (owner == NULL || g_str_has_prefix((const gchar *)owner, "ui-"))
				g_hash_table_replace(seen, (gpointer)keys[k], (gpointer)names[i]);
		}
	}
	g_hash_table_unref(seen);
}

static void
test_preset_per_family(void)
{
	g_autoptr(LfConfig) xbox = lf_config_new();
	g_autoptr(LfConfig) nintendo = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) keys = NULL;

	g_assert_true(lf_controller_apply_preset(xbox, LF_CONTROLLER_FAMILY_STEAM_DECK, FALSE, &error));
	g_assert_true(lf_controller_apply_preset(nintendo, LF_CONTROLLER_FAMILY_SWITCH_PRO, FALSE, &error));

	/* the Switch Pro confirms with its right face button and cancels with the bottom one */
	g_assert_true(holds(lf_config_get_binding(xbox, "ui-click"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(xbox, "ui-back"), "PadB"));
	g_assert_true(holds(lf_config_get_binding(nintendo, "ui-click"), "PadB"));
	g_assert_true(holds(lf_config_get_binding(nintendo, "ui-back"), "PadA"));

	/* the profile names the family; unknown and generic both say generic */
	assert_profile(xbox, "steam-deck");
	g_assert_true(lf_controller_apply_preset(xbox, LF_CONTROLLER_FAMILY_UNKNOWN, FALSE, &error));
	assert_profile(xbox, "generic");

	/* the keys of one action, per family */
	keys = lf_controller_preset_get_keys(LF_CONTROLLER_FAMILY_XBOX_ONE, "action-bar-1-3");
	g_assert_nonnull(keys);
	g_assert_cmpstr(keys[0], ==, "PadLB+PadX");
	g_assert_null(keys[1]);
	g_assert_null(lf_controller_preset_get_keys(LF_CONTROLLER_FAMILY_XBOX_ONE, "not-an-action"));
}

static void
test_preset_clear(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before_jump = NULL;

	before_jump = keyboard_keys(config, "jump");
	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_DUALSHOCK4, FALSE, &error));
	{
		g_autofree gchar *some = lf_controller_get_profile(config);

		g_assert_nonnull(some);
	}

	g_assert_true(lf_controller_clear_preset(config, FALSE, &error));
	assert_profile(config, NULL);
	/* the keyboard is untouched, the pad's action keys are gone, the pointer's defaults are back */
	{
		g_autofree gchar *after_jump = keyboard_keys(config, "jump");

		g_assert_cmpstr(after_jump, ==, before_jump);
	}
	g_assert_false(holds(lf_config_get_binding(config, "jump"), "PadA"));
	g_assert_false(holds(lf_config_get_binding(config, "action-bar-1-1"), "PadLB+PadA"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-click"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-nav-down"), "PadDown"));
}

static void
test_preset_saves_profile_only(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfConfig) loaded = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *profile = NULL;
	gint width;

	/* a command-line override of this run must not reach the file */
	g_object_set(config, "video-width", 1920, NULL);
	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_XBOX_SERIES, TRUE, &error));
	g_assert_no_error(error);

	path = lf_config_get_user_yaml_path();
	g_assert_true(g_file_test(path, G_FILE_TEST_EXISTS));
	g_assert_true(lf_config_load_yaml_file(loaded, path, &error));
	g_assert_no_error(error);
	profile = lf_controller_get_profile(loaded);
	g_assert_cmpstr(profile, ==, "xbox-series");
	g_assert_true(holds(lf_config_get_binding(loaded, "jump"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(loaded, "jump"), "Space"));
	g_assert_true(holds(lf_config_get_binding(loaded, "action-bar-1-5"), "PadLB+PadUp"));
	g_object_get(loaded, "video-width", &width, NULL);
	g_assert_cmpint(width, ==, 1280);
}

static void
test_preset_refuses_broken_file(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *after = NULL;

	path = lf_config_get_user_yaml_path();
	dir = g_path_get_dirname(path);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	g_assert_true(g_file_set_contents(path, "video: [this is: not valid\n  yaml", -1, NULL));

	/* applied in memory, but the broken file is never overwritten */
	g_assert_false(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_XBOX_ONE, TRUE, &error));
	g_assert_nonnull(error);
	assert_profile(config, "xbox-one");
	g_assert_true(g_file_get_contents(path, &after, NULL, NULL));
	g_assert_cmpstr(after, ==, "video: [this is: not valid\n  yaml");
	g_assert_true(g_remove(path) == 0);
}

static void
test_apply_for_pad(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	g_autoptr(GError) error = NULL;

	controller = lf_controller_new(config, G_OBJECT(mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), FALSE);

	/* no pad: refused, nothing bound */
	g_assert_false(lf_controller_apply_for_pad(controller, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	assert_profile(config, NULL);

	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Sony Interactive Entertainment DualSense Wireless Controller");
	lf_controller_poll(controller);
	g_assert_true(lf_controller_apply_for_pad(controller, &error));
	g_assert_no_error(error);
	assert_profile(config, "dualsense");
}

/* ------------------------------------------------------------------ */
/* glyphs and prompts                                                   */

static void
test_labels(void)
{
	g_autofree gchar *a = NULL;
	g_autofree gchar *chord = NULL;
	g_autofree gchar *short_chord = NULL;
	g_autofree gchar *stick = NULL;
	g_autofree gchar *keyboard = NULL;

	a = lf_controller_key_label(LF_CONTROLLER_FAMILY_XBOX_SERIES, "PadA", FALSE);
	g_assert_cmpstr(a, ==, "A");
	g_clear_pointer(&a, g_free);
	a = lf_controller_key_label(LF_CONTROLLER_FAMILY_DUALSENSE, "PadA", FALSE);
	g_assert_cmpstr(a, ==, "Cross");
	g_clear_pointer(&a, g_free);
	a = lf_controller_key_label(LF_CONTROLLER_FAMILY_DUALSENSE, "PadA", TRUE);
	g_assert_cmpstr(a, ==, "Cr");
	g_clear_pointer(&a, g_free);
	a = lf_controller_key_label(LF_CONTROLLER_FAMILY_STEAM_DECK, "PadLB", FALSE);
	g_assert_cmpstr(a, ==, "L1");
	g_clear_pointer(&a, g_free);
	a = lf_controller_key_label(LF_CONTROLLER_FAMILY_SWITCH_PRO, "PadB", FALSE);
	g_assert_cmpstr(a, ==, "A");

	chord = lf_controller_key_label(LF_CONTROLLER_FAMILY_DUALSHOCK4, "PadLB+PadX", FALSE);
	g_assert_cmpstr(chord, ==, "L1 + Square");
	short_chord = lf_controller_key_label(LF_CONTROLLER_FAMILY_DUALSHOCK4, "PadRB+PadUp", TRUE);
	g_assert_cmpstr(short_chord, ==, "R1+DU");
	stick = lf_controller_key_label(LF_CONTROLLER_FAMILY_XBOX_ONE, "PadLeftStickUp", FALSE);
	g_assert_cmpstr(stick, ==, "LS Up");
	g_clear_pointer(&stick, g_free);
	stick = lf_controller_key_label(LF_CONTROLLER_FAMILY_XBOX_ONE, "PadRightStickRight", TRUE);
	g_assert_cmpstr(stick, ==, "RSR");

	/* keyboard keys are the key bindings' own labels */
	keyboard = lf_controller_key_label(LF_CONTROLLER_FAMILY_XBOX_ONE, "LeftShift", FALSE);
	g_assert_cmpstr(keyboard, ==, "Sh");
	g_clear_pointer(&keyboard, g_free);
	keyboard = lf_controller_key_label(LF_CONTROLLER_FAMILY_XBOX_ONE, NULL, FALSE);
	g_assert_cmpstr(keyboard, ==, "");
}

static void
test_prompt_line_and_hint(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfController) controller = NULL;
	g_autofree gchar *line = NULL;

	controller = lf_controller_new(config, NULL);

	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_DUALSENSE, TRUE);
	lf_controller_poll(controller);
	line = lf_controller_get_prompt_line(controller);
	g_assert_true(strstr(line, "Cross") != NULL);
	g_assert_true(strstr(line, "Circle") != NULL);
	g_assert_true(strstr(line, "L1 / R1") != NULL);
	g_assert_null(lf_controller_get_keyboard_hint(controller));
	g_clear_pointer(&line, g_free);

	/* the Switch confirms on its A, the right button */
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_SWITCH_PRO, TRUE);
	lf_controller_poll(controller);
	line = lf_controller_get_prompt_line(controller);
	g_assert_true(strstr(line, "A Select") != NULL);
	g_assert_true(strstr(line, "B Back") != NULL);
	g_clear_pointer(&line, g_free);

	/* the Steam families point at the on-screen keyboard; the option silences it */
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_STEAM_DECK, TRUE);
	lf_controller_poll(controller);
	g_assert_nonnull(lf_controller_get_keyboard_hint(controller));
	g_assert_true(strstr(lf_controller_get_keyboard_hint(controller), "Steam") != NULL);
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_STEAM_FRAME, TRUE);
	lf_controller_poll(controller);
	g_assert_nonnull(lf_controller_get_keyboard_hint(controller));
	g_object_set(config, "controller-keyboard-hint", FALSE, NULL);
	g_assert_null(lf_controller_get_keyboard_hint(controller));
}

/* ------------------------------------------------------------------ */
/* chords and the window mode of LfInput                                */

static void
test_parse_binding(void)
{
	LfInputDevice device;
	gint code;
	gint mod;

	g_assert_true(lf_input_parse_binding("PadLB+PadA", &device, &code, &mod));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_GAMEPAD);
	g_assert_cmpint(code, ==, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
	g_assert_cmpint(mod, ==, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1);

	g_assert_true(lf_input_parse_binding("W", &device, &code, &mod));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_KEY);
	g_assert_cmpint(mod, ==, -1);
	g_assert_true(lf_input_parse_binding("PadA", &device, &code, NULL));

	/* a chord is a held pad button and another pad input: not keys, not a stick as the modifier, not itself */
	g_assert_false(lf_input_parse_binding("LeftShift+PadA", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("PadLB+W", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("PadLeftStickUp+PadA", &device, &code, &mod));
	/* the pressed input may be a stick direction (LB held, left stick up) */
	g_assert_true(lf_input_parse_binding("PadLB+PadLeftStickUp", &device, &code, &mod));
	g_assert_cmpint(code, >=, LF_INPUT_GAMEPAD_AXIS_BASE);
	g_assert_cmpint(mod, ==, GRL_GAMEPAD_BUTTON_LEFT_TRIGGER_1);
	g_assert_false(lf_input_parse_binding("PadA+PadA", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("PadLB+Nope", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("PadLB+", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding(NULL, &device, &code, &mod));

	/* G7: a keyboard chord is a modifier key and a key; any other first key is no chord */
	g_assert_true(lf_input_parse_binding("RightShift+1", &device, &code, &mod));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_KEY);
	g_assert_cmpint(code, ==, '1');
	g_assert_cmpint(mod, ==, GRL_KEY_RIGHT_SHIFT);
	g_assert_true(lf_input_parse_binding("LeftControl+Minus", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("A+B", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("RightShift+RightShift", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("RightShift+PadA", &device, &code, &mod));
	g_assert_false(lf_input_parse_binding("RightShift+", &device, &code, &mod));
}

static LfInput *
make_pad_input(LfConfig *config)
{
	LfInput *input;

	input = lf_input_new(config, NULL);
	lf_input_set_reader(input, nothing_held, NULL, NULL);
	return input;
}

static void
inject(
	LfInput     *input,
	const gchar *key,
	guint        polls
){
	g_assert_true(lf_input_inject_key(input, key, polls));
}

static void
test_chords(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_XBOX_ONE, FALSE, &error));
	input = make_pad_input(config);

	/* A alone jumps */
	inject(input, "PadA", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "jump"));
	g_assert_false(lf_input_is_down(input, "action-bar-1-1"));
	lf_input_poll(input);

	/* LB held with A fires slot 1, not the jump */
	inject(input, "PadLB", 2);
	inject(input, "PadA", 2);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "action-bar-1-1"));
	g_assert_false(lf_input_is_down(input, "jump"));
	g_assert_false(lf_input_was_pressed(input, "jump"));
	lf_input_poll(input);
	lf_input_poll(input);

	/* LB with the d-pad: slot 5, not the inventory; RB with it: the character sheet */
	inject(input, "PadLB", 1);
	inject(input, "PadUp", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "action-bar-1-5"));
	g_assert_false(lf_input_is_down(input, "inventory"));
	lf_input_poll(input);
	inject(input, "PadRB", 1);
	inject(input, "PadUp", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "character-sheet"));
	g_assert_false(lf_input_is_down(input, "inventory"));
	lf_input_poll(input);

	/* RB with the d-pad's right side: the next page */
	inject(input, "PadRB", 1);
	inject(input, "PadRight", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "action-bar-page-next"));
	g_assert_false(lf_input_is_down(input, "quest-journal"));
	lf_input_poll(input);

	/* the d-pad alone opens the inventory; the modifier alone does nothing */
	inject(input, "PadUp", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "inventory"));
	lf_input_poll(input);
	inject(input, "PadLB", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "action-bar-1-1"));
	g_assert_false(lf_input_is_down(input, "jump"));
}

/* G7: a keyboard chord claims its key while held, and the keypad actions have one by default */
static void
test_key_chords(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	const gchar * const *keys;

	/* every keypad / Pause default has a second binding for keyboards without them */
	keys = lf_config_get_binding(config, "materials-bag");
	g_assert_true(holds(keys, "KP1"));
	g_assert_true(holds(keys, "RightShift+1"));
	g_assert_true(holds(lf_config_get_binding(config, "call-steed"), "RightShift+Space"));
	g_assert_true(holds(lf_config_get_binding(config, "travel-view"), "RightShift+Minus"));
	g_assert_true(holds(lf_config_get_binding(config, "delve-board"), "RightShift+Equal"));
	g_assert_true(holds(lf_config_get_binding(config, "holdings"), "RightShift+Enter"));

	input = make_pad_input(config);
	/* the chord presses the keypad action and not action bar 1 on the digit */
	inject(input, "RightShift", 2);
	inject(input, "1", 2);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "materials-bag"));
	g_assert_false(lf_input_is_down(input, "action-bar-1-1"));
	lf_input_poll(input);
	lf_input_poll(input);
	/* the digit alone is the action bar's, the modifier alone nothing */
	inject(input, "1", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "action-bar-1-1"));
	g_assert_false(lf_input_is_down(input, "materials-bag"));
	lf_input_poll(input);
	inject(input, "RightShift", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "materials-bag"));
	g_assert_false(lf_input_is_down(input, "action-bar-1-1"));
}

/* G7: "any key": a key no action binds is noticed, a bound one and a modifier are not */
static void
test_raw_keys(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;

	input = make_pad_input(config);
	lf_input_poll(input);
	g_assert_false(lf_input_was_raw_pressed(input));
	/* "W" is bound: its action's press is the news */
	inject(input, "W", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_was_raw_pressed(input));
	/* Shift alone is held for running, not pressed for stopping */
	inject(input, "LeftShift", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_was_raw_pressed(input));
	/* a key nobody binds: ScrollLock */
	lf_input_inject(input, LF_INPUT_DEVICE_KEY, GRL_KEY_SCROLL_LOCK, 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_raw_pressed(input));
	/* held, it is no new press */
	lf_input_inject(input, LF_INPUT_DEVICE_KEY, GRL_KEY_SCROLL_LOCK, 1);
	lf_input_poll(input);
	lf_input_poll(input);
	g_assert_false(lf_input_was_raw_pressed(input));
}

static void
test_pad_ui_mode(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_controller_apply_preset(config, LF_CONTROLLER_FAMILY_XBOX_ONE, FALSE, &error));
	input = make_pad_input(config);
	g_assert_false(lf_input_get_pad_ui_mode(input));
	lf_input_set_pad_ui_mode(input, TRUE);
	g_assert_true(lf_input_get_pad_ui_mode(input));

	/* in a window the d-pad is navigation: the inventory's pad key is silent, ui-nav-up is not */
	inject(input, "PadUp", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_was_pressed(input, "inventory"));
	g_assert_true(lf_input_was_pressed(input, "ui-nav-up"));
	lf_input_poll(input);

	/* the pointer actions and chords: ui- stays, chords are silent */
	inject(input, "PadA", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "ui-click"));
	g_assert_false(lf_input_was_pressed(input, "jump"));
	lf_input_poll(input);
	inject(input, "PadLB", 1);
	inject(input, "PadA", 1);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "action-bar-1-1"));
	lf_input_poll(input);

	/* keyboard bindings are not the pad's: the keyboard's inventory key still works */
	inject(input, "I", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "inventory"));
	lf_input_poll(input);

	/* out of the window mode the pad's keys work again */
	lf_input_set_pad_ui_mode(input, FALSE);
	inject(input, "PadUp", 1);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "inventory"));
}

static void
test_key_bindings_take_chords(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfKeyBindings) bindings = NULL;
	g_autoptr(GError) error = NULL;

	bindings = lf_key_bindings_new(config);
	/* the key binding window may bind a chord, and refuses a bad one */
	g_assert_true(lf_key_bindings_bind(bindings, "macros", 0, "PadRB+PadBack", LF_BINDING_CONFLICT_REFUSE, NULL, &error));
	g_assert_no_error(error);
	g_assert_true(holds(lf_config_get_binding(config, "macros"), "PadRB+PadBack"));
	g_assert_false(lf_key_bindings_bind(bindings, "macros", 0, "W+PadA", LF_BINDING_CONFLICT_REFUSE, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_true(lf_key_bindings_key_is_gamepad("PadRB+PadBack"));
}

/* ------------------------------------------------------------------ */
/* the stick                                                            */

static void
test_look_curve_and_invert(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfControls controls;
	LfControlsFrame linear;
	LfControlsFrame curved;
	LfControlsFrame inverted;
	LfControlsFrame both;

	input = make_pad_input(config);
	lf_controls_init(&controls);

	/* a half lean up and right: linear first */
	lf_input_inject_stick(input, 2, 0.5f, 1);
	lf_input_inject_stick(input, 3, -0.5f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f, &linear);
	g_assert_cmpfloat(linear.pitch, >, 0.0f);
	g_assert_cmpfloat(linear.turn, <, 0.0f);

	/* a curve of 2 makes a half lean a quarter of the speed */
	g_object_set(config, "controller-look-curve", 2.0, NULL);
	lf_input_inject_stick(input, 2, 0.5f, 1);
	lf_input_inject_stick(input, 3, -0.5f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f, &curved);
	g_assert_cmpfloat(fabsf(curved.pitch), ==, fabsf(linear.pitch) * 0.5f);
	g_assert_cmpfloat(fabsf(curved.turn), ==, fabsf(linear.turn) * 0.5f);

	/* invert flips the vertical only */
	g_object_set(config, "controller-look-curve", 1.0, "controller-invert-look-y", TRUE, NULL);
	lf_input_inject_stick(input, 2, 0.5f, 1);
	lf_input_inject_stick(input, 3, -0.5f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f, &inverted);
	g_assert_cmpfloat(inverted.pitch, ==, -linear.pitch);
	g_assert_cmpfloat(inverted.turn, ==, linear.turn);

	/* the mouse's invert and the pad's cancel out */
	g_object_set(config, "camera-invert-y", TRUE, NULL);
	lf_input_inject_stick(input, 2, 0.5f, 1);
	lf_input_inject_stick(input, 3, -0.5f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f, &both);
	g_assert_cmpfloat(both.pitch, ==, linear.pitch);
}

/* ------------------------------------------------------------------ */
/* the Steam Deck                                                       */

static void
test_deck_layout(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	gint width;
	gint height;
	gdouble scale;

	/* not a Deck: nothing changes */
	g_assert_false(lf_controller_apply_deck_layout(config, FALSE));
	g_object_get(config, "video-height", &height, NULL);
	g_assert_cmpint(height, ==, 720);

	/* a Deck at the defaults: 1280x800 and the larger HUD text */
	g_assert_true(lf_controller_apply_deck_layout(config, TRUE));
	g_object_get(config, "video-width", &width, "video-height", &height, "ui-hud-text-scale", &scale, NULL);
	g_assert_cmpint(width, ==, 1280);
	g_assert_cmpint(height, ==, 800);
	g_assert_cmpfloat(scale, ==, 1.25);
	/* the 320x200 classic screen fits 1280x800 four times: scale 4, no borders */
	g_assert_cmpint(width / 320, ==, 4);
	g_assert_cmpint(height / 200, ==, 4);

	/* applying again changes nothing (the size is no longer the default) */
	g_assert_false(lf_controller_apply_deck_layout(config, TRUE));

	/* a size the player chose, a HUD scale they chose, or the option off, keep their values */
	{
		g_autoptr(LfConfig) chosen = lf_config_new();
		g_autoptr(LfConfig) hud = lf_config_new();
		g_autoptr(LfConfig) off = lf_config_new();

		g_object_set(chosen, "video-width", 1920, "video-height", 1080, NULL);
		g_assert_false(lf_controller_apply_deck_layout(chosen, TRUE));
		g_object_set(hud, "ui-hud-text-scale", 1.5, NULL);
		g_assert_false(lf_controller_apply_deck_layout(hud, TRUE));
		g_object_set(off, "controller-steam-deck-layout", FALSE, NULL);
		g_assert_false(lf_controller_apply_deck_layout(off, TRUE));
		g_object_get(off, "video-height", &height, NULL);
		g_assert_cmpint(height, ==, 720);
	}
}

/* ------------------------------------------------------------------ */
/* rumble                                                               */

static LfHookEvent *
damage_event(
	gint64 target,
	gint64 attacker,
	gint64 amount
){
	LfHookEvent *event;

	event = lf_hook_event_new(LF_HOOK_DAMAGE_APPLIED);
	lf_hook_event_set_int(event, "amount", amount);
	lf_hook_event_set_int(event, "max-health", 100);
	lf_hook_event_set_int(event, "target-load-id", target);
	lf_hook_event_set_int(event, "attacker-load-id", attacker);
	return event;
}

static void
test_rumble_soft_failures(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	g_autoptr(LfHookEvent) hit = NULL;
	g_autoptr(LfHookEvent) landed = NULL;
	g_autoptr(LfHookEvent) other = NULL;

	controller = lf_controller_new(config, G_OBJECT(mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), FALSE);
	hit = damage_event(LF_ENTITY_PLAYER_LOAD_ID, 7, 20);
	landed = damage_event(7, LF_ENTITY_PLAYER_LOAD_ID, 5);
	other = damage_event(7, 8, 5);

	/* vibration off (the default), and no pad: no rumble, no crash */
	g_assert_false(lf_controller_rumble(controller, 1.0, 100));
	g_assert_false(lf_controller_handle_damage(controller, hit));
	g_object_set(config, "controller-vibration", TRUE, NULL);
	g_assert_false(lf_controller_rumble(controller, 1.0, 100));

	/* a pad with no force feedback device in the (isolated) sysfs: soft failure, remembered */
	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Xbox One Controller");
	lf_controller_poll(controller);
	g_assert_false(lf_controller_rumble(controller, 1.0, 100));
	g_assert_false(lf_controller_handle_damage(controller, hit));
	g_assert_false(lf_controller_handle_damage(controller, landed));
	g_assert_false(lf_controller_handle_damage(controller, other));

	/* Steam owns the Deck's and the Frame's pads */
	lf_controller_set_test_pad(controller, LF_CONTROLLER_FAMILY_STEAM_DECK, TRUE);
	lf_controller_poll(controller);
	g_assert_false(lf_controller_rumble(controller, 1.0, 100));

	/* an event with no damage is ignored */
	{
		g_autoptr(LfHookEvent) none = damage_event(LF_ENTITY_PLAYER_LOAD_ID, 7, 0);

		g_assert_false(lf_controller_handle_damage(controller, none));
	}
}

/* ------------------------------------------------------------------ */
/* the config keys                                                      */

static void
test_config_keys(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autofree gchar *family = NULL;
	g_autofree gchar *profile = NULL;
	gboolean flag;
	gdouble number;

	g_object_get(config, "controller-family", &family, "controller-profile", &profile, NULL);
	g_assert_cmpstr(family, ==, "auto");
	g_assert_null(profile);
	g_object_get(config, "controller-offer", &flag, NULL);
	g_assert_true(flag);
	g_object_get(config, "controller-offered", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "controller-invert-look-y", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "controller-vibration", &flag, NULL);
	g_assert_false(flag);
	g_object_get(config, "controller-look-curve", &number, NULL);
	g_assert_cmpfloat(number, ==, 1.0);
	g_object_get(config, "controller-vibration-strength", &number, NULL);
	g_assert_cmpfloat(number, ==, 0.7);
	g_object_get(config, "controller-prompts", &flag, NULL);
	g_assert_true(flag);
	g_object_get(config, "controller-steam-deck-layout", &flag, NULL);
	g_assert_true(flag);
	g_object_get(config, "controller-keyboard-hint", &flag, NULL);
	g_assert_true(flag);

	/* the window navigation actions are bound to the pad by default */
	g_assert_true(holds(lf_config_get_binding(config, "ui-nav-left"), "PadLeft"));
	g_assert_true(holds(lf_config_get_binding(config, "ui-tab-previous"), "PadLB"));

	/* the YAML section loads and validates */
	{
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_config_load_yaml_data(config,
		    "controller:\n  family: steam-deck\n  vibration: true\n  look-curve: 2.0\n", -1, &error));
		g_assert_no_error(error);
		g_object_get(config, "controller-look-curve", &number, NULL);
		g_assert_cmpfloat(number, ==, 2.0);
		/* out of range is refused and leaves everything as it was */
		g_assert_false(lf_config_load_yaml_data(config, "controller:\n  look-curve: 9.0\n", -1, &error));
		g_clear_error(&error);
		g_object_get(config, "controller-look-curve", &number, NULL);
		g_assert_cmpfloat(number, ==, 2.0);
	}
}

/* ------------------------------------------------------------------ */
/* the offer (a session and its message box)                            */

typedef struct {
	LfTsWorld     world;
	LfSession    *session;
	LfUiManager  *ui;
} Offer;

static void
offer_setup(
	Offer         *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
offer_teardown(
	Offer         *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static void
test_offer_yes(
	Offer         *t,
	gconstpointer  data
){
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	g_auto(GStrv) lines = NULL;
	gboolean offered;

	(void)data;
	controller = lf_controller_new(t->world.config, G_OBJECT(mock));
	lrg_controller_monitor_set_steam_deck_host(lf_controller_get_monitor(controller), FALSE);

	/* no pad: no offer */
	g_assert_false(lf_controller_should_offer(controller));
	g_assert_false(lf_controller_offer(controller, t->ui));

	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Xbox Wireless Controller");
	lrg_input_mock_set_gamepad_ids(mock, 0, 0x045e, 0x0b13);
	lf_controller_poll(controller);
	g_assert_true(lf_controller_should_offer(controller));
	g_assert_true(lf_controller_offer(controller, t->ui));

	/* the box names the pad and asks */
	lines = lf_ui_message_box_get_lines(t->ui);
	g_assert_nonnull(lines);
	g_assert_true(strstr(lines[0], "Xbox Series controller") != NULL);

	/* Yes applies the preset; the keyboard's keys stay */
	g_assert_true(lf_ui_message_box_answer(t->ui, 0));
	assert_profile(t->world.config, "xbox-series");
	g_assert_true(holds(lf_config_get_binding(t->world.config, "jump"), "PadA"));
	g_assert_true(holds(lf_config_get_binding(t->world.config, "jump"), "Space"));
	g_object_get(t->world.config, "controller-offered", &offered, NULL);
	g_assert_true(offered);

	/* never offered twice */
	g_assert_false(lf_controller_should_offer(controller));
	g_assert_false(lf_controller_offer(controller, t->ui));
}

static void
test_offer_no(
	Offer         *t,
	gconstpointer  data
){
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;
	g_autoptr(LfConfig) saved = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gboolean offered;

	(void)data;
	controller = lf_controller_new(t->world.config, G_OBJECT(mock));
	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Sony Interactive Entertainment DualSense Wireless Controller");
	lf_controller_poll(controller);
	g_assert_true(lf_controller_offer(controller, t->ui));

	/* No leaves the bindings and is remembered, in the user's file too */
	g_assert_true(lf_ui_message_box_answer(t->ui, 1));
	assert_profile(t->world.config, NULL);
	g_assert_false(holds(lf_config_get_binding(t->world.config, "jump"), "PadA"));
	g_object_get(t->world.config, "controller-offered", &offered, NULL);
	g_assert_true(offered);
	g_assert_false(lf_controller_should_offer(controller));
	path = lf_config_get_user_yaml_path();
	g_assert_true(lf_config_load_yaml_file(saved, path, &error));
	g_assert_no_error(error);
	g_object_get(saved, "controller-offered", &offered, NULL);
	g_assert_true(offered);

	/* the option off: no offer for a fresh pad either */
	g_object_set(t->world.config, "controller-offered", FALSE, "controller-offer", FALSE, NULL);
	g_assert_false(lf_controller_should_offer(controller));
}

static void
test_offer_dismissed(
	Offer         *t,
	gconstpointer  data
){
	g_autoptr(LrgInputMock) mock = lrg_input_mock_new();
	g_autoptr(LfController) controller = NULL;

	(void)data;
	controller = lf_controller_new(t->world.config, G_OBJECT(mock));
	lrg_input_mock_set_gamepad_available(mock, 0, TRUE);
	lrg_input_mock_set_gamepad_name(mock, 0, "Steam Deck");
	lf_controller_poll(controller);
	g_assert_true(lf_controller_offer(controller, t->ui));

	/* a dismissed box (-1) is "no": nothing applied, never asked again */
	g_assert_true(lf_ui_message_box_answer(t->ui, -1));
	assert_profile(t->world.config, NULL);
	g_assert_false(lf_controller_should_offer(controller));

	/* a UI with a controller attached finds it again */
	lf_controller_attach_ui(controller, t->ui);
	g_assert_true(lf_controller_get_for_ui(t->ui) == controller);
	{
		g_autofree gchar *label = lf_controller_ui_key_label(t->ui, "PadA", FALSE);
		g_autofree gchar *chord = lf_controller_ui_key_text(t->ui, "PadLB+PadX");
		g_autofree gchar *keyboard = lf_controller_ui_key_text(t->ui, "W");

		g_assert_cmpstr(label, ==, "A");
		/* the key lists read the Deck's glyphs while the pad is connected, and the key as written otherwise */
		g_assert_cmpstr(chord, ==, "L1 + X");
		g_assert_cmpstr(keyboard, ==, "W");
	}
	lrg_input_mock_set_gamepad_available(mock, 0, FALSE);
	lf_controller_poll(controller);
	{
		g_autofree gchar *chord = lf_controller_ui_key_text(t->ui, "PadLB+PadX");

		g_assert_cmpstr(chord, ==, "PadLB+PadX");
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/controller/config-keys", test_config_keys);
	g_test_add_func("/controller/watch/families", test_watch_families);
	g_test_add_func("/controller/watch/override-and-test-pad", test_watch_override_and_test_pad);
	g_test_add_func("/controller/preset/applies-pad-only", test_preset_applies_pad_only);
	g_test_add_func("/controller/preset/no-button-twice", test_preset_no_button_twice);
	g_test_add_func("/controller/preset/per-family", test_preset_per_family);
	g_test_add_func("/controller/preset/clear", test_preset_clear);
	g_test_add_func("/controller/preset/saves-profile-only", test_preset_saves_profile_only);
	g_test_add_func("/controller/preset/refuses-broken-file", test_preset_refuses_broken_file);
	g_test_add_func("/controller/preset/apply-for-pad", test_apply_for_pad);
	g_test_add_func("/controller/labels", test_labels);
	g_test_add_func("/controller/prompt-line-and-hint", test_prompt_line_and_hint);
	g_test_add_func("/controller/input/parse-binding", test_parse_binding);
	g_test_add_func("/controller/input/chords", test_chords);
	g_test_add_func("/controller/input/key-chords", test_key_chords);
	g_test_add_func("/controller/input/raw-keys", test_raw_keys);
	g_test_add_func("/controller/input/pad-ui-mode", test_pad_ui_mode);
	g_test_add_func("/controller/input/key-bindings-take-chords", test_key_bindings_take_chords);
	g_test_add_func("/controller/stick/look-curve-and-invert", test_look_curve_and_invert);
	g_test_add_func("/controller/deck/layout", test_deck_layout);
	g_test_add_func("/controller/rumble/soft-failures", test_rumble_soft_failures);
	g_test_add("/controller/offer/yes", Offer, NULL, offer_setup, test_offer_yes, offer_teardown);
	g_test_add("/controller/offer/no", Offer, NULL, offer_setup, test_offer_no, offer_teardown);
	g_test_add("/controller/offer/dismissed", Offer, NULL, offer_setup, test_offer_dismissed, offer_teardown);

	return g_test_run();
}
