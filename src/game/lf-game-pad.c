/*
 * lf-game-pad.c - the pad in the game window: the controller watch and the
 * offer, window navigation, the focus ring, the prompts and the keyboard hint
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.1 (docs/game/controller.org).  lf_game_pad_frame() polls the
 * controller once per frame (a connected pad with no profile makes the
 * one-time offer of the "Use controller" setup, including when
 * controller.offer is turned on later; the question is queued once)
 * and tells the input map whether the pad is
 * navigating a window; lf_game_pad_nav_input() and lf_game_pad_nav_pointer()
 * are the two halves of the window routing in lf_game_route_ui_input()
 * (the d-pad moves the focus ring, the bumpers cycle the tabs, ui-back
 * closes the top window, and the confirm button clicks the focused frame by
 * way of the pointer); lf_game_draw_ui_pad() draws the ring, the prompt
 * line and the on-screen keyboard hint last.
 */

#include "lf-game-private.h"

#include <libregnum.h>

/* the controller connected: the offer is made once the UI can show it */
static void
on_pad_connected(
	LfController        *controller,
	LfControllerFamily   family,
	gpointer             user_data
){
	LfGame *game;

	(void)controller;
	(void)family;
	game = (LfGame *)user_data;
	game->pad_offer_pending = TRUE;
}

/* a hit the player took or landed: rumble */
static gboolean
on_pad_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGame *game;

	game = (LfGame *)user_data;
	if (game->controller != NULL)
		lf_controller_handle_damage(game->controller, event);
	return FALSE;
}

void
lf_game_pad_init(LfGame *game)
{
	/* the real gamepad source: raylib's pad 0, with ids from sysfs */
	game->pad_source = lrg_input_gamepad_new();
	game->controller = lf_controller_new(game->config, G_OBJECT(game->pad_source));
	g_signal_connect(game->controller, "connected", G_CALLBACK(on_pad_connected), game);
	game->pad_damage_hook = lf_hook_bus_connect(game->hooks, LF_HOOK_DAMAGE_APPLIED, on_pad_damage,
	                                            game, NULL, LF_HOOK_PRIORITY_LATE);
}

void
lf_game_pad_shutdown(LfGame *game)
{
	if (game->pad_damage_hook != 0 && game->hooks != NULL)
		lf_hook_bus_disconnect(game->hooks, game->pad_damage_hook);
	game->pad_damage_hook = 0;
	if (game->controller != NULL)
		g_signal_handlers_disconnect_by_data(game->controller, game);
	g_clear_object(&game->controller);
	g_clear_object(&game->pad_source);
}

/* whether a pad should navigate: a menu or a window is up */
static gboolean
pad_navigates(LfGame *game)
{
	if (game->ui == NULL)
		return FALSE;
	return lf_game_front_end_active(game) || lf_ui_windows_any_open(game->ui);
}

void
lf_game_pad_frame(LfGame *game)
{
	if (game->controller == NULL)
		return;

	/* chunk 1: the pad appeared, changed or went away */
	lf_controller_poll(game->controller);

	lf_controller_set_pad_in_use(game->controller,
	                             lf_input_get_last_device(game->input) == LF_INPUT_DEVICE_GAMEPAD);

	/* chunk 2: with a window up the pad's buttons are the window's */
	lf_input_set_pad_ui_mode(game->input, pad_navigates(game));

	/*
	 * One question, when a connected pad still needs it and the UI can
	 * show a box. The pending flag is that edge: the connect signal
	 * sets it, and so does the option coming on after the pad was
	 * already connected (resetting controller.offered asks again too).
	 * The latch is what keeps a later frame from queuing another copy
	 * while the first box is still up. A box that cannot be shown yet
	 * stays pending and is tried again.
	 */
	if (lf_controller_should_offer(game->controller)) {
		if (!game->pad_offer_latched)
			game->pad_offer_pending = TRUE;
	} else {
		game->pad_offer_pending = FALSE;
		game->pad_offer_latched = FALSE;
	}
	if (game->pad_offer_latched)
		game->pad_offer_pending = FALSE;
	if (game->pad_offer_pending && game->ui != NULL) {
		if (lf_controller_offer(game->controller, game->ui)) {
			game->pad_offer_pending = FALSE;
			game->pad_offer_latched = TRUE;
		}
	}
}

void
lf_game_pad_nav_input(
	LfGame *game,
	gfloat  mouse_x,
	gfloat  mouse_y
){
	if (game->ui == NULL || game->controller == NULL)
		return;

	/* the mouse moving gives the pointer back */
	lf_ui_nav_note_mouse(game->ui, mouse_x, mouse_y);
	if (!lf_input_get_gamepad_enabled(game->input))
		return;
	if (!pad_navigates(game) || !lf_ui_nav_is_active(game->ui)) {
		lf_ui_nav_clear(game->ui);
		return;
	}

	/* the d-pad moves the ring */
	if (lf_input_was_pressed(game->input, "ui-nav-up"))
		lf_ui_nav_move(game->ui, LF_UI_NAV_UP);
	if (lf_input_was_pressed(game->input, "ui-nav-down"))
		lf_ui_nav_move(game->ui, LF_UI_NAV_DOWN);
	if (lf_input_was_pressed(game->input, "ui-nav-left"))
		lf_ui_nav_move(game->ui, LF_UI_NAV_LEFT);
	if (lf_input_was_pressed(game->input, "ui-nav-right"))
		lf_ui_nav_move(game->ui, LF_UI_NAV_RIGHT);

	/* the bumpers cycle the tabs; a window without tabs pages (PageUp / PageDown) */
	if (lf_input_was_pressed(game->input, "ui-tab-previous") &&
	    !lf_ui_nav_cycle_tab(game->ui, -1))
		lf_ui_manager_key(game->ui, "PageUp", TRUE);
	if (lf_input_was_pressed(game->input, "ui-tab-next") &&
	    !lf_ui_nav_cycle_tab(game->ui, 1))
		lf_ui_manager_key(game->ui, "PageDown", TRUE);

	/* back closes the top window (Escape's way: the pause action) */
	if (lf_input_was_pressed(game->input, "ui-back") && lf_ui_windows_any_open(game->ui))
		lf_ui_windows_handle_action(game->ui, "pause");
}

void
lf_game_pad_nav_pointer(
	LfGame *game,
	gfloat *x,
	gfloat *y
){
	if (game->ui == NULL || game->controller == NULL)
		return;

	/* the stick's pointer took over: the ring is off */
	if (game->pad_pointer) {
		lf_ui_nav_clear(game->ui);
		return;
	}
	/* a ring on a frame hands the UI the frame's centre: the confirm
	 * button then clicks it like the mouse would */
	lf_ui_nav_get_pointer(game->ui, x, y);
}

/* a rectangle outline @thickness pixels in, in @color */
static void
draw_outline(
	gint            x,
	gint            y,
	gint            width,
	gint            height,
	gint            thickness,
	const GrlColor *color
){
	gint i;

	for (i = 0; i < thickness; i++) {
		grl_draw_line(x + i, y + i, x + width - 1 - i, y + i, color);
		grl_draw_line(x + i, y + height - 1 - i, x + width - 1 - i, y + height - 1 - i, color);
		grl_draw_line(x + i, y + i, x + i, y + height - 1 - i, color);
		grl_draw_line(x + width - 1 - i, y + i, x + width - 1 - i, y + height - 1 - i, color);
	}
}

/* centred text with a shadow */
static void
draw_centred(
	const gchar *text,
	gint         width,
	gint         y,
	gint         size,
	const GrlColor *ink
){
	GrlColor shadow = { 0, 0, 0, 220 };
	gint x;

	x = MAX(4, (width - grl_measure_text(text, size)) / 2);
	grl_draw_text(text, x + 1, y + 1, size, &shadow);
	grl_draw_text(text, x, y, size, ink);
}

/* whether the keyboard focus rests on a text field of a window (not a menu root) */
static gboolean
text_field_focused(LfGame *game)
{
	LfUiFrame *focus;
	const gchar *name;

	focus = lf_ui_manager_get_focus(game->ui);
	if (focus == NULL || lf_ui_frame_get_parent(focus) == lf_ui_manager_get_root(game->ui))
		return FALSE;
	name = lf_ui_frame_get_name(focus);
	/* the options window's key rows wait for a key, not for text */
	return name == NULL || !g_str_has_prefix(name, "OptionsWindow");
}

void
lf_game_draw_ui_pad(
	LfGame *game,
	gint    width,
	gint    height
){
	GrlColor gold = { 255, 214, 110, 255 };
	GrlColor dark = { 20, 12, 4, 255 };
	GrlColor ink = { 236, 232, 220, 255 };
	GrlColor hint = { 150, 205, 255, 255 };
	gfloat x;
	gfloat y;
	gfloat w;
	gfloat h;
	gboolean show_prompts;
	gboolean pad_last;
	gint size;

	if (game->ui == NULL || game->controller == NULL)
		return;

	/* the focus ring: a gold frame with a dark edge, two units thick */
	if (lf_ui_nav_get_focus_rect(game->ui, &x, &y, &w, &h)) {
		draw_outline((gint)x - 2, (gint)y - 2, (gint)w + 4, (gint)h + 4, 1, &dark);
		draw_outline((gint)x - 1, (gint)y - 1, (gint)w + 2, (gint)h + 2, 2, &gold);
	}

	/* the prompt text grows with the interface (14 pixels at scale 1 and 2, 20 at 4) */
	size = CLAMP((gint)(lf_ui_manager_get_canvas_scale(game->ui) * 5.0f), 14, 30);
	pad_last = lf_input_get_last_device(game->input) == LF_INPUT_DEVICE_GAMEPAD &&
	           lf_controller_is_connected(game->controller);
	if (!pad_last)
		return;

	/* the prompts along the bottom while a window is up */
	g_object_get(game->config, "controller-prompts", &show_prompts, NULL);
	if (show_prompts && pad_navigates(game) && lf_ui_nav_is_active(game->ui)) {
		g_autofree gchar *line = NULL;

		line = lf_controller_get_prompt_line(game->controller);
		draw_centred(line, width, height - size - 8, size, &ink);
	}

	/* the on-screen keyboard hint while a text field waits for text */
	if (text_field_focused(game)) {
		const gchar *text;

		text = lf_controller_get_keyboard_hint(game->controller);
		if (text != NULL)
			draw_centred(text, width, 6, size, &hint);
	}
}
