/*
 * lf-ui-map-window.c - the one map window and the held map
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Online's one map (MIT License, Copyright (c) 2026
 * Lattymoy), re-implemented natively: one window, a tab per sheet, the
 * tabs gated by where the player stands (lf_map_context_get_tabs()), one
 * key, waypoints and quest marks on every sheet, the places filtered by
 * kind, and the held map in the hands.  The classic travel map, town map
 * and automap windows stay as they were: with `ui.map-window` classic
 * (the default) M opens the local map, then the world map, then closes
 * it, and V cycles nameplates.  Unified, M opens this window, and its
 * Travel button hands the selected place to the classic travel map's
 * popup (the journey, its options and its costs stay one code path).
 *
 * The window is the LfUiWindowKind "map": lf_ui_windows_install() builds
 * it through lf_ui_map_window_install(), the windows stack opens and
 * closes its root, and the game pauses while it is open.  Its state is
 * object data of the UI manager.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>
#include <string.h>

#define STATE_KEY      "lf-ui-map-window"
#define VIEW_NAME      "MapWindowView"
#define STATUS_NAME    "MapWindowStatus"
#define TITLE_NAME     "MapWindowTitle"

/* the held map's sheet is refreshed this often while held (seconds) */
#define HELD_REFRESH   (0.5)

/* the world and region sheets zoom this much into the held map */
#define HELD_WORLD_ZOOM (3.0)

/* a click finds a place within this many sheet pixels */
#define PICK_RADIUS    (8.0)

/* the status-line find keeps this many typed characters */
#define FIND_MAX_CHARS (32)

/* G7 (U10.1): the identify crosshair's flashes, as the classic travel map
 * (Daggerfall Unity's identifyFlashInterval and identifyFlashCount) */
#define IDENTIFY_INTERVAL (0.5)
#define IDENTIFY_FLASHES  (4)

enum {
	BUTTON_WORLD,
	BUTTON_REGION,
	BUTTON_TOWN,
	BUTTON_DUNGEON,
	BUTTON_CLOSE,
	BUTTON_TRAVEL,
	BUTTON_STYLE,
	BUTTON_UP,
	BUTTON_DOWN,
	BUTTON_FILTER_TOWNS,
	BUTTON_FILTER_TAVERNS,
	BUTTON_FILTER_TEMPLES,
	BUTTON_FILTER_HOMES,
	BUTTON_FILTER_DUNGEONS,
	BUTTON_FILTER_GRAVEYARDS,
	BUTTON_FILTER_COVENS,
	BUTTON_FILTER_PORTS,
	BUTTON_SHEET,
	N_BUTTONS
};

typedef struct {
	const gchar *name;    /* the click name and the frame suffix */
	const gchar *text;
	gfloat       x;
	gfloat       y;
	gfloat       width;
} ButtonDef;

static const ButtonDef buttons[BUTTON_SHEET] = {
	{ "World",      "World",      120.0f, 2.0f,   40.0f },
	{ "Region",     "Region",     162.0f, 2.0f,   40.0f },
	{ "Town",       "Town",       204.0f, 2.0f,   40.0f },
	{ "Dungeon",    "Dungeon",    246.0f, 2.0f,   46.0f },
	{ "Close",      "X",          302.0f, 2.0f,   14.0f },
	{ "Travel",     "Travel",     280.0f, 178.0f, 36.0f },
	{ "Style",      "Style",      4.0f,   178.0f, 70.0f },
	{ "Up",         "Up",         78.0f,  178.0f, 30.0f },
	{ "Down",       "Down",       112.0f, 178.0f, 30.0f },
	{ "Towns",      "Towns",      4.0f,   178.0f, 36.0f },
	{ "Taverns",    "Taverns",    42.0f,  178.0f, 38.0f },
	{ "Temples",    "Temples",    82.0f,  178.0f, 38.0f },
	{ "Homes",      "Homes",      122.0f, 178.0f, 34.0f },
	{ "Dungeons",   "Dungeons",   158.0f, 178.0f, 42.0f },
	{ "Graveyards", "Graves",     202.0f, 178.0f, 34.0f },
	{ "Covens",     "Covens",     238.0f, 178.0f, 36.0f },
	{ "Ports",      "Ports",      30.0f,  2.0f,   34.0f }
};

static const LfMapPlaceFilter filter_of[] = {
	LF_MAP_PLACE_TOWNS, LF_MAP_PLACE_TAVERNS, LF_MAP_PLACE_TEMPLES, LF_MAP_PLACE_HOMES,
	LF_MAP_PLACE_DUNGEONS, LF_MAP_PLACE_GRAVEYARDS, LF_MAP_PLACE_COVENS
};

typedef struct {
	LfUiManager *ui;          /* borrowed: the state dies with it */
	GWeakRef     session;
	LfMapModel  *model;       /* ref; the session's model */
	LfHeldMap   *held;        /* ref */
	LfUiFrame   *view;        /* borrowed: a frame of the manager */
	LfUiFrame   *held_view;   /* borrowed */
	gchar       *status;
	gdouble      held_clock;
	gulong       changed_id;  /* the model's "changed" handler */
	gboolean     refreshing;

	/* F on the world and region tabs types a place name into the status line */
	gboolean     finding;
	GString     *query;
	gchar       *note;        /* replaces the status line until the next key */
	guint        find_matches; /* > 1 appends a count to the status line */

	/* G7 (U10.1): the identify crosshair: flashing, its pixel, the phase */
	gboolean     identifying;
	gboolean     identify_on;
	gint         identify_x;
	gint         identify_y;
	gdouble      identify_timer;
	guint        identify_flashes;
} MapState;

static void
state_free(gpointer data)
{
	MapState *state;

	state = (MapState *)data;
	g_weak_ref_clear(&state->session);
	if (state->model != NULL && state->changed_id != 0)
		g_signal_handler_disconnect(state->model, state->changed_id);
	g_clear_object(&state->model);
	g_clear_object(&state->held);
	if (state->query != NULL)
		g_string_free(state->query, TRUE);
	g_free(state->note);
	g_free(state->status);
	g_free(state);
}

static MapState *
get_state(LfUiManager *ui)
{
	return (MapState *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

/* the session's configuration value of an enum or boolean option */
static gint
config_int(
	MapState    *state,
	const gchar *key,
	gint         fallback
){
	g_autoptr(LfSession) session = NULL;
	LfConfig *config;
	GParamSpec *pspec;
	gint value;

	session = (LfSession *)g_weak_ref_get(&state->session);
	config = session != NULL ? lf_session_get_config(session) : NULL;
	if (config == NULL)
		return fallback;
	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(config), key);
	if (pspec == NULL)
		return fallback;
	value = fallback;
	if (G_IS_PARAM_SPEC_BOOLEAN(pspec)) {
		gboolean b;

		g_object_get(config, key, &b, NULL);
		value = b ? 1 : 0;
	} else if (G_IS_PARAM_SPEC_ENUM(pspec)) {
		g_object_get(config, key, &value, NULL);
	}
	return value;
}

/* --- refresh --- */

static void
set_text(
	MapState    *state,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(state->ui, name);
	if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
}

static LfUiFrame *
button_frame(
	MapState *state,
	guint     id
){
	g_autofree gchar *name = NULL;

	name = g_strdup_printf("MapWindow%s", buttons[id].name);
	return lf_ui_manager_get_frame(state->ui, name);
}

static void
show_button(
	MapState *state,
	guint     id,
	gboolean  shown
){
	LfUiFrame *frame;

	frame = button_frame(state, id);
	if (frame == NULL)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

/* the status line of the tab shown */
static gchar *
status_text(MapState *state)
{
	const LfMapPlace *places;
	GString *text;
	LfMapTab tab;
	gint selected;
	guint n;

	tab = lf_map_model_get_tab(state->model);
	text = g_string_new(NULL);
	switch (tab) {
	case LF_MAP_TAB_WORLD:
		g_string_printf(text, "The Iliac Bay: %u places", lf_map_model_count_shown(state->model, tab));
		break;
	case LF_MAP_TAB_REGION: {
		gint region;

		region = lf_map_model_get_region(state->model);
		g_string_printf(text, "%s: %u places",
		                region >= 0 && lf_maps_file_get_region_name((guint)region) != NULL
		                ? lf_maps_file_get_region_name((guint)region) : "Open water",
		                lf_map_model_count_shown(state->model, tab));
		break;
	}
	case LF_MAP_TAB_TOWN: {
		LfExteriorAutomap *town;

		town = lf_map_model_get_town(state->model);
		g_string_assign(text, town != NULL && lf_exterior_automap_get_location_name(town) != NULL
		                      ? lf_exterior_automap_get_location_name(town) : "No town here");
		break;
	}
	case LF_MAP_TAB_DUNGEON:
	default:
		switch (lf_map_model_get_dungeon_style(state->model)) {
		case LF_DUNGEON_MAP_STYLE_FLOOR: {
			LfMapFloorPlan *plan;

			plan = lf_map_model_get_floor_plan(state->model);
			if (plan == NULL || lf_map_floor_plan_get_floor_count(plan) == 0)
				g_string_assign(text, "Nothing mapped yet");
			else
				g_string_printf(text, "Floor %d of %u", lf_map_model_get_floor(state->model) + 1,
				                lf_map_floor_plan_get_floor_count(plan));
			break;
		}
		case LF_DUNGEON_MAP_STYLE_INKED:
			g_string_assign(text, "Inked map: Q / E turn, R / F tilt");
			break;
		case LF_DUNGEON_MAP_STYLE_CLASSIC:
		default:
			g_string_assign(text, "Classic map: Q / E turn, R / F slice");
			break;
		}
		break;
	}
	selected = lf_map_model_get_selected(state->model);
	places = lf_map_model_get_places(state->model, &n);
	if ((tab == LF_MAP_TAB_WORLD || tab == LF_MAP_TAB_REGION) && selected >= 0 && places != NULL &&
	    (guint)selected < n)
		g_string_append_printf(text, " - %s", places[selected].name);
	return g_string_free(text, FALSE);
}

static const gchar *
style_label(LfDungeonMapStyle style)
{
	switch (style) {
	case LF_DUNGEON_MAP_STYLE_FLOOR:
		return "Style: Floor";
	case LF_DUNGEON_MAP_STYLE_INKED:
		return "Style: Inked";
	case LF_DUNGEON_MAP_STYLE_CLASSIC:
	default:
		return "Style: Classic";
	}
}

/* pushes the crosshair's phase to the view */
static void
show_identify(MapState *state)
{
	if (state->view != NULL)
		lf_ui_map_view_set_identify(LF_UI_MAP_VIEW(state->view), state->identifying && state->identify_on,
		                            state->identify_x, state->identify_y);
}

/* AnimateIdentify: the crosshair flashes on a map pixel */
static void
start_identify(
	MapState *state,
	gint      map_x,
	gint      map_y
){
	state->identifying = TRUE;
	state->identify_on = TRUE;
	state->identify_x = map_x;
	state->identify_y = map_y;
	state->identify_timer = 0.0;
	state->identify_flashes = 0;
	show_identify(state);
}

static void
stop_identify(MapState *state)
{
	state->identifying = FALSE;
	state->identify_on = FALSE;
	show_identify(state);
}

/* the player's map pixel from the model's player marker; FALSE without one */
static gboolean
player_pixel(
	MapState *state,
	gint     *map_x,
	gint     *map_y
){
	const LfMapMarker *player;
	GPtrArray *markers;

	markers = lf_map_model_get_markers(state->model);
	player = markers != NULL && markers->len > 0 ? (const LfMapMarker *)g_ptr_array_index(markers, 0) : NULL;
	if (player == NULL || player->kind != LF_MAP_MARKER_PLAYER || !player->has_map_point)
		return FALSE;
	*map_x = (gint)floor(player->map_x);
	*map_y = (gint)floor(player->map_y);
	return TRUE;
}

/* the selected place's pixel flashes (a click, a find) */
static void
identify_selected(MapState *state)
{
	const LfMapPlace *places;
	gint selected;
	guint n;

	selected = lf_map_model_get_selected(state->model);
	places = lf_map_model_get_places(state->model, &n);
	if (selected >= 0 && places != NULL && (guint)selected < n)
		start_identify(state, places[selected].map_x, places[selected].map_y);
	else
		stop_identify(state);
}

static void
refresh(MapState *state)
{
	/* the classic text yellow, and a grey for a kind hidden */
	static const gfloat shown_ink[4] = { 0.97f, 0.86f, 0.26f, 1.0f };
	static const gfloat grey[4] = { 0.45f, 0.45f, 0.45f, 1.0f };
	LfMapTab tab;
	LfMapPlaceFilter filter;
	gboolean places_tab;
	guint tabs;
	guint i;

	tab = lf_map_model_get_tab(state->model);
	tabs = lf_map_model_get_tabs(state->model);
	places_tab = tab == LF_MAP_TAB_WORLD || tab == LF_MAP_TAB_REGION;

	/* the tab strip: only the tabs the place offers, the shown one in
	 * brackets */
	for (i = BUTTON_WORLD; i <= BUTTON_DUNGEON; i++) {
		g_autofree gchar *text = NULL;
		LfUiFrame *frame;

		frame = button_frame(state, i);
		if (frame == NULL)
			continue;
		show_button(state, i, (tabs & (1u << i)) != 0);
		text = (gint)i == (gint)tab ? g_strdup_printf("[%s]", buttons[i].text) : g_strdup(buttons[i].text);
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	}

	/* the bottom row: filters on the place tabs, style and storeys inside */
	filter = lf_map_model_get_filter(state->model);
	for (i = 0; i < G_N_ELEMENTS(filter_of); i++) {
		LfUiFrame *frame;

		show_button(state, BUTTON_FILTER_TOWNS + i, places_tab);
		frame = button_frame(state, BUTTON_FILTER_TOWNS + i);
		/* a kind shown in the skin's colour, a hidden one greyed */
		if (frame != NULL && lf_ui_button_get_font_string(LF_UI_BUTTON(frame)) != NULL) {
			const gfloat *c;

			c = (filter & filter_of[i]) != 0 ? shown_ink : grey;
			lf_ui_font_string_set_color(lf_ui_button_get_font_string(LF_UI_BUTTON(frame)), c[0], c[1], c[2],
			                            c[3]);
		}
	}
	/* G7: the ports narrowing, lit while on */
	show_button(state, BUTTON_FILTER_PORTS, places_tab);
	{
		LfUiFrame *frame;

		frame = button_frame(state, BUTTON_FILTER_PORTS);
		if (frame != NULL && lf_ui_button_get_font_string(LF_UI_BUTTON(frame)) != NULL) {
			const gfloat *c;

			c = (filter & LF_MAP_PLACE_PORTS) != 0 ? shown_ink : grey;
			lf_ui_font_string_set_color(lf_ui_button_get_font_string(LF_UI_BUTTON(frame)), c[0], c[1], c[2],
			                            c[3]);
		}
	}
	show_button(state, BUTTON_TRAVEL, places_tab && lf_map_model_get_selected(state->model) >= 0);
	show_button(state, BUTTON_STYLE, tab == LF_MAP_TAB_DUNGEON);
	show_button(state, BUTTON_UP, tab == LF_MAP_TAB_DUNGEON &&
	            lf_map_model_get_dungeon_style(state->model) != LF_DUNGEON_MAP_STYLE_INKED);
	show_button(state, BUTTON_DOWN, tab == LF_MAP_TAB_DUNGEON &&
	            lf_map_model_get_dungeon_style(state->model) != LF_DUNGEON_MAP_STYLE_INKED);
	{
		LfUiFrame *frame;

		frame = button_frame(state, BUTTON_STYLE);
		if (frame != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(frame), style_label(lf_map_model_get_dungeon_style(state->model)));
	}

	g_free(state->status);
	if (state->finding && state->query != NULL)
		state->status = g_strdup_printf("Find: %s_", state->query->str);
	else if (state->note != NULL)
		state->status = g_strdup(state->note);
	else
		state->status = status_text(state);
	/* several matches: the first is selected, and the line says how many */
	if (!state->finding && state->note == NULL && state->find_matches > 1) {
		gchar *with;

		with = g_strdup_printf("%s (%u matches)", state->status, state->find_matches);
		g_free(state->status);
		state->status = with;
	}
	set_text(state, STATUS_NAME, state->status);
}

/* the model changed (a script, a refresh): the open window follows */
static void
on_model_changed(
	LfMapModel *model,
	gpointer    user_data
){
	MapState *state;

	(void)model;
	state = (MapState *)user_data;
	if (state->refreshing || !lf_ui_map_window_is_open(state->ui))
		return;
	state->refreshing = TRUE;
	refresh(state);
	state->refreshing = FALSE;
}

/* --- actions --- */

/* the classic style's camera at the player (the window opened, H) */
static void
reset_classic_camera(MapState *state)
{
	LfAutomapCamera *camera;
	gfloat feet[3];

	if (state->view == NULL || !LF_IS_UI_MAP_VIEW(state->view))
		return;
	camera = lf_ui_map_view_get_automap_camera(LF_UI_MAP_VIEW(state->view));
	if (camera != NULL && lf_map_model_get_player(state->model, NULL, NULL, feet)) {
		feet[1] += 1.6f;
		lf_automap_camera_reset(camera, feet);
	}
}

static gboolean
select_tab(
	MapState *state,
	LfMapTab  tab
){
	if (!lf_map_model_set_tab(state->model, tab))
		return FALSE;
	refresh(state);
	return TRUE;
}

static void
cycle_style(MapState *state)
{
	LfDungeonMapStyle style;

	style = (LfDungeonMapStyle)(((gint)lf_map_model_get_dungeon_style(state->model) + 1) % 3);
	lf_map_model_set_dungeon_style(state->model, style);
	lf_map_model_reset_view(state->model, LF_MAP_TAB_DUNGEON);
}

/* Travel: the classic travel map takes the place (its popup, its costs) */
static gboolean
travel(MapState *state)
{
	g_autoptr(GError) error = NULL;
	const LfMapPlace *places;
	gint selected;
	guint n;

	selected = lf_map_model_get_selected(state->model);
	places = lf_map_model_get_places(state->model, &n);
	if (selected < 0 || places == NULL || (guint)selected >= n)
		return FALSE;
	lf_ui_map_window_close(state->ui);
	if (!lf_ui_travel_map_window_show_place(state->ui, places[selected].region, places[selected].index,
	                                        &error)) {
		g_debug("map: travel: %s", error != NULL ? error->message : "?");
		return FALSE;
	}
	lf_ui_travel_map_window_open_popup(state->ui);
	return TRUE;
}

/* a press of one of the window's buttons */
static gboolean
press(
	MapState *state,
	guint     id
){
	LfMapTab tab;

	tab = lf_map_model_get_tab(state->model);
	switch (id) {
	case BUTTON_WORLD:
	case BUTTON_REGION:
	case BUTTON_TOWN:
	case BUTTON_DUNGEON:
		return select_tab(state, (LfMapTab)id);
	case BUTTON_CLOSE:
		return lf_ui_map_window_close(state->ui);
	case BUTTON_TRAVEL:
		return travel(state);
	case BUTTON_STYLE:
		if (tab != LF_MAP_TAB_DUNGEON)
			return FALSE;
		cycle_style(state);
		break;
	case BUTTON_UP:
	case BUTTON_DOWN:
		if (tab != LF_MAP_TAB_DUNGEON)
			return FALSE;
		if (lf_map_model_get_dungeon_style(state->model) == LF_DUNGEON_MAP_STYLE_CLASSIC) {
			LfAutomapCamera *camera;

			camera = state->view != NULL ? lf_ui_map_view_get_automap_camera(LF_UI_MAP_VIEW(state->view))
			                             : NULL;
			if (camera != NULL)
				lf_automap_camera_move_slice(camera, id == BUTTON_UP ? LF_UI_AUTOMAP_SLICE_STEP
				                                                     : -LF_UI_AUTOMAP_SLICE_STEP);
		} else {
			lf_map_model_step_floor(state->model, id == BUTTON_UP ? 1 : -1);
		}
		break;
	default:
		if (id >= BUTTON_FILTER_TOWNS && id <= BUTTON_FILTER_COVENS) {
			if (tab != LF_MAP_TAB_WORLD && tab != LF_MAP_TAB_REGION)
				return FALSE;
			lf_map_model_toggle_filter(state->model, filter_of[id - BUTTON_FILTER_TOWNS]);
			break;
		}
		/* G7 (U10.1): the classic travel map's ports filter: port towns only */
		if (id == BUTTON_FILTER_PORTS) {
			if (tab != LF_MAP_TAB_WORLD && tab != LF_MAP_TAB_REGION)
				return FALSE;
			lf_map_model_toggle_filter(state->model, LF_MAP_PLACE_PORTS);
			break;
		}
		return FALSE;
	}
	refresh(state);
	return TRUE;
}

/* OnClick of a button, and of the sheet (with its point) */
static void
on_button(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	MapState *state;

	state = get_state(w->ui);
	if (state == NULL)
		return;
	if (id == BUTTON_SHEET) {
		gdouble sx;
		gdouble sy;
		LfMapCanvas *canvas;

		if (args == NULL || state->view == NULL ||
		    !lf_ui_map_view_frame_to_sheet(LF_UI_MAP_VIEW(state->view),
		                                   lf_hook_event_get_double(args, "x", -1.0),
		                                   lf_hook_event_get_double(args, "y", -1.0), &sx, &sy))
			return;
		canvas = lf_ui_map_view_paint(LF_UI_MAP_VIEW(state->view));
		if (canvas != NULL)
			lf_ui_map_window_click_sheet(state->ui, sx / (gdouble)lf_map_canvas_get_width(canvas),
			                             sy / (gdouble)lf_map_canvas_get_height(canvas));
		return;
	}
	press(state, (guint)id);
}

gboolean
lf_ui_map_window_click_sheet(
	LfUiManager *ui,
	gdouble      u,
	gdouble      v
){
	LfMapTransform transform;
	LfMapCanvas *canvas;
	MapState *state;
	LfMapTab tab;
	gdouble sx;
	gdouble sy;
	gdouble px;
	gdouble py;
	gint place;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_map_window_is_open(ui) || state->view == NULL || !isfinite(u) ||
	    !isfinite(v) || u < 0.0 || v < 0.0 || u > 1.0 || v > 1.0)
		return FALSE;
	canvas = lf_ui_map_view_paint(LF_UI_MAP_VIEW(state->view));
	if (canvas == NULL || !lf_ui_map_view_get_transform(LF_UI_MAP_VIEW(state->view), &transform))
		return FALSE;
	sx = u * (gdouble)lf_map_canvas_get_width(canvas);
	sy = v * (gdouble)lf_map_canvas_get_height(canvas);
	tab = lf_map_model_get_tab(state->model);
	if (tab == LF_MAP_TAB_WORLD || tab == LF_MAP_TAB_REGION) {
		place = lf_map_model_place_at(state->model, tab, &transform, sx, sy, PICK_RADIUS);
		if (place >= 0) {
			lf_map_model_set_selected(state->model, place);
			identify_selected(state);
			refresh(state);
			return TRUE;
		}
		/* the world's land opens its region's tab */
		if (tab == LF_MAP_TAB_WORLD && lf_map_transform_unapply(&transform, sx, sy, &px, &py)) {
			gint region;

			region = lf_map_model_region_at(state->model, (gint)floor(px), (gint)floor(py));
			if (region >= 0 && lf_map_context_offers_tab(lf_map_model_get_context(state->model),
			                                             LF_MAP_TAB_REGION)) {
				lf_map_model_set_region(state->model, region);
				select_tab(state, LF_MAP_TAB_REGION);
				return TRUE;
			}
		}
		if (lf_map_model_get_selected(state->model) >= 0) {
			lf_map_model_set_selected(state->model, -1);
			stop_identify(state);
			refresh(state);
			return TRUE;
		}
		return FALSE;
	}
	if (tab == LF_MAP_TAB_DUNGEON && lf_map_model_get_dungeon_style(state->model) != LF_DUNGEON_MAP_STYLE_FLOOR)
		return FALSE;
	if (!lf_map_transform_unapply(&transform, sx, sy, &px, &py))
		return FALSE;
	lf_map_model_centre_on(state->model, tab, px, py);
	refresh(state);
	return TRUE;
}

/* the inked and classic dungeon views turn; the sheets pan */
static void
turn(
	MapState *state,
	gfloat    yaw,
	gfloat    pitch
){
	LfDungeonMapStyle style;

	style = lf_map_model_get_dungeon_style(state->model);
	if (style == LF_DUNGEON_MAP_STYLE_INKED) {
		lf_map_model_turn_ink(state->model, yaw, pitch);
	} else if (style == LF_DUNGEON_MAP_STYLE_CLASSIC && state->view != NULL) {
		LfAutomapCamera *camera;

		camera = lf_ui_map_view_get_automap_camera(LF_UI_MAP_VIEW(state->view));
		if (camera != NULL && yaw != 0.0f)
			lf_automap_camera_rotate(camera, yaw);
		if (camera != NULL && pitch != 0.0f)
			lf_automap_camera_move_slice(camera, pitch > 0.0f ? LF_UI_AUTOMAP_SLICE_STEP
			                                                  : -LF_UI_AUTOMAP_SLICE_STEP);
	}
}

/* pans the sheet, or the classic camera */
static void
pan(
	MapState *state,
	gdouble   dx,
	gdouble   dy
){
	LfMapTab tab;

	tab = lf_map_model_get_tab(state->model);
	if (tab == LF_MAP_TAB_DUNGEON &&
	    lf_map_model_get_dungeon_style(state->model) == LF_DUNGEON_MAP_STYLE_CLASSIC) {
		LfAutomapCamera *camera;
		gfloat step;

		camera = state->view != NULL ? lf_ui_map_view_get_automap_camera(LF_UI_MAP_VIEW(state->view)) : NULL;
		if (camera == NULL)
			return;
		step = LF_UI_AUTOMAP_PAN_STEP * lf_automap_camera_get_zoom(camera);
		lf_automap_camera_pan(camera, (gfloat)(-dy * 10.0) * step, (gfloat)(dx * 10.0) * step);
		return;
	}
	lf_map_model_pan(state->model, tab, dx, dy);
}

static void
zoom(
	MapState *state,
	gdouble   factor
){
	LfMapTab tab;

	tab = lf_map_model_get_tab(state->model);
	if (tab == LF_MAP_TAB_DUNGEON &&
	    lf_map_model_get_dungeon_style(state->model) == LF_DUNGEON_MAP_STYLE_CLASSIC) {
		LfAutomapCamera *camera;

		camera = state->view != NULL ? lf_ui_map_view_get_automap_camera(LF_UI_MAP_VIEW(state->view)) : NULL;
		if (camera != NULL)
			lf_automap_camera_zoom(camera, (gfloat)(1.0 / factor));
		return;
	}
	lf_map_model_zoom(state->model, tab, factor);
}

/* F on a place tab: the status line becomes the find field */
static void
start_find(MapState *state)
{
	state->finding = TRUE;
	state->find_matches = 0;
	g_clear_pointer(&state->note, g_free);
	if (state->query == NULL)
		state->query = g_string_new("");
	else
		g_string_truncate(state->query, 0);
}

/*
 * run_find:
 * Exact name, then a prefix, then a name that contains the text.  The
 * first place of the best tier is selected and centred; a region tab
 * switches to that place's region.
 */
static void
run_find(MapState *state)
{
	const LfMapPlace *places;
	g_autofree gchar *needle = NULL;
	LfMapTab tab;
	gint best;
	gint best_tier;
	gint region;
	gint map_x;
	gint map_y;
	guint count;
	guint n;
	guint i;

	tab = lf_map_model_get_tab(state->model);
	places = lf_map_model_get_places(state->model, &n);
	needle = state->query != NULL ? g_ascii_strdown(state->query->str, -1) : g_strdup("");
	g_strstrip(needle);
	best = -1;
	best_tier = -1;
	count = 0;
	for (i = 0; places != NULL && needle[0] != '\0' && i < n; i++) {
		g_autofree gchar *candidate = NULL;
		gint tier;

		if (!places[i].discovered || places[i].name == NULL)
			continue;
		candidate = g_ascii_strdown(places[i].name, -1);
		if (strcmp(candidate, needle) == 0)
			tier = 2;
		else if (g_str_has_prefix(candidate, needle))
			tier = 1;
		else if (strstr(candidate, needle) != NULL)
			tier = 0;
		else
			tier = -1;
		if (tier < 0)
			continue;
		if (tier > best_tier) {
			best_tier = tier;
			best = (gint)i;
			count = 1;
		} else if (tier == best_tier) {
			count++;
		}
	}

	state->finding = FALSE;
	if (state->query != NULL)
		g_string_truncate(state->query, 0);
	g_clear_pointer(&state->note, g_free);
	state->find_matches = 0;
	if (best < 0) {
		state->note = g_strdup("No such place.");
		refresh(state);
		return;
	}

	/* copy before the model notifies: a refresh must not use a stale row */
	region = places[best].region;
	map_x = places[best].map_x;
	map_y = places[best].map_y;
	if (count > 1)
		state->find_matches = count;
	if (tab == LF_MAP_TAB_REGION && region != lf_map_model_get_region(state->model))
		lf_map_model_set_region(state->model, region);
	lf_map_model_set_selected(state->model, best);
	identify_selected(state);
	lf_map_model_centre_on(state->model, lf_map_model_get_tab(state->model),
	                       (gdouble)map_x + 0.5, (gdouble)map_y + 0.5);
	refresh(state);
}

/* letters go into the find field; Escape cancels, Enter searches */
static gboolean
find_key(
	MapState    *state,
	const gchar *key
){
	if (!state->finding)
		return FALSE;
	if (g_ascii_strcasecmp(key, "Escape") == 0) {
		state->finding = FALSE;
		state->find_matches = 0;
		g_clear_pointer(&state->note, g_free);
		if (state->query != NULL)
			g_string_truncate(state->query, 0);
		refresh(state);
		return TRUE;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		run_find(state);
		return TRUE;
	}
	if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (state->query != NULL && state->query->len > 0)
			g_string_truncate(state->query, state->query->len - 1);
		refresh(state);
		return TRUE;
	}
	/* m is a letter here: the map stays open while the name is typed */
	if (state->query != NULL && strlen(key) == 1 && g_ascii_isprint(key[0]) &&
	    state->query->len < FIND_MAX_CHARS)
		g_string_append_c(state->query, key[0]);
	refresh(state);
	return TRUE;
}

gboolean
lf_ui_map_window_wheel(
	LfUiManager *ui,
	gfloat       notches
){
	MapState *state;
	gdouble factor;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (notches == 0.0f || !isfinite(notches))
		return FALSE;
	state = get_state(ui);
	if (state == NULL)
		return FALSE;
	factor = pow(LF_UI_MAP_WINDOW_ZOOM_STEP, (gdouble)notches);
	if (lf_ui_map_window_is_open(ui)) {
		zoom(state, factor);
		refresh(state);
		return TRUE;
	}
	/* the sheet held in the view zooms the same way */
	if (state->held != NULL && lf_held_map_get_held(state->held)) {
		lf_held_map_zoom(state->held, factor);
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_ui_map_window_handle_key(
	LfUiManager *ui,
	const gchar *key
){
	MapState *state;
	LfMapTab tab;
	gboolean cleared;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_map_window_is_open(ui))
		return FALSE;
	if (find_key(state, key))
		return TRUE;

	/* a find's note lasts until the next key */
	cleared = FALSE;
	if (state->note != NULL || state->find_matches > 1) {
		g_clear_pointer(&state->note, g_free);
		state->find_matches = 0;
		cleared = TRUE;
	}
	tab = lf_map_model_get_tab(state->model);

	if (g_ascii_strcasecmp(key, "Escape") == 0 || g_ascii_strcasecmp(key, "m") == 0)
		return lf_ui_map_window_close(ui);
	if (g_strcmp0(key, "Tab") == 0) {
		lf_map_model_cycle_tab(state->model, 1);
	} else if (strlen(key) == 1 && key[0] >= '1' && key[0] <= '4') {
		select_tab(state, (LfMapTab)(key[0] - '1'));
	} else if (g_strcmp0(key, "Up") == 0 || g_strcmp0(key, "w") == 0) {
		pan(state, 0.0, -LF_UI_MAP_WINDOW_PAN_STEP);
	} else if (g_strcmp0(key, "Down") == 0 || g_strcmp0(key, "s") == 0) {
		pan(state, 0.0, LF_UI_MAP_WINDOW_PAN_STEP);
	} else if (g_strcmp0(key, "Left") == 0 || g_strcmp0(key, "a") == 0) {
		pan(state, -LF_UI_MAP_WINDOW_PAN_STEP, 0.0);
	} else if (g_strcmp0(key, "Right") == 0 || g_strcmp0(key, "d") == 0) {
		pan(state, LF_UI_MAP_WINDOW_PAN_STEP, 0.0);
	} else if (g_strcmp0(key, "+") == 0 || g_strcmp0(key, "=") == 0) {
		zoom(state, LF_UI_MAP_WINDOW_ZOOM_STEP);
	} else if (g_strcmp0(key, "-") == 0) {
		zoom(state, 1.0 / LF_UI_MAP_WINDOW_ZOOM_STEP);
	} else if (g_strcmp0(key, "Home") == 0 || g_strcmp0(key, "h") == 0) {
		lf_map_model_reset_view(state->model, tab);
		reset_classic_camera(state);
	} else if (g_strcmp0(key, "PageUp") == 0) {
		return press(state, BUTTON_UP);
	} else if (g_strcmp0(key, "PageDown") == 0) {
		return press(state, BUTTON_DOWN);
	} else if (g_strcmp0(key, "q") == 0) {
		turn(state, -15.0f, 0.0f);
	} else if (g_strcmp0(key, "e") == 0) {
		turn(state, 15.0f, 0.0f);
	} else if (g_strcmp0(key, "r") == 0) {
		turn(state, 0.0f, 10.0f);
	} else if (g_ascii_strcasecmp(key, "f") == 0) {
		/* world and region: Find, as the classic travel map.  A dungeon still tilts. */
		if (tab == LF_MAP_TAB_WORLD || tab == LF_MAP_TAB_REGION)
			start_find(state);
		else
			turn(state, 0.0f, -10.0f);
	} else if (g_strcmp0(key, "y") == 0) {
		return press(state, BUTTON_STYLE);
	} else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		return travel(state);
	} else {
		if (cleared)
			refresh(state);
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
		lf_ui_map_window_handle_key(lf_ui_frame_get_manager(frame), key);
}

/* the root takes the keyboard while shown and gives it back when hidden */
static void
on_show_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiManager *ui;

	(void)args;
	(void)user_data;
	ui = lf_ui_frame_get_manager(frame);
	if (ui == NULL)
		return;
	if (slot == LF_UI_SCRIPT_ON_SHOW)
		lf_ui_manager_set_focus(ui, frame);
	else if (lf_ui_manager_get_focus(ui) == frame)
		lf_ui_manager_set_focus(ui, NULL);
}

/* --- the held map --- */

/* centres the held sheet on the player (the place sheets zoomed in) */
static void
centre_held(MapState *state)
{
	LfMapTransform transform;
	const LfMapMarker *player;
	LfMapCanvas *canvas;
	GPtrArray *markers;
	LfMapTab tab;
	gdouble px;
	gdouble py;
	gdouble sx;
	gdouble sy;

	lf_held_map_reset(state->held);
	tab = lf_map_context_default_tab(lf_map_model_get_context(state->model));
	markers = lf_map_model_get_markers(state->model);
	player = markers->len > 0 ? (const LfMapMarker *)g_ptr_array_index(markers, 0) : NULL;
	canvas = lf_ui_held_map_view_paint(LF_UI_HELD_MAP_VIEW(state->held_view));
	if (player == NULL || player->kind != LF_MAP_MARKER_PLAYER || canvas == NULL ||
	    !lf_map_model_marker_point(state->model, player, tab, &px, &py))
		return;
	lf_map_model_get_transform(state->model, tab, (gdouble)lf_map_canvas_get_width(canvas),
	                           (gdouble)lf_map_canvas_get_height(canvas), &transform);
	lf_map_transform_apply(&transform, px, py, &sx, &sy);
	if (tab == LF_MAP_TAB_WORLD || tab == LF_MAP_TAB_REGION)
		lf_held_map_zoom(state->held, HELD_WORLD_ZOOM);
	lf_held_map_centre_on(state->held, sx / (gdouble)lf_map_canvas_get_width(canvas),
	                      sy / (gdouble)lf_map_canvas_get_height(canvas));
}

/* refreshes the model from the session; FALSE without one */
static gboolean
refresh_model(MapState *state)
{
	g_autoptr(LfSession) session = NULL;

	session = (LfSession *)g_weak_ref_get(&state->session);
	return session != NULL && lf_map_model_refresh(state->model, session);
}

gboolean
lf_ui_map_window_set_held(
	LfUiManager *ui,
	gboolean     held
){
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL)
		return FALSE;
	if (held) {
		lf_ui_map_window_close(ui);
		refresh_model(state);
		lf_map_model_reset_view(state->model,
		                        lf_map_context_default_tab(lf_map_model_get_context(state->model)));
		centre_held(state);
		state->held_clock = 0.0;
	}
	lf_held_map_set_held(state->held, held);
	lf_ui_win_fire(lf_ui_windows_state_ensure(ui, NULL), held ? "MAP_HELD" : "MAP_LOWERED", NULL);
	return TRUE;
}

/* OnUpdate of the held map: the raise, and the sheet kept current */
static void
on_held_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	MapState *state;
	gdouble delta;

	(void)slot;
	(void)user_data;
	state = get_state(lf_ui_frame_get_manager(frame));
	if (state == NULL)
		return;
	delta = args != NULL ? lf_hook_event_get_double(args, "elapsed",
	                                                lf_hook_event_get_double(args, "delta", 0.0))
	                     : 0.0;
	/* M14 (U14.8): a11y.reduced-motion holds the paper still */
	lf_held_map_set_sway(state->held,
	                     lf_a11y_get_motion_scale(lf_ui_manager_get_config(lf_ui_frame_get_manager(frame)),
	                                              LF_MOTION_EFFECT_WEAPON_SWAY));
	lf_held_map_update(state->held, delta);
	if (!lf_held_map_get_held(state->held))
		return;
	state->held_clock += MAX(delta, 0.0);
	if (state->held_clock >= HELD_REFRESH) {
		state->held_clock = 0.0;
		refresh_model(state);
	}
}

/* OnUpdate of the window: the identify crosshair flashes (G7, U10.1) */
static void
on_window_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	MapState *state;
	gdouble delta;

	(void)slot;
	(void)user_data;
	state = get_state(lf_ui_frame_get_manager(frame));
	if (state == NULL || !state->identifying)
		return;
	delta = args != NULL ? lf_hook_event_get_double(args, "elapsed",
	                                                lf_hook_event_get_double(args, "delta", 0.0))
	                     : 0.0;
	state->identify_timer += MAX(delta, 0.0);
	while (state->identifying && state->identify_timer >= IDENTIFY_INTERVAL) {
		state->identify_timer -= IDENTIFY_INTERVAL;
		state->identify_on = !state->identify_on;
		/* a flash is an on and an off: four, then it stays off */
		if (!state->identify_on && ++state->identify_flashes >= IDENTIFY_FLASHES)
			state->identifying = FALSE;
	}
	show_identify(state);
}

gboolean
lf_ui_map_window_get_identify(
	LfUiManager *ui,
	gint        *out_x,
	gint        *out_y
){
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL)
		return FALSE;
	if (out_x != NULL)
		*out_x = state->identify_x;
	if (out_y != NULL)
		*out_y = state->identify_y;
	return state->identifying && state->identify_on;
}

/* --- building --- */

static void
make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	guint         id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *button;

	name = g_strdup_printf("MapWindow%s", buttons[id].name);
	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, buttons[id].x, buttons[id].y, buttons[id].width, 11.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(button), buttons[id].text);
	lf_ui_win_on_click(button, w, on_button, (gint)id);
}

/* the "MapView" widget when the manager knows it, else a plain frame */
static LfUiFrame *
make_view(
	LfUiManager  *ui,
	LfUiFrame    *panel,
	const gchar  *type,
	const gchar  *name,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *view;

	view = lf_ui_manager_create_frame(ui, type, name, panel, NULL, &local);
	if (view == NULL && g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
		view = lf_ui_manager_create_frame(ui, "Frame", name, panel, NULL, error);
	else if (view == NULL)
		g_propagate_error(error, g_steal_pointer(&local));
	return view;
}

gboolean
lf_ui_map_window_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	MapState *state;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *frame;
	LfUiFrame *held;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (get_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_MAP_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_MAP_WINDOW_NAME);
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	/* --- the window --- */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_MAP_WINDOW_NAME, 0.55f, &panel, &local);
	frame = lf_ui_win_make(w, "Texture", "MapWindowBack", panel, &local);
	if (frame != NULL) {
		lf_ui_win_place(frame, 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.17f, 0.12f, 0.08f, 0.97f);
	}
	frame = lf_ui_win_make(w, "FontString", TITLE_NAME, panel, &local);
	if (frame != NULL) {
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f, 4.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), "Map");
	}
	if (local == NULL && panel != NULL) {
		frame = make_view(ui, panel, LF_UI_MAP_VIEW_TYPE_NAME, VIEW_NAME, &local);
		if (frame != NULL) {
			lf_ui_win_place(frame, 4.0f, 15.0f, 312.0f, 160.0f);
			lf_ui_win_on_click(frame, w, on_button, BUTTON_SHEET);
		}
	}
	for (i = 0; i < BUTTON_SHEET; i++)
		make_button(w, panel, i, &local);
	frame = lf_ui_win_make(w, "FontString", STATUS_NAME, panel, &local);
	if (frame != NULL)
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 6.0f, 191.0f);

	/* --- the held map: full screen, under the windows, never clicked --- */
	held = NULL;
	if (local == NULL) {
		held = make_view(ui, NULL, LF_UI_HELD_MAP_VIEW_TYPE_NAME, LF_UI_HELD_MAP_NAME, &local);
		if (held != NULL) {
			lf_ui_frame_set_all_points(held, NULL);
			lf_ui_frame_set_strata(held, LF_UI_STRATA_LOW);
			lf_ui_frame_set_mouse_enabled(held, FALSE);
		}
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_MAP_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		held = lf_ui_manager_get_frame(ui, LF_UI_HELD_MAP_NAME);
		if (held != NULL)
			lf_ui_manager_destroy_frame(ui, held);
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	/* --- the state and the scripts --- */
	state = g_new0(MapState, 1);
	state->query = g_string_new("");
	state->ui = ui;
	g_weak_ref_init(&state->session, session);
	state->model = (LfMapModel *)g_object_ref(lf_map_model_attach(session));
	state->held = lf_held_map_new();
	state->view = lf_ui_manager_get_frame(ui, VIEW_NAME);
	state->held_view = held;
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, state_free);
	state->changed_id = g_signal_connect(state->model, "changed", G_CALLBACK(on_model_changed), state);
	lf_map_model_set_dungeon_style(state->model,
	                               (LfDungeonMapStyle)config_int(state, "ui-dungeon-map",
	                                                             LF_DUNGEON_MAP_STYLE_CLASSIC));

	if (state->view != NULL && LF_IS_UI_MAP_VIEW(state->view)) {
		lf_ui_map_view_set_model(LF_UI_MAP_VIEW(state->view), state->model);
		lf_ui_map_view_set_session(LF_UI_MAP_VIEW(state->view), session);
	} else {
		state->view = NULL;
	}
	if (LF_IS_UI_HELD_MAP_VIEW(held))
		lf_ui_held_map_view_set_model(LF_UI_HELD_MAP_VIEW(held), state->model, state->held);
	else
		state->held_view = NULL;
	lf_ui_frame_set_script(held, LF_UI_SCRIPT_ON_UPDATE, on_held_update, NULL, NULL);

	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, NULL, NULL);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show_hide, NULL, NULL);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_show_hide, NULL, NULL);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_window_update, NULL, NULL);
	refresh(state);
	return TRUE;
}

/* --- open and close --- */

gboolean
lf_ui_map_window_open(
	LfUiManager *ui,
	gint         tab
){
	MapState *state;
	LfMapTab shown;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = get_state(ui);
	if (state == NULL || !refresh_model(state))
		return FALSE;
	shown = lf_map_context_open_on(lf_map_model_get_context(state->model), tab);
	lf_map_model_set_tab(state->model, shown);
	lf_map_model_set_selected(state->model, -1);
	lf_map_model_set_region(state->model, -1);
	lf_map_model_reset_view(state->model, shown);
	if (shown == LF_MAP_TAB_DUNGEON)
		reset_classic_camera(state);
	if (lf_held_map_get_held(state->held))
		lf_held_map_set_held(state->held, FALSE);
	/* G7 (U10.1): opened on a place sheet, the crosshair flashes on the player */
	{
		gint px;
		gint py;

		if ((shown == LF_MAP_TAB_WORLD || shown == LF_MAP_TAB_REGION) && player_pixel(state, &px, &py))
			start_identify(state, px, py);
		else
			stop_identify(state);
	}
	refresh(state);
	if (lf_ui_map_window_is_open(ui))
		return TRUE;
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_MAP);
}

gboolean
lf_ui_map_window_close(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (!lf_ui_map_window_is_open(ui))
		return FALSE;
	return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_MAP);
}

gboolean
lf_ui_map_window_is_open(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	root = lf_ui_manager_get_frame(ui, LF_UI_MAP_WINDOW_NAME);
	return root != NULL && lf_ui_frame_is_shown(root);
}

/* opens or closes; with ui.held-map the held map instead of the window */
static gboolean
toggle(
	MapState *state,
	gint      tab,
	gboolean  allow_held
){
	if (allow_held && config_int(state, "ui-held-map", FALSE))
		return lf_ui_map_window_set_held(state->ui, !lf_held_map_get_held(state->held));
	if (lf_ui_map_window_is_open(state->ui)) {
		/* the travel key on another tab goes to the world first */
		if (tab >= 0 && (gint)lf_map_model_get_tab(state->model) != tab &&
		    lf_map_context_offers_tab(lf_map_model_get_context(state->model), (LfMapTab)tab))
			return select_tab(state, (LfMapTab)tab);
		return lf_ui_map_window_close(state->ui);
	}
	return lf_ui_map_window_open(state->ui, tab);
}

gboolean
lf_ui_map_window_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	MapState *state;
	gboolean unified;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL)
		return FALSE;
	if (strcmp(action, "map") == 0) {
		toggle(state, -1, TRUE);
		return TRUE;
	}
	if (strcmp(action, "held-map") == 0)
		return lf_ui_map_window_set_held(ui, !lf_held_map_get_held(state->held));
	/* Escape lowers a held map first */
	if (strcmp(action, "pause") == 0 && lf_held_map_get_held(state->held) &&
	    !lf_ui_map_window_is_open(ui))
		return lf_ui_map_window_set_held(ui, FALSE);
	unified = config_int(state, "ui-map-window", LF_MAP_WINDOW_STYLE_CLASSIC) == LF_MAP_WINDOW_STYLE_UNIFIED;
	if (!unified)
		return FALSE;
	if (strcmp(action, "automap") == 0) {
		toggle(state, -1, TRUE);
		return TRUE;
	}
	if (strcmp(action, "travel-map") == 0) {
		toggle(state, LF_MAP_TAB_WORLD, FALSE);
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_ui_map_window_click(
	LfUiManager *ui,
	const gchar *button
){
	MapState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(button != NULL, FALSE);

	state = get_state(ui);
	if (state == NULL || !lf_ui_map_window_is_open(ui))
		return FALSE;
	for (i = 0; i < BUTTON_SHEET; i++) {
		LfUiFrame *frame;

		if (g_strcmp0(buttons[i].name, button) != 0)
			continue;
		frame = button_frame(state, i);
		if (frame == NULL || !lf_ui_frame_is_shown(frame))
			return FALSE;
		return press(state, i);
	}
	return FALSE;
}

/* --- queries --- */

LfMapModel *
lf_ui_map_window_get_model(LfUiManager *ui)
{
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->model : NULL;
}

LfMapCanvas *
lf_ui_map_window_get_canvas(LfUiManager *ui)
{
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	if (state == NULL || state->view == NULL)
		return NULL;
	return lf_ui_map_view_paint(LF_UI_MAP_VIEW(state->view));
}

const gchar *
lf_ui_map_window_get_status(LfUiManager *ui)
{
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->status : NULL;
}

LfHeldMap *
lf_ui_map_window_get_held_map(LfUiManager *ui)
{
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	return state != NULL ? state->held : NULL;
}

LfMapCanvas *
lf_ui_map_window_get_held_canvas(LfUiManager *ui)
{
	MapState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = get_state(ui);
	if (state == NULL || state->held_view == NULL)
		return NULL;
	return lf_ui_held_map_view_paint(LF_UI_HELD_MAP_VIEW(state->held_view));
}
