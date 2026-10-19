/*
 * lf-ui-explore.c - the exploration aids on the HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/explore/00_index.org).  Frames:
 *
 *   HudExplore            the root (low stratum, no clicks), updates
 *   HudPinLabel           the chosen pin's name and distance over it
 *   HudCompassWayOutMark  green, on HudCompass: the way out
 *   HudCompassPinMark     cyan, on HudCompass: the chosen pin
 *   HudCompassRaidMark    red, on HudCompass (M19 U19.3): online, the
 *                         realm's raid where the player is (its site, or
 *                         the sigil stone of the gate's plane); offline
 *                         (gaps) the same mark for the open gate's portal,
 *                         the sigil stone of the plane the player is in, or
 *                         the nearest standing world boss
 *
 * The compass marks use the detect markers' placement
 * (lf_ui_hud_marker_lerp(), as U8.2's quest mark).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define EXPLORE_STATE_KEY  "lf-ui-explore"
#define COMPASS_BOX_W      (69.0f)
#define MARK_SIZE          (5.0f)
#define LABEL_EDGE_MARGIN  (14.0f)

typedef struct {
	GWeakRef  session;
	gboolean  view_valid;
	gfloat    eye[3];
	gfloat    target[3];
	gfloat    fovy;
	gboolean  way_out_shown;
	gfloat    way_out_lerp;
	gboolean  pin_shown;
	gfloat    pin_lerp;
	gboolean  raid_shown;
	gfloat    raid_lerp;
	gchar    *pin_label;
	gboolean  echo_pending;   /* a lever moved something this frame */
} ExploreState;

static void
explore_state_free(gpointer data)
{
	ExploreState *state;

	state = (ExploreState *)data;
	g_weak_ref_clear(&state->session);
	g_free(state->pin_label);
	g_free(state);
}

static ExploreState *
explore_state(LfUiManager *ui)
{
	return (ExploreState *)g_object_get_data(G_OBJECT(ui), EXPLORE_STATE_KEY);
}

static LfUiFrame *
hud_part(
	LfUiManager *ui,
	const gchar *name,
	GType        type
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	return frame != NULL && G_TYPE_CHECK_INSTANCE_TYPE(frame, type) ? frame : NULL;
}

static void
set_shown(
	LfUiFrame *frame,
	gboolean   shown
){
	if (frame == NULL || lf_ui_frame_is_shown(frame) == shown)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

static gboolean
config_bool(
	LfSession   *session,
	const gchar *key
){
	gboolean value;

	value = FALSE;
	if (session != NULL)
		g_object_get(lf_session_get_config(session), key, &value, NULL);
	return value;
}

/* a mark on the compass, made the first time the compass exists */
static LfUiFrame *
compass_mark(
	LfUiManager *ui,
	const gchar *name,
	gfloat       r,
	gfloat       g,
	gfloat       b
){
	LfUiFrame *mark;

	mark = hud_part(ui, name, LF_TYPE_UI_TEXTURE);
	if (mark == NULL && lf_ui_manager_get_frame(ui, LF_UI_HUD_COMPASS_NAME) != NULL &&
	    lf_ui_windows_state_peek(ui) != NULL) {
		g_autoptr(GError) error = NULL;

		mark = lf_ui_win_make(lf_ui_windows_state_peek(ui), "Texture", name,
		                      lf_ui_manager_get_frame(ui, LF_UI_HUD_COMPASS_NAME), &error);
		if (mark != NULL) {
			lf_ui_frame_set_mouse_enabled(mark, FALSE);
			lf_ui_frame_set_size(mark, MARK_SIZE, MARK_SIZE);
			lf_ui_texture_set_color(LF_UI_TEXTURE(mark), r, g, b, 1.0f);
			lf_ui_frame_hide(mark);
		}
	}
	return mark;
}

/* places a compass mark for a bearing (degrees, the look yaw's kind) */
static gfloat
place_mark(
	LfUiFrame *mark,
	LfSession *session,
	gfloat     bearing,
	gboolean   shown,
	gboolean   above
){
	gfloat yaw;
	gfloat lerp;

	lf_session_get_player_look(session, &yaw, NULL);
	lerp = lf_ui_hud_marker_lerp(yaw, bearing);
	if (mark != NULL && shown) {
		lf_ui_frame_clear_all_points(mark);
		/* over the compass box, above U8.2's quest mark (which stands on
		 * its top edge): the pin one row up, the way out two */
		lf_ui_frame_set_point(mark, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      lerp * (COMPASS_BOX_W - MARK_SIZE), above ? -MARK_SIZE : -2.0f * MARK_SIZE);
	}
	set_shown(mark, shown);
	return lerp;
}

static void
hide_label(
	LfUiManager  *ui,
	ExploreState *state
){
	g_clear_pointer(&state->pin_label, g_free);
	set_shown(hud_part(ui, "HudPinLabel", LF_TYPE_UI_FONT_STRING), FALSE);
}

/* the chosen pin: its compass mark and its label */
static void
update_pin(
	LfUiManager  *ui,
	ExploreState *state,
	LfSession    *session,
	gboolean      free_view
){
	g_autoptr(LfMapPin) pin = NULL;
	g_autofree gchar *distance = NULL;
	LrgWaypointIndicator ind;
	LfMapPins *pins;
	LfUiFrame *label;
	gfloat where[3];
	gfloat feet[3];
	gfloat point[3];
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat d;
	gboolean resolved;

	pins = lf_map_pins_get_for_session(session);
	pin = pins != NULL ? lf_map_pins_get(pins, lf_map_pins_get_chosen(pins)) : NULL;
	resolved = free_view && pin != NULL && lf_map_pins_resolve(pins, session, pin->id, where);
	lf_session_get_player_position(session, feet);
	state->pin_shown = resolved;
	state->pin_lerp = place_mark(compass_mark(ui, "HudCompassPinMark", 0.30f, 0.85f, 1.0f), session,
	                             resolved ? atan2f(where[0] - feet[0], where[2] - feet[2]) * 180.0f /
	                                        (gfloat)G_PI : 0.0f,
	                             resolved, TRUE);
	if (!resolved || !state->view_valid) {
		hide_label(ui, state);
		return;
	}
	/* the label two metres over the spot, pinned to the screen's edge */
	point[0] = where[0];
	point[1] = where[1] + 2.5f;
	point[2] = where[2];
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	{
		static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		if (!lrg_waypoint_indicator_compute(&ind, state->eye, state->target, up, state->fovy,
		                                    canvas_w, canvas_h, LABEL_EDGE_MARGIN, point)) {
			hide_label(ui, state);
			return;
		}
	}
	d = sqrtf((where[0] - feet[0]) * (where[0] - feet[0]) + (where[1] - feet[1]) * (where[1] - feet[1]) +
	          (where[2] - feet[2]) * (where[2] - feet[2]));
	distance = lrg_waypoint_format_distance(d);
	g_free(state->pin_label);
	state->pin_label = g_strdup_printf("%s %s", pin->name, distance);
	label = hud_part(ui, "HudPinLabel", LF_TYPE_UI_FONT_STRING);
	if (label != NULL) {
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(label), state->pin_label);
		lf_ui_frame_clear_all_points(label);
		lf_ui_frame_set_point(label, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_TOP_LEFT, ind.x, ind.y);
		set_shown(label, TRUE);
	}
}

/*
 * offline_raid_mark:
 * Gaps (G10): the compass marks gates and bosses without a realm.  In a
 * gate's plane it is the sigil stone; in the street of a town whose gate is
 * open it is the portal; else the nearest world boss that stands in the
 * loaded world.  Returns whether @where was filled (engine space).
 */
static gboolean
offline_raid_mark(
	LfSession *session,
	gfloat    *where
){
	LfWorldBosses *bosses;
	LfEntityManager *entities;
	LfGates *gates;
	GPtrArray *list;
	gfloat feet[3];
	gfloat best;
	gboolean found;
	guint i;

	/* an open gate is marked whoever opened it (the scheduler under
	 * gates.enabled, a quest or a script) */
	gates = lf_gates_get_for_session(session);
	if (gates != NULL) {
		if (lf_gates_is_in_plane(gates))
			return lf_gates_get_sigil_position(gates, where);
		if (lf_gates_get_position(gates, where))
			return TRUE;
	}
	bosses = lf_world_bosses_get_for_session(session);
	entities = lf_session_get_entities(session);
	if (bosses == NULL || entities == NULL || !lf_world_bosses_is_enabled(bosses))
		return FALSE;
	lf_session_get_player_position(session, feet);
	found = FALSE;
	best = 1e30f;
	list = lf_world_bosses_list(bosses);
	for (i = 0; list != NULL && i < list->len; i++) {
		LfWorldBoss *boss = (LfWorldBoss *)g_ptr_array_index(list, i);
		LfEntity *entity;
		gfloat at[3];
		gfloat d;

		if (boss->state != LF_WORLD_BOSS_STATE_STANDING || boss->load_id == 0)
			continue;
		entity = lf_entity_manager_find(entities, boss->load_id);
		if (entity == NULL)
			continue;
		lf_entity_get_position(entity, at);
		d = (at[0] - feet[0]) * (at[0] - feet[0]) + (at[2] - feet[2]) * (at[2] - feet[2]);
		if (d < best) {
			best = d;
			memcpy(where, at, sizeof(gfloat) * 3);
			found = TRUE;
		}
	}
	g_clear_pointer(&list, g_ptr_array_unref);
	return found;
}

gboolean
lf_ui_explore_update(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	ExploreState *state;
	LfWayOut way;
	gboolean free_view;
	gboolean shown;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = explore_state(ui);
	if (state == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL)
		return TRUE;
	free_view = !lf_ui_windows_any_open(ui);

	/* --- the way out, in dungeons with explore.way-out-compass --- */
	shown = free_view && config_bool(session, "explore-way-out-compass") &&
	        lf_way_out_for_session(session, &way);
	state->way_out_shown = shown;
	state->way_out_lerp = place_mark(compass_mark(ui, "HudCompassWayOutMark", 0.25f, 0.95f, 0.35f),
	                                 session, shown ? way.bearing : 0.0f, shown, FALSE);

	/* --- the chosen pin --- */
	update_pin(ui, state, session, free_view);

	/* --- M19: the realm's raid where the player is (online only) --- */
	{
		LfOnlineWorld *online;
		gfloat where[3];
		gfloat feet[3];

		online = free_view ? lf_online_world_get_for_session(session) : NULL;
		shown = online != NULL && lf_online_world_get_raid_mark(online, session, NULL, where, NULL);
		/* gaps (G10): offline, the gates' and the world bosses' own marks */
		if (!shown && free_view && online == NULL)
			shown = offline_raid_mark(session, where);
		lf_session_get_player_position(session, feet);
		state->raid_shown = shown;
		state->raid_lerp = place_mark(compass_mark(ui, "HudCompassRaidMark", 0.95f, 0.15f, 0.10f), session,
		                              shown ? atan2f(where[0] - feet[0], where[2] - feet[2]) * 180.0f /
		                                      (gfloat)G_PI : 0.0f,
		                              shown, FALSE);
	}

	/* --- the lever echo's message, once per chain --- */
	if (state->echo_pending && lf_dungeon_sense_get_for_session(session) != NULL) {
		g_autofree gchar *text = NULL;

		state->echo_pending = FALSE;
		text = lf_dungeon_sense_describe_echo(lf_dungeon_sense_get_for_session(session), session);
		if (text != NULL)
			lf_ui_hud_add_message(ui, text);
	}
	return TRUE;
}

static void
on_echoed(
	LfDungeonSense *sense,
	guint64         load_id,
	gpointer        user_data
){
	ExploreState *state;

	(void)sense;
	(void)load_id;
	state = explore_state(LF_UI_MANAGER(user_data));
	if (state != NULL)
		state->echo_pending = TRUE;
}

/* --- M8 (U8.8): a bookshelf's books; G7: DFU's title picker --- */

typedef struct {
	LfUiManager *ui;      /* borrowed: the window lives in it */
	GArray      *books;   /* gint book ids */
} Shelf;

static void
shelf_free(gpointer data)
{
	Shelf *shelf;

	shelf = (Shelf *)data;
	g_array_unref(shelf->books);
	g_free(shelf);
}

/* the shelf's titles, a row each */
static gchar **
shelf_titles(
	Shelf     *shelf,
	LfSession *session
){
	GPtrArray *rows;
	guint i;

	rows = g_ptr_array_new();
	for (i = 0; i < shelf->books->len; i++) {
		const gchar *title;

		title = NULL;
		lf_book_catalog_lookup(lf_book_catalog_for_session(session), g_array_index(shelf->books, gint, i),
		                       NULL, &title);
		g_ptr_array_add(rows, g_strdup(title != NULL ? title : "?"));
	}
	g_ptr_array_add(rows, NULL);
	return (gchar **)g_ptr_array_free(rows, FALSE);
}

/* Read opens the book reader on the chosen title; Close closes the shelf */
static gboolean
on_shelf_pick(
	LfUiManager *ui,
	gint         row,
	gint         button,
	const gchar *text,
	gpointer     user_data
){
	Shelf *shelf;

	(void)text;
	shelf = (Shelf *)user_data;
	if (button == 0 && row >= 0 && (guint)row < shelf->books->len) {
		g_autoptr(GError) error = NULL;

		if (!lf_ui_book_reader_window_open_id(ui, g_array_index(shelf->books, gint, row), &error))
			lf_ui_hud_add_message(ui, error->message);
	}
	return FALSE;
}

static void
on_bookshelf_opened(
	LfEconomy *economy,
	guint64    load_id,
	gpointer   user_data
){
	static const gchar *const buttons[] = { "Read", "Close", NULL };
	g_autoptr(LfSession) session = NULL;
	g_auto(GStrv) titles = NULL;
	ExploreState *state;
	Shelf *shelf;

	state = explore_state(LF_UI_MANAGER(user_data));
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	if (session == NULL)
		return;
	shelf = g_new0(Shelf, 1);
	shelf->ui = LF_UI_MANAGER(user_data);
	shelf->books = lf_economy_get_bookshelf_books(economy, session, load_id);
	if (shelf->books->len == 0) {
		shelf_free(shelf);
		lf_ui_hud_add_message(LF_UI_MANAGER(user_data), "The shelf holds nothing you can read.");
		return;
	}
	/* the titles in a list: pick one, Read opens it */
	titles = shelf_titles(shelf, session);
	if (!lf_ui_picker_show(shelf->ui, "Bookshelf", (const gchar * const *)titles, 0, buttons, on_shelf_pick,
	                       shelf, shelf_free))
		lf_ui_hud_add_message(LF_UI_MANAGER(user_data), "The shelf cannot be read now.");
}

/* --- G7: the player's map pins in a list: choose, rename, remove --- */

typedef struct {
	GArray *ids;   /* guint: the pin of each row */
} PinList;

static void
pin_list_free(gpointer data)
{
	PinList *list;

	list = (PinList *)data;
	g_array_unref(list->ids);
	g_free(list);
}

/* the rows of the pins (and their ids in @list), the chosen pin marked */
static gchar **
pin_rows(
	LfMapPins *pins,
	PinList   *list
){
	g_autoptr(GPtrArray) all = NULL;
	GPtrArray *rows;
	guint i;

	all = lf_map_pins_list(pins);
	g_array_set_size(list->ids, 0);
	rows = g_ptr_array_new();
	for (i = 0; i < all->len; i++) {
		const LfMapPin *pin;

		pin = (const LfMapPin *)g_ptr_array_index(all, i);
		g_array_append_val(list->ids, pin->id);
		g_ptr_array_add(rows, g_strdup_printf("%s%s  (%s)", pin->id == lf_map_pins_get_chosen(pins) ? "* " : "",
		                                      pin->name, pin->space == NULL ? "map" : "here"));
	}
	g_ptr_array_add(rows, NULL);
	return (gchar **)g_ptr_array_free(rows, FALSE);
}

static gboolean
on_pins_pick(
	LfUiManager *ui,
	gint         row,
	gint         button,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) rows = NULL;
	ExploreState *state;
	LfMapPins *pins;
	PinList *list;
	guint id;

	list = (PinList *)user_data;
	state = explore_state(ui);
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	pins = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
	if (pins == NULL || button == LF_UI_PICKER_CLOSED)
		return FALSE;
	id = row >= 0 && (guint)row < list->ids->len ? g_array_index(list->ids, guint, row) : 0;
	if (id == 0 && button != 3) {
		lf_ui_picker_set_status(ui, "Select a pin first.");
		return TRUE;
	}
	switch (button) {
	case 0:
		/* Choose: the beacon, the compass and the label follow this pin (again: none) */
		lf_map_pins_set_chosen(pins, id == lf_map_pins_get_chosen(pins) ? 0 : id);
		break;
	case 1: {
		g_autoptr(LfMapPin) pin = lf_map_pins_get(pins, id);

		lf_ui_picker_edit(ui, "Name", pin != NULL ? pin->name : "");
		return TRUE;
	}
	case LF_UI_PICKER_EDITED:
		if (!lf_map_pins_rename(pins, id, text, &error)) {
			lf_ui_picker_set_status(ui, error->message);
			return TRUE;
		}
		lf_ui_picker_set_status(ui, "Renamed.");
		break;
	case 2:
		lf_map_pins_remove(pins, id);
		row = -1;
		break;
	default:
		return FALSE;
	}
	rows = pin_rows(pins, list);
	lf_ui_picker_set_rows(ui, (const gchar * const *)rows,
	                      row >= 0 ? row : (list->ids->len > 0 ? 0 : -1));
	return TRUE;
}

gboolean
lf_ui_explore_open_pins(LfUiManager *ui)
{
	static const gchar *const buttons[] = { "Choose", "Rename", "Remove", "Close", NULL };
	g_autoptr(LfSession) session = NULL;
	g_auto(GStrv) rows = NULL;
	ExploreState *state;
	LfMapPins *pins;
	PinList *list;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = explore_state(ui);
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	pins = session != NULL ? lf_map_pins_get_for_session(session) : NULL;
	if (pins == NULL)
		return FALSE;
	list = g_new0(PinList, 1);
	list->ids = g_array_new(FALSE, FALSE, sizeof(guint));
	rows = pin_rows(pins, list);
	return lf_ui_picker_show(ui, "Map pins", (const gchar * const *)rows, list->ids->len > 0 ? 0 : -1, buttons,
	                         on_pins_pick, list, pin_list_free);
}

/* a bulletin board was read: its lines in a message box */
static void
on_board_read(
	LfBulletinBoards *boards,
	gchar           **lines,
	gpointer          user_data
){
	(void)boards;
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), (const gchar *const *)lines, NULL, NULL, NULL, NULL);
}

static void
on_hud_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	lf_ui_explore_update(LF_UI_MANAGER(user_data));
}

gboolean
lf_ui_explore_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	ExploreState *state;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *label;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (explore_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_EXPLORE_HUD_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the exploration HUD is installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(ExploreState, 1);
	g_weak_ref_init(&state->session, session);
	g_object_set_data_full(G_OBJECT(ui), EXPLORE_STATE_KEY, state, explore_state_free);

	root = lf_ui_win_make(w, "Frame", LF_UI_EXPLORE_HUD_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
		lf_ui_frame_set_mouse_enabled(root, FALSE);
		label = lf_ui_win_make(w, "FontString", "HudPinLabel", root, &local);
		if (label != NULL) {
			lf_ui_frame_set_mouse_enabled(label, FALSE);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), LF_UI_JUSTIFY_CENTER);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(label), 0.45f, 0.88f, 1.0f, 1.0f);
			lf_ui_frame_hide(label);
		}
	}
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_EXPLORE_HUD_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), EXPLORE_STATE_KEY, NULL);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "explore: ");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_hud_update, ui, NULL);
	if (lf_dungeon_sense_get_for_session(session) != NULL)
		g_signal_connect_object(lf_dungeon_sense_get_for_session(session), "echoed",
		                        G_CALLBACK(on_echoed), ui, 0);
	/* the bookshelves of libraries, guild halls and temples */
	if (lf_session_get_economy(session) != NULL)
		g_signal_connect_object(lf_session_get_economy(session), "bookshelf-opened",
		                        G_CALLBACK(on_bookshelf_opened), ui, 0);
	/* the towns' bulletin boards (a base-game leftover) */
	if (lf_bulletin_boards_get_for_session(session) != NULL)
		g_signal_connect_object(lf_bulletin_boards_get_for_session(session), "read",
		                        G_CALLBACK(on_board_read), ui, 0);
	return TRUE;
}

/* map-pin: the pin where the player stands goes, or a new one comes */
static void
toggle_pin_here(
	LfUiManager *ui,
	LfSession   *session
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMapPin) pin = NULL;
	g_autofree gchar *text = NULL;
	LfMapPins *pins;
	guint id;

	pins = lf_map_pins_get_for_session(session);
	if (pins == NULL)
		return;
	id = lf_map_pins_find_near(pins, session, LF_UI_EXPLORE_PIN_REACH);
	if (id != 0) {
		pin = lf_map_pins_get(pins, id);
		text = g_strdup_printf("Pin \"%s\" removed.", pin->name);
		lf_map_pins_remove(pins, id);
	} else {
		id = lf_map_pins_add_here(pins, session, NULL, &error);
		pin = id != 0 ? lf_map_pins_get(pins, id) : NULL;
		text = pin != NULL ? g_strdup_printf("Pin \"%s\" placed.", pin->name)
		                   : g_strdup(error != NULL ? error->message : "No pin placed.");
	}
	lf_ui_hud_add_message(ui, text);
}

static void
sense_pulse(
	LfUiManager *ui,
	LfSession   *session
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) marks = NULL;
	g_autofree gchar *text = NULL;
	LfDungeonSense *sense;

	sense = lf_dungeon_sense_get_for_session(session);
	if (sense == NULL)
		return;
	if (!lf_dungeon_sense_pulse(sense, session, &error)) {
		lf_ui_hud_add_message(ui, error->message);
		return;
	}
	marks = lf_dungeon_sense_get_marks(sense);
	if (marks->len == 0)
		text = g_strdup("You sense nothing nearby.");
	else if (marks->len == 1)
		text = g_strdup("You sense one thing nearby.");
	else
		text = g_strdup_printf("You sense %u things nearby.", marks->len);
	lf_ui_hud_add_message(ui, text);
}

gboolean
lf_ui_explore_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_autoptr(LfSession) session = NULL;
	ExploreState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	state = explore_state(ui);
	if (state == NULL)
		return FALSE;
	if (strcmp(action, "map-pin") != 0 && strcmp(action, "sense-pulse") != 0 && strcmp(action, "map-pins") != 0)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL || lf_ui_windows_any_open(ui))
		return FALSE;
	if (strcmp(action, "map-pins") == 0)
		return lf_ui_explore_open_pins(ui);
	if (strcmp(action, "map-pin") == 0)
		toggle_pin_here(ui, session);
	else
		sense_pulse(ui, session);
	return TRUE;
}

void
lf_ui_explore_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
){
	ExploreState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(eye != NULL && target != NULL);

	state = explore_state(ui);
	if (state == NULL)
		return;
	memcpy(state->eye, eye, sizeof(state->eye));
	memcpy(state->target, target, sizeof(state->target));
	state->fovy = fovy;
	state->view_valid = TRUE;
}

gboolean
lf_ui_explore_get_way_out_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
){
	ExploreState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = explore_state(ui);
	if (state == NULL || !state->way_out_shown)
		return FALSE;
	if (out_lerp != NULL)
		*out_lerp = state->way_out_lerp;
	return TRUE;
}

gboolean
lf_ui_explore_get_pin_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
){
	ExploreState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = explore_state(ui);
	if (state == NULL || !state->pin_shown)
		return FALSE;
	if (out_lerp != NULL)
		*out_lerp = state->pin_lerp;
	return TRUE;
}

gboolean
lf_ui_explore_get_raid_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
){
	ExploreState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = explore_state(ui);
	if (state == NULL || !state->raid_shown)
		return FALSE;
	if (out_lerp != NULL)
		*out_lerp = state->raid_lerp;
	return TRUE;
}

const gchar *
lf_ui_explore_get_pin_label(LfUiManager *ui)
{
	ExploreState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = explore_state(ui);
	return state != NULL ? state->pin_label : NULL;
}
