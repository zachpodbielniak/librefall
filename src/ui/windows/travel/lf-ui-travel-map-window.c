/*
 * lf-ui-travel-map-window.c - the travel map and the travel popup
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallTravelMapWindow and DaggerfallTravelPopUp
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): their layouts (the
 * rectangles below are DFU's, in native 320x200 pixels), the overview,
 * the region panel with its border, dots, crosshair and zoom, the
 * buttons, the find prompt and location list, the popup's toggles,
 * labels and countdown.  The rules live in #LfTravelMap (geometry,
 * dots, search) and #LfTravel (plans, the trip); this file only shows
 * them.  Differences: a click on a dot selects and opens the popup at
 * once (DFU selects on hover), the player's region is named rather
 * than flashed on the overview, and the find prompt and list are
 * librefall panels instead of DFU's message boxes.
 *
 * The view state (TravelState) lives in the windows state's
 * travel_state slot (applied by the M6 contract).  See
 * docs/travel/travel-map.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/travel/lf-ui-travel-map-window.h"
#include "travel/lf-travel-time.h"
#include "travel/lf-travel.h"
#include "travel/lf-travel-map.h"

#include <math.h>
#include <string.h>


#define OVERVIEW_ART  "classic:TRAV0I00.IMG"
#define BORDER_ART    "classic:MBRD00I0.IMG"
#define FIND_ART      "classic:TRAV0I03.IMG#0,0,45,11"
#define AT_ART        "classic:TRAV0I03.IMG#0,11,45,11"
#define FILTER_ON     "TRAV01I0.IMG"
#define FILTER_OFF    "TRAV01I1.IMG"
#define ARROW_DOWN    "classic:TRAVAI05.IMG"
#define ARROW_UP      "classic:TRAVBI05.IMG"
#define ARROW_RIGHT   "classic:TRAVCI05.IMG"
#define ARROW_LEFT    "classic:TRAVDI05.IMG"
#define POPUP_ART     "classic:TRAV0I04.IMG"

/* DaggerfallTravelPopUp.nativePanelRect: the popup's origin */
#define POPUP_X (49.0f)
#define POPUP_Y (28.0f)
#define POPUP_W (223.0f)
#define POPUP_H (97.0f)

/* the zoom (DFU zoomfactor).  The wheel steps by ZOOM_WHEEL up to ZOOM_MAX. */
#define ZOOM_FACTOR (2)
#define ZOOM_WHEEL  (1.25f)
#define ZOOM_MAX    (8.0f)

/* identify: flash interval and flashes (DFU identifyFlash*) */
#define IDENTIFY_INTERVAL (0.5)
#define IDENTIFY_FLASHES (4)

/* rows of the location list and the longest typed name (DFU 32) */
#define LIST_ROWS (12)
#define FIND_MAX_CHARS (32)

/* the popup's toggle colour (DFU toggleColor 85, 117, 48) */
#define TOGGLE_R (85.0f / 255.0f)
#define TOGGLE_G (117.0f / 255.0f)
#define TOGGLE_B (48.0f / 255.0f)

/* what a click acts on */
enum {
	ACT_OVERVIEW,
	ACT_REGION,
	ACT_FIND,
	ACT_AT,
	ACT_FILTER_DUNGEONS,
	ACT_FILTER_TEMPLES,
	ACT_FILTER_HOMES,
	ACT_FILTER_TOWNS,
	ACT_ARROW_H,
	ACT_ARROW_V,
	ACT_EXIT,
	ACT_PROMPT_OK,
	ACT_PROMPT_CANCEL,
	ACT_PROMPT_FOCUS,
	ACT_LIST_UP,
	ACT_LIST_DOWN,
	ACT_LIST_CLOSE,
	ACT_POPUP_CAUTIOUS,
	ACT_POPUP_RECKLESS,
	ACT_POPUP_FOOT,
	ACT_POPUP_SHIP,
	ACT_POPUP_INN,
	ACT_POPUP_CAMP,
	ACT_POPUP_BEGIN,
	ACT_POPUP_EXIT,
	ACT_LIST_ROW      /* + row */
};

/* the window's view state */
typedef struct {
	LfTravelMap        *map;              /* owned, created on first use */
	gint                region;           /* -1: the overview */
	guint               map_index;
	LfTravelMapFilter   filters;

	gboolean            zoom;
	gfloat              zoom_scale;       /* 1 shows the region; 2 is the right-click zoom */
	gint                zoom_x;           /* panel pixel at the zoomed top-left */
	gint                zoom_y;

	gboolean            selected;
	LfTravelMapDot      selection;
	gchar              *selection_name;

	gboolean            identifying;      /* the crosshair flashes */
	gboolean            identify_on;
	gdouble             identify_timer;
	guint               identify_flashes;
	gint                cross_x;          /* map pixel of the crosshair */
	gint                cross_y;

	gboolean            prompt;
	GString            *typed;

	gboolean            listing;
	GArray             *list;             /* guint location indices */
	guint               list_scroll;

	gboolean            popup;
	LfTravelOptions     choices;
	LfTravelPlan        plan;
	gboolean            plan_ok;
	gboolean            counting;
	gint                countdown;
	gdouble             countdown_timer;
	gchar              *note;

	guint               dot_frames;       /* dot frames created */
	guint               dots_shown;
	guint               mark_frames;      /* U8.2: quest mark frames created */
	guint               marks_shown;
	guint               pin_frames;       /* U8.8: map pin frames created */
	guint               pins_shown;
	guint               event_frames;     /* M13 U13.4: gate and boss mark frames created */
	guint               events_shown;
	guint               traffic_frames;   /* M23: airship traffic marks created */
	guint               traffic_shown;
	gboolean            open;

	/* M7 parity (U7.3): a pick mode (the Mages Guild's teleport) takes
	 * the selected location instead of the travel popup */
	LfUiManager           *ui;            /* borrowed: the state is the manager's */
	LfUiTravelMapPickFunc  pick_func;
	gpointer               pick_data;
	GDestroyNotify         pick_destroy;
} TravelState;

/* drops the pick mode (its data freed) */
static void
clear_pick(TravelState *state)
{
	GDestroyNotify destroy;
	gpointer data;

	destroy = state->pick_destroy;
	data = state->pick_data;
	state->pick_func = NULL;
	state->pick_data = NULL;
	state->pick_destroy = NULL;
	if (destroy != NULL)
		destroy(data);
}

static void
travel_state_free(gpointer data)
{
	TravelState *state;

	state = (TravelState *)data;
	clear_pick(state);
	g_clear_object(&state->map);
	g_free(state->selection_name);
	g_string_free(state->typed, TRUE);
	g_array_unref(state->list);
	g_free(state->note);
	g_free(state);
}

static TravelState *
travel_state(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	return w != NULL ? (TravelState *)w->travel_state : NULL;
}

/* --- the session's pieces --- */

/* the session's travel, or NULL */
static LfTravel *
session_travel(LfSession *session)
{
	return session != NULL ? lf_travel_get_for_session(session) : NULL;
}

/* the travel map (created with the session's maps and art), or NULL */
static LfTravelMap *
ensure_map(
	TravelState *state,
	LfSession   *session
){
	LfWorld *world;
	LfMapsFile *maps;

	if (state->map != NULL)
		return state->map;
	world = session != NULL ? lf_session_get_world(session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return NULL;
	state->map = lf_travel_map_new(maps, lf_session_get_tables(session));
	if (lf_session_get_vfs(session) != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_travel_map_load_art(state->map, lf_session_get_vfs(session), &error))
			g_debug("travel map: %s", error->message);
	}
	return state->map;
}

/* --- small helpers --- */

static void
set_color(
	LfUiWindows *w,
	const gchar *name,
	gfloat       r,
	gfloat       g,
	gfloat       b,
	gfloat       a
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
}

/* the point of a click in a frame's own native pixels (@w x @h) */
static gboolean
click_point(
	LfUiWindows *w,
	const gchar *name,
	LfHookEvent *args,
	gfloat       width,
	gfloat       height,
	gint        *out_x,
	gint        *out_y
){
	LfUiFrame *frame;
	LfUiRect rect;
	gdouble x;
	gdouble y;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_FRAME);
	if (frame == NULL || args == NULL || !lf_ui_frame_get_rect(frame, &rect) ||
	    rect.width <= 0.0f || rect.height <= 0.0f)
		return FALSE;
	x = lf_hook_event_get_double(args, "x", -1.0);
	y = lf_hook_event_get_double(args, "y", -1.0);
	*out_x = (gint)((x - rect.x) * width / rect.width);
	*out_y = (gint)((y - rect.y) * height / rect.height);
	return *out_x >= 0 && *out_y >= 0 && *out_x < (gint)width && *out_y < (gint)height;
}

/* the scale in use: 1 when the region is shown whole */
static gfloat
zoom_now(TravelState *state)
{
	if (!state->zoom || state->zoom_scale < 1.0f)
		return 1.0f;
	return state->zoom_scale;
}

static void
clear_zoom(TravelState *state)
{
	state->zoom = FALSE;
	state->zoom_scale = 1.0f;
	state->zoom_x = 0;
	state->zoom_y = 0;
}

/* a region panel point (zoom applied) to the unzoomed panel */
static void
unzoom(
	TravelState *state,
	gint        *x,
	gint        *y
){
	gfloat scale;

	scale = zoom_now(state);
	if (scale <= 1.0f)
		return;
	*x = state->zoom_x + (gint)((gfloat)*x / scale);
	*y = state->zoom_y + (gint)((gfloat)*y / scale);
}

/* an unzoomed panel point to the shown panel; FALSE when outside */
static gboolean
zoom_point(
	TravelState *state,
	gint        *x,
	gint        *y
){
	gfloat scale;

	scale = zoom_now(state);
	if (scale > 1.0f) {
		*x = (gint)((gfloat)(*x - state->zoom_x) * scale);
		*y = (gint)((gfloat)(*y - state->zoom_y) * scale);
	}
	return *x >= 0 && *y >= 0 && *x < LF_TRAVEL_MAP_REGION_W && *y < LF_TRAVEL_MAP_REGION_H;
}

/*
 * zoom_around:
 * The point under @view_x, @view_y (panel pixels of the picture as
 * drawn) stays there.  A scale of 1 shows the whole region.
 */
static void
zoom_around(
	TravelState *state,
	gfloat       new_scale,
	gint         view_x,
	gint         view_y
){
	gfloat old_scale;
	gfloat ux;
	gfloat uy;
	gfloat view_w;
	gfloat view_h;
	gfloat zx;
	gfloat zy;

	old_scale = zoom_now(state);
	new_scale = CLAMP(new_scale, 1.0f, ZOOM_MAX);
	ux = old_scale <= 1.0f ? (gfloat)view_x : (gfloat)state->zoom_x + (gfloat)view_x / old_scale;
	uy = old_scale <= 1.0f ? (gfloat)view_y : (gfloat)state->zoom_y + (gfloat)view_y / old_scale;
	if (new_scale <= 1.0f) {
		clear_zoom(state);
		return;
	}
	view_w = (gfloat)LF_TRAVEL_MAP_REGION_W / new_scale;
	view_h = (gfloat)LF_TRAVEL_MAP_REGION_H / new_scale;
	zx = ux - (gfloat)view_x / new_scale;
	zy = uy - (gfloat)view_y / new_scale;
	state->zoom = TRUE;
	state->zoom_scale = new_scale;
	state->zoom_x = (gint)CLAMP(zx, 0.0f, (gfloat)LF_TRAVEL_MAP_REGION_W - view_w);
	state->zoom_y = (gint)CLAMP(zy, 0.0f, (gfloat)LF_TRAVEL_MAP_REGION_H - view_h);
}

/* the player's map pixel and region, -1 / -1 without */
static gint
player_region(
	TravelState *state,
	LfSession   *session,
	gint        *out_x,
	gint        *out_y
){
	gint x;
	gint y;

	if (session == NULL || state->map == NULL || !lf_travel_get_player_pixel(session, &x, &y))
		return -1;
	if (out_x != NULL)
		*out_x = x;
	if (out_y != NULL)
		*out_y = y;
	return lf_travel_map_get_region_of_pixel(state->map, x, y);
}

/* StartIdentify: the crosshair flashes on @map_x, @map_y */
static void
start_identify(
	TravelState *state,
	gint         map_x,
	gint         map_y
){
	state->identifying = TRUE;
	state->identify_on = TRUE;
	state->identify_timer = 0.0;
	state->identify_flashes = 0;
	state->cross_x = map_x;
	state->cross_y = map_y;
}

/* --- refresh --- */

/* the dot frames: created on demand, hidden beyond the dots shown */
static void
refresh_dots(
	LfUiWindows *w,
	TravelState *state,
	LfTravel    *travel
){
	g_autoptr(GArray) dots = NULL;
	LfUiFrame *region_frame;
	guint shown;
	guint i;

	shown = 0;
	region_frame = lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_TEXTURE);
	if (state->region >= 0 && state->map != NULL && region_frame != NULL)
		dots = lf_travel_map_list_dots(state->map, travel, (guint)state->region,
		                               state->map_index, state->filters);

	for (i = 0; dots != NULL && i < dots->len; i++) {
		const LfTravelMapDot *dot;
		g_autofree gchar *name = NULL;
		LfUiFrame *frame;
		guint8 rgb[3];
		gint x;
		gint y;

		dot = &g_array_index(dots, LfTravelMapDot, i);
		x = dot->panel_x;
		y = dot->panel_y;
		if (!zoom_point(state, &x, &y))
			continue;

		name = g_strdup_printf("TravelMapWindowDot%u", shown);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
		if (frame == NULL) {
			g_autoptr(GError) error = NULL;

			frame = lf_ui_win_make(w, "Texture", name, region_frame, &error);
			if (frame == NULL)
				break;
			lf_ui_frame_set_mouse_enabled(frame, FALSE);
			state->dot_frames++;
		}
		lf_ui_win_place(frame, (gfloat)x, (gfloat)y, zoom_now(state), zoom_now(state));
		lf_travel_map_get_dot_color(state->map, dot->kind, rgb);
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), (gfloat)rgb[0] / 255.0f,
		                        (gfloat)rgb[1] / 255.0f, (gfloat)rgb[2] / 255.0f, 1.0f);
		lf_ui_frame_show(frame);
		shown++;
	}
	for (i = shown; i < state->dot_frames; i++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowDot%u", i);

		lf_ui_win_set_shown(w, name, FALSE);
	}
	state->dots_shown = shown;
}

/*
 * refresh_quest_marks (U8.2):
 * The tracked quests' sites of the open region
 * (lf_quest_guidance_get_map_marks(), none at the journal tier): a
 * yellow mark over the location's dot, and at the town tier a faint
 * square around it, the area the target is somewhere in.
 */
static void
refresh_quest_marks(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	g_autoptr(GPtrArray) marks = NULL;
	LfQuestGuidance *guidance;
	LfUiFrame *region_frame;
	gboolean area;
	guint shown;
	guint i;

	shown = 0;
	region_frame = lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_TEXTURE);
	guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
	if (state->region >= 0 && state->map != NULL && region_frame != NULL && guidance != NULL)
		marks = lf_quest_guidance_get_map_marks(guidance);
	area = guidance != NULL && lf_quest_guidance_get_tier(guidance) == LF_QUEST_GUIDANCE_TIER_TOWN;

	for (i = 0; marks != NULL && i < marks->len; i++) {
		const LfQuestObjective *o;
		g_autofree gchar *name = NULL;
		g_autofree gchar *area_name = NULL;
		LfUiFrame *frame;
		LfUiFrame *ring;
		gfloat size;
		gint x;
		gint y;

		o = (const LfQuestObjective *)g_ptr_array_index(marks, i);
		if (o->site.region != state->region)
			continue;
		lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index,
		                             o->site.map_x, o->site.map_y, &x, &y);
		if (!zoom_point(state, &x, &y))
			continue;
		name = g_strdup_printf("TravelMapWindowQuestMark%u", shown);
		area_name = g_strdup_printf("TravelMapWindowQuestArea%u", shown);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
		ring = lf_ui_win_get(w, area_name, LF_TYPE_UI_TEXTURE);
		if (frame == NULL || ring == NULL) {
			g_autoptr(GError) error = NULL;

			ring = lf_ui_win_make(w, "Texture", area_name, region_frame, &error);
			frame = lf_ui_win_make(w, "Texture", name, region_frame, &error);
			if (frame == NULL || ring == NULL)
				break;
			lf_ui_frame_set_mouse_enabled(frame, FALSE);
			lf_ui_frame_set_mouse_enabled(ring, FALSE);
			lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.98f, 0.82f, 0.16f, 1.0f);
			lf_ui_texture_set_color(LF_UI_TEXTURE(ring), 0.98f, 0.82f, 0.16f, 0.3f);
			/* over the dots */
			lf_ui_frame_set_level(ring, lf_ui_frame_get_level(region_frame) + 8);
			lf_ui_frame_set_level(frame, lf_ui_frame_get_level(region_frame) + 9);
			state->mark_frames++;
		}
		size = state->zoom ? 4.0f : 3.0f;
		lf_ui_win_place(frame, (gfloat)x - size * 0.5f + 0.5f, (gfloat)y - size * 0.5f + 0.5f, size, size);
		lf_ui_frame_show(frame);
		if (area) {
			gfloat ring_size;

			ring_size = state->zoom ? 18.0f : 11.0f;
			lf_ui_win_place(ring, (gfloat)x - ring_size * 0.5f + 0.5f, (gfloat)y - ring_size * 0.5f + 0.5f,
			                ring_size, ring_size);
			lf_ui_frame_show(ring);
		} else {
			lf_ui_frame_hide(ring);
		}
		shown++;
	}
	for (i = shown; i < state->mark_frames; i++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowQuestMark%u", i);
		g_autofree gchar *area_name = g_strdup_printf("TravelMapWindowQuestArea%u", i);

		lf_ui_win_set_shown(w, name, FALSE);
		lf_ui_win_set_shown(w, area_name, FALSE);
	}
	state->marks_shown = shown;
}

/*
 * refresh_pin_marks (U8.8):
 * The character's location pins of the open region (lf-map-pins.h): a
 * cyan square over the location's dot, a larger one for the chosen pin.
 */
static void
refresh_pin_marks(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	g_autoptr(GPtrArray) pins = NULL;
	LfMapPins *model;
	LfUiFrame *region_frame;
	guint shown;
	guint i;

	shown = 0;
	region_frame = lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_TEXTURE);
	model = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
	if (state->region >= 0 && state->map != NULL && region_frame != NULL && model != NULL)
		pins = lf_map_pins_list(model);
	for (i = 0; pins != NULL && i < pins->len; i++) {
		const LfMapPin *pin;
		g_autofree gchar *name = NULL;
		LfUiFrame *frame;
		gboolean chosen;
		gfloat size;
		gint x;
		gint y;

		pin = (const LfMapPin *)g_ptr_array_index(pins, i);
		/* location pins, and spots inside, mark their location's dot */
		if (pin->map_x < 0 || pin->map_y < 0 ||
		    lf_travel_map_get_region_of_pixel(state->map, pin->map_x, pin->map_y) != state->region)
			continue;
		lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index,
		                             pin->map_x, pin->map_y, &x, &y);
		if (!zoom_point(state, &x, &y))
			continue;
		name = g_strdup_printf("TravelMapWindowPinMark%u", shown);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
		if (frame == NULL) {
			g_autoptr(GError) error = NULL;

			frame = lf_ui_win_make(w, "Texture", name, region_frame, &error);
			if (frame == NULL)
				break;
			lf_ui_frame_set_mouse_enabled(frame, FALSE);
			lf_ui_frame_set_level(frame, lf_ui_frame_get_level(region_frame) + 10);
			state->pin_frames++;
		}
		chosen = lf_map_pins_get_chosen(model) == pin->id;
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.30f, 0.85f, 1.0f, chosen ? 1.0f : 0.8f);
		size = (state->zoom ? 4.0f : 3.0f) + (chosen ? 1.0f : 0.0f);
		/* beside the dot (up and right), so the quest mark stays visible */
		lf_ui_win_place(frame, (gfloat)x + 1.0f, (gfloat)y - size, size, size);
		lf_ui_frame_show(frame);
		shown++;
	}
	for (i = shown; i < state->pin_frames; i++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowPinMark%u", i);

		lf_ui_win_set_shown(w, name, FALSE);
	}
	state->pins_shown = shown;
}

/* one gate or boss mark of the open region at map pixel (@map_x, @map_y) */
static gboolean
place_event_mark(
	LfUiWindows *w,
	TravelState *state,
	LfUiFrame   *region_frame,
	guint        index,
	gint         map_x,
	gint         map_y,
	gfloat       r,
	gfloat       g,
	gfloat       b
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;
	gfloat size;
	gint x;
	gint y;

	if (map_x < 0 || map_y < 0 || lf_travel_map_get_region_of_pixel(state->map, map_x, map_y) != state->region)
		return FALSE;
	lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index, map_x, map_y, &x, &y);
	if (!zoom_point(state, &x, &y))
		return FALSE;
	name = g_strdup_printf("TravelMapWindowEventMark%u", index);
	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame == NULL) {
		g_autoptr(GError) error = NULL;

		frame = lf_ui_win_make(w, "Texture", name, region_frame, &error);
		if (frame == NULL)
			return FALSE;
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(region_frame) + 11);
		state->event_frames++;
	}
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, 1.0f);
	size = state->zoom ? 5.0f : 4.0f;
	/* beside the dot (down and left), clear of the quest and pin marks */
	lf_ui_win_place(frame, (gfloat)x - size - 1.0f, (gfloat)y + 1.0f, size, size);
	lf_ui_frame_show(frame);
	return TRUE;
}

/*
 * refresh_event_marks (M13, U13.4):
 * The open Oblivion gate's town (deep red) and the world bosses
 * stirring or standing at their sites (orange) in the open region; online
 * (M19, U19.3) the realm's raids that stand: its gates (deep red), its
 * world bosses (orange) and its raided towns (gold).
 */
static void
refresh_event_marks(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	LfUiFrame *region_frame;
	guint shown;
	guint i;

	shown = 0;
	region_frame = lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_TEXTURE);
	if (state->region >= 0 && state->map != NULL && region_frame != NULL && session != NULL) {
		LfGates *gates;
		LfWorldBosses *bosses;

		gates = lf_gates_get_for_session(session);
		if (gates != NULL) {
			g_autoptr(LfGate) gate = NULL;

			gate = lf_gates_get_open(gates);
			if (gate != NULL &&
			    place_event_mark(w, state, region_frame, shown, gate->map_x, gate->map_y, 0.85f, 0.08f, 0.04f))
				shown++;
		}
		bosses = lf_world_bosses_get_for_session(session);
		if (bosses != NULL) {
			g_autoptr(GPtrArray) list = NULL;

			list = lf_world_bosses_list(bosses);
			for (i = 0; i < list->len; i++) {
				const LfWorldBoss *boss;

				boss = (const LfWorldBoss *)g_ptr_array_index(list, i);
				if (boss->state == LF_WORLD_BOSS_STATE_WAITING)
					continue;
				if (place_event_mark(w, state, region_frame, shown, boss->site_x, boss->site_y, 1.0f, 0.55f,
				                     0.05f))
					shown++;
			}
		}
		/* M19: the realm's raids, at the pixels of their rooms */
		if (lf_online_world_get_for_session(session) != NULL) {
			g_autoptr(GPtrArray) raids = NULL;

			raids = lf_online_world_list_raids(lf_online_world_get_for_session(session));
			for (i = 0; i < raids->len; i++) {
				LfRaid *raid;
				LfOnlineSpaceKind kind;
				gint x;
				gint y;

				raid = (LfRaid *)g_ptr_array_index(raids, i);
				if (!lf_online_room_key_parse(raid->room, &kind, &x, &y) ||
				    g_str_has_prefix(raid->room, "interior:custom:"))
					continue;
				if (place_event_mark(w, state, region_frame, shown, x, y,
				                     raid->kind == LF_RAID_KIND_GATE ? 0.85f : raid->kind == LF_RAID_KIND_TOWN ? 0.95f : 1.0f,
				                     raid->kind == LF_RAID_KIND_GATE ? 0.08f : raid->kind == LF_RAID_KIND_TOWN ? 0.80f : 0.55f,
				                     raid->kind == LF_RAID_KIND_GATE ? 0.04f : raid->kind == LF_RAID_KIND_TOWN ? 0.20f : 0.05f))
					shown++;
			}
		}
	}
	for (i = shown; i < state->event_frames; i++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowEventMark%u", i);

		lf_ui_win_set_shown(w, name, FALSE);
	}
	state->events_shown = shown;
}

/*
 * place_airship_mark:
 * One crossing airship of the open region. Pale blue, no mesh. The
 * pre-update hook stored the pixel; a pixel outside this region is skipped.
 */
static gboolean
place_airship_mark(
	LfUiWindows *w,
	TravelState *state,
	LfUiFrame   *region_frame,
	guint        index,
	gint         map_x,
	gint         map_y
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;
	gfloat size;
	gint x;
	gint y;

	if (map_x < 0 || map_y < 0 ||
	    lf_travel_map_get_region_of_pixel(state->map, map_x, map_y) != state->region)
		return FALSE;
	lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index,
	                             map_x, map_y, &x, &y);
	if (!zoom_point(state, &x, &y))
		return FALSE;
	name = g_strdup_printf("TravelMapWindowAirship%u", index);
	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame == NULL) {
		g_autoptr(GError) error = NULL;

		frame = lf_ui_win_make(w, "Texture", name, region_frame, &error);
		if (frame == NULL)
			return FALSE;
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(region_frame) + 12);
		state->traffic_frames++;
	}
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.65f, 0.80f, 0.95f, 1.0f);
	size = state->zoom ? 5.0f : 4.0f;
	lf_ui_win_place(frame, (gfloat)x + 1.0f, (gfloat)y + 1.0f, size, size);
	lf_ui_frame_show(frame);
	return TRUE;
}

/* the airships pre-update stored, painted only in the open region */
static void
refresh_traffic(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	LfUiFrame *region_frame;
	LfAirship *airship;
	guint shown;
	guint i;

	shown = 0;
	region_frame = lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_TEXTURE);
	airship = session != NULL ? lf_airship_get_for_session(session) : NULL;
	for (i = 0; i < LF_AIRSHIP_TRAFFIC_COUNT; i++) {
		g_autofree gchar *name = NULL;
		gint map_x;
		gint map_y;
		gboolean placed;

		map_x = 0;
		map_y = 0;
		placed = FALSE;
		if (state->region >= 0 && state->map != NULL && region_frame != NULL &&
		    airship != NULL && lf_airship_get_drawn_traffic(airship, i, &map_x, &map_y))
			placed = place_airship_mark(w, state, region_frame, i, map_x, map_y);
		if (placed) {
			shown++;
			continue;
		}
		/* outside this region, or not stored: the old mark must not linger */
		name = g_strdup_printf("TravelMapWindowAirship%u", i);
		lf_ui_win_set_shown(w, name, FALSE);
	}
	state->traffic_shown = shown;
}

/* the crosshair lines through the identified pixel */
static void
refresh_crosshair(
	LfUiWindows *w,
	TravelState *state
){
	LfUiFrame *h;
	LfUiFrame *v;
	gboolean show;
	gint x;
	gint y;

	h = lf_ui_win_get(w, "TravelMapWindowCrossH", LF_TYPE_UI_TEXTURE);
	v = lf_ui_win_get(w, "TravelMapWindowCrossV", LF_TYPE_UI_TEXTURE);
	if (h == NULL || v == NULL)
		return;

	show = state->region >= 0 && state->map != NULL && state->identifying && state->identify_on;
	if (show) {
		lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index,
		                             state->cross_x, state->cross_y, &x, &y);
		show = zoom_point(state, &x, &y);
	}
	if (!show) {
		lf_ui_frame_hide(h);
		lf_ui_frame_hide(v);
		return;
	}
	lf_ui_win_place(h, 0.0f, (gfloat)y, (gfloat)LF_TRAVEL_MAP_REGION_W, 1.0f);
	lf_ui_win_place(v, (gfloat)x, 0.0f, 1.0f, (gfloat)LF_TRAVEL_MAP_REGION_H);
	lf_ui_frame_show(h);
	lf_ui_frame_show(v);
}

/* the region image, whole or the zoomed quarter */
static void
refresh_region_art(
	LfUiWindows *w,
	TravelState *state
){
	g_auto(GStrv) names = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *plain = NULL;
	guint width;
	guint height;

	if (state->region < 0)
		return;
	names = lf_travel_map_get_region_map_names((guint)state->region);
	if (state->map_index >= g_strv_length(names))
		return;
	plain = g_strdup_printf("classic:%s", names[state->map_index]);
	if (state->zoom) {
		gfloat ratio_x;
		gfloat ratio_y;

		/* DFU ZoomMapTextures: the crop scales with the image */
		width = LF_TRAVEL_MAP_REGION_W;
		height = LF_TRAVEL_MAP_REGION_H;
		if (!lf_ui_win_image_size(w, plain, &width, &height) || width == 0 || height == 0) {
			width = LF_TRAVEL_MAP_REGION_W;
			height = LF_TRAVEL_MAP_REGION_H;
		}
		ratio_x = (gfloat)width / (gfloat)LF_TRAVEL_MAP_REGION_W;
		ratio_y = (gfloat)height / (gfloat)LF_TRAVEL_MAP_REGION_H;
		source = g_strdup_printf("%s#%d,%d,%d,%d", plain, (gint)((gfloat)state->zoom_x * ratio_x),
		                         (gint)((gfloat)state->zoom_y * ratio_y),
		                         (gint)((gfloat)LF_TRAVEL_MAP_REGION_W / zoom_now(state) * ratio_x),
		                         (gint)((gfloat)LF_TRAVEL_MAP_REGION_H / zoom_now(state) * ratio_y));
		lf_ui_win_set_source(w, "TravelMapWindowRegion", source);
	} else {
		lf_ui_win_set_source(w, "TravelMapWindowRegion", plain);
	}
}

static void
refresh_buttons(
	LfUiWindows *w,
	TravelState *state
){
	guint count;

	lf_ui_win_set_source(w, "TravelMapWindowFilterDungeons",
	                     (state->filters & LF_TRAVEL_MAP_FILTER_DUNGEONS)
	                     ? "classic:" FILTER_OFF "#0,0,99,11" : "classic:" FILTER_ON "#0,0,99,11");
	lf_ui_win_set_source(w, "TravelMapWindowFilterTemples",
	                     (state->filters & LF_TRAVEL_MAP_FILTER_TEMPLES)
	                     ? "classic:" FILTER_OFF "#0,11,99,11" : "classic:" FILTER_ON "#0,11,99,11");
	lf_ui_win_set_source(w, "TravelMapWindowFilterHomes",
	                     (state->filters & LF_TRAVEL_MAP_FILTER_HOMES)
	                     ? "classic:" FILTER_OFF "#99,0,80,11" : "classic:" FILTER_ON "#99,0,80,11");
	lf_ui_win_set_source(w, "TravelMapWindowFilterTowns",
	                     (state->filters & LF_TRAVEL_MAP_FILTER_TOWNS)
	                     ? "classic:" FILTER_OFF "#99,11,80,11" : "classic:" FILTER_ON "#99,11,80,11");

	/* SetupArrowButtons */
	count = state->region >= 0 && state->map != NULL
	        ? lf_travel_map_get_map_count(state->map, (guint)state->region) : 0;
	lf_ui_win_set_shown(w, "TravelMapWindowArrowH", count > 1);
	lf_ui_win_set_source(w, "TravelMapWindowArrowH",
	                     state->map_index % 2 == 0 ? ARROW_RIGHT : ARROW_LEFT);
	lf_ui_win_set_shown(w, "TravelMapWindowArrowV", count > 2);
	lf_ui_win_set_source(w, "TravelMapWindowArrowV", state->map_index > 1 ? ARROW_UP : ARROW_DOWN);
	/* Find stays on the overview too: F searches every region from there */
	lf_ui_win_set_shown(w, "TravelMapWindowFind", TRUE);
}

/* the region label: the region, or "region : location" */
static void
refresh_label(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	g_autofree gchar *text = NULL;
	gint region;

	region = state->region;
	if (region < 0)
		region = player_region(state, session, NULL, NULL);
	if (region < 0) {
		lf_ui_win_set_text(w, "TravelMapWindowRegionLabel", NULL);
		return;
	}
	if (state->region >= 0 && state->selected && state->selection_name != NULL)
		text = g_strdup_printf("%s : %s", lf_maps_file_get_region_name((guint)region),
		                       state->selection_name);
	else
		text = g_strdup(lf_maps_file_get_region_name((guint)region));
	lf_ui_win_set_text(w, "TravelMapWindowRegionLabel", text);
}

/* DaggerfallTravelPopUp.UpdateLabels / UpdateTogglePanels */
static void
refresh_popup(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	g_autofree gchar *gold = NULL;
	g_autofree gchar *cost = NULL;
	g_autofree gchar *days = NULL;
	LfPlayer *player;
	LfUiFrame *frame;

	lf_ui_win_set_shown(w, "TravelMapWindowPopup", state->popup);
	lf_ui_win_set_text(w, "TravelMapWindowPopupNote", state->popup ? state->note : NULL);
	if (!state->popup)
		return;

	if (!state->counting && session != NULL && state->selected) {
		g_autoptr(GError) error = NULL;

		state->plan_ok = lf_travel_plan(session_travel(session), session, state->selection.map_x,
		                                state->selection.map_y, &state->choices, &state->plan,
		                                &error);
		if (!state->plan_ok) {
			g_free(state->note);
			state->note = g_strdup(error->message);
			lf_ui_win_set_text(w, "TravelMapWindowPopupNote", state->note);
		}
	}

	player = session != NULL ? lf_session_get_player(session) : NULL;
	gold = g_strdup_printf("%d", player != NULL ? lf_entity_get_gold(LF_ENTITY(player)) : 0);
	cost = g_strdup_printf("%d", state->plan_ok ? state->plan.total_cost : 0);
	days = g_strdup_printf("%d", state->counting ? state->countdown
	                                             : (state->plan_ok ? state->plan.days : 0));
	lf_ui_win_set_text(w, "TravelMapWindowPopupGold", gold);
	lf_ui_win_set_text(w, "TravelMapWindowPopupCost", cost);
	lf_ui_win_set_text(w, "TravelMapWindowPopupTime", days);

	/* the toggle marks, relative to the popup's origin */
	frame = lf_ui_win_get(w, "TravelMapWindowPopupSpeedMark", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, 52.25f - POPUP_X, (state->choices.speed_cautious ? 53.0f : 63.25f) -
		                POPUP_Y, 4.75f, 4.75f);
	frame = lf_ui_win_get(w, "TravelMapWindowPopupSleepMark", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (state->choices.sleep_inn ? 52.25f : 165.0f) - POPUP_X,
		                85.5f - POPUP_Y, 4.75f, 4.75f);
	frame = lf_ui_win_get(w, "TravelMapWindowPopupTransportMark", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, 165.0f - POPUP_X, (state->choices.travel_ship ? 63.25f : 53.0f) -
		                POPUP_Y, 4.75f, 4.75f);
}

/* the find prompt and the location list */
static void
refresh_panels(
	LfUiWindows *w,
	TravelState *state,
	LfSession   *session
){
	g_autofree gchar *typed = NULL;
	g_autoptr(LfRegion) region = NULL;
	guint row;

	lf_ui_win_set_shown(w, "TravelMapWindowPrompt", state->prompt);
	typed = g_strdup_printf("%s_", state->typed->str);
	lf_ui_win_set_text(w, "TravelMapWindowPromptText", typed);

	lf_ui_win_set_shown(w, "TravelMapWindowList", state->listing);
	if (state->listing && state->map != NULL && state->region >= 0)
		region = lf_maps_file_get_region(lf_travel_map_get_maps(state->map),
		                                 (guint)state->region, NULL);
	for (row = 0; row < LIST_ROWS; row++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowListRow%u", row);
		const LfLocationSummary *summary;
		guint index;
		LfUiFrame *button;

		summary = NULL;
		index = state->list_scroll + row;
		if (region != NULL && index < state->list->len)
			summary = lf_region_get_location(region, g_array_index(state->list, guint, index));
		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button == NULL)
			continue;
		lf_ui_button_set_text(LF_UI_BUTTON(button), summary != NULL ? summary->name : NULL);
		if (summary != NULL)
			lf_ui_frame_show(button);
		else
			lf_ui_frame_hide(button);
	}
	(void)session;
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	TravelState *state;
	gboolean in_region;

	state = travel_state(w->ui);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	ensure_map(state, session);

	in_region = state->region >= 0;
	lf_ui_win_set_shown(w, "TravelMapWindowRegion", in_region);
	lf_ui_win_set_shown(w, "TravelMapWindowBorder", in_region && !state->zoom);
	refresh_region_art(w, state);
	refresh_dots(w, state, session_travel(session));
	refresh_quest_marks(w, state, session);
	refresh_pin_marks(w, state, session);
	refresh_event_marks(w, state, session);
	refresh_traffic(w, state, session);
	refresh_crosshair(w, state);
	refresh_buttons(w, state);
	refresh_label(w, state, session);
	refresh_panels(w, state, session);
	refresh_popup(w, state, session);
}

/* --- actions --- */

static void
clear_selection(TravelState *state)
{
	state->selected = FALSE;
	g_clear_pointer(&state->selection_name, g_free);
}

/* selects location @index of the open region (its dot, even if filtered) */
static gboolean
select_location(
	TravelState *state,
	guint        index
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *summary;

	if (state->map == NULL || state->region < 0)
		return FALSE;
	region = lf_maps_file_get_region(lf_travel_map_get_maps(state->map), (guint)state->region,
	                                 NULL);
	summary = region != NULL ? lf_region_get_location(region, index) : NULL;
	if (summary == NULL)
		return FALSE;
	clear_selection(state);
	state->selected = TRUE;
	memset(&state->selection, 0, sizeof(state->selection));
	state->selection.map_x = summary->map_pixel_x;
	state->selection.map_y = summary->map_pixel_y;
	state->selection.location_index = index;
	state->selection.location_type = summary->location_type;
	state->selection.kind = lf_travel_map_get_dot_kind(summary->location_type,
	                                                   LF_TRAVEL_MAP_FILTER_NONE);
	lf_travel_map_pixel_to_panel(state->map, (guint)state->region, state->map_index,
	                             summary->map_pixel_x, summary->map_pixel_y,
	                             &state->selection.panel_x, &state->selection.panel_y);
	state->selection_name = g_strdup(summary->name);
	return TRUE;
}

/* OpenRegionPanel */
static gboolean
open_region(
	LfUiWindows *w,
	TravelState *state,
	gint         region
){
	g_autoptr(LfSession) session = NULL;
	gint x;
	gint y;

	session = lf_ui_windows_get_session(w);
	if (ensure_map(state, session) == NULL || region < 0 ||
	    lf_travel_map_get_map_count(state->map, (guint)region) == 0)
		return FALSE;
	state->region = region;
	state->map_index = 0;
	clear_zoom(state);
	state->prompt = FALSE;
	state->listing = FALSE;
	state->popup = FALSE;
	clear_selection(state);

	/* UpdateCrosshair: the player when the region is the player's */
	if (player_region(state, session, &x, &y) == region)
		start_identify(state, x, y);
	else
		state->identifying = FALSE;
	return TRUE;
}

/* CloseRegionPanel */
static void
close_region(TravelState *state)
{
	state->region = -1;
	state->map_index = 0;
	clear_zoom(state);
	state->identifying = FALSE;
	state->prompt = FALSE;
	state->listing = FALSE;
	state->popup = FALSE;
	clear_selection(state);
}

static void
open_popup(TravelState *state)
{
	if (!state->selected)
		return;
	/* M7 parity: the pick mode answers instead of the travel popup */
	if (state->pick_func != NULL && state->ui != NULL &&
	    state->pick_func(state->ui, state->selection_name, state->selection.map_x,
	                     state->selection.map_y, state->pick_data))
		return;
	state->popup = TRUE;
	state->counting = FALSE;
	g_clear_pointer(&state->note, g_free);
}

/* one match of a search: a location in one region */
typedef struct {
	guint region;
	guint index;
	gboolean exact;
} PlaceHit;

/* the open region's matches, or every region's when the overview is up.
 * An exact name anywhere wins over a partial one. */
static GArray *
collect_hits(
	TravelState *state,
	LfTravel    *travel,
	const gchar *name
){
	GArray *hits;
	guint first;
	guint count;
	guint region;

	hits = g_array_new(FALSE, FALSE, sizeof(PlaceHit));
	if (state->map == NULL || name == NULL || name[0] == '\0')
		return hits;
	if (state->region >= 0) {
		first = (guint)state->region;
		count = 1;
	} else {
		first = 0;
		count = LF_REGION_COUNT;
	}
	for (region = first; region < first + count; region++) {
		g_autoptr(GArray) matches = NULL;
		g_autoptr(LfRegion) info = NULL;
		guint i;

		if (lf_travel_map_get_map_count(state->map, region) == 0)
			continue;
		matches = lf_travel_map_find(state->map, travel, region, name);
		info = lf_maps_file_get_region(lf_travel_map_get_maps(state->map), region, NULL);
		for (i = 0; matches != NULL && i < matches->len; i++) {
			const LfLocationSummary *summary;
			PlaceHit hit;
			guint index;

			index = g_array_index(matches, guint, i);
			summary = info != NULL ? lf_region_get_location(info, index) : NULL;
			hit.region = region;
			hit.index = index;
			hit.exact = summary != NULL && summary->name != NULL &&
			            g_ascii_strcasecmp(summary->name, name) == 0;
			g_array_append_val(hits, hit);
		}
	}
	return hits;
}

/* shows the matches that share @region (one selected, several listed) */
static guint
show_hits(
	LfUiWindows *w,
	TravelState *state,
	GArray      *hits,
	guint        region
){
	guint i;
	guint count;

	if (state->region != (gint)region && !open_region(w, state, (gint)region))
		return 0;
	g_array_set_size(state->list, 0);
	count = 0;
	for (i = 0; i < hits->len; i++) {
		PlaceHit *hit;

		hit = &g_array_index(hits, PlaceHit, i);
		if (hit->region != region)
			continue;
		g_array_append_val(state->list, hit->index);
		count++;
	}
	if (count == 1) {
		select_location(state, g_array_index(state->list, guint, 0));
		start_identify(state, state->selection.map_x, state->selection.map_y);
		state->identify_flashes = IDENTIFY_FLASHES - 2;
		state->listing = FALSE;
		return 1;
	}
	state->list_scroll = 0;
	state->listing = count > 1;
	return count;
}

/* the find prompt's answer: HandleLocationFindEvent.
 * On the overview the name is looked for in every region. */
static guint
find_location(
	LfUiWindows *w,
	TravelState *state,
	const gchar *name
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GArray) hits = NULL;
	g_autoptr(GArray) chosen = NULL;
	guint i;
	guint exact;
	guint region;
	guint shown;
	gboolean several;

	session = lf_ui_windows_get_session(w);
	state->prompt = FALSE;
	if (state->map == NULL)
		return 0;
	hits = collect_hits(state, session_travel(session), name);
	exact = 0;
	for (i = 0; i < hits->len; i++) {
		if (g_array_index(hits, PlaceHit, i).exact)
			exact++;
	}
	chosen = g_array_new(FALSE, FALSE, sizeof(PlaceHit));
	for (i = 0; i < hits->len; i++) {
		PlaceHit *hit;

		hit = &g_array_index(hits, PlaceHit, i);
		if (exact > 0 && !hit->exact)
			continue;
		g_array_append_val(chosen, *hit);
	}
	if (chosen->len == 0) {
		lf_ui_win_set_text(w, "TravelMapWindowRegionLabel", "No such place.");
		if (session != NULL)
			lf_session_post_message(session, state->region < 0
			                        ? "There is no such place."
			                        : "There is no such place in this region.");
		return 0;
	}
	region = g_array_index(chosen, PlaceHit, 0).region;
	several = FALSE;
	for (i = 1; i < chosen->len; i++) {
		if (g_array_index(chosen, PlaceHit, i).region != region)
			several = TRUE;
	}
	shown = show_hits(w, state, chosen, region);
	if (several && session != NULL)
		lf_session_post_message(session, "Several regions have a place by that name.");
	return shown;
}

/* orders location indices by name (DFU's OrderBy) */
static gint
compare_names(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	LfRegion *region;
	const LfLocationSummary *sa;
	const LfLocationSummary *sb;

	region = (LfRegion *)user_data;
	sa = lf_region_get_location(region, *(const guint *)a);
	sb = lf_region_get_location(region, *(const guint *)b);
	if (sa == NULL || sb == NULL)
		return 0;
	return g_ascii_strcasecmp(sa->name, sb->name);
}

/* the region's locations, filtered, by name (the list shortcut) */
static void
list_region(
	LfUiWindows *w,
	TravelState *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GArray) dots = NULL;
	g_autoptr(LfRegion) region = NULL;
	guint i;

	if (state->map == NULL || state->region < 0)
		return;
	session = lf_ui_windows_get_session(w);
	dots = lf_travel_map_list_dots(state->map, session_travel(session), (guint)state->region,
	                               state->map_index, state->filters);
	g_array_set_size(state->list, 0);
	for (i = 0; i < dots->len; i++)
		g_array_append_val(state->list, g_array_index(dots, LfTravelMapDot, i).location_index);
	region = lf_maps_file_get_region(lf_travel_map_get_maps(state->map), (guint)state->region,
	                                 NULL);
	if (region != NULL)
		g_array_sort_with_data(state->list, compare_names, region);
	state->list_scroll = 0;
	state->listing = state->list->len > 0;
}

/* U8.8: the selected location's pin goes, or comes; the HUD says which */
static gboolean
toggle_selected_pin(
	TravelState *state,
	LfSession   *session
){
	g_autofree gchar *text = NULL;
	LfMapPins *pins;
	guint id;

	pins = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
	if (pins == NULL || !state->selected)
		return FALSE;
	id = lf_map_pins_toggle_location(pins, state->selection.map_x, state->selection.map_y,
	                                 state->selection_name);
	text = id != 0 ? g_strdup_printf("Pinned %s.", state->selection_name != NULL ? state->selection_name : "")
	               : g_strdup_printf("Unpinned %s.", state->selection_name != NULL ? state->selection_name : "");
	if (state->ui != NULL)
		lf_ui_hud_add_message(state->ui, text);
	return TRUE;
}

/* a click on the region panel: a dot, another region, or nothing */
static void
region_click(
	LfUiWindows *w,
	TravelState *state,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	LfTravelMapDot dot;
	gint button;
	gint x;
	gint y;
	gint map_x;
	gint map_y;
	gint other;

	if (state->region < 0 || state->map == NULL ||
	    !click_point(w, "TravelMapWindowRegion", args, (gfloat)LF_TRAVEL_MAP_REGION_W,
	                 (gfloat)LF_TRAVEL_MAP_REGION_H, &x, &y))
		return;
	session = lf_ui_windows_get_session(w);
	button = args != NULL ? lf_hook_event_get_int(args, "button", 0) : 0;

	/* right click: the classic twice zoom, centred on the point */
	if (button == 1) {
		if (state->zoom) {
			clear_zoom(state);
			return;
		}
		state->zoom = TRUE;
		state->zoom_scale = (gfloat)ZOOM_FACTOR;
		state->zoom_x = CLAMP(x - LF_TRAVEL_MAP_REGION_W / (2 * ZOOM_FACTOR), 0,
		                      LF_TRAVEL_MAP_REGION_W - LF_TRAVEL_MAP_REGION_W / ZOOM_FACTOR);
		state->zoom_y = CLAMP(y - LF_TRAVEL_MAP_REGION_H / (2 * ZOOM_FACTOR), 0,
		                      LF_TRAVEL_MAP_REGION_H - LF_TRAVEL_MAP_REGION_H / ZOOM_FACTOR);
		return;
	}

	unzoom(state, &x, &y);
	if (lf_travel_map_location_at(state->map, session_travel(session), (guint)state->region,
	                              state->map_index, x, y, state->filters, &dot)) {
		select_location(state, dot.location_index);
		/* U8.8: a middle click pins the location (or unpins it) */
		if (button == 2) {
			toggle_selected_pin(state, session);
			return;
		}
		open_popup(state);
		return;
	}

	/* MouseOverOtherRegion: switch to the region under the point */
	if (lf_travel_map_panel_to_pixel(state->map, (guint)state->region, state->map_index, x, y,
	                                 &map_x, &map_y)) {
		other = lf_travel_map_get_region_of_pixel(state->map, map_x, map_y);
		if (other >= 0 && other != state->region)
			open_region(w, state, other);
	}
}

/* DaggerfallTravelPopUp's begin: the gold check, then the countdown */
static void
popup_begin(
	LfUiWindows *w,
	TravelState *state
){
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	if (session == NULL || !state->popup || state->counting)
		return;
	refresh_popup(w, state, session);
	if (!state->plan_ok)
		return;
	/* M10 (U10.2): with travel.realtime a trip over land is walked or
	 * ridden through the world (Travel Options' player-controlled travel;
	 * a ship still sails at once) */
	{
		gboolean realtime;

		g_object_get(lf_session_get_config(session), "travel-realtime", &realtime, NULL);
		if (realtime && !state->plan.options.travel_ship && lf_journey_get_for_session(session) != NULL) {
			g_autoptr(GError) error = NULL;

			if (!lf_journey_travel_to(lf_journey_get_for_session(session), state->plan.to_x,
			                          state->plan.to_y,
			                          state->plan.options.has_horse ? LF_JOURNEY_MODE_RIDE
			                                                        : LF_JOURNEY_MODE_WALK, &error)) {
				g_free(state->note);
				state->note = g_strdup(error->message);
				return;
			}
			lf_ui_travel_map_window_close(w->ui);
			return;
		}
	}
	if (!lf_travel_can_afford(session, &state->plan)) {
		g_free(state->note);
		state->note = g_strdup("You do not have enough gold.");
		return;
	}
	state->counting = TRUE;
	state->countdown = state->plan.days;
	state->countdown_timer = 0.0;
}

/* performFastTravel at the end of the countdown */
static void
popup_travel(
	LfUiWindows *w,
	TravelState *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfTravelPlan plan;

	state->counting = FALSE;
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	plan = state->plan;
	if (!lf_travel_execute(session_travel(session), session, &plan, NULL, &error)) {
		g_free(state->note);
		state->note = g_strdup(error->message);
		return;
	}
	lf_ui_travel_map_window_close(w->ui);
}

static void
travel_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	TravelState *state;
	gint x;
	gint y;

	state = travel_state(w->ui);
	if (state == NULL || !state->open)
		return;
	session = lf_ui_windows_get_session(w);
	ensure_map(state, session);

	/* the popup and the countdown are modal */
	if (state->counting)
		return;
	if (state->popup && id < ACT_POPUP_CAUTIOUS)
		return;
	if ((state->prompt || state->listing) && id < ACT_PROMPT_OK)
		return;

	switch (id) {
	case ACT_OVERVIEW:
		if (state->region < 0 && state->map != NULL &&
		    click_point(w, "TravelMapWindowOverview", args, LF_UI_WIN_NATIVE_W,
		                LF_UI_WIN_NATIVE_H, &x, &y))
			open_region(w, state, lf_travel_map_region_at(state->map, x, y));
		break;
	case ACT_REGION:
		region_click(w, state, args);
		break;
	case ACT_FIND:
		state->prompt = TRUE;
		g_string_truncate(state->typed, 0);
		break;
	case ACT_AT:
		/* AtButtonClickHandler: the crosshair back on the player */
		if (state->region >= 0 && player_region(state, session, &x, &y) >= 0)
			start_identify(state, x, y);
		break;
	case ACT_FILTER_DUNGEONS:
		state->filters ^= LF_TRAVEL_MAP_FILTER_DUNGEONS;
		break;
	case ACT_FILTER_TEMPLES:
		state->filters ^= LF_TRAVEL_MAP_FILTER_TEMPLES;
		break;
	case ACT_FILTER_HOMES:
		state->filters ^= LF_TRAVEL_MAP_FILTER_HOMES;
		break;
	case ACT_FILTER_TOWNS:
		state->filters ^= LF_TRAVEL_MAP_FILTER_TOWNS;
		break;
	case ACT_ARROW_H:
	case ACT_ARROW_V:
		if (state->region >= 0 && state->map != NULL) {
			state->map_index = lf_travel_map_next_map(state->map, (guint)state->region,
			                                          state->map_index, id == ACT_ARROW_V);
			clear_zoom(state);
		}
		break;
	case ACT_EXIT:
		/* CloseTravelWindows: the region first, then the window */
		if (state->region >= 0)
			close_region(state);
		else
			lf_ui_travel_map_window_close(w->ui);
		break;
	case ACT_PROMPT_OK:
		find_location(w, state, state->typed->str);
		break;
	case ACT_PROMPT_CANCEL:
		state->prompt = FALSE;
		break;
	case ACT_LIST_UP:
		state->list_scroll = state->list_scroll >= LIST_ROWS ? state->list_scroll - LIST_ROWS : 0;
		break;
	case ACT_LIST_DOWN:
		if (state->list_scroll + LIST_ROWS < state->list->len)
			state->list_scroll += LIST_ROWS;
		break;
	case ACT_LIST_CLOSE:
		state->listing = FALSE;
		break;
	case ACT_POPUP_CAUTIOUS:
	case ACT_POPUP_RECKLESS:
		state->choices.speed_cautious = !state->choices.speed_cautious;
		break;
	case ACT_POPUP_FOOT:
	case ACT_POPUP_SHIP:
		state->choices.travel_ship = !state->choices.travel_ship;
		break;
	case ACT_POPUP_INN:
	case ACT_POPUP_CAMP:
		state->choices.sleep_inn = !state->choices.sleep_inn;
		break;
	case ACT_POPUP_BEGIN:
		popup_begin(w, state);
		break;
	case ACT_POPUP_EXIT:
		state->popup = FALSE;
		break;
	case ACT_PROMPT_FOCUS:
		break;
	default:
		if (id >= ACT_LIST_ROW && id < ACT_LIST_ROW + LIST_ROWS) {
			guint index;

			index = state->list_scroll + (guint)(id - ACT_LIST_ROW);
			if (index < state->list->len) {
				state->listing = FALSE;
				select_location(state, g_array_index(state->list, guint, index));
				start_identify(state, state->selection.map_x, state->selection.map_y);
				open_popup(state);
			}
		}
		break;
	}
	if (state->open)
		refresh(w);
}

/*
 * on_key:
 * The window's keys (the root holds the focus while it is open; the
 * find field takes the typing while the prompt shows).
 */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TravelState *state;
	const gchar *key;
	gint action;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = travel_state(w->ui);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (state == NULL || key == NULL || !state->open || state->counting) {
		lf_ui_windows_state_unref(w);
		return;
	}

	action = -1;
	if (state->prompt) {
		/* the find prompt types */
		if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
			action = ACT_PROMPT_OK;
		} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
			action = ACT_PROMPT_CANCEL;
		} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
			if (state->typed->len > 0)
				g_string_truncate(state->typed, state->typed->len - 1);
		} else if (g_ascii_strcasecmp(key, "Space") == 0) {
			if (state->typed->len < FIND_MAX_CHARS)
				g_string_append_c(state->typed, ' ');
		} else if (strlen(key) == 1 && g_ascii_isprint(key[0]) &&
		           state->typed->len < FIND_MAX_CHARS) {
			g_string_append_c(state->typed, key[0]);
		}
	} else if (g_ascii_strcasecmp(key, "m") == 0) {
		/* M steps the map: the world map closes (the local map opened it) */
		lf_ui_windows_handle_action(w->ui, "automap");
		lf_ui_windows_state_unref(w);
		return;
	} else if (state->popup) {
		if (g_ascii_strcasecmp(key, "Escape") == 0 || g_ascii_strcasecmp(key, "e") == 0)
			action = ACT_POPUP_EXIT;
		else if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0 ||
		         g_ascii_strcasecmp(key, "b") == 0)
			action = ACT_POPUP_BEGIN;
		else if (g_ascii_strcasecmp(key, "s") == 0)
			action = ACT_POPUP_CAUTIOUS;
		else if (g_ascii_strcasecmp(key, "t") == 0)
			action = ACT_POPUP_SHIP;
		else if (g_ascii_strcasecmp(key, "i") == 0)
			action = ACT_POPUP_INN;
	} else if (state->listing) {
		if (g_ascii_strcasecmp(key, "Escape") == 0)
			action = ACT_LIST_CLOSE;
	} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
		action = ACT_EXIT;
	} else if (g_ascii_strcasecmp(key, "f") == 0) {
		/* Find on the overview searches every region */
		action = ACT_FIND;
	} else if (state->region < 0) {
		g_autoptr(LfSession) session = lf_ui_windows_get_session(w);

		/* Enter opens the player's region while identifying */
		if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0)
			open_region(w, state, player_region(state, session, NULL, NULL));
	} else if (g_ascii_strcasecmp(key, "l") == 0) {
		list_region(w, state);
	}

	if (action >= 0)
		travel_action(w, action, NULL);
	else if (state->open)
		refresh(w);
	lf_ui_windows_state_unref(w);
}

/* the crosshair flash and the countdown (real time) */
static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	TravelState *state;
	gdouble delta;
	gboolean changed;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = travel_state(w->ui);
	delta = args != NULL ? lf_hook_event_get_double(args, "elapsed",
	                                                lf_hook_event_get_double(args, "delta", 0.0))
	                     : 0.0;
	if (state == NULL || !state->open || delta <= 0.0) {
		lf_ui_windows_state_unref(w);
		return;
	}

	changed = FALSE;
	/* AnimateIdentify */
	if (state->identifying) {
		state->identify_timer += delta;
		if (state->identify_timer >= IDENTIFY_INTERVAL) {
			state->identify_timer = 0.0;
			state->identify_on = !state->identify_on;
			if (state->identify_on && ++state->identify_flashes > IDENTIFY_FLASHES) {
				state->identifying = FALSE;
				state->identify_on = FALSE;
			}
			changed = TRUE;
		}
	}
	/* TickCountdown */
	if (state->counting) {
		state->countdown_timer += delta;
		while (state->counting && state->countdown_timer >= LF_UI_TRAVEL_MAP_COUNTDOWN_TICK) {
			state->countdown_timer -= LF_UI_TRAVEL_MAP_COUNTDOWN_TICK;
			if (state->countdown > 0)
				state->countdown--;
			if (state->countdown <= 0)
				popup_travel(w, state);
		}
		changed = TRUE;
	}
	if (changed && state->open)
		refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
art(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *source,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
	if (id >= 0)
		lf_ui_win_on_click(frame, w, travel_action, id);
	return frame;
}

/* an invisible click area */
static LfUiFrame *
area(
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
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Frame", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_win_on_click(frame, w, travel_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame != NULL)
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	return frame;
}

static LfUiFrame *
text_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, 9.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	lf_ui_win_on_click(button, w, travel_action, id);
	return button;
}

/* a dark panel for the prompt and the list */
static LfUiFrame *
box(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *frame;

	frame = art(w, parent, name, NULL, x, y, width, height, -1, error);
	if (frame == NULL)
		return NULL;
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.1f, 0.1f, 0.15f, 0.95f);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 20);
	lf_ui_frame_set_mouse_enabled(frame, TRUE);
	lf_ui_frame_hide(frame);
	return frame;
}

static void
build_prompt(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *prompt;
	LfUiFrame *field;
	LfUiFrame *child;

	prompt = box(w, panel, "TravelMapWindowPrompt", 4.0f, 70.0f, 312.0f, 40.0f, error);
	if (prompt == NULL)
		return;
	label(w, prompt, "TravelMapWindowPromptLabel", 4.0f, 3.0f, error);
	lf_ui_win_set_text(w, "TravelMapWindowPromptLabel", "Find which place?");
	field = area(w, prompt, "TravelMapWindowPromptField", 4.0f, 14.0f, 304.0f, 10.0f,
	             ACT_PROMPT_FOCUS, error);
	if (field != NULL) {
		lf_ui_frame_set_keyboard_enabled(field, TRUE);
		lf_ui_frame_set_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, on_key,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
		child = art(w, field, "TravelMapWindowPromptFieldBackground", NULL, 0.0f, 0.0f, 304.0f,
		            10.0f, -1, error);
		if (child != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.3f, 0.3f, 0.3f, 1.0f);
		label(w, field, "TravelMapWindowPromptText", 2.0f, 1.0f, error);
	}
	text_button(w, prompt, "TravelMapWindowPromptOk", "OK", 100.0f, 27.0f, 40.0f, ACT_PROMPT_OK,
	            error);
	text_button(w, prompt, "TravelMapWindowPromptCancel", "Cancel", 172.0f, 27.0f, 48.0f,
	            ACT_PROMPT_CANCEL, error);
}

static void
build_list(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *list;
	guint row;

	list = box(w, panel, "TravelMapWindowList", 60.0f, 14.0f, 200.0f, 12.0f + 10.0f * LIST_ROWS + 12.0f,
	           error);
	if (list == NULL)
		return;
	for (row = 0; row < LIST_ROWS; row++) {
		g_autofree gchar *name = g_strdup_printf("TravelMapWindowListRow%u", row);

		text_button(w, list, name, NULL, 4.0f, 6.0f + 10.0f * (gfloat)row, 192.0f,
		            ACT_LIST_ROW + (gint)row, error);
	}
	text_button(w, list, "TravelMapWindowListUp", "Up", 4.0f, 8.0f + 10.0f * LIST_ROWS, 40.0f,
	            ACT_LIST_UP, error);
	text_button(w, list, "TravelMapWindowListDown", "Down", 50.0f, 8.0f + 10.0f * LIST_ROWS, 40.0f,
	            ACT_LIST_DOWN, error);
	text_button(w, list, "TravelMapWindowListClose", "Close", 150.0f, 8.0f + 10.0f * LIST_ROWS,
	            46.0f, ACT_LIST_CLOSE, error);
}

/* the travel popup: DFU's rectangles minus the popup's origin */
static void
build_popup(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *popup;
	LfUiFrame *mark;
	static const struct {
		const gchar *name;
		gfloat x;
		gfloat y;
		gfloat width;
		gfloat height;
		gint id;
	} areas[] = {
		{ "TravelMapWindowPopupCautious", 50.0f, 51.0f, 108.0f, 9.0f, ACT_POPUP_CAUTIOUS },
		{ "TravelMapWindowPopupReckless", 50.0f, 61.0f, 108.0f, 9.0f, ACT_POPUP_RECKLESS },
		{ "TravelMapWindowPopupFoot", 163.0f, 51.0f, 108.0f, 9.0f, ACT_POPUP_FOOT },
		{ "TravelMapWindowPopupShip", 163.0f, 61.0f, 108.0f, 9.0f, ACT_POPUP_SHIP },
		{ "TravelMapWindowPopupInn", 50.0f, 83.0f, 108.0f, 9.0f, ACT_POPUP_INN },
		{ "TravelMapWindowPopupCamp", 163.0f, 83.0f, 108.0f, 9.0f, ACT_POPUP_CAMP },
		{ "TravelMapWindowPopupBegin", 222.0f, 98.0f, 48.0f, 10.0f, ACT_POPUP_BEGIN },
		{ "TravelMapWindowPopupExit", 222.0f, 112.0f, 48.0f, 10.0f, ACT_POPUP_EXIT }
	};
	static const gchar *const marks[] = {
		"TravelMapWindowPopupSpeedMark",
		"TravelMapWindowPopupSleepMark",
		"TravelMapWindowPopupTransportMark"
	};
	guint i;

	popup = art(w, panel, "TravelMapWindowPopup", POPUP_ART, POPUP_X, POPUP_Y, POPUP_W, POPUP_H,
	            -1, error);
	if (popup == NULL)
		return;
	lf_ui_frame_set_level(popup, lf_ui_frame_get_level(panel) + 30);
	lf_ui_frame_set_mouse_enabled(popup, TRUE);
	lf_ui_frame_hide(popup);

	for (i = 0; i < G_N_ELEMENTS(areas); i++)
		area(w, popup, areas[i].name, areas[i].x - POPUP_X, areas[i].y - POPUP_Y,
		     areas[i].width, areas[i].height, areas[i].id, error);
	for (i = 0; i < G_N_ELEMENTS(marks); i++) {
		mark = art(w, popup, marks[i], NULL, 0.0f, 0.0f, 4.75f, 4.75f, -1, error);
		if (mark != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(mark), TOGGLE_R, TOGGLE_G, TOGGLE_B, 1.0f);
	}
	label(w, popup, "TravelMapWindowPopupGold", 148.0f - POPUP_X, 97.0f - POPUP_Y, error);
	label(w, popup, "TravelMapWindowPopupCost", 117.0f - POPUP_X, 107.0f - POPUP_Y, error);
	label(w, popup, "TravelMapWindowPopupTime", 129.0f - POPUP_X, 117.0f - POPUP_Y, error);
	label(w, panel, "TravelMapWindowPopupNote", 52.0f, POPUP_Y + POPUP_H + 3.0f, error);
}

LfUiFrame *
lf_ui_travel_map_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *region;
	LfUiFrame *frame;
	TravelState *state;
	guint8 rgb[3] = { 163, 39, 15 };

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TRAVEL_MAP_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_TRAVEL_MAP_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	/* DFU's ParentPanel is black */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TRAVEL_MAP_WINDOW_NAME, 1.0f, &panel, &local);

	/* --- the overview, the region panel and its overlays --- */
	art(w, panel, "TravelMapWindowOverview", OVERVIEW_ART, 0.0f, 0.0f, LF_UI_WIN_NATIVE_W,
	    LF_UI_WIN_NATIVE_H, ACT_OVERVIEW, &local);
	region = art(w, panel, "TravelMapWindowRegion", NULL, (gfloat)LF_TRAVEL_MAP_REGION_X,
	             (gfloat)LF_TRAVEL_MAP_REGION_Y, (gfloat)LF_TRAVEL_MAP_REGION_W,
	             (gfloat)LF_TRAVEL_MAP_REGION_H, ACT_REGION, &local);
	if (region != NULL) {
		lf_ui_frame_set_level(region, lf_ui_frame_get_level(panel) + 5);
		lf_ui_frame_hide(region);
	}
	frame = art(w, panel, "TravelMapWindowBorder", BORDER_ART, (gfloat)LF_TRAVEL_MAP_REGION_X,
	            (gfloat)LF_TRAVEL_MAP_REGION_Y, (gfloat)LF_TRAVEL_MAP_REGION_W,
	            (gfloat)LF_TRAVEL_MAP_REGION_H, -1, &local);
	if (frame != NULL) {
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(panel) + 10);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_hide(frame);
	}
	if (region != NULL) {
		art(w, region, "TravelMapWindowCrossH", NULL, 0.0f, 0.0f, 1.0f, 1.0f, -1, &local);
		art(w, region, "TravelMapWindowCrossV", NULL, 0.0f, 0.0f, 1.0f, 1.0f, -1, &local);
	}
	frame = label(w, panel, "TravelMapWindowRegionLabel", 0.0f, 2.0f, &local);
	if (frame != NULL) {
		lf_ui_frame_clear_all_points(frame);
		lf_ui_frame_set_point(frame, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 2.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_CENTER);
	}

	/* --- the buttons (DFU SetupButtons) --- */
	art(w, panel, "TravelMapWindowFind", FIND_ART, 3.0f, 175.0f, 45.0f, 11.0f, ACT_FIND, &local);
	art(w, panel, "TravelMapWindowAt", AT_ART, 3.0f, 186.0f, 45.0f, 11.0f, ACT_AT, &local);
	art(w, panel, "TravelMapWindowFilterDungeons", NULL, 50.0f, 175.0f, 99.0f, 11.0f,
	    ACT_FILTER_DUNGEONS, &local);
	art(w, panel, "TravelMapWindowFilterTemples", NULL, 50.0f, 186.0f, 99.0f, 11.0f,
	    ACT_FILTER_TEMPLES, &local);
	art(w, panel, "TravelMapWindowFilterHomes", NULL, 149.0f, 175.0f, 80.0f, 11.0f,
	    ACT_FILTER_HOMES, &local);
	art(w, panel, "TravelMapWindowFilterTowns", NULL, 149.0f, 186.0f, 80.0f, 11.0f,
	    ACT_FILTER_TOWNS, &local);
	art(w, panel, "TravelMapWindowArrowH", ARROW_RIGHT, 231.0f, 176.0f, 22.0f, 20.0f, ACT_ARROW_H,
	    &local);
	art(w, panel, "TravelMapWindowArrowV", ARROW_DOWN, 254.0f, 176.0f, 22.0f, 20.0f, ACT_ARROW_V,
	    &local);
	area(w, panel, "TravelMapWindowExit", 278.0f, 175.0f, 39.0f, 22.0f, ACT_EXIT, &local);

	/* --- prompt, list, popup --- */
	if (panel != NULL) {
		build_prompt(w, panel, &local);
		build_list(w, panel, &local);
		build_popup(w, panel, &local);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TRAVEL_MAP_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the view state and the scripts --- */
	state = g_new0(TravelState, 1);
	state->region = -1;
	state->zoom_scale = 1.0f;
	state->typed = g_string_new(NULL);
	state->list = g_array_new(FALSE, FALSE, sizeof(guint));
	lf_travel_get_choices(lf_travel_get_for_session(session), &state->choices);
	{
		LfUiWindows *windows;

		windows = lf_ui_windows_state_ensure(ui, session);
		lf_ui_win_set_state(&windows->travel_state, &windows->travel_state_free, state, travel_state_free);
	}

	lf_ui_frame_set_keyboard_enabled(root, TRUE);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);

	/* the crosshair's colour once the art is known */
	if (ensure_map(state, session) != NULL)
		lf_travel_map_get_identify_color(state->map, rgb);
	set_color(w, "TravelMapWindowCrossH", (gfloat)rgb[0] / 255.0f, (gfloat)rgb[1] / 255.0f,
	          (gfloat)rgb[2] / 255.0f, 1.0f);
	set_color(w, "TravelMapWindowCrossV", (gfloat)rgb[0] / 255.0f, (gfloat)rgb[1] / 255.0f,
	          (gfloat)rgb[2] / 255.0f, 1.0f);
	refresh(w);
	return root;
}

/* --- opening and closing --- */

gboolean
lf_ui_travel_map_window_open(
	LfUiManager  *ui,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_TRAVEL_MAP_WINDOW_NAME);
	if (w == NULL || state == NULL || root == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel map: no window");
		return FALSE;
	}
	session = lf_ui_windows_get_session(w);
	if (session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel map: no session");
		return FALSE;
	}
	if (!lf_travel_check_can_travel(session, error)) {
		const gchar *message;

		message = (*error)->message;
		if (g_str_has_prefix(message, "travel: "))
			message += strlen("travel: ");
		lf_session_post_message(session, message);
		return FALSE;
	}

	/* OnPush: the overview, the popup's remembered choices */
	close_region(state);
	state->counting = FALSE;
	lf_travel_get_choices(session_travel(session), &state->choices);
	state->open = TRUE;
	lf_ui_frame_set_level(root, ++w->next_level);
	lf_ui_frame_show(root);
	lf_ui_manager_set_focus(ui, root);
	refresh(w);
	lf_ui_win_fire(w, "WINDOW_OPENED", "travel-map");
	return TRUE;
}

void
lf_ui_travel_map_window_close(LfUiManager *ui)
{
	LfUiWindows *w;
	LfUiFrame *root;
	TravelState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	root = lf_ui_manager_get_frame(ui, LF_UI_TRAVEL_MAP_WINDOW_NAME);
	if (w == NULL || state == NULL || root == NULL || !state->open)
		return;
	state->open = FALSE;
	state->counting = FALSE;
	state->popup = FALSE;
	/* M7 parity: a pick mode lasts one opening */
	clear_pick(state);
	lf_ui_frame_hide(root);
	if (lf_ui_manager_get_focus(ui) != NULL)
		lf_ui_manager_set_focus(ui, NULL);
	lf_ui_win_fire(w, "WINDOW_CLOSED", "travel-map");
}

gboolean
lf_ui_travel_map_window_is_open(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = travel_state(ui);
	return state != NULL && state->open;
}

gboolean
lf_ui_travel_map_window_toggle(
	LfUiManager  *ui,
	GError      **error
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (lf_ui_travel_map_window_is_open(ui)) {
		lf_ui_travel_map_window_close(ui);
		return FALSE;
	}
	return lf_ui_travel_map_window_open(ui, error);
}

/* --- script and test entry points --- */

gboolean
lf_ui_travel_map_window_open_region(
	LfUiManager *ui,
	gint         region
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	TravelState *state;
	gboolean ok;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	session = lf_ui_windows_get_session(w);
	ensure_map(state, session);
	if (region < 0)
		region = player_region(state, session, NULL, NULL);
	ok = open_region(w, state, region);
	refresh(w);
	return ok;
}

gint
lf_ui_travel_map_window_get_region(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), -1);

	state = travel_state(ui);
	return state != NULL ? state->region : -1;
}

gfloat
lf_ui_travel_map_window_get_zoom(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 1.0f);

	state = travel_state(ui);
	return state != NULL ? zoom_now(state) : 1.0f;
}

gboolean
lf_ui_travel_map_window_wheel(
	LfUiManager *ui,
	gfloat       notches,
	gfloat       x,
	gfloat       y
){
	LfUiWindows *w;
	TravelState *state;
	LfUiFrame *frame;
	LfUiRect rect;
	gint vx;
	gint vy;
	gint px;
	gint py;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = travel_state(ui);
	if (state == NULL || !state->open || notches == 0.0f || !isfinite(notches))
		return FALSE;
	/* the overview has nothing to zoom; the wheel still belongs to the map */
	if (state->region < 0 || state->counting)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	vx = LF_TRAVEL_MAP_REGION_W / 2;
	vy = LF_TRAVEL_MAP_REGION_H / 2;
	frame = w != NULL ? lf_ui_win_get(w, "TravelMapWindowRegion", LF_TYPE_UI_FRAME) : NULL;
	if (frame != NULL && isfinite(x) && isfinite(y) &&
	    lf_ui_frame_get_rect(frame, &rect) && rect.width > 0.0f && rect.height > 0.0f) {
		px = (gint)((x - rect.x) * (gfloat)LF_TRAVEL_MAP_REGION_W / rect.width);
		py = (gint)((y - rect.y) * (gfloat)LF_TRAVEL_MAP_REGION_H / rect.height);
		if (px >= 0 && py >= 0 && px < LF_TRAVEL_MAP_REGION_W && py < LF_TRAVEL_MAP_REGION_H) {
			vx = px;
			vy = py;
		}
	}
	scale = zoom_now(state);
	zoom_around(state, scale * powf(ZOOM_WHEEL, notches), vx, vy);
	if (w != NULL)
		refresh(w);
	return TRUE;
}

guint
lf_ui_travel_map_window_get_dot_count(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = travel_state(ui);
	return state != NULL ? state->dots_shown : 0;
}

guint
lf_ui_travel_map_window_find(
	LfUiManager *ui,
	const gchar *name
){
	LfUiWindows *w;
	TravelState *state;
	guint count;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	if (w == NULL || state == NULL)
		return 0;
	count = find_location(w, state, name);
	refresh(w);
	return count;
}

const gchar *
lf_ui_travel_map_window_get_selection(
	LfUiManager *ui,
	gint        *out_x,
	gint        *out_y
){
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = travel_state(ui);
	if (state == NULL || !state->selected)
		return NULL;
	if (out_x != NULL)
		*out_x = state->selection.map_x;
	if (out_y != NULL)
		*out_y = state->selection.map_y;
	return state->selection_name;
}

gboolean
lf_ui_travel_map_window_open_popup(LfUiManager *ui)
{
	LfUiWindows *w;
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	if (w == NULL || state == NULL || !state->selected)
		return FALSE;
	open_popup(state);
	refresh(w);
	return TRUE;
}

/* --- M7 parity (U7.3): the pick mode --- */

gboolean
lf_ui_travel_map_window_set_pick_func(
	LfUiManager           *ui,
	LfUiTravelMapPickFunc  func,
	gpointer               user_data,
	GDestroyNotify         destroy
){
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = travel_state(ui);
	if (state == NULL) {
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	clear_pick(state);
	state->ui = ui;
	state->pick_func = func;
	state->pick_data = user_data;
	state->pick_destroy = destroy;
	return TRUE;
}

gboolean
lf_ui_travel_map_window_get_pick_mode(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = travel_state(ui);
	return state != NULL && state->pick_func != NULL;
}

/* --- U8.2: quest places --- */

gboolean
lf_ui_travel_map_window_show_place(
	LfUiManager  *ui,
	gint          region,
	gint          location,
	GError      **error
){
	LfUiWindows *w;
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = travel_state(ui);
	if (w == NULL || state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel map: no window");
		return FALSE;
	}
	if (!state->open && !lf_ui_travel_map_window_open(ui, error))
		return FALSE;
	if (!open_region(w, state, region)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "travel map: no region %d", region);
		refresh(w);
		return FALSE;
	}
	/* DFU HandleQuestClicks: the place selected, the crosshair on it */
	if (location >= 0 && select_location(state, (guint)location))
		start_identify(state, state->selection.map_x, state->selection.map_y);
	refresh(w);
	return TRUE;
}

guint
lf_ui_travel_map_window_get_quest_mark_count(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = travel_state(ui);
	return state != NULL ? state->marks_shown : 0;
}

/* --- U8.8: map pins --- */

gboolean
lf_ui_travel_map_window_toggle_pin(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	TravelState *state;
	LfUiWindows *w;
	gboolean done;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = travel_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL)
		return FALSE;
	session = lf_ui_windows_get_session(w);
	done = toggle_selected_pin(state, session);
	if (done)
		refresh(w);
	return done;
}

guint
lf_ui_travel_map_window_get_pin_mark_count(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = travel_state(ui);
	return state != NULL ? state->pins_shown : 0;
}

guint
lf_ui_travel_map_window_get_event_mark_count(LfUiManager *ui)
{
	TravelState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = travel_state(ui);
	return state != NULL ? state->events_shown : 0;
}
