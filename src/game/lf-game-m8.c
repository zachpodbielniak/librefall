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
#include <math.h>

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

	/* the view for the HUD's label and the hit numbers (one frame late,
	 * which is invisible) */
	if (game->ui != NULL) {
		g_object_get(game->config, "video-fov", &fov, NULL);
		lf_camera_rig_get_target(game->rig, target);
		lf_ui_guidance_set_view(game->ui, eye, target, (gfloat)fov);
		lf_ui_hud_pieces_set_view(game->ui, eye, target, (gfloat)fov);
	}

	guidance = lf_quest_guidance_get_for_session(game->session);
	beacon = FALSE;
	beacon = lf_config_get_hud_piece(game->config, "ui-quest-beacon");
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

/* --- U8.4: camera zoom and the HUD's input --- */

/* the zoom modifier of controls.camera-zoom-modifier is held */
static gboolean
zoom_modifier_held(
	LfGame   *game,
	gboolean  shift,
	gboolean  ctrl,
	gboolean  alt
){
	gint modifier;

	modifier = LF_ZOOM_MODIFIER_CTRL;
	g_object_get(game->config, "controls-camera-zoom-modifier", &modifier, NULL);
	switch (modifier) {
	case LF_ZOOM_MODIFIER_CTRL:
		return ctrl && !alt;
	case LF_ZOOM_MODIFIER_ALT:
		return alt && !ctrl;
	case LF_ZOOM_MODIFIER_SHIFT:
		return shift && !ctrl && !alt;
	case LF_ZOOM_MODIFIER_NONE:
		return TRUE;
	case LF_ZOOM_MODIFIER_OFF:
	default:
		return FALSE;
	}
}

/*
 * input_hud_m8:
 * The wheel goes to the first that wants it: an open map zooms, Shift
 * over an action bar (with the pointer free) turns its page, the open
 * mode wheel steps, the shown quick-loot plaque cycles (no modifier
 * held), the camera zooms (controls.camera-zoom-modifier).  Then, in
 * play, the zoom keys, the quick-loot keys and the mode wheel's key.
 */
static void
input_hud_m8(
	LfGame   *game,
	gboolean  ui_consumed,
	gboolean  shift,
	gfloat    pointer_x,
	gfloat    pointer_y
){
	LfHud *hud;
	LfQuickLoot *loot;
	LfInteractionWheel *wheel;
	gboolean ctrl;
	gboolean alt;
	gboolean play;
	gboolean plaque;
	gfloat notches;

	hud = lf_hud_get_for_session(game->session);
	ctrl = grl_input_is_key_down(GRL_KEY_LEFT_CONTROL) || grl_input_is_key_down(GRL_KEY_RIGHT_CONTROL);
	alt = grl_input_is_key_down(GRL_KEY_LEFT_ALT) || grl_input_is_key_down(GRL_KEY_RIGHT_ALT);
	play = !ui_consumed && !lf_ui_windows_any_open(game->ui) && !game->paused;
	loot = hud != NULL ? lf_hud_get_quick_loot(hud) : NULL;
	wheel = hud != NULL ? lf_hud_get_interaction_wheel(hud) : NULL;
	plaque = hud != NULL && loot != NULL && lf_hud_is_enabled(hud, "ui-quick-loot") &&
	         lf_quick_loot_get_count(loot) > 0;

	/* --- the mouse wheel --- */
	notches = grl_input_get_mouse_wheel_move();
	if (notches != 0.0f) {
		if (game->ui != NULL &&
		    lf_ui_windows_map_wheel(game->ui, notches, pointer_x, pointer_y)) {
			/* an open map zoomed; the camera and the bars do not */
		} else if (shift && !game->captured &&
		    lf_ui_action_bars_wheel(game->ui, pointer_x, pointer_y, notches)) {
			/* U8.3: the bar under the pointer turned */
		} else if (play && wheel != NULL && lf_interaction_wheel_is_open(wheel)) {
			lf_interaction_wheel_step(wheel, notches > 0.0f ? -1 : 1);
		} else if (play && plaque && !shift && !ctrl && !alt) {
			lf_quick_loot_cycle(loot, notches > 0.0f ? -1 : 1);
		} else if (play && zoom_modifier_held(game, shift, ctrl, alt)) {
			lf_camera_rig_zoom(game->rig, notches);
		}
	}
	if (!play || hud == NULL)
		return;

	/* --- the zoom keys --- */
	if (lf_input_was_pressed(game->input, "camera-zoom-in"))
		lf_camera_rig_zoom(game->rig, 1.0f);
	if (lf_input_was_pressed(game->input, "camera-zoom-out"))
		lf_camera_rig_zoom(game->rig, -1.0f);

	/* --- the quick-loot keys (only while the plaque shows) --- */
	if (plaque) {
		if (lf_input_was_pressed(game->input, "quick-loot-take"))
			lf_quick_loot_take(loot);
		else if (lf_input_was_pressed(game->input, "quick-loot-take-all"))
			lf_quick_loot_take_all(loot);
		if (lf_input_was_pressed(game->input, "quick-loot-next"))
			lf_quick_loot_cycle(loot, 1);
		if (lf_input_was_pressed(game->input, "quick-loot-previous"))
			lf_quick_loot_cycle(loot, -1);
	}

	/* --- the mode wheel: held open, chosen when let go (a wheel a
	 * script opened stays until the script closes it) --- */
	if (wheel != NULL && lf_hud_is_enabled(hud, "ui-mode-wheel")) {
		if (lf_input_was_pressed(game->input, "interaction-wheel") && !lf_interaction_wheel_is_open(wheel)) {
			game->wheel_pointer[0] = 0.0f;
			game->wheel_pointer[1] = 0.0f;
			game->wheel_by_key = lf_hud_open_wheel(hud);
		} else if (game->wheel_by_key && lf_interaction_wheel_is_open(wheel) &&
		           !lf_input_is_down(game->input, "interaction-wheel")) {
			lf_hud_close_wheel(hud, TRUE);
			game->wheel_by_key = FALSE;
		}
	} else if (wheel != NULL && lf_interaction_wheel_is_open(wheel)) {
		lf_hud_close_wheel(hud, FALSE);
		game->wheel_by_key = FALSE;
	}
	if (wheel != NULL && !lf_interaction_wheel_is_open(wheel))
		game->wheel_by_key = FALSE;
}

/* the wheel's pointer stays within this many canvas units of its centre */
#define WHEEL_POINTER_RADIUS (48.0f)

gboolean
lf_game_mouse_look_m8(
	LfGame *game,
	gfloat  delta_x,
	gfloat  delta_y
){
	LfInteractionWheel *wheel;
	LfHud *hud;
	gfloat scale;
	gfloat length;

	if (game->session == NULL)
		return FALSE;
	hud = lf_hud_get_for_session(game->session);
	wheel = hud != NULL ? lf_hud_get_interaction_wheel(hud) : NULL;
	if (wheel == NULL || !lf_interaction_wheel_is_open(wheel))
		return FALSE;
	scale = game->ui != NULL ? lf_ui_manager_get_canvas_scale(game->ui) : 1.0f;
	if (scale <= 0.0f)
		scale = 1.0f;
	game->wheel_pointer[0] += delta_x / scale;
	game->wheel_pointer[1] += delta_y / scale;
	length = sqrtf(game->wheel_pointer[0] * game->wheel_pointer[0] +
	               game->wheel_pointer[1] * game->wheel_pointer[1]);
	if (length > WHEEL_POINTER_RADIUS) {
		game->wheel_pointer[0] *= WHEEL_POINTER_RADIUS / length;
		game->wheel_pointer[1] *= WHEEL_POINTER_RADIUS / length;
	}
	lf_interaction_wheel_point(wheel, game->wheel_pointer[0], game->wheel_pointer[1]);
	return TRUE;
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

	/* --- the pointer carried content and dragged boxes follow --- */
	scale = lf_ui_manager_get_canvas_scale(game->ui);
	if (scale <= 0.0f)
		scale = 1.0f;
	x = game->pad_pointer ? game->pad_pointer_at[0] : (gfloat)grl_input_get_mouse_x();
	y = game->pad_pointer ? game->pad_pointer_at[1] : (gfloat)grl_input_get_mouse_y();
	if (game->script_pointer) {
		x = game->script_pointer_at[0];
		y = game->script_pointer_at[1];
	}
	lf_ui_action_bars_set_pointer(game->ui, x / scale, y / scale);
	/* M21 (U21.3): the item tooltips follow the pointer, and the compare
	 * modifier: Shift, or the item-tooltip-compare action (a pad button) */
	lf_ui_item_tooltip_set_pointer(game->ui, x / scale, y / scale);
	{
		LfItemTooltips *tooltips;

		tooltips = lf_item_tooltips_get_for_session(game->session);
		if (tooltips != NULL) {
			lf_item_tooltips_set_compare_held(tooltips, "keyboard", shift);
			lf_item_tooltips_set_compare_held(tooltips, "action",
			                                  lf_input_is_down(game->input, "item-tooltip-compare"));
			/* M21 integration (U21.1 -> U21.3): the pad's ui-compare (LT),
			 * which still reads while a window has the pad */
			lf_item_tooltips_set_compare_held(tooltips, "pad",
			                                  lf_input_is_down(game->input, "ui-compare"));
		}
	}
	lf_ui_hud_layout_window_set_pointer(game->ui, x / scale, y / scale);

	/* --- U8.4: the wheel, the zoom, quick loot, the mode wheel --- */
	input_hud_m8(game, ui_consumed, shift, x / scale, y / scale);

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
