/*
 * lf-ui-death-screen.c - the death screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The screen fades to black over two seconds and shows the death art
 * (DIE_00I0.IMG from the user's ARENA2) three seconds after the death,
 * the timing of Daggerfall Unity's PlayerDeath (FadeDuration,
 * TimeBeforeReset; MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).  A click
 * or Escape then returns to the title menu as DFU does (StateManager
 * back to the start state), when a front end presents the game; without
 * one (a game started from the command line) it opens the load window,
 * or starts a new game when there is no save to load.  See
 * docs/ui/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>

#define DEATH_ART "classic:DIE_00I0.IMG"

/* M21 (U21.6): the spirit prompt's buttons (click ids) */
#define DEATH_ID_ANY     (0)
#define DEATH_ID_ACCEPT  (1)
#define DEATH_ID_RELEASE (2)

/*
 * death_spirit:
 * M21 (U21.6): the session's spirit when death.mode spirit holds the
 * dead at the release prompt, else NULL (the classic death screen).
 */
static LfSpirit *
death_spirit(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfSpirit *spirit;

	session = lf_ui_windows_get_session(w);
	spirit = session != NULL ? lf_spirit_get_for_session(session) : NULL;
	if (spirit == NULL || !lf_spirit_is_enabled(spirit) || lf_spirit_get_state(spirit) != LF_SPIRIT_STATE_DEAD)
		return NULL;
	return spirit;
}

/* the prompt: "Release spirit" and, while someone offers one, "Accept resurrection" */
static void
death_apply_prompt(LfUiWindows *w)
{
	g_autofree gchar *accept = NULL;
	LfSpirit *spirit;
	const gchar *from;
	gdouble left;
	gboolean show;

	spirit = death_spirit(w);
	show = spirit != NULL && w->death_ready;
	lf_ui_win_set_shown(w, "DeathScreenRelease", show);
	from = show ? lf_spirit_get_offer(spirit, &left) : NULL;
	lf_ui_win_set_shown(w, "DeathScreenAccept", from != NULL);
	if (from != NULL) {
		if (left > 0.0)
			accept = g_strdup_printf("Accept resurrection (%s, %d s)", from, (gint)ceil(left));
		else
			accept = g_strdup_printf("Accept resurrection (%s)", from);
		lf_ui_win_set_text(w, "DeathScreenAcceptText", accept);
	}
	lf_ui_win_set_text(w, "DeathScreenReleaseText", "Release spirit");
}

/* fade and art from the elapsed time */
static void
death_apply(LfUiWindows *w)
{
	LfUiFrame *fade;
	gfloat alpha;

	alpha = (gfloat)CLAMP(w->death_time / LF_UI_WIN_DEATH_FADE_SECONDS, 0.0, 1.0);
	fade = lf_ui_win_get(w, "DeathScreenFade", LF_TYPE_UI_TEXTURE);
	if (fade != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(fade), 0.0f, 0.0f, 0.0f, alpha);
	w->death_ready = w->death_time >= LF_UI_WIN_DEATH_SCREEN_SECONDS;
	lf_ui_win_set_shown(w, "DeathScreenImage", w->death_ready);
	death_apply_prompt(w);
}

void
lf_ui_death_screen_reset(
	LfUiWindows *w,
	gboolean     ready
){
	w->death_time = ready ? LF_UI_WIN_DEATH_SCREEN_SECONDS : 0.0;
	death_apply(w);
}

/*
 * lf_ui_death_screen_advance:
 * DFU returns to the title menu after a death: with a front end that
 * presents the game, the death screen closes and the front end goes
 * back to its title (LfGame then shows the menu).  Without a front end
 * librefall goes straight to what the player would pick there: the load
 * window when a save exists, else a new game with the configured start.
 * M11 (U11.5): with death.mode respawn the click brings the player back
 * (lf_combat_feel_respawn()) and the screen closes.
 */
void
lf_ui_death_screen_advance(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	LfSaveGame *saves;

	if (!w->death_ready)
		return;
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;

	/* --- M21 (U21.6): death.mode spirit: the click releases the spirit --- */
	if (death_spirit(w) != NULL) {
		LfSpirit *spirit;

		spirit = death_spirit(w);
		if (lf_spirit_release(spirit, &error)) {
			/* the gaps unit G5: online the realm answers later; the
			 * prompt stays until the ghost stands (death_on_update) */
			if (lf_spirit_get_state(spirit) != LF_SPIRIT_STATE_DEAD)
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
			return;
		}
		/* a hook refused or the place cannot be entered: stay at the prompt */
		g_message("death screen: no release: %s", error->message);
		lf_session_post_message(session, error->message);
		g_clear_error(&error);
		return;
	}

	/* --- M11 (U11.5): death.mode respawn brings the player back --- */
	if (lf_combat_feel_get_for_session(session) != NULL &&
	    lf_combat_feel_get_death_mode(lf_combat_feel_get_for_session(session)) == LF_DEATH_MODE_RESPAWN) {
		if (lf_combat_feel_respawn(lf_combat_feel_get_for_session(session), &error)) {
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
			return;
		}
		/* a hook refused or the point cannot be entered: the classic way */
		g_message("death screen: no respawn: %s", error->message);
		g_clear_error(&error);
	}

	/* --- M13 (U13.9): with activities.permadeath the heir continues --- */
	if (lf_activities_get_for_session(session) != NULL &&
	    lf_activities_heir_waits(lf_activities_get_for_session(session))) {
		if (lf_activities_continue_line(lf_activities_get_for_session(session), LF_FAMILY_FATE_DEAD, NULL,
		                                &error) != NULL) {
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
			return;
		}
		g_warning("death: no heir: %s", error->message);
		g_clear_error(&error);
	}

	/* --- the title menu of the front end --- */
	front_end = (LfFrontEnd *)g_weak_ref_get(&w->front_end);
	if (front_end != NULL && lf_front_end_get_session(front_end) == session &&
	    lf_front_end_get_stage(front_end) == LF_FRONT_END_STAGE_GAME) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
		lf_front_end_return_to_title(front_end);
		return;
	}

	saves = lf_session_get_save_game(session);
	if (saves != NULL)
		slots = lf_save_game_list_slots(saves, NULL);
	if (slots != NULL && slots->len > 0) {
		/* the load window covers the death screen; leaving it comes back */
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_LOAD);
		return;
	}

	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
	options = lf_new_game_options_new_from_config(lf_session_get_config(session));
	if (!lf_new_game_start(session, options, &error)) {
		g_message("death screen: no new game: %s", error->message);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_DEATH);
		lf_ui_death_screen_reset(w, TRUE);
	}
}

static void
death_on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)slot;
	w = (LfUiWindows *)user_data;
	if (!lf_ui_frame_is_visible(frame))
		return;
	/* M21 (U21.6): the spirit left the prompt elsewhere (a script, a mod,
	 * the spirit action): the screen goes with it */
	{
		g_autoptr(LfSession) session = NULL;
		LfSpirit *spirit;

		session = lf_ui_windows_get_session(w);
		spirit = session != NULL ? lf_spirit_get_for_session(session) : NULL;
		if (spirit != NULL && lf_spirit_is_enabled(spirit) &&
		    lf_spirit_get_state(spirit) != LF_SPIRIT_STATE_DEAD && !lf_session_is_player_dead(session)) {
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
			return;
		}
	}
	if (w->death_ready) {
		/* M21 (U21.6): the offer's clock runs while the prompt shows */
		death_apply_prompt(w);
		return;
	}
	w->death_time += args != NULL ? lf_hook_event_get_double(args, "delta", 0.0) : 0.0;
	death_apply(w);
}

/* M21 (U21.6): the buttons of the spirit prompt */
static void
death_on_button(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfSpirit *spirit;

	(void)args;
	spirit = death_spirit(w);
	session = lf_ui_windows_get_session(w);
	if (spirit == NULL || !w->death_ready || session == NULL)
		return;
	if (id == DEATH_ID_ACCEPT) {
		if (lf_spirit_accept_offer(spirit, &error)) {
			/* the gaps unit G5: a realm's answer closes it later */
			if (lf_spirit_get_state(spirit) != LF_SPIRIT_STATE_DEAD)
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DEATH);
		} else
			lf_session_post_message(session, error->message);
		return;
	}
	lf_ui_death_screen_advance(w);
}

static void
death_on_click(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)id;
	(void)args;
	lf_ui_death_screen_advance(w);
}

/* a prompt button: a dark box with its label, clickable */
static void
death_make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gint          id,
	GError      **error
){
	g_autofree gchar *text_name = NULL;
	LfUiFrame *button;
	LfUiFrame *text;

	button = lf_ui_win_make(w, "Texture", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, x, y, id == DEATH_ID_ACCEPT ? 180.0f : 120.0f, 14.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(button), 0.1f, 0.1f, 0.14f, 0.92f);
	lf_ui_frame_set_level(button, lf_ui_frame_get_level(panel) + 10);
	lf_ui_win_on_click(button, w, death_on_button, id);
	text_name = g_strdup_printf("%sText", name);
	text = lf_ui_win_make(w, "FontString", text_name, button, error);
	if (text != NULL) {
		lf_ui_frame_set_point(text, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(text), 0.9f, 0.9f, 0.78f, 1.0f);
	}
}

/*
 * lf_ui_death_screen_create:
 * DeathScreen (input-opaque, no dim: the fade does it), DeathScreenFade
 * over the whole canvas, DeathScreenPanel with DeathScreenImage.
 */
LfUiFrame *
lf_ui_death_screen_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *fade;
	LfUiFrame *image;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_DEATH_SCREEN_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the death screen (%s) already exists",
		            LF_UI_DEATH_SCREEN_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_DEATH_SCREEN_NAME, 0.0f, &panel, &local);
	fade = lf_ui_win_make(w, "Texture", "DeathScreenFade", root, &local);
	if (fade != NULL) {
		lf_ui_frame_set_all_points(fade, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(fade), 0.0f, 0.0f, 0.0f, 0.0f);
		/* the fade lies under the art panel */
		if (panel != NULL)
			lf_ui_frame_set_level(panel, lf_ui_frame_get_level(fade) + 1);
	}
	image = lf_ui_win_make(w, "Texture", "DeathScreenImage", panel, &local);
	if (image != NULL) {
		lf_ui_frame_set_all_points(image, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(image), DEATH_ART);
		lf_ui_frame_hide(image);
	}
	/* M21 (U21.6): the spirit prompt, over the art */
	death_make_button(w, panel, "DeathScreenRelease", 100.0f, 150.0f, DEATH_ID_RELEASE, &local);
	death_make_button(w, panel, "DeathScreenAccept", 70.0f, 168.0f, DEATH_ID_ACCEPT, &local);
	lf_ui_win_set_shown(w, "DeathScreenRelease", FALSE);
	lf_ui_win_set_shown(w, "DeathScreenAccept", FALSE);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_DEATH_SCREEN_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, death_on_update,
	                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
	lf_ui_win_on_click(root, w, death_on_click, 0);
	return root;
}
