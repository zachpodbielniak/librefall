/*
 * lf-ui-automap-window.c - the dungeon and interior automap window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallAutomapWindow (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's art:
 * AMAP00I0.IMG (AMAP01I0.IMG over the grid button in the 3D view, as
 * DFU swaps the grid button's texture), the map area at (1, 1,
 * 318, 169), the button row at y 171 (grid 78, forward 105, backward
 * 126, left 149, right 170, rotate left 193, rotate right 214, upstairs
 * 237, downstairs 258, exit 281), the compass panel at (3, 172, 76, 17).
 * DFU moves the view while a button is held; here one click is one
 * step (LF_UI_AUTOMAP_*_STEP).  The mouse wheel zooms
 * (lf_ui_automap_window_wheel()); DFU's mouse dragging and
 * teleporter markers are not ported.  Notes are written at the player's
 * position (DFU places them where the map is double-clicked).
 *
 * The window is the LfUiWindowKind "automap" (applied by the M6
 * contract): lf_ui_windows_install() builds it, its state is the
 * windows state's automap_state slot, the `automap` action toggles it
 * and the game pauses while it is open; the frame helpers of
 * lf-ui-windows-private.h build it.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>
#include <string.h>

#define VIEW_NAME        "AutomapWindowView"
#define NOTE_EDIT_RADIUS (2.0f)
#define NOTE_DROP_RADIUS (3.0f)
#define NOTE_MAX_CHARS   (60)
#define WINDOW_LEVEL     (900)

/* the buttons (DFU rectangles) */
enum {
	BUTTON_GRID,
	BUTTON_FORWARD,
	BUTTON_BACKWARD,
	BUTTON_LEFT,
	BUTTON_RIGHT,
	BUTTON_ROTATE_LEFT,
	BUTTON_ROTATE_RIGHT,
	BUTTON_UPSTAIRS,
	BUTTON_DOWNSTAIRS,
	BUTTON_EXIT,
	BUTTON_COMPASS,
	N_BUTTONS
};

typedef struct {
	const gchar *name;
	gfloat       x;
	gfloat       y;
	gfloat       width;
	gfloat       height;
} ButtonRect;

static const ButtonRect buttons[N_BUTTONS] = {
	{ "Grid",        78.0f,  171.0f, 27.0f, 19.0f },
	{ "Forward",     105.0f, 171.0f, 21.0f, 19.0f },
	{ "Backward",    126.0f, 171.0f, 21.0f, 19.0f },
	{ "Left",        149.0f, 171.0f, 21.0f, 19.0f },
	{ "Right",       170.0f, 171.0f, 21.0f, 19.0f },
	{ "RotateLeft",  193.0f, 171.0f, 21.0f, 19.0f },
	{ "RotateRight", 214.0f, 171.0f, 21.0f, 19.0f },
	{ "Upstairs",    237.0f, 171.0f, 21.0f, 19.0f },
	{ "Downstairs",  258.0f, 171.0f, 21.0f, 19.0f },
	{ "Exit",        281.0f, 171.0f, 28.0f, 19.0f },
	{ "Compass",     3.0f,   172.0f, 76.0f, 17.0f }
};

/* the window's state (the windows state's automap_state slot) */
typedef struct {
	LfUiManager     *ui;          /* borrowed: the data dies with it */
	GWeakRef         session;
	LfAutomap       *automap;     /* ref */
	LfAutomapCamera *camera;      /* ref */
	gboolean         prompt;      /* the note prompt is open */
	guint            editing;     /* the note being edited, 0 for a new one */
	GString         *typed;
} AutomapState;

static void
state_free(gpointer data)
{
	AutomapState *state;

	state = (AutomapState *)data;
	g_weak_ref_clear(&state->session);
	g_clear_object(&state->automap);
	g_clear_object(&state->camera);
	g_string_free(state->typed, TRUE);
	g_free(state);
}

static AutomapState *
get_state(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	return w != NULL ? (AutomapState *)w->automap_state : NULL;
}

static LfUiFrame *
get_frame(
	AutomapState *state,
	const gchar  *name
){
	return lf_ui_manager_get_frame(state->ui, name);
}

/* the player's feet and eye from the session; FALSE without one */
static gboolean
player_eye(
	AutomapState *state,
	gfloat       *feet,
	gfloat       *eye
){
	g_autoptr(LfSession) session = NULL;
	LfPlayerMotor *motor;

	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	memcpy(eye, feet, 3u * sizeof(gfloat));
	eye[1] += 1.6f;
	motor = lf_session_get_player_motor(session);
	if (motor != NULL)
		lf_player_motor_get_eye_position(motor, eye);
	return TRUE;
}

/*
 * scan_on_open:
 * One discovery pass from where the player stands and looks before the
 * map shows (DFU discovers continuously; the session's 5 Hz scan may
 * not have run yet when a held game opens the map), so the room the
 * player is in is on the map the moment it opens.
 */
static void
scan_on_open(AutomapState *state)
{
	g_autoptr(LfSession) session = NULL;
	LfPlayerMotor *motor;
	LfWorld *world;
	gfloat eye[3];
	gfloat yaw;
	gfloat pitch;

	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL || lf_session_is_player_dead(session))
		return;
	motor = lf_session_get_player_motor(session);
	if (motor == NULL)
		return;
	lf_player_motor_get_eye_position(motor, eye);
	lf_session_get_player_look(session, &yaw, &pitch);
	world = lf_session_get_world(session);
	lf_automap_scan(state->automap, eye, yaw, pitch,
	                world != NULL ? lf_world_get_collision(world) : NULL);
}

/* --- refresh --- */

/*
 * refresh:
 * The grid picture of the view mode, the status line (the space, the nearest
 * note's text) and the prompt.
 */
static void
refresh(AutomapState *state)
{
	g_autofree gchar *status = NULL;
	g_autofree gchar *typed = NULL;
	LfUiFrame *frame;
	gfloat feet[3];
	gfloat eye[3];
	guint note;

	frame = get_frame(state, "AutomapWindowGridArt");
	if (frame != NULL) {
		if (lf_automap_camera_get_mode(state->camera) == LF_AUTOMAP_VIEW_3D)
			lf_ui_frame_show(frame);
		else
			lf_ui_frame_hide(frame);
	}

	note = 0;
	if (player_eye(state, feet, eye))
		note = lf_automap_find_note(state->automap, feet, NOTE_DROP_RADIUS);
	if (note != 0) {
		guint i;

		for (i = 0; i < lf_automap_get_note_count(state->automap); i++) {
			const gchar *text;
			guint id;

			text = lf_automap_get_note(state->automap, i, &id, NULL);
			if (id == note && text != NULL)
				status = g_strdup_printf(LF_TR("Note: %s"), text);
		}
	}
	if (status == NULL)
		status = g_strdup_printf(LF_TR("%u of %u revealed, %u notes"),
		                         lf_automap_get_revealed_count(state->automap),
		                         lf_automap_get_geometry(state->automap) != NULL
		                         ? lf_automap_geometry_get_segment_count(
		                               lf_automap_get_geometry(state->automap)) : 0u,
		                         lf_automap_get_note_count(state->automap));
	frame = get_frame(state, "AutomapWindowStatus");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), status);

	frame = get_frame(state, "AutomapWindowNotePrompt");
	if (frame != NULL) {
		if (state->prompt)
			lf_ui_frame_show(frame);
		else
			lf_ui_frame_hide(frame);
	}
	typed = g_strdup_printf("%s_", state->typed->str);
	frame = get_frame(state, "AutomapWindowNotePromptText");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), typed);
}

/* --- actions --- */

/* one step of a button (DFU moves while held; one step per click here) */
static void
press(
	AutomapState *state,
	gint          id
){
	gfloat step;
	gfloat feet[3];
	gfloat eye[3];

	step = LF_UI_AUTOMAP_PAN_STEP * lf_automap_camera_get_zoom(state->camera);
	switch (id) {
	case BUTTON_GRID:
		lf_automap_camera_toggle_mode(state->camera);
		break;
	case BUTTON_FORWARD:
		lf_automap_camera_pan(state->camera, step, 0.0f);
		break;
	case BUTTON_BACKWARD:
		lf_automap_camera_pan(state->camera, -step, 0.0f);
		break;
	case BUTTON_LEFT:
		lf_automap_camera_pan(state->camera, 0.0f, -step);
		break;
	case BUTTON_RIGHT:
		lf_automap_camera_pan(state->camera, 0.0f, step);
		break;
	case BUTTON_ROTATE_LEFT:
		lf_automap_camera_rotate(state->camera, -LF_UI_AUTOMAP_ROTATE_STEP);
		break;
	case BUTTON_ROTATE_RIGHT:
		lf_automap_camera_rotate(state->camera, LF_UI_AUTOMAP_ROTATE_STEP);
		break;
	case BUTTON_UPSTAIRS:
		lf_automap_camera_move_slice(state->camera, LF_UI_AUTOMAP_SLICE_STEP);
		break;
	case BUTTON_DOWNSTAIRS:
		lf_automap_camera_move_slice(state->camera, -LF_UI_AUTOMAP_SLICE_STEP);
		break;
	case BUTTON_EXIT:
		lf_ui_automap_window_close(state->ui);
		return;
	case BUTTON_COMPASS:
		if (player_eye(state, feet, eye))
			lf_automap_camera_reset(state->camera, eye);
		break;
	default:
		return;
	}
	refresh(state);
}

static void
on_button(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	AutomapState *state;

	(void)args;
	state = get_state(w->ui);
	if (state != NULL && !state->prompt)
		press(state, id);
}

/* opens the prompt for a note at the player (or the one near) */
static void
open_note_prompt(AutomapState *state)
{
	gfloat feet[3];
	gfloat eye[3];
	guint i;

	if (lf_automap_get_space_key(state->automap) == NULL || !player_eye(state, feet, eye))
		return;
	state->prompt = TRUE;
	state->editing = lf_automap_find_note(state->automap, feet, NOTE_EDIT_RADIUS);
	g_string_truncate(state->typed, 0);
	for (i = 0; state->editing != 0 && i < lf_automap_get_note_count(state->automap); i++) {
		const gchar *text;
		guint id;

		text = lf_automap_get_note(state->automap, i, &id, NULL);
		if (id == state->editing && text != NULL)
			g_string_assign(state->typed, text);
	}
}

/* Enter in the prompt: writes the note (an empty one is a plain marker) */
static void
commit_note(AutomapState *state)
{
	gfloat feet[3];
	gfloat eye[3];

	if (state->editing != 0)
		lf_automap_edit_note(state->automap, state->editing, state->typed->str);
	else if (player_eye(state, feet, eye))
		lf_automap_add_note(state->automap, feet, state->typed->str);
	state->prompt = FALSE;
	state->editing = 0;
	g_string_truncate(state->typed, 0);
}

/* a key while the prompt is open */
static gboolean
prompt_key(
	AutomapState *state,
	const gchar  *key
){
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		commit_note(state);
	} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
		state->prompt = FALSE;
		state->editing = 0;
		g_string_truncate(state->typed, 0);
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		const gchar *last;

		if (state->typed->len > 0) {
			last = g_utf8_find_prev_char(state->typed->str,
			                             state->typed->str + state->typed->len);
			g_string_truncate(state->typed,
			                  last != NULL ? (gsize)(last - state->typed->str) : 0u);
		}
	} else if (g_utf8_strlen(key, -1) == 1 &&
	           g_utf8_strlen(state->typed->str, -1) < NOTE_MAX_CHARS) {
		g_string_append(state->typed, key);
	}
	refresh(state);
	return TRUE;
}

gboolean
lf_ui_automap_window_handle_key(
	LfUiManager *ui,
	const gchar *key
){
	AutomapState *state;
	gfloat feet[3];
	gfloat eye[3];
	gint id;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_automap_window_is_open(ui))
		return FALSE;
	if (state->prompt)
		return prompt_key(state, key);

	id = -1;
	if (g_strcmp0(key, "w") == 0 || g_strcmp0(key, "Up") == 0)
		id = BUTTON_FORWARD;
	else if (g_strcmp0(key, "s") == 0 || g_strcmp0(key, "Down") == 0)
		id = BUTTON_BACKWARD;
	else if (g_strcmp0(key, "a") == 0 || g_strcmp0(key, "Left") == 0)
		id = BUTTON_LEFT;
	else if (g_strcmp0(key, "d") == 0 || g_strcmp0(key, "Right") == 0)
		id = BUTTON_RIGHT;
	else if (g_strcmp0(key, "q") == 0 || g_strcmp0(key, ",") == 0)
		id = BUTTON_ROTATE_LEFT;
	else if (g_strcmp0(key, "e") == 0 || g_strcmp0(key, ".") == 0)
		id = BUTTON_ROTATE_RIGHT;
	else if (g_strcmp0(key, "r") == 0 || g_strcmp0(key, "PageUp") == 0)
		id = BUTTON_UPSTAIRS;
	else if (g_strcmp0(key, "f") == 0 || g_strcmp0(key, "PageDown") == 0)
		id = BUTTON_DOWNSTAIRS;
	else if (g_strcmp0(key, "g") == 0 || g_strcmp0(key, " ") == 0 || g_strcmp0(key, "Tab") == 0)
		id = BUTTON_GRID;
	else if (g_strcmp0(key, "h") == 0 || g_strcmp0(key, "Home") == 0)
		id = BUTTON_COMPASS;
	else if (g_ascii_strcasecmp(key, "Escape") == 0)
		id = BUTTON_EXIT;
	else if (g_ascii_strcasecmp(key, "m") == 0) {
		/* M steps to the travel map.  Indoors that is refused, and a
		 * window built without the window stack has nothing to step
		 * to: either way this map closes. */
		if (lf_ui_windows_handle_action(ui, "automap"))
			return TRUE;
		return lf_ui_automap_window_close(ui);
	}
	if (id >= 0) {
		press(state, id);
		return TRUE;
	}

	if (g_strcmp0(key, "+") == 0 || g_strcmp0(key, "=") == 0) {
		lf_automap_camera_zoom(state->camera, 1.0f / LF_UI_AUTOMAP_ZOOM_STEP);
	} else if (g_strcmp0(key, "-") == 0) {
		lf_automap_camera_zoom(state->camera, LF_UI_AUTOMAP_ZOOM_STEP);
	} else if (g_strcmp0(key, "n") == 0) {
		open_note_prompt(state);
	} else if (g_strcmp0(key, "x") == 0) {
		if (player_eye(state, feet, eye))
			lf_automap_remove_note(state->automap,
			                       lf_automap_find_note(state->automap, feet, NOTE_DROP_RADIUS));
	} else {
		return FALSE;
	}
	refresh(state);
	return TRUE;
}

/* OnKeyDown of the root (it holds the focus while open) */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	const gchar *key;

	(void)slot;
	(void)user_data;
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (key != NULL)
		lf_ui_automap_window_handle_key(lf_ui_frame_get_manager(frame), key);
}

/* --- building --- */

static void
make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	guint         index,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *button;

	name = g_strdup_printf("AutomapWindow%s", buttons[index].name);
	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, buttons[index].x, buttons[index].y, buttons[index].width,
	                buttons[index].height);
	lf_ui_win_on_click(button, w, on_button, (gint)index);
}

/*
 * make_view:
 * The "AutomapView" widget when the manager knows it, else a plain frame
 * (headless managers in tests, a build before the type is registered).
 */
static LfUiFrame *
make_view(
	LfUiManager  *ui,
	LfUiFrame    *panel,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *view;

	view = lf_ui_manager_create_frame(ui, LF_UI_AUTOMAP_VIEW_TYPE_NAME, VIEW_NAME, panel, NULL,
	                                  &local);
	if (view == NULL && g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
		view = lf_ui_manager_create_frame(ui, "Frame", VIEW_NAME, panel, NULL, error);
	else if (view == NULL)
		g_propagate_error(error, g_steal_pointer(&local));
	if (view != NULL)
		lf_ui_win_place(view, 1.0f, 1.0f, 318.0f, 169.0f);
	return view;
}

LfUiFrame *
lf_ui_automap_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	LfAutomap    *automap,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	AutomapState *state;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *frame;
	LfUiFrame *prompt;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(LF_IS_AUTOMAP(automap), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_AUTOMAP_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_AUTOMAP_WINDOW_NAME, 0.5f, &panel, &local);
	frame = lf_ui_win_make(w, "Texture", "AutomapWindowArt", panel, &local);
	if (frame != NULL) {
		lf_ui_win_place(frame, 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), LF_UI_AUTOMAP_ART);
	}
	if (local == NULL && panel != NULL)
		make_view(ui, panel, &local);
	for (i = 0; i < N_BUTTONS; i++)
		make_button(w, panel, i, &local);

	/* the 3D grid picture over the grid button (clicks go to the button) */
	frame = lf_ui_win_make(w, "Texture", "AutomapWindowGridArt", panel, &local);
	if (frame != NULL) {
		lf_ui_win_place(frame, buttons[BUTTON_GRID].x, buttons[BUTTON_GRID].y,
		                buttons[BUTTON_GRID].width, buttons[BUTTON_GRID].height);
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), LF_UI_AUTOMAP_ART_3D);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_hide(frame);
	}

	frame = lf_ui_win_make(w, "FontString", "AutomapWindowStatus", panel, &local);
	if (frame != NULL)
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 4.0f,
		                      160.0f);

	/* the note prompt (DFU's DaggerfallInputMessageBox for user notes) */
	prompt = lf_ui_win_make(w, "Texture", "AutomapWindowNotePrompt", panel, &local);
	if (prompt != NULL) {
		lf_ui_win_place(prompt, 40.0f, 70.0f, 240.0f, 30.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(prompt), 0.15f, 0.15f, 0.2f, 0.95f);
		lf_ui_frame_hide(prompt);
	}
	frame = lf_ui_win_make(w, "FontString", "AutomapWindowNotePromptLabel", prompt, &local);
	if (frame != NULL) {
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f, 4.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), "Note:");
	}
	frame = lf_ui_win_make(w, "FontString", "AutomapWindowNotePromptText", prompt, &local);
	if (frame != NULL)
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f,
		                      16.0f);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the state and the scripts --- */
	state = g_new0(AutomapState, 1);
	state->ui = ui;
	g_weak_ref_init(&state->session, session);
	state->automap = g_object_ref(automap);
	state->camera = lf_automap_camera_new();
	state->typed = g_string_new(NULL);
	{
		LfUiWindows *windows;

		windows = lf_ui_windows_state_ensure(ui, session);
		lf_ui_win_set_state(&windows->automap_state, &windows->automap_state_free, state, state_free);
	}

	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, NULL, NULL);

	frame = lf_ui_manager_get_frame(ui, VIEW_NAME);
	if (frame != NULL && LF_IS_UI_AUTOMAP_VIEW(frame)) {
		lf_ui_automap_view_set_session(LF_UI_AUTOMAP_VIEW(frame), session);
		lf_ui_automap_view_show_dungeon(LF_UI_AUTOMAP_VIEW(frame), automap, state->camera);
	}
	refresh(state);
	return root;
}

/* --- open and close --- */

gboolean
lf_ui_automap_window_open(LfUiManager *ui)
{
	AutomapState *state;
	LfUiFrame *root;
	gfloat feet[3];
	gfloat eye[3];

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME);
	if (state == NULL || root == NULL || lf_automap_get_space_key(state->automap) == NULL)
		return FALSE;

	/* DFU UpdateAutomapStateOnWindowPush: the view starts at the player */
	scan_on_open(state);
	if (player_eye(state, feet, eye))
		lf_automap_camera_reset(state->camera, eye);
	state->prompt = FALSE;
	state->editing = 0;
	g_string_truncate(state->typed, 0);
	refresh(state);

	lf_ui_frame_set_level(root, WINDOW_LEVEL);
	lf_ui_frame_show(root);
	lf_ui_manager_set_focus(ui, root);
	lf_ui_win_fire(lf_ui_windows_state_ensure(ui, NULL), "WINDOW_OPENED", "automap");
	return TRUE;
}

gboolean
lf_ui_automap_window_close(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME);
	if (root == NULL || !lf_ui_frame_is_shown(root))
		return FALSE;
	lf_ui_frame_hide(root);
	if (lf_ui_manager_get_focus(ui) == root)
		lf_ui_manager_set_focus(ui, NULL);
	lf_ui_win_fire(lf_ui_windows_state_ensure(ui, NULL), "WINDOW_CLOSED", "automap");
	return TRUE;
}

gboolean
lf_ui_automap_window_is_open(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_AUTOMAP_WINDOW_NAME);
	return root != NULL && lf_ui_frame_is_shown(root);
}

gboolean
lf_ui_automap_window_wheel(
	LfUiManager *ui,
	gfloat       notches
){
	AutomapState *state;
	gfloat factor;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_automap_window_is_open(ui) || state->camera == NULL ||
	    notches == 0.0f || !isfinite(notches))
		return FALSE;
	/* + zooms in by dividing the camera zoom (a larger zoom shows more) */
	factor = powf(LF_UI_AUTOMAP_ZOOM_STEP, -notches);
	lf_automap_camera_zoom(state->camera, factor);
	if (!state->prompt)
		refresh(state);
	return TRUE;
}

LfAutomapCamera *
lf_ui_automap_window_get_camera(LfUiManager *ui)
{
	AutomapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->camera : NULL;
}

gboolean
lf_ui_automap_window_click(
	LfUiManager *ui,
	const gchar *button
){
	AutomapState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(button != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_automap_window_is_open(ui) || state->prompt)
		return FALSE;
	for (i = 0; i < N_BUTTONS; i++) {
		if (g_strcmp0(buttons[i].name, button) == 0) {
			press(state, (gint)i);
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_ui_automap_toggle(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (lf_ui_automap_window_close(ui))
		return TRUE;
	if (lf_ui_exterior_automap_window_close(ui))
		return TRUE;
	if (lf_ui_exterior_automap_window_open(ui))
		return TRUE;
	return lf_ui_automap_window_open(ui);
}
