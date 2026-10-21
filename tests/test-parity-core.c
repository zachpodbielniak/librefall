/*
 * test-parity-core.c - the third-person body, gamepad keys, the backstory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3): LfPlayerBody (the people archives, eight
 * directions from five records, the walk and the stand, teleports),
 * LfInput's gamepad names and its controller switch, the new
 * configuration keys and bindings, and the backstory from character
 * creation through lf_new_game_start() into LfPlayerHistory (synthetic
 * BIOG and TEXT.RSC fixtures).
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m4.h"
#include "fixtures/lf-test-session.h"

/* ------------------------------------------------------------------ */
/* the body                                                            */
/* ------------------------------------------------------------------ */

static void
test_body_archives(void)
{
	g_autoptr(LfPlayerBody) body = lf_player_body_new();

	/* MobilePersonBillboard's tables (Breton, Redguard, Nord) */
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 385);
	lf_player_body_set_character(body, LF_RACE_REDGUARD, LF_MOBILE_GENDER_FEMALE, 0);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 395);
	lf_player_body_set_character(body, LF_RACE_NORD, LF_MOBILE_GENDER_MALE, 2);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 389);
	lf_player_body_set_character(body, LF_RACE_BRETON, LF_MOBILE_GENDER_FEMALE, 3);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 456);
	/* races without townsfolk art are Bretons; outfits are clamped */
	lf_player_body_set_character(body, LF_RACE_KHAJIIT, LF_MOBILE_GENDER_MALE, 9);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 394);

	/* the feature's option wins over the race */
	lf_player_body_set_archive(body, 504);
	lf_player_body_set_character(body, LF_RACE_REDGUARD, LF_MOBILE_GENDER_FEMALE, 0);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 504);

	/* M7: a lycanthrope's beast form wins over both, -1 gives the
	 * person back */
	lf_player_body_set_beast_archive(body, 264);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 264);
	lf_player_body_set_character(body, LF_RACE_NORD, LF_MOBILE_GENDER_MALE, 1);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 264);
	lf_player_body_set_beast_archive(body, -1);
	g_assert_cmpint(lf_player_body_get_archive(body), ==, 504);
}

static void
test_body_views(void)
{
	g_autoptr(LfPlayerBody) body = lf_player_body_new();
	const gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	gfloat behind[3];
	gfloat front[3];
	gfloat side[3];
	gfloat got[3];
	gfloat yaw;
	gint record;
	gint frame;
	gboolean flip;

	/* heading +Z (yaw 0): the camera behind is at -Z */
	lf_player_body_update(body, feet, 0.0f, 0.0);
	lf_player_body_get_position(body, got, &yaw);
	g_assert_cmpfloat(got[0], ==, 0.0f);
	g_assert_cmpfloat(yaw, ==, 0.0f);
	behind[0] = 0.0f;
	behind[1] = 1.6f;
	behind[2] = -4.0f;
	lf_player_body_get_frame(body, behind, &record, &frame, &flip);
	g_assert_cmpint(record, ==, 4);
	g_assert_false(flip);
	g_assert_cmpint(frame, ==, 0);
	front[0] = 0.0f;
	front[1] = 1.6f;
	front[2] = 4.0f;
	lf_player_body_get_frame(body, front, &record, NULL, &flip);
	g_assert_cmpint(record, ==, 0);
	g_assert_false(flip);
	/* the sides: records 2, one of them mirrored */
	side[0] = 4.0f;
	side[1] = 1.6f;
	side[2] = 0.0f;
	lf_player_body_get_frame(body, side, &record, NULL, &flip);
	g_assert_cmpint(record, ==, 2);
	side[0] = -4.0f;
	{
		gint other;
		gboolean other_flip;

		lf_player_body_get_frame(body, side, &other, NULL, &other_flip);
		g_assert_cmpint(other, ==, 2);
		g_assert_true(flip != other_flip);
	}
	/* the heading follows the rig: turned around, the camera at -Z
	 * sees the front */
	lf_player_body_update(body, feet, 180.0f, 0.0);
	lf_player_body_get_frame(body, behind, &record, NULL, NULL);
	g_assert_cmpint(record, ==, 0);
}

static void
test_body_walk(void)
{
	g_autoptr(LfPlayerBody) body = lf_player_body_new();
	const gfloat behind[3] = { 0.0f, 1.6f, -40.0f };
	gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	gboolean frames_seen[4];
	gint record;
	gint frame;
	guint i;

	memset(frames_seen, 0, sizeof(frames_seen));
	lf_player_body_update(body, feet, 0.0f, 0.0);
	g_assert_false(lf_player_body_is_walking(body));

	/* walking 2 units per second: four frames a second */
	for (i = 0; i < 60; i++) {
		feet[2] += 2.0f / 60.0f;
		lf_player_body_update(body, feet, 0.0f, 1.0 / 60.0);
		g_assert_true(lf_player_body_is_walking(body));
		lf_player_body_get_frame(body, behind, &record, &frame, NULL);
		g_assert_cmpint(record, ==, 4);
		g_assert_cmpint(frame, >=, 0);
		g_assert_cmpint(frame, <, 4);
		frames_seen[frame] = TRUE;
	}
	for (i = 0; i < 4; i++)
		g_assert_true(frames_seen[i]);

	/* standing: frame 0 of the view */
	lf_player_body_update(body, feet, 0.0f, 1.0 / 60.0);
	g_assert_false(lf_player_body_is_walking(body));
	lf_player_body_get_frame(body, behind, NULL, &frame, NULL);
	g_assert_cmpint(frame, ==, 0);

	/* a teleport (or an origin shift) is no step */
	feet[0] += 500.0f;
	lf_player_body_update(body, feet, 0.0f, 1.0 / 60.0);
	g_assert_false(lf_player_body_is_walking(body));

	/* a short record cycles its own frames */
	lf_player_body_set_frame_count(body, 2);
	for (i = 0; i < 30; i++) {
		feet[2] += 2.0f / 60.0f;
		lf_player_body_update(body, feet, 0.0f, 1.0 / 60.0);
		lf_player_body_get_frame(body, behind, NULL, &frame, NULL);
		g_assert_cmpint(frame, <, 2);
	}
}

/* a swing and a cast move the sheet; a combat archive changes record */
static void
test_body_actions(void)
{
	g_autoptr(LfPlayerBody) body = lf_player_body_new();
	const gfloat behind[3] = { 0.0f, 1.6f, -40.0f };
	const gfloat feet[3] = { 0.0f, 0.0f, 0.0f };
	gfloat lunge;
	gfloat lift;
	gfloat lean;
	gint record;
	gint frame;

	lf_player_body_update(body, feet, 0.0f, 0.0);
	g_assert_cmpfloat(lf_player_body_get_strike(body), <, 0.0f);
	g_assert_cmpfloat(lf_player_body_get_cast(body), <, 0.0f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 4);
	g_assert_cmpint(frame, ==, 0);
	lf_player_body_get_action_shape(body, &lunge, &lift, &lean);
	g_assert_cmpfloat(lunge, ==, 0.0f);

	/* townsfolk: the back stays the walking record, mid-swing is frame
	 * 2 of 4 and the full step */
	lf_player_body_set_strike(body, 0.5f);
	g_assert_cmpfloat(lf_player_body_get_strike(body), ==, 0.5f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 4);
	g_assert_cmpint(frame, ==, 2);
	lf_player_body_get_action_shape(body, &lunge, &lift, &lean);
	g_assert_cmpfloat_with_epsilon(lunge, LF_PLAYER_BODY_LUNGE, 0.001f);
	g_assert_cmpfloat(lift, ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(lean, LF_PLAYER_BODY_STRIKE_LEAN, 0.001f);

	/* the ends of the swing are the stand, still on the swing clock */
	lf_player_body_set_strike(body, 0.0f);
	lf_player_body_get_frame(body, behind, NULL, &frame, NULL);
	g_assert_cmpint(frame, ==, 0);
	lf_player_body_get_action_shape(body, &lunge, NULL, NULL);
	g_assert_cmpfloat(lunge, ==, 0.0f);
	lf_player_body_set_strike(body, 1.0f);
	lf_player_body_get_frame(body, behind, NULL, &frame, NULL);
	g_assert_cmpint(frame, ==, 3);

	/* a cast lifts, and a swing wins while both are set */
	lf_player_body_set_strike(body, -1.0f);
	lf_player_body_set_cast(body, 0.5f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 4);
	g_assert_cmpint(frame, ==, 2);
	lf_player_body_get_action_shape(body, &lunge, &lift, &lean);
	g_assert_cmpfloat(lunge, ==, 0.0f);
	g_assert_cmpfloat_with_epsilon(lift, LF_PLAYER_BODY_CAST_LIFT, 0.001f);
	g_assert_cmpfloat_with_epsilon(lean, LF_PLAYER_BODY_CAST_LEAN, 0.001f);
	lf_player_body_set_strike(body, 0.5f);
	lf_player_body_get_action_shape(body, &lunge, &lift, NULL);
	g_assert_cmpfloat_with_epsilon(lunge, LF_PLAYER_BODY_LUNGE, 0.001f);
	g_assert_cmpfloat(lift, ==, 0.0f);

	/* the beast is a combat sheet: the back's attack record, no lunge */
	lf_player_body_set_beast_archive(body, 264);
	lf_player_body_set_strike(body, 0.5f);
	lf_player_body_set_cast(body, -1.0f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 9);
	g_assert_cmpint(frame, ==, 2);
	lf_player_body_get_action_shape(body, &lunge, &lift, &lean);
	g_assert_cmpfloat(lunge, ==, 0.0f);
	g_assert_cmpfloat(lift, ==, 0.0f);
	g_assert_cmpfloat(lean, ==, 0.0f);

	/* spell records once the file is long enough; attack records before */
	lf_player_body_set_strike(body, -1.0f);
	lf_player_body_set_cast(body, 0.5f);
	lf_player_body_get_frame(body, behind, &record, NULL, NULL);
	g_assert_cmpint(record, ==, 9);
	lf_player_body_set_record_count(body, 30);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 24);
	g_assert_cmpint(frame, ==, 2);

	/* back to the person: a short archive is the townsfolk sheet again */
	lf_player_body_set_beast_archive(body, -1);
	lf_player_body_set_record_count(body, 6);
	lf_player_body_set_cast(body, -1.0f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 4);
	g_assert_cmpint(frame, ==, 0);

	/* a guard's archive, forced, plays attacks once its length is known */
	lf_player_body_set_archive(body, 399);
	lf_player_body_set_record_count(body, 16);
	lf_player_body_set_strike(body, 0.0f);
	lf_player_body_get_frame(body, behind, &record, &frame, NULL);
	g_assert_cmpint(record, ==, 9);
	g_assert_cmpint(frame, ==, 0);
	lf_player_body_get_action_shape(body, &lunge, NULL, NULL);
	g_assert_cmpfloat(lunge, ==, 0.0f);
}

/* ------------------------------------------------------------------ */
/* gamepad keys                                                        */
/* ------------------------------------------------------------------ */

static gboolean
fake_reader(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	(void)user_data;
	/* only the A button and the left stick pushed up are held */
	return device == LF_INPUT_DEVICE_GAMEPAD &&
	       (code == GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN ||
	        code == LF_INPUT_GAMEPAD_AXIS_BASE + GRL_GAMEPAD_AXIS_LEFT_Y * 2);
}

static void
test_gamepad(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfInputDevice device;
	gint code;
	gboolean enabled;
	gdouble deadzone;
	const gchar *jump[] = { "PadA", NULL };
	const gchar *forward[] = { "W", "PadLeftStickUp", NULL };

	/* the names */
	g_assert_true(lf_input_parse_key("PadA", &device, &code));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_GAMEPAD);
	g_assert_cmpint(code, ==, GRL_GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
	g_assert_true(lf_input_parse_key("padstart", &device, &code));
	g_assert_cmpint(code, ==, GRL_GAMEPAD_BUTTON_MIDDLE_RIGHT);
	g_assert_true(lf_input_parse_key("PadRightStickRight", &device, &code));
	g_assert_cmpint(code, ==, LF_INPUT_GAMEPAD_AXIS_BASE + GRL_GAMEPAD_AXIS_RIGHT_X * 2 + 1);
	g_assert_true(lf_input_parse_key("PadUp", &device, &code));
	g_assert_cmpint(code, ==, GRL_GAMEPAD_BUTTON_LEFT_FACE_UP);
	g_assert_false(lf_input_parse_key("PadZ", &device, &code));
	/* keys are still keys */
	g_assert_true(lf_input_parse_key("Up", &device, &code));
	g_assert_cmpint(device, ==, LF_INPUT_DEVICE_KEY);

	/* the defaults of the new keys */
	g_object_get(config, "controls-enable-controller", &enabled, "controls-joystick-deadzone",
	             &deadzone, NULL);
	g_assert_true(enabled);
	g_assert_cmpfloat(deadzone, >, 0.0);
	g_assert_cmpstr(lf_config_get_binding(config, "transport")[0], ==, "T");

	/* bound actions follow the pad */
	lf_config_set_binding(config, "jump", jump);
	lf_config_set_binding(config, "move-forward", forward);
	input = lf_input_new(config, NULL);
	lf_input_set_reader(input, fake_reader, NULL, NULL);
	lf_input_poll(input);
	g_assert_true(lf_input_is_down(input, "jump"));
	g_assert_true(lf_input_was_pressed(input, "jump"));
	g_assert_true(lf_input_is_down(input, "move-forward"));
	g_assert_cmpuint(lf_input_get_binding_count(input, "move-forward"), ==, 2);

	/* switched off: the pad holds nothing */
	g_object_set(config, "controls-enable-controller", FALSE, NULL);
	lf_input_reload_bindings(input, config);
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "jump"));
	g_assert_false(lf_input_is_down(input, "move-forward"));
}

static void
test_config_keys(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autofree gchar *icon = NULL;
	gboolean large;
	gboolean tooltips;
	gboolean wagon;
	gboolean near_death;

	g_object_get(config, "ui-large-hud", &large, "ui-tooltips", &tooltips,
	             "ui-dungeon-exit-wagon-prompt", &wagon, "enhancements-near-death-warning",
	             &near_death, "ui-interaction-mode-icon", &icon, NULL);
	/* Daggerfall Unity's defaults */
	g_assert_false(large);
	g_assert_true(tooltips);
	g_assert_true(wagon);
	g_assert_true(near_death);
	g_assert_cmpstr(icon, ==, "classic");
}

/* ------------------------------------------------------------------ */
/* the backstory of a created character                                */
/* ------------------------------------------------------------------ */

static void
test_backstory_new_game(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;
	LfPlayerHistory *history;
	guint expected;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm4_add_m4_data(world.arena2);
	lf_tm4_add_chargen_data(world.arena2);
	g_object_set(world.config, "debug-seed", (gint64)1234, NULL);
	session = lf_ts_world_new_session(&world);
	history = lf_player_history_get_for_session(session);
	g_assert_nonnull(history);

	chargen = lf_chargen_new(session);
	g_assert_true(lf_chargen_load_data(chargen, &error));
	g_assert_no_error(error);
	doc = lf_chargen_roll_random(chargen, &error);
	g_assert_no_error(error);
	g_assert_nonnull(doc);
	expected = doc->backstory != NULL ? g_strv_length(doc->backstory) : 0;
	/* the fixture's biography writes a backstory */
	g_assert_cmpuint(expected, >, 0);
	options = lf_new_game_options_new_from_config(world.config);
	lf_new_game_options_set_character(options, doc);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, expected);
	g_assert_cmpstr(lf_player_history_get_lines(history)[0], ==, doc->backstory[0]);

	/* a quick start afterwards has none */
	{
		g_autoptr(LfNewGameOptions) quick = lf_new_game_options_new_from_config(world.config);

		g_assert_true(lf_new_game_start(session, quick, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 0);
	}
	g_clear_object(&chargen);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/parity-core/body/archives", test_body_archives);
	g_test_add_func("/parity-core/body/views", test_body_views);
	g_test_add_func("/parity-core/body/walk", test_body_walk);
	g_test_add_func("/parity-core/body/actions", test_body_actions);
	g_test_add_func("/parity-core/input/gamepad", test_gamepad);
	g_test_add_func("/parity-core/config", test_config_keys);
	g_test_add_func("/parity-core/backstory", test_backstory_new_game);
	return g_test_run();
}
