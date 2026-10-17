/*
 * lf-ui-pause-menu.c - the pause menu
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The classic options panel (OPTN00I0.IMG from the user's ARENA2) with
 * invisible buttons over its art: save, load, exit (with a yes/no
 * confirmation), continue, controls (a note pointing at the options
 * window's keys page), the sound and music volume bars, the
 * "full screen" tick (classic: the view without the HUD) and the head
 * bobbing tick.  M4 (U4.7) adds a labelled Options button under the art
 * that opens the options window over the pause menu.  Button rectangles, the bar length and the tick
 * rectangles are Daggerfall Unity's DaggerfallPauseOptionsWindow (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).  The detail bar has
 * no librefall setting yet and is not shown.  See docs/ui/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>

#define PAUSE_ART           "classic:OPTN00I0.IMG"
#define PAUSE_PANEL_Y       (40.0f)
#define PAUSE_PANEL_W       (150.0f)   /* until the skin reports the art's size */
#define PAUSE_PANEL_H       (80.0f)
#define PAUSE_BAR_MAX       (109.1f)
#define PAUSE_BAR_HEIGHT    (5.5f)

enum {
	PAUSE_SAVE,
	PAUSE_LOAD,
	PAUSE_EXIT,
	PAUSE_CONTINUE,
	PAUSE_CONTROLS,
	PAUSE_FULL_SCREEN,
	PAUSE_HEAD_BOBBING,
	PAUSE_SOUND,
	PAUSE_MUSIC,
	PAUSE_CONFIRM_YES,
	PAUSE_CONFIRM_NO,
	PAUSE_OPTIONS
};

/* DaggerfallUI.DaggerfallUnityDefaultCheckboxToggleColor, approximately */
static const gfloat tick_color[4] = { 0.70f, 0.55f, 0.35f, 1.0f };

/* a bar's level fill: @fraction of the bar */
static void
set_bar(
	LfUiWindows *w,
	const gchar *name,
	gdouble      fraction
){
	LfUiFrame *level;

	level = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (level == NULL)
		return;
	fraction = CLAMP(fraction, 0.0, 1.0);
	lf_ui_win_place(level, 0.0f, 1.0f, PAUSE_BAR_MAX * (gfloat)fraction, 3.5f);
	if (fraction <= 0.0)
		lf_ui_frame_hide(level);
	else
		lf_ui_frame_show(level);
}

/* whether the classic HUD is shown (the "full screen" tick is its inverse) */
static gboolean
hud_shown(LfUiWindows *w)
{
	LfUiFrame *hud;

	hud = lf_ui_manager_get_frame(w->ui, LF_UI_HUD_NAME);
	return hud != NULL && lf_ui_frame_is_shown(hud);
}

void
lf_ui_pause_menu_refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfUiFrame *options;
	gdouble sfx;
	gdouble music;
	gboolean bobbing;
	guint width;
	guint height;

	session = lf_ui_windows_get_session(w);

	/* the panel takes the art's own size when the skin knows it */
	options = lf_ui_win_get(w, "PauseMenuOptions", LF_TYPE_UI_FRAME);
	if (options != NULL && lf_ui_win_image_size(w, PAUSE_ART, &width, &height) &&
	    width > 0 && height > 0)
		lf_ui_frame_set_size(options, (gfloat)width, (gfloat)height);

	sfx = 1.0;
	music = 1.0;
	bobbing = TRUE;
	if (session != NULL)
		g_object_get(lf_session_get_config(session),
		             "audio-sfx-volume", &sfx,
		             "audio-music-volume", &music,
		             "controls-head-bobbing", &bobbing,
		             NULL);
	set_bar(w, "PauseMenuSoundLevel", sfx);
	set_bar(w, "PauseMenuMusicLevel", music);
	lf_ui_win_set_shown(w, "PauseMenuHeadBobbingTick", bobbing);
	lf_ui_win_set_shown(w, "PauseMenuFullScreenTick", hud_shown(w));

	lf_ui_win_set_shown(w, "PauseMenuConfirm", w->confirm_quit);
	lf_ui_win_set_text(w, "PauseMenuNote", w->pause_note);
}

/*
 * bar_fraction:
 * DFU SoundBar_OnMouseClick: the click's distance into the bar, snapped
 * to full and mute at the ends, rounded to hundredths.
 */
static gdouble
bar_fraction(
	LfUiWindows *w,
	const gchar *bar_name,
	LfHookEvent *args
){
	LfUiFrame *bar;
	LfUiRect rect;
	gdouble x;
	gdouble fraction;

	bar = lf_ui_manager_get_frame(w->ui, bar_name);
	if (bar == NULL || args == NULL || !lf_ui_frame_get_rect(bar, &rect))
		return -1.0;
	x = lf_hook_event_get_double(args, "x", (gdouble)rect.x) - (gdouble)rect.x;
	fraction = x / (gdouble)PAUSE_BAR_MAX;
	if (fraction > 0.99)
		fraction = 1.0;
	else if (fraction < 0.01)
		fraction = 0.0;
	return floor(fraction * 100.0 + 0.5) / 100.0;
}

static void
pause_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	LfConfig *config;
	gdouble fraction;
	gboolean bobbing;
	LfUiFrame *hud;

	session = lf_ui_windows_get_session(w);
	config = session != NULL ? lf_session_get_config(session) : NULL;

	/* the confirmation is modal: only its buttons work */
	if (w->confirm_quit && id != PAUSE_CONFIRM_YES && id != PAUSE_CONFIRM_NO)
		return;

	switch (id) {
	case PAUSE_SAVE:
		if (session != NULL && lf_session_is_player_dead(session)) {
			g_free(w->pause_note);
			w->pause_note = g_strdup(LF_N("You cannot save now."));
			break;
		}
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PAUSE);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_SAVE);
		return;
	case PAUSE_LOAD:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PAUSE);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_LOAD);
		return;
	case PAUSE_EXIT:
		w->confirm_quit = TRUE;
		break;
	case PAUSE_CONFIRM_YES:
		w->confirm_quit = FALSE;
		if (session != NULL)
			lf_session_request_quit(session, 0);
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PAUSE);
		return;
	case PAUSE_CONFIRM_NO:
		w->confirm_quit = FALSE;
		break;
	case PAUSE_CONTINUE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PAUSE);
		return;
	case PAUSE_CONTROLS:
		/* the key bindings are a page of the options window (M4) */
		g_free(w->pause_note);
		w->pause_note = g_strdup(LF_N("Key bindings: Options, Keys page."));
		break;
	case PAUSE_OPTIONS:
		/* over the pause menu: Escape or Close comes back here */
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_OPTIONS);
		return;
	case PAUSE_FULL_SCREEN:
		hud = lf_ui_manager_get_frame(w->ui, LF_UI_HUD_NAME);
		if (hud != NULL) {
			if (lf_ui_frame_is_shown(hud))
				lf_ui_frame_hide(hud);
			else
				lf_ui_frame_show(hud);
		}
		break;
	case PAUSE_HEAD_BOBBING:
		if (config != NULL) {
			g_object_get(config, "controls-head-bobbing", &bobbing, NULL);
			g_object_set(config, "controls-head-bobbing", !bobbing, NULL);
		}
		break;
	case PAUSE_SOUND:
		fraction = bar_fraction(w, "PauseMenuSoundBar", args);
		if (config != NULL && fraction >= 0.0)
			g_object_set(config, "audio-sfx-volume", fraction, NULL);
		break;
	case PAUSE_MUSIC:
		fraction = bar_fraction(w, "PauseMenuMusicBar", args);
		if (config != NULL && fraction >= 0.0)
			g_object_set(config, "audio-music-volume", fraction, NULL);
		break;
	default:
		break;
	}
	lf_ui_pause_menu_refresh(w);
}

/* an invisible button over the art */
static LfUiFrame *
pause_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, pause_action, id);
	return button;
}

/* a solid-colour part (ticks, bar levels) */
static LfUiFrame *
pause_fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *fill;

	fill = lf_ui_win_make(w, "Texture", name, parent, error);
	if (fill == NULL)
		return NULL;
	lf_ui_win_place(fill, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(fill), tick_color[0], tick_color[1],
	                        tick_color[2], tick_color[3]);
	return fill;
}

/* a centred label on a button */
static void
set_label(
	LfUiFrame   *button,
	const gchar *text
){
	LfUiFontString *label;

	lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (label == NULL)
		return;
	lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
	lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
	                      0.0f, 0.0f);
}

/*
 * plaque:
 * M7 polish: the buttons librefall adds beside the classic art (no
 * classic counterpart) stood as bare text under the art and read as a
 * stray label.  A bevelled dark plaque under them makes them buttons:
 * a light stone border and a dark face, @width x @height, anchored with
 * its top centre @dy below the bottom of @below.  Created before the
 * button so it draws under it.
 */
static void
plaque(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	LfUiFrame    *below,
	gfloat        dy,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	g_autofree gchar *face_name = NULL;
	LfUiFrame *border;
	LfUiFrame *face;

	if (parent == NULL || (error != NULL && *error != NULL))
		return;
	border = lf_ui_win_make(w, "Texture", name, parent, error);
	if (border == NULL)
		return;
	lf_ui_frame_set_point(border, LF_UI_POINT_TOP, below, LF_UI_POINT_BOTTOM, 0.0f, dy);
	lf_ui_frame_set_size(border, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(border), 0.55f, 0.53f, 0.50f, 1.0f);
	face_name = g_strconcat(name, LF_N("Face"), NULL);
	face = lf_ui_win_make(w, "Texture", face_name, border, error);
	if (face == NULL)
		return;
	lf_ui_frame_set_point(face, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(face, width - 2.0f, height - 2.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(face), 0.20f, 0.17f, 0.14f, 1.0f);
}

/* the yes/no box of the exit button */
static void
build_confirm(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *text;
	LfUiFrame *button;

	box = lf_ui_win_make(w, "Texture", "PauseMenuConfirm", panel, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, 120.0f, 34.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.0f, 0.0f, 0.0f, 0.9f);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 10);
	lf_ui_frame_set_mouse_enabled(box, TRUE);
	lf_ui_frame_hide(box);

	text = lf_ui_win_make(w, "FontString", "PauseMenuConfirmText", box, error);
	if (text == NULL)
		return;
	lf_ui_frame_set_point(text, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 5.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(text), LF_N("Quit the game?"));

	button = pause_button(w, box, "PauseMenuConfirmYes", 20.0f, 18.0f, 35.0f, 11.0f,
	                      PAUSE_CONFIRM_YES, error);
	if (button != NULL)
		set_label(button, LF_N("Yes"));
	button = pause_button(w, box, "PauseMenuConfirmNo", 65.0f, 18.0f, 35.0f, 11.0f,
	                      PAUSE_CONFIRM_NO, error);
	if (button != NULL)
		set_label(button, LF_N("No"));
}

/*
 * lf_ui_pause_menu_create:
 * PauseMenu > PauseMenuPanel (320x200) > PauseMenuOptions (the art,
 * centred, 40 pixels down) with the buttons over it.
 */
LfUiFrame *
lf_ui_pause_menu_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *options;
	LfUiFrame *child;
	LfUiFrame *bar;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_PAUSE_MENU_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the pause menu (%s) already exists",
		            LF_UI_PAUSE_MENU_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_PAUSE_MENU_NAME, 0.5f, &panel, &local);

	/* the options art on black (DFU optionsPanel.BackgroundColor) */
	options = lf_ui_win_make(w, "Texture", "PauseMenuOptions", panel, &local);
	if (options != NULL) {
		lf_ui_frame_set_point(options, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, PAUSE_PANEL_Y);
		lf_ui_frame_set_size(options, PAUSE_PANEL_W, PAUSE_PANEL_H);
		lf_ui_texture_set_color(LF_UI_TEXTURE(options), 0.0f, 0.0f, 0.0f, 1.0f);
	}
	child = lf_ui_win_make(w, "Texture", "PauseMenuBackground", options, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), PAUSE_ART);
	}

	pause_button(w, options, "PauseMenuSave", 4.0f, 4.0f, 45.0f, 16.0f, PAUSE_SAVE, &local);
	pause_button(w, options, "PauseMenuLoad", 52.0f, 4.0f, 46.0f, 16.0f, PAUSE_LOAD, &local);
	pause_button(w, options, "PauseMenuExit", 101.0f, 4.0f, 45.0f, 16.0f, PAUSE_EXIT, &local);
	pause_button(w, options, "PauseMenuContinue", 76.0f, 60.0f, 70.0f, 17.0f, PAUSE_CONTINUE,
	             &local);
	pause_button(w, options, "PauseMenuControls", 5.0f, 60.0f, 70.0f, 17.0f, PAUSE_CONTROLS,
	             &local);

	bar = pause_button(w, options, "PauseMenuSoundBar", 6.15f, 23.20f, PAUSE_BAR_MAX,
	                   PAUSE_BAR_HEIGHT, PAUSE_SOUND, &local);
	pause_fill(w, bar, "PauseMenuSoundLevel", 0.0f, 1.0f, PAUSE_BAR_MAX, 3.5f, &local);
	bar = pause_button(w, options, "PauseMenuMusicBar", 6.15f, 30.85f, PAUSE_BAR_MAX,
	                   PAUSE_BAR_HEIGHT, PAUSE_MUSIC, &local);
	pause_fill(w, bar, "PauseMenuMusicLevel", 0.0f, 1.0f, PAUSE_BAR_MAX, 3.5f, &local);

	bar = pause_button(w, options, "PauseMenuFullScreen", 5.0f, 47.0f, 70.0f, 8.0f,
	                   PAUSE_FULL_SCREEN, &local);
	pause_fill(w, bar, "PauseMenuFullScreenTick", 64.0f, 3.2f, 3.7f, 3.2f, &local);
	bar = pause_button(w, options, "PauseMenuHeadBobbing", 76.0f, 47.0f, 70.0f, 8.0f,
	                   PAUSE_HEAD_BOBBING, &local);
	pause_fill(w, bar, "PauseMenuHeadBobbingTick", 64.0f, 3.2f, 3.7f, 3.2f, &local);

	/* a line under the art for notes (controls, refusals) */
	child = lf_ui_win_make(w, "FontString", "PauseMenuNote", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, options, LF_UI_POINT_BOTTOM, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
	/* M4: the options window (no classic button: a labelled one) */
	if (options != NULL)
		plaque(w, panel, "PauseMenuOptionsPlaque", options, 14.0f, 60.0f, 12.0f, &local);
	child = pause_button(w, panel, "PauseMenuOptionsButton", 0.0f, 0.0f, 60.0f, 12.0f,
	                     PAUSE_OPTIONS, &local);
	if (child != NULL && options != NULL) {
		lf_ui_frame_clear_all_points(child);
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, options, LF_UI_POINT_BOTTOM, 0.0f, 14.0f);
		set_label(child, LF_N("Options"));
	}
	if (panel != NULL)
		build_confirm(w, panel, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_PAUSE_MENU_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_pause_menu_refresh(w);
	return root;
}
