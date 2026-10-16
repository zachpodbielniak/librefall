/*
 * test-controls.c - M7 acceptance: the controls the parity audit missed
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity controls that docs/design/dfu-parity.org listed as
 * missing, now in (src/game/lf-controls.c, lf-input.c, lf-melee.c,
 * lf-item-template-table.c):
 *
 *   - the configuration keys of the approved plan (mouse smoothing, bow
 *     drawback, enhanced item lists, retro mode) and the joystick ones;
 *   - the default bindings of auto-run, slide, key look, center-view,
 *     switch-hand and the pad's UI actions;
 *   - LfControls: auto-run, slide, key look, center-view, analog sticks
 *     (dead zone, movement threshold, look sensitivity, a switched-off
 *     controller), mouse smoothing at different frame rates and the
 *     pad's UI pointer;
 *   - bows: drawn and held with controls.bow-drawback, released, lowered
 *     after ten seconds or on request; in the left hand with
 *     enhancements.bow-left-hand-with-switching and switch-hand.
 *
 * Hermetic: a fake reader holds nothing; keys are injected, sticks are
 * injected leans; the melee runs on the synthetic session fixture.
 */

#include "librefall.h"

#include <math.h>

#include "game/lf-controls-private.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

#define EPS (1e-3f)

/* a reader that holds nothing: only injected keys and sticks count */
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

static LfInput *
make_input(LfConfig *config)
{
	LfInput *input;

	input = lf_input_new(config, NULL);
	lf_input_set_reader(input, nothing_held, NULL, NULL);
	return input;
}

/* injects @key for one poll and polls */
static void
press(
	LfInput     *input,
	const gchar *key
){
	g_assert_true(lf_input_inject_key(input, key, 1));
	lf_input_poll(input);
}

/* ------------------------------------------------------------------ */
/* configuration and bindings                                           */

static void
test_config_keys(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	gdouble smoothing;
	gdouble threshold;
	gboolean drawback;
	gboolean enhanced;
	gboolean bow_left;
	gint retro;

	/* the plan's keys, classic defaults */
	g_object_get(config,
	             "controls-mouse-smoothing", &smoothing,
	             "controls-bow-drawback", &drawback,
	             "ui-enhanced-item-lists", &enhanced,
	             "video-retro-mode", &retro,
	             "enhancements-bow-left-hand-with-switching", &bow_left,
	             "controls-joystick-movement-threshold", &threshold,
	             NULL);
	g_assert_cmpfloat(smoothing, ==, 0.0);
	g_assert_false(drawback);
	g_assert_false(enhanced);
	g_assert_cmpint(retro, ==, LF_RETRO_MODE_OFF);
	g_assert_false(bow_left);
	g_assert_cmpfloat_with_epsilon(threshold, 0.9, 1e-9);

	/* set through the dotted keys, as YAML and -s do */
	g_assert_true(lf_config_set_from_string(config, "video.retro-mode", "320x200", &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_set_from_string(config, "controls.mouse-smoothing", "0.5", &error));
	g_assert_true(lf_config_set_from_string(config, "ui.enhanced-item-lists", "true", &error));
	g_assert_true(lf_config_set_from_string(config, "controls.bow-drawback", "true", &error));
	g_assert_no_error(error);
	g_object_get(config, "video-retro-mode", &retro, "controls-mouse-smoothing", &smoothing,
	             "ui-enhanced-item-lists", &enhanced, "controls-bow-drawback", &drawback, NULL);
	g_assert_cmpint(retro, ==, LF_RETRO_MODE_320X200);
	g_assert_cmpfloat(smoothing, ==, 0.5);
	g_assert_true(enhanced);
	g_assert_true(drawback);

	/* out of range and unknown values are refused */
	g_assert_false(lf_config_set_from_string(config, "video.retro-mode", "1024x768", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_config_set_from_string(config, "controls.mouse-smoothing", "0.95", &error));
	g_assert_nonnull(error);
}

static void
test_default_bindings(void)
{
	static const gchar *const actions[] = {
		"auto-run", "slide", "look-up", "look-down", "center-view", "switch-hand",
		"ui-click", "ui-right-click", "ui-middle-click", "ui-back"
	};
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	guint i;

	input = make_input(config);
	for (i = 0; i < G_N_ELEMENTS(actions); i++) {
		if (lf_input_get_binding_count(input, actions[i]) == 0)
			g_error("action %s has no default key", actions[i]);
	}
	/* the documented keys */
	press(input, "Home");
	g_assert_true(lf_input_was_pressed(input, "center-view"));
	press(input, "H");
	g_assert_true(lf_input_was_pressed(input, "switch-hand"));
	press(input, "PadA");
	g_assert_true(lf_input_was_pressed(input, "ui-click"));
}

/* ------------------------------------------------------------------ */
/* LfControls                                                           */

static void
test_auto_run(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfControls controls;
	LfControlsFrame frame;

	input = make_input(config);
	lf_controls_init(&controls);

	/* idle: nothing */
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.forward, ==, 0.0f);
	g_assert_false(frame.run);

	/* the toggle runs forwards on its own */
	press(input, "MouseMiddle");
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_true(controls.auto_run);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.forward, ==, 1.0f);
	g_assert_true(frame.run);
	/* strafing keeps it */
	g_assert_true(lf_input_inject_key(input, "D", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.forward, ==, 1.0f);
	g_assert_cmpfloat(frame.right, ==, 1.0f);

	/* moving backwards cancels it */
	press(input, "S");
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_false(controls.auto_run);
	g_assert_cmpfloat(frame.forward, ==, -1.0f);

	/* pressed again: on; pressed once more: off */
	lf_input_poll(input);
	press(input, "MouseMiddle");
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_true(controls.auto_run);
	lf_input_poll(input);
	press(input, "MouseMiddle");
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_false(controls.auto_run);
}

static void
test_slide_and_key_look(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfControls controls;
	LfControlsFrame frame;

	input = make_input(config);
	lf_controls_init(&controls);

	/* the turn keys turn at 90 degrees per second (left positive) */
	g_assert_true(lf_input_inject_key(input, "Left", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.5f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.turn, 45.0f, EPS);
	g_assert_cmpfloat(frame.right, ==, 0.0f);

	/* with slide held they step sideways instead */
	g_assert_true(lf_input_inject_key(input, "Left", 1));
	g_assert_true(lf_input_inject_key(input, "LeftAlt", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.5f, &frame);
	g_assert_cmpfloat(frame.turn, ==, 0.0f);
	g_assert_cmpfloat(frame.right, ==, -1.0f);
	g_assert_true(lf_input_inject_key(input, "Right", 1));
	g_assert_true(lf_input_inject_key(input, "LeftAlt", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.5f, &frame);
	g_assert_cmpfloat(frame.right, ==, 1.0f);

	/* key look up and down, and the view levelled */
	g_assert_true(lf_input_inject_key(input, "Insert", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.25f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.pitch, 22.5f, EPS);
	g_assert_true(lf_input_inject_key(input, "Delete", 1));
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.25f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.pitch, -22.5f, EPS);
	g_assert_false(frame.center);
	press(input, "Home");
	lf_controls_frame(&controls, input, config, 0.25f, &frame);
	g_assert_true(frame.center);
}

static void
test_sticks(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfControls controls;
	LfControlsFrame frame;

	input = make_input(config);
	lf_controls_init(&controls);

	/* inside the dead zone (0.25): nothing */
	lf_input_inject_stick(input, 1, -0.2f, 1);
	lf_input_poll(input);
	g_assert_cmpfloat_with_epsilon(lf_input_get_stick(input, 1), -0.2f, EPS);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.forward, ==, 0.0f);

	/* half a lean walks at 0.45 / 0.9 = half speed, a full one at 1 */
	lf_input_inject_stick(input, 1, -0.45f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.forward, 0.5f, EPS);
	lf_input_inject_stick(input, 1, -1.0f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.forward, 1.0f, EPS);
	/* sideways: strafes */
	lf_input_inject_stick(input, 0, 0.9f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.right, 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(frame.forward, 0.0f, EPS);

	/* the injection lasts its polls */
	lf_input_poll(input);
	g_assert_cmpfloat(lf_input_get_stick(input, 0), ==, 0.0f);

	/* the right stick looks: 120 degrees per second at full lean */
	lf_input_inject_stick(input, 2, 1.0f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.5f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.turn, -60.0f, EPS);
	g_object_set(config, "controls-joystick-look-sensitivity", 2.0, NULL);
	lf_input_inject_stick(input, 3, -1.0f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 0.5f, &frame);
	g_assert_cmpfloat_with_epsilon(frame.pitch, 120.0f, EPS);

	/* auto-run is cancelled by a stick pulled back */
	controls.auto_run = TRUE;
	lf_input_inject_stick(input, 1, 1.0f, 1);
	lf_input_poll(input);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_false(controls.auto_run);
	g_assert_cmpfloat_with_epsilon(frame.forward, -1.0f, EPS);

	/* a switched-off controller reads nothing */
	g_object_set(config, "controls-enable-controller", FALSE, NULL);
	lf_input_reload_bindings(input, config);
	g_assert_false(lf_input_get_gamepad_enabled(input));
	lf_input_inject_stick(input, 1, -1.0f, 1);
	lf_input_poll(input);
	g_assert_cmpfloat(lf_input_get_stick(input, 1), ==, 0.0f);
	lf_controls_frame(&controls, input, config, 1.0f / 60.0f, &frame);
	g_assert_cmpfloat(frame.forward, ==, 0.0f);
}

static void
test_mouse_smoothing(void)
{
	LfControls controls;
	gfloat yaw;
	gfloat pitch;
	gfloat total;
	guint i;

	/* off: everything at once */
	lf_controls_init(&controls);
	lf_controls_add_mouse_look(&controls, 10.0f, -4.0f);
	lf_controls_take_mouse_look(&controls, 0.0, 1.0f / 60.0f, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 10.0f);
	g_assert_cmpfloat(pitch, ==, -4.0f);
	lf_controls_take_mouse_look(&controls, 0.0, 1.0f / 60.0f, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 0.0f);

	/* 0.5 at 60 FPS: half of what remains per frame */
	lf_controls_add_mouse_look(&controls, 10.0f, 0.0f);
	lf_controls_take_mouse_look(&controls, 0.5, 1.0f / 60.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 5.0f, EPS);
	lf_controls_take_mouse_look(&controls, 0.5, 1.0f / 60.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 2.5f, EPS);

	/* at 30 FPS a frame takes 1 - 1 / (2 + 1) = two thirds */
	lf_controls_clear_mouse_look(&controls);
	lf_controls_add_mouse_look(&controls, 9.0f, 0.0f);
	lf_controls_take_mouse_look(&controls, 0.5, 1.0f / 30.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon(yaw, 6.0f, EPS);

	/* the whole turn arrives in the end; a 0 frame applies nothing */
	lf_controls_clear_mouse_look(&controls);
	lf_controls_add_mouse_look(&controls, 30.0f, 0.0f);
	lf_controls_take_mouse_look(&controls, 0.7, 0.0f, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 0.0f);
	total = 0.0f;
	for (i = 0; i < 600; i++) {
		lf_controls_take_mouse_look(&controls, 0.7, 1.0f / 60.0f, &yaw, &pitch);
		total += yaw;
	}
	g_assert_cmpfloat_with_epsilon(total, 30.0f, 0.01f);

	/* non-finite deltas are ignored */
	lf_controls_add_mouse_look(&controls, NAN, 1.0f);
	lf_controls_take_mouse_look(&controls, 0.0, 1.0f / 60.0f, &yaw, &pitch);
	g_assert_cmpfloat(fabsf(yaw), <, 0.01f);
	g_assert_cmpfloat(pitch, ==, 0.0f);
}

static void
test_pad_pointer(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(LfInput) input = NULL;
	LfControls controls;
	gfloat x;
	gfloat y;

	input = make_input(config);
	lf_controls_init(&controls);

	/* the mouse has the pointer */
	lf_input_poll(input);
	g_assert_false(lf_controls_pointer(&controls, input, config, 0.1f, 100.0f, 50.0f, 640, 400,
	                                   &x, &y));
	g_assert_cmpfloat(x, ==, 100.0f);

	/* the left stick takes it over from there: 600 px/s at full lean */
	lf_input_inject_stick(input, 0, 1.0f, 1);
	lf_input_poll(input);
	g_assert_true(lf_controls_pointer(&controls, input, config, 0.1f, 100.0f, 50.0f, 640, 400,
	                                  &x, &y));
	g_assert_cmpfloat_with_epsilon(x, 160.0f, EPS);
	g_assert_cmpfloat_with_epsilon(y, 50.0f, EPS);
	/* it stays where the stick left it */
	lf_input_poll(input);
	g_assert_true(lf_controls_pointer(&controls, input, config, 0.1f, 100.0f, 50.0f, 640, 400,
	                                  &x, &y));
	g_assert_cmpfloat_with_epsilon(x, 160.0f, EPS);
	/* inside the window */
	g_object_set(config, "controls-joystick-cursor-sensitivity", 5.0, NULL);
	lf_input_inject_stick(input, 1, -1.0f, 1);
	lf_input_poll(input);
	g_assert_true(lf_controls_pointer(&controls, input, config, 1.0f, 100.0f, 50.0f, 640, 400,
	                                  &x, &y));
	g_assert_cmpfloat(y, ==, 0.0f);

	/* the mouse moves: it has the pointer again */
	lf_input_poll(input);
	g_assert_false(lf_controls_pointer(&controls, input, config, 0.1f, 101.0f, 50.0f, 640, 400,
	                                   &x, &y));
	g_assert_cmpfloat(x, ==, 101.0f);
}

/* ------------------------------------------------------------------ */
/* bows                                                                 */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfMelee   *melee;
	LfPlayer  *player;
	LfItem    *arrows;   /* in the player's inventory */
} Fx;

static void
fx_init(Fx *fx)
{
	lf_ts_world_setup(&fx->world);
	lf_tm_add_m3_data(fx->world.arena2);
	fx->session = lf_ts_world_new_session(&fx->world);
	fx->melee = lf_session_get_melee(fx->session);
	fx->player = lf_session_get_player(fx->session);
	g_assert_nonnull(fx->melee);
	g_assert_nonnull(fx->player);
	g_assert_nonnull(lf_session_get_item_templates(fx->session));
	lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(fx->player)));
}

static void
fx_clear(Fx *fx)
{
	g_clear_object(&fx->session);
	lf_ts_world_teardown(&fx->world);
}

/* a weapon of @group_index in the player's inventory, equipped when asked */
static LfItem *
fx_weapon(
	Fx       *fx,
	gint      group_index,
	gboolean  equip
){
	g_autoptr(LfItem) weapon = NULL;
	g_autoptr(GError) error = NULL;
	LfItem *stored;

	weapon = lf_item_new_weapon(lf_session_get_item_templates(fx->session), group_index, 0,
	                            &error);
	g_assert_no_error(error);
	stored = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(fx->player)), weapon);
	if (equip)
		g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(fx->player)),
		                                     stored, NULL), !=, LF_EQUIP_SLOT_NONE);
	return stored;
}

/* the melee runs @seconds in steps of 50 ms */
static void
fx_run(
	Fx     *fx,
	gfloat  seconds
){
	gfloat t;

	for (t = 0.0f; t < seconds; t += 0.05f)
		lf_melee_update(fx->melee, 0.05f);
}

static void
test_bow_drawback(void)
{
	Fx fx;
	LfItem *bow;

	fx_init(&fx);
	g_object_set(fx.world.config, "controls-bow-drawback", TRUE, NULL);
	bow = fx_weapon(&fx, 16, TRUE);   /* short bow */
	fx.arrows = fx_weapon(&fx, 18, FALSE);
	lf_item_set_stack_count(fx.arrows, 5);
	g_assert_true(lf_melee_toggle_ready(fx.melee));
	g_assert_cmpint(lf_melee_get_weapon_type(fx.melee), ==, LF_WEAPON_TYPE_BOW);
	g_assert_true(lf_melee_get_weapon(fx.melee) == bow);

	/* held: the bow draws to frame 3 and stays drawn */
	lf_melee_set_attack_held(fx.melee, TRUE);
	fx_run(&fx, 2.0f);
	g_assert_true(lf_melee_is_swinging(fx.melee));
	g_assert_cmpint(lf_melee_get_frame(fx.melee), ==, 3);
	g_assert_true(lf_melee_is_bow_drawn(fx.melee));
	g_assert_cmpint(lf_item_get_stack_count(fx.arrows), ==, 5);

	/* released: the arrow flies and the bow goes back to idle */
	lf_melee_set_attack_held(fx.melee, FALSE);
	fx_run(&fx, 2.0f);
	g_assert_false(lf_melee_is_swinging(fx.melee));
	g_assert_cmpint(lf_item_get_stack_count(fx.arrows), ==, 4);

	/* held for more than ten seconds: lowered without a shot */
	lf_melee_set_attack_held(fx.melee, TRUE);
	fx_run(&fx, 11.0f);
	g_assert_false(lf_melee_is_swinging(fx.melee));
	g_assert_false(lf_melee_is_bow_drawn(fx.melee));
	lf_melee_set_attack_held(fx.melee, FALSE);
	fx_run(&fx, 1.0f);
	g_assert_cmpint(lf_item_get_stack_count(fx.arrows), ==, 4);

	/* lowered on request (activate) */
	lf_melee_set_attack_held(fx.melee, TRUE);
	fx_run(&fx, 1.0f);
	g_assert_true(lf_melee_is_bow_drawn(fx.melee));
	g_assert_true(lf_melee_lower_bow(fx.melee));
	g_assert_false(lf_melee_is_swinging(fx.melee));
	g_assert_false(lf_melee_lower_bow(fx.melee));
	lf_melee_set_attack_held(fx.melee, FALSE);
	fx_run(&fx, 1.0f);
	g_assert_cmpint(lf_item_get_stack_count(fx.arrows), ==, 4);

	/* without the option a press shoots at once, held or not */
	g_object_set(fx.world.config, "controls-bow-drawback", FALSE, "controls-weapon-swing-mode",
	             LF_WEAPON_SWING_MODE_CLICK, NULL);
	lf_melee_set_attack_held(fx.melee, TRUE);
	fx_run(&fx, 2.0f);
	g_assert_false(lf_melee_is_bow_drawn(fx.melee));
	g_assert_cmpint(lf_item_get_stack_count(fx.arrows), ==, 3);
	lf_melee_set_attack_held(fx.melee, FALSE);
	fx_clear(&fx);
}

static void
test_bow_left_hand(void)
{
	Fx fx;
	LfEquipTable *equip;
	LfItem *dagger;
	LfItem *bow;

	fx_init(&fx);
	equip = lf_entity_get_equipment(LF_ENTITY(fx.player));

	/* classic: a bow takes both hands, the dagger leaves */
	dagger = fx_weapon(&fx, 0, TRUE);
	g_assert_cmpint(lf_equip_table_get_slot(equip, dagger), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	bow = fx_weapon(&fx, 16, TRUE);
	g_assert_cmpint(lf_equip_table_get_slot(equip, bow), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpint(lf_equip_table_get_slot(equip, dagger), ==, LF_EQUIP_SLOT_NONE);
	g_assert_true(lf_melee_toggle_ready(fx.melee));
	/* switch-hand means nothing with the right handedness */
	g_assert_false(lf_melee_switch_hand(fx.melee));

	/* the option: bows go in the left hand beside the dagger */
	g_object_set(fx.world.config, "enhancements-bow-left-hand-with-switching", TRUE, NULL);
	lf_equip_table_unequip(equip, bow);
	g_assert_cmpint(lf_equip_table_equip(equip, dagger, NULL), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpint(lf_equip_table_equip(equip, bow, NULL), ==, LF_EQUIP_SLOT_LEFT_HAND);
	g_assert_cmpint(lf_equip_table_get_slot(equip, dagger), ==, LF_EQUIP_SLOT_RIGHT_HAND);

	/* the right hand's dagger attacks until switch-hand picks the bow,
	 * which is drawn as it is (not mirrored) */
	g_assert_true(lf_melee_get_weapon(fx.melee) == dagger);
	g_assert_true(lf_melee_switch_hand(fx.melee));
	g_assert_true(lf_melee_get_using_left_hand(fx.melee));
	g_assert_true(lf_melee_get_weapon(fx.melee) == bow);
	g_assert_cmpint(lf_melee_get_weapon_type(fx.melee), ==, LF_WEAPON_TYPE_BOW);
	g_assert_false(lf_melee_is_left_hand(fx.melee));
	g_assert_true(lf_melee_switch_hand(fx.melee));
	g_assert_true(lf_melee_get_weapon(fx.melee) == dagger);

	/* an empty left hand cannot be chosen */
	lf_equip_table_unequip(equip, bow);
	g_assert_false(lf_melee_switch_hand(fx.melee));
	fx_clear(&fx);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/controls/config-keys", test_config_keys);
	g_test_add_func("/controls/default-bindings", test_default_bindings);
	g_test_add_func("/controls/auto-run", test_auto_run);
	g_test_add_func("/controls/slide-key-look", test_slide_and_key_look);
	g_test_add_func("/controls/sticks", test_sticks);
	g_test_add_func("/controls/mouse-smoothing", test_mouse_smoothing);
	g_test_add_func("/controls/pad-pointer", test_pad_pointer);
	g_test_add_func("/controls/bow-drawback", test_bow_drawback);
	g_test_add_func("/controls/bow-left-hand", test_bow_left_hand);
	return g_test_run();
}
