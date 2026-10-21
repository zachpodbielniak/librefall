/*
 * lf-ui-exterior-automap-window.c - the town map window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallExteriorAutomapWindow (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's art:
 * AMAP00I0.IMG, the caption TOWN00I0.IMG at (0, 190, 320, 10) with the
 * legend swatches at (97, 2), (141, 2), (183, 2) (5 x 5: temples and
 * guilds, shops, taverns), the map area (1, 1, 318, 169) and DFU's
 * button row.  The grid button switches between DFU's "original" view
 * (ships and special buildings hidden) and "all"; upstairs and
 * downstairs zoom, as the exterior window maps them.  Name plates are
 * drawn without DFU's overlap resolution.
 *
 * As the dungeon window, the state hangs off the manager (see
 * lf-ui-automap-window.c for why).  The view state lives in an
 * LfUiAutomapView: the window's own when the manager knows the widget
 * type, else a detached one, so the window behaves the same headless.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>
#include <string.h>

#define VIEW_NAME     "ExteriorAutomapWindowView"
#define PAN_STEP      (16.0f)     /* virtual units */
#define ROTATE_STEP   (15.0f)
#define ZOOM_STEP     (1.25f)
#define WINDOW_LEVEL  (900)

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

/* legend swatches inside the caption: x, colour (DaggerfallUI defaults) */
static const struct {
	const gchar *name;
	gfloat       x;
	gfloat       rgb[3];
} legend[] = {
	{ "ExteriorAutomapWindowTempleColor", 97.0f,  { 69.0f / 255.0f, 125.0f / 255.0f, 195.0f / 255.0f } },
	{ "ExteriorAutomapWindowShopColor",   141.0f, { 190.0f / 255.0f, 85.0f / 255.0f, 24.0f / 255.0f } },
	{ "ExteriorAutomapWindowTavernColor", 183.0f, { 85.0f / 255.0f, 117.0f / 255.0f, 48.0f / 255.0f } }
};

typedef struct {
	LfUiManager           *ui;          /* borrowed */
	GWeakRef               session;
	LfUiAutomapView       *view;        /* ref: the frame, or a detached view */
	LfExteriorAutomap     *automap;     /* ref: the last town shown */
	gint                   region;      /* its location, -1 none */
	gint                   location;
	LfAutomapNameProvider *provider;    /* ref */
} ExteriorState;

static void
state_free(gpointer data)
{
	ExteriorState *state;

	state = (ExteriorState *)data;
	g_weak_ref_clear(&state->session);
	g_clear_object(&state->view);
	g_clear_object(&state->automap);
	g_clear_object(&state->provider);
	g_free(state);
}

static ExteriorState *
get_state(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	return w != NULL ? (ExteriorState *)w->exterior_automap_state : NULL;
}

/* the location name line */
static void
refresh(ExteriorState *state)
{
	LfUiFrame *frame;
	const gchar *name;

	name = state->automap != NULL ? lf_exterior_automap_get_location_name(state->automap) : NULL;
	frame = lf_ui_manager_get_frame(state->ui, "ExteriorAutomapWindowLocation");
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), name);
}

static void
press(
	ExteriorState *state,
	gint           id
){
	switch (id) {
	case BUTTON_GRID:
		lf_ui_automap_view_set_show_all(state->view, !lf_ui_automap_view_get_show_all(state->view));
		break;
	case BUTTON_FORWARD:
		lf_ui_automap_view_pan_exterior(state->view, PAN_STEP, 0.0f);
		break;
	case BUTTON_BACKWARD:
		lf_ui_automap_view_pan_exterior(state->view, -PAN_STEP, 0.0f);
		break;
	case BUTTON_LEFT:
		lf_ui_automap_view_pan_exterior(state->view, 0.0f, -PAN_STEP);
		break;
	case BUTTON_RIGHT:
		lf_ui_automap_view_pan_exterior(state->view, 0.0f, PAN_STEP);
		break;
	case BUTTON_ROTATE_LEFT:
		lf_ui_automap_view_rotate_exterior(state->view, -ROTATE_STEP);
		break;
	case BUTTON_ROTATE_RIGHT:
		lf_ui_automap_view_rotate_exterior(state->view, ROTATE_STEP);
		break;
	case BUTTON_UPSTAIRS:
		lf_ui_automap_view_zoom_exterior(state->view, ZOOM_STEP);
		break;
	case BUTTON_DOWNSTAIRS:
		lf_ui_automap_view_zoom_exterior(state->view, 1.0f / ZOOM_STEP);
		break;
	case BUTTON_EXIT:
		lf_ui_exterior_automap_window_close(state->ui);
		return;
	case BUTTON_COMPASS:
		lf_ui_automap_view_reset_exterior(state->view);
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
	ExteriorState *state;

	(void)args;
	state = get_state(w->ui);
	if (state != NULL)
		press(state, id);
}

gboolean
lf_ui_exterior_automap_window_handle_key(
	LfUiManager *ui,
	const gchar *key
){
	ExteriorState *state;
	gint id;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_exterior_automap_window_is_open(ui))
		return FALSE;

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
	else if (g_strcmp0(key, "r") == 0 || g_strcmp0(key, "PageUp") == 0 ||
	         g_strcmp0(key, "+") == 0 || g_strcmp0(key, "=") == 0)
		id = BUTTON_UPSTAIRS;
	else if (g_strcmp0(key, "f") == 0 || g_strcmp0(key, "PageDown") == 0 ||
	         g_strcmp0(key, "-") == 0)
		id = BUTTON_DOWNSTAIRS;
	else if (g_strcmp0(key, "g") == 0 || g_strcmp0(key, " ") == 0 || g_strcmp0(key, "Tab") == 0)
		id = BUTTON_GRID;
	else if (g_strcmp0(key, "h") == 0 || g_strcmp0(key, "Home") == 0)
		id = BUTTON_COMPASS;
	else if (g_ascii_strcasecmp(key, "Escape") == 0)
		id = BUTTON_EXIT;
	else if (g_ascii_strcasecmp(key, "m") == 0) {
		/* M steps to the travel map.  Refused, or with no window
		 * stack, this town map closes. */
		if (lf_ui_windows_handle_action(ui, "automap"))
			return TRUE;
		return lf_ui_exterior_automap_window_close(ui);
	}
	else if (g_strcmp0(key, "p") == 0) {
		/* DFU's focus on the player (the reset centres on the town) */
		if (!lf_ui_automap_view_focus_player(state->view))
			return FALSE;
		refresh(state);
		return TRUE;
	}
	if (id < 0)
		return FALSE;
	press(state, id);
	return TRUE;
}

gboolean
lf_ui_exterior_automap_window_wheel(
	LfUiManager *ui,
	gfloat       notches
){
	ExteriorState *state;
	gfloat factor;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_exterior_automap_window_is_open(ui) || state->view == NULL ||
	    notches == 0.0f || !isfinite(notches))
		return FALSE;
	/* upstairs zooms in: a larger factor shows the town closer */
	factor = powf(ZOOM_STEP, notches);
	lf_ui_automap_view_zoom_exterior(state->view, factor);
	refresh(state);
	return TRUE;
}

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
		lf_ui_exterior_automap_window_handle_key(lf_ui_frame_get_manager(frame), key);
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

	name = g_strdup_printf("ExteriorAutomapWindow%s", buttons[index].name);
	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, buttons[index].x, buttons[index].y, buttons[index].width,
	                buttons[index].height);
	lf_ui_win_on_click(button, w, on_button, (gint)index);
}

LfUiFrame *
lf_ui_exterior_automap_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	g_autoptr(GError) view_error = NULL;
	LfUiWindows *w;
	ExteriorState *state;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *frame;
	LfUiFrame *caption;
	LfUiFrame *view;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME, 0.5f, &panel, &local);
	frame = lf_ui_win_make(w, "Texture", "ExteriorAutomapWindowArt", panel, &local);
	if (frame != NULL) {
		lf_ui_win_place(frame, 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), LF_UI_AUTOMAP_ART);
	}

	/* the map area: the widget, or a plain frame before it is registered */
	view = NULL;
	if (local == NULL && panel != NULL) {
		view = lf_ui_manager_create_frame(ui, LF_UI_AUTOMAP_VIEW_TYPE_NAME, VIEW_NAME, panel,
		                                  NULL, &view_error);
		if (view == NULL && g_error_matches(view_error, LF_ERROR, LF_ERROR_NOT_FOUND))
			view = lf_ui_manager_create_frame(ui, "Frame", VIEW_NAME, panel, NULL, &local);
		else if (view == NULL)
			g_propagate_error(&local, g_steal_pointer(&view_error));
		if (view != NULL)
			lf_ui_win_place(view, 1.0f, 1.0f, 318.0f, 169.0f);
	}
	for (i = 0; i < N_BUTTONS; i++)
		make_button(w, panel, i, &local);

	/* the caption with the legend (DFU panelCaption) */
	caption = lf_ui_win_make(w, "Texture", "ExteriorAutomapWindowCaption", panel, &local);
	if (caption != NULL) {
		lf_ui_win_place(caption, 0.0f, 190.0f, 320.0f, 10.0f);
		lf_ui_texture_set_source(LF_UI_TEXTURE(caption), LF_UI_EXTERIOR_AUTOMAP_CAPTION_ART);
	}
	for (i = 0; i < G_N_ELEMENTS(legend); i++) {
		frame = lf_ui_win_make(w, "Texture", legend[i].name, caption, &local);
		if (frame == NULL)
			continue;
		lf_ui_win_place(frame, legend[i].x, 2.0f, 5.0f, 5.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), legend[i].rgb[0], legend[i].rgb[1],
		                        legend[i].rgb[2], 1.0f);
	}
	frame = lf_ui_win_make(w, "FontString", "ExteriorAutomapWindowLocation", panel, &local);
	if (frame != NULL)
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 4.0f, 4.0f);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	state = g_new0(ExteriorState, 1);
	state->ui = ui;
	g_weak_ref_init(&state->session, session);
	state->region = -1;
	state->location = -1;
	if (view != NULL && LF_IS_UI_AUTOMAP_VIEW(view))
		state->view = LF_UI_AUTOMAP_VIEW(g_object_ref(view));
	else
		state->view = (LfUiAutomapView *)g_object_new(LF_TYPE_UI_AUTOMAP_VIEW, NULL);
	lf_ui_automap_view_set_session(state->view, session);
	{
		LfUiWindows *windows;

		windows = lf_ui_windows_state_ensure(ui, session);
		lf_ui_win_set_state(&windows->exterior_automap_state, &windows->exterior_automap_state_free, state, state_free);
	}

	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, NULL, NULL);
	refresh(state);
	return root;
}

/* --- open and close --- */

/*
 * current_town:
 * The location of the player's map pixel when outside, with the engine
 * position of its origin; FALSE inside or in the wilderness.
 */
static gboolean
current_town(
	ExteriorState   *state,
	LfLocation     **out_location,
	gfloat          *origin,
	LfBlocksFile   **out_blocks,
	LfBuildOptions  *out_options
){
	g_autoptr(LfSession) session = NULL;
	LfOverworld *overworld;
	LfLocation *location;
	LfWorld *world;
	gint map_x;
	gint map_y;

	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;
	overworld = lf_world_get_overworld(world);
	location = lf_world_get_location(world);
	if (overworld == NULL || location == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return FALSE;
	if (lf_location_get_width(location) == 0 || lf_location_get_height(location) == 0)
		return FALSE;
	if (!lf_overworld_get_pixel_scene_origin(overworld, map_x, map_y, origin))
		return FALSE;
	*out_location = location;
	*out_blocks = lf_world_get_blocks(world);
	if (out_options != NULL) {
		LfClimateSettings settings;

		lf_location_get_climate_settings(location, &settings);
		lf_build_options_from_climate(out_options, &settings, LF_CLIMATE_SEASON_SUMMER);
		lf_build_options_apply_exteriors(out_options, lf_world_get_config(world),
		                                 lf_overworld_get_from_ship(overworld));
	}
	return TRUE;
}

gboolean
lf_ui_exterior_automap_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	ExteriorState *state;
	LfUiFrame *root;
	LfLocation *location;
	LfBlocksFile *blocks;
	LfBuildOptions options;
	gfloat origin[3];
	gint region;
	gint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME);
	if (state == NULL || root == NULL || !current_town(state, &location, origin, &blocks, &options))
		return FALSE;

	/* one read per location */
	region = (gint)lf_location_get_region_index(location);
	index = (gint)lf_location_get_location_index(location);
	if (state->automap == NULL || state->region != region || state->location != index) {
		LfExteriorAutomap *automap;

		automap = lf_exterior_automap_new_matched(blocks, location, options.exterior_mode,
		                                        options.climate, options.from_ship, &error);
		if (automap == NULL) {
			g_warning("exterior automap: %s", error->message);
			return FALSE;
		}
		g_clear_object(&state->automap);
		state->automap = automap;
		state->region = region;
		state->location = index;
	}
	lf_exterior_automap_set_name_provider(state->automap, state->provider);
	lf_ui_automap_view_show_exterior(state->view, state->automap, origin);
	refresh(state);

	lf_ui_frame_set_level(root, WINDOW_LEVEL);
	lf_ui_frame_show(root);
	lf_ui_manager_set_focus(ui, root);
	lf_ui_win_fire(lf_ui_windows_state_ensure(ui, NULL), "WINDOW_OPENED", "exterior-automap");
	return TRUE;
}

gboolean
lf_ui_exterior_automap_window_close(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME);
	if (root == NULL || !lf_ui_frame_is_shown(root))
		return FALSE;
	lf_ui_frame_hide(root);
	if (lf_ui_manager_get_focus(ui) == root)
		lf_ui_manager_set_focus(ui, NULL);
	lf_ui_win_fire(lf_ui_windows_state_ensure(ui, NULL), "WINDOW_CLOSED", "exterior-automap");
	return TRUE;
}

gboolean
lf_ui_exterior_automap_window_is_open(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_EXTERIOR_AUTOMAP_WINDOW_NAME);
	return root != NULL && lf_ui_frame_is_shown(root);
}

gboolean
lf_ui_exterior_automap_window_click(
	LfUiManager *ui,
	const gchar *button
){
	ExteriorState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(button != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_exterior_automap_window_is_open(ui))
		return FALSE;
	for (i = 0; i < N_BUTTONS; i++) {
		if (g_strcmp0(buttons[i].name, button) == 0) {
			press(state, (gint)i);
			return TRUE;
		}
	}
	return FALSE;
}

LfExteriorAutomap *
lf_ui_exterior_automap_window_get_automap(LfUiManager *ui)
{
	ExteriorState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->automap : NULL;
}

LfUiAutomapView *
lf_ui_exterior_automap_window_get_view(LfUiManager *ui)
{
	ExteriorState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->view : NULL;
}

void
lf_ui_exterior_automap_window_set_name_provider(
	LfUiManager           *ui,
	LfAutomapNameProvider *provider
){
	ExteriorState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(provider == NULL || LF_IS_AUTOMAP_NAME_PROVIDER(provider));

	state = get_state(ui);
	if (state == NULL)
		return;
	g_set_object(&state->provider, provider);
	if (state->automap != NULL) {
		lf_exterior_automap_set_name_provider(state->automap, provider);
		lf_ui_automap_view_refresh_labels(state->view);
	}
}
