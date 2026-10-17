/*
 * lf-game-m8.c - the M8 units' presentation in the game window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.2 (quest log and guidance): the waypoint's beacon of light in the
 * 3D pass (libregnum's LrgBeacon over the position #LfQuestGuidance
 * resolves: the next door, the exit, the person, a corner of the path),
 * with ui.quest-beacon at the town and exact tiers, and the view the
 * HUD places the beacon's label for.
 *
 * U8.3 (action bars and macros): the keys the key binding window waits
 * for (raw key presses and gamepad buttons, before any action sees
 * them), the action bar keys while no window is open, Shift and the
 * wheel over a bar, the pointer the carried content follows, the
 * gamepad cursor assist, the modifier keys macro conditions see, and
 * the device of the last input for the key labels' gamepad glyphs.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the beacon's colour: the gold of the quest marks */
#define BEACON_R (250)
#define BEACON_G (205)
#define BEACON_B (50)

void
lf_game_draw_world_m8(
	LfGame       *game,
	const gfloat *eye
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	LfQuestGuidance *guidance;
	LrgBeaconShape shape;
	gboolean beacon;
	gdouble fov;
	gfloat target[3];

	if (game->session == NULL)
		return;

	/* the view for the HUD's label (one frame late, which is invisible) */
	if (game->ui != NULL) {
		g_object_get(game->config, "video-fov", &fov, NULL);
		lf_camera_rig_get_target(game->rig, target);
		lf_ui_guidance_set_view(game->ui, eye, target, (gfloat)fov);
	}

	guidance = lf_quest_guidance_get_for_session(game->session);
	beacon = FALSE;
	g_object_get(game->config, "ui-quest-beacon", &beacon, NULL);
	if (guidance == NULL || !beacon ||
	    lf_quest_guidance_get_tier(guidance) == LF_QUEST_GUIDANCE_TIER_JOURNAL ||
	    (game->ui != NULL && lf_ui_windows_any_open(game->ui)))
		return;
	w = lf_quest_guidance_get_waypoint(guidance, 0);
	if (w == NULL || !w->has_position || w->step == LF_QUEST_WAYPOINT_STEP_AREA ||
	    w->step == LF_QUEST_WAYPOINT_STEP_HERE || w->step == LF_QUEST_WAYPOINT_STEP_NONE)
		return;
	if (lrg_beacon_compute(NULL, eye, w->position, lf_session_get_time(game->session), &shape))
		lrg_beacon_draw(&shape, BEACON_R, BEACON_G, BEACON_B);
}

/* --- U8.3: action bars and macros --- */

gboolean
lf_game_capture_keys_m8(LfGame *game)
{
	gboolean taken;
	gint code;
	gint b;

	if (game->ui == NULL || !lf_ui_keybind_window_is_capturing(game->ui))
		return FALSE;
	taken = FALSE;
	/* keyboard keys, in the order they were pressed */
	while ((code = (gint)grl_input_get_key_pressed()) > 0) {
		g_autofree gchar *name = NULL;

		name = lf_input_key_name(code);
		if (name != NULL && lf_ui_keybind_window_key(game->ui, name))
			taken = TRUE;
	}
	/* the gamepad's buttons (the window binds them like keys) */
	if (lf_input_get_gamepad_enabled(game->input) && grl_input_is_gamepad_available(0)) {
		for (b = GRL_GAMEPAD_BUTTON_LEFT_FACE_UP; b <= GRL_GAMEPAD_BUTTON_RIGHT_THUMB; b++) {
			g_autofree gchar *name = NULL;

			if (!grl_input_is_gamepad_button_pressed(0, (GrlGamepadButton)b))
				continue;
			name = lf_input_gamepad_name(b);
			if (name != NULL && lf_ui_keybind_window_key(game->ui, name))
				taken = TRUE;
		}
	}
	/* the side mouse buttons (the left one clicks the window) */
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_MIDDLE))
		taken |= lf_ui_keybind_window_key(game->ui, "MouseMiddle");
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_SIDE))
		taken |= lf_ui_keybind_window_key(game->ui, "MouseSide");
	if (grl_input_is_mouse_button_pressed(GRL_MOUSE_BUTTON_EXTRA))
		taken |= lf_ui_keybind_window_key(game->ui, "MouseExtra");
	return taken;
}

void
lf_game_input_m8(
	LfGame   *game,
	gboolean  ui_consumed
){
	LfActionBars *bars;
	LfMacroRunner *runner;
	gboolean shift;
	gfloat scale;
	gfloat x;
	gfloat y;

	if (game->session == NULL || game->ui == NULL)
		return;
	bars = lf_action_bars_get_for_session(game->session);
	runner = lf_macro_runner_get_for_session(game->session);

	/* --- the input the bars and the glyphs read --- */
	if (bars != NULL)
		lf_action_bars_set_input(bars, game->input);
	lf_ui_action_bars_set_input(game->ui, game->input);
	{
		g_autoptr(GrlVector2) motion = NULL;

		motion = grl_input_get_mouse_delta();
		if (!game->pad_pointer && motion != NULL && (motion->x != 0.0f || motion->y != 0.0f) &&
		    !game->captured)
			lf_input_set_last_device(game->input, LF_INPUT_DEVICE_KEY);
	}

	/* --- the modifiers macro conditions see --- */
	shift = grl_input_is_key_down(GRL_KEY_LEFT_SHIFT) || grl_input_is_key_down(GRL_KEY_RIGHT_SHIFT);
	if (runner != NULL)
		lf_macro_runner_set_modifiers(runner,
			(shift ? LF_MACRO_MOD_SHIFT : 0u) |
			(grl_input_is_key_down(GRL_KEY_LEFT_CONTROL) || grl_input_is_key_down(GRL_KEY_RIGHT_CONTROL)
			     ? LF_MACRO_MOD_CTRL : 0u) |
			(grl_input_is_key_down(GRL_KEY_LEFT_ALT) || grl_input_is_key_down(GRL_KEY_RIGHT_ALT)
			     ? LF_MACRO_MOD_ALT : 0u));

	/* --- the pointer carried content follows; Shift and the wheel --- */
	scale = lf_ui_manager_get_canvas_scale(game->ui);
	if (scale <= 0.0f)
		scale = 1.0f;
	x = game->pad_pointer ? game->pad_pointer_at[0] : (gfloat)grl_input_get_mouse_x();
	y = game->pad_pointer ? game->pad_pointer_at[1] : (gfloat)grl_input_get_mouse_y();
	lf_ui_action_bars_set_pointer(game->ui, x / scale, y / scale);
	if (shift && !game->captured) {
		gfloat wheel;

		wheel = grl_input_get_mouse_wheel_move();
		if (wheel != 0.0f)
			lf_ui_action_bars_wheel(game->ui, x / scale, y / scale, wheel);
	}

	/* --- the bars' keys, in play only (a window takes the keys) --- */
	if (bars == NULL || ui_consumed || lf_ui_windows_any_open(game->ui) || game->paused)
		return;
	{
		guint bar;
		guint index;

		if (lf_input_was_pressed(game->input, "action-bar-page-next"))
			lf_action_bars_handle_action(bars, "action-bar-page-next");
		if (lf_input_was_pressed(game->input, "action-bar-page-previous"))
			lf_action_bars_handle_action(bars, "action-bar-page-previous");
		for (bar = 0; bar < lf_action_bars_get_count(bars); bar++) {
			for (index = 0; index < LF_ACTION_BAR_SLOTS; index++) {
				g_autofree gchar *action = lf_action_bars_get_action_name(bar, index);

				if (lf_input_was_pressed(game->input, action))
					lf_action_bars_handle_action(bars, action);
			}
		}
	}
}

gboolean
lf_game_assist_pointer_m8(
	LfGame *game,
	gfloat *x,
	gfloat *y
){
	gfloat scale;
	gfloat ax;
	gfloat ay;

	if (game->ui == NULL || !game->pad_pointer)
		return FALSE;
	scale = lf_ui_manager_get_canvas_scale(game->ui);
	if (scale <= 0.0f)
		return FALSE;
	if (!lf_ui_action_bars_assist_pointer(game->ui, *x / scale, *y / scale, &ax, &ay))
		return FALSE;
	*x = ax * scale;
	*y = ay * scale;
	return TRUE;
}
