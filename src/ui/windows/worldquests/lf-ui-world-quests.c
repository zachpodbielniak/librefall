/*
 * lf-ui-world-quests.c - the world quest board window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  Our own layout on the 320x200 panel of the other
 * windows: a title with the region and the emissary's count, a row per
 * quest of the region's board (state mark, title, kind, time left), the
 * selected quest's details (objective, spot, rewards), and the Take,
 * Map, Up, Down and Close buttons.  Built on its first open, read again
 * on every open and when the boards change.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define STATE_KEY      "lf-ui-world-quests"
#define ROW_TOP        (22.0f)
#define ROW_H          (11.0f)
#define DETAILS_TOP    (ROW_TOP + ROW_H * (gfloat)LF_UI_WORLD_QUESTS_ROWS + 4.0f)

/* the board window's state (object data of the UI manager) */
typedef struct {
	GWeakRef  session;
	guint64   uids[LF_UI_WORLD_QUESTS_ROWS];
	gchar    *lines[LF_UI_WORLD_QUESTS_ROWS];
	gchar    *details;
	guint     selected;
	gint      region;
	gulong    changed_id;
	GWeakRef  boards;
} BoardUiState;

/* the parts a click names */
enum {
	PART_TAKE,
	PART_MAP,
	PART_UP,
	PART_DOWN,
	PART_CLOSE,
	PART_ROW0
};

static void
state_free(gpointer data)
{
	BoardUiState *state;
	LfWorldQuests *boards;
	guint i;

	state = (BoardUiState *)data;
	boards = (LfWorldQuests *)g_weak_ref_get(&state->boards);
	if (boards != NULL) {
		if (state->changed_id != 0)
			g_signal_handler_disconnect(boards, state->changed_id);
		g_object_unref(boards);
	}
	g_weak_ref_clear(&state->boards);
	g_weak_ref_clear(&state->session);
	for (i = 0; i < LF_UI_WORLD_QUESTS_ROWS; i++)
		g_free(state->lines[i]);
	g_free(state->details);
	g_free(state);
}

static BoardUiState *
state_of(LfUiManager *ui)
{
	return (BoardUiState *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
}

/* the session's boards, a new reference or NULL */
static LfWorldQuests *
boards_ref(BoardUiState *state)
{
	return (LfWorldQuests *)g_weak_ref_get(&state->boards);
}

/* the region the player stands in, -1 */
static gint
player_region(LfSession *session)
{
	LfWorld *world;
	gint x;
	gint y;

	world = lf_session_get_world(session);
	if (world == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), x, y);
}

static const gchar *
state_mark(LfWorldQuestState state)
{
	switch (state) {
	case LF_WORLD_QUEST_STATE_ACTIVE:
		return "*";
	case LF_WORLD_QUEST_STATE_COMPLETED:
		return "+";
	case LF_WORLD_QUEST_STATE_EXPIRED:
		return "x";
	case LF_WORLD_QUEST_STATE_OFFERED:
	default:
		return " ";
	}
}

/* =========================================================================
 * Refresh
 * ========================================================================= */

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfWorldQuests) boards = NULL;
	g_autoptr(GPtrArray) board = NULL;
	g_autofree gchar *title = NULL;
	BoardUiState *state;
	guint64 now;
	guint i;

	state = state_of(w->ui);
	if (state == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	boards = boards_ref(state);
	if (session == NULL || boards == NULL)
		return;
	now = lf_world_time_to_seconds(lf_session_get_world_time(session));
	state->region = player_region(session);
	if (state->region >= 0)
		lf_world_quests_roll_board(boards, state->region, now);
	board = lf_world_quests_get_board(boards, state->region);

	/* --- the title: the region and the emissary --- */
	if (state->region >= 0 && lf_world_quests_get_emissary_count(boards) > 0)
		title = g_strdup_printf(LF_TR("World Quests: %s  (emissary %u/%u%s)"),
		                        lf_maps_file_get_region_name((guint)state->region),
		                        MIN(lf_world_quests_get_emissary_progress(boards, state->region),
		                            lf_world_quests_get_emissary_count(boards)),
		                        lf_world_quests_get_emissary_count(boards),
		                        lf_world_quests_is_emissary_paid(boards, state->region) ? LF_TR(", paid") : "");
	else if (state->region >= 0)
		title = g_strdup_printf(LF_TR("World Quests: %s"), lf_maps_file_get_region_name((guint)state->region));
	else
		title = g_strdup(LF_TR("World Quests: no region here"));
	lf_ui_win_set_text(w, LF_UI_WORLD_QUESTS_WINDOW_NAME "Title", title);

	/* --- one row per quest --- */
	for (i = 0; i < LF_UI_WORLD_QUESTS_ROWS; i++) {
		LfUiFrame *row;

		g_clear_pointer(&state->lines[i], g_free);
		state->uids[i] = 0;
		if (i < board->len) {
			g_autofree gchar *left = NULL;
			LfWorldQuest *quest;

			quest = (LfWorldQuest *)g_ptr_array_index(board, i);
			left = lf_world_quest_format_time_left(lf_world_quest_get_time_left(quest, now));
			state->uids[i] = lf_world_quest_get_uid(quest);
			state->lines[i] = g_strdup_printf("%s%s %-24.24s %-10s %s", i == state->selected ? ">" : " ",
			                                  state_mark(lf_world_quest_get_state(quest)),
			                                  lf_world_quest_get_title(quest),
			                                  lf_enum_to_nick(LF_TYPE_WORLD_QUEST_KIND,
			                                                  (gint)lf_world_quest_get_template(quest)->kind),
			                                  left);
		}
		row = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%u", LF_UI_WORLD_QUESTS_WINDOW_NAME, i);
		if (row == NULL)
			continue;
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(row), state->lines[i] != NULL ? state->lines[i] : "");
		if (i == state->selected)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.98f, 0.82f, 0.3f, 1.0f);
		else
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.9f, 0.9f, 0.85f, 1.0f);
	}

	/* --- the selected quest --- */
	g_clear_pointer(&state->details, g_free);
	if (state->selected < board->len) {
		g_autofree gchar *objective = NULL;
		g_autofree gchar *rewards = NULL;
		LfWorldQuest *quest;

		quest = (LfWorldQuest *)g_ptr_array_index(board, state->selected);
		objective = lf_world_quest_objective_describe(lf_world_quest_get_objective(quest));
		rewards = lf_world_quest_describe_rewards(quest);
		state->details = g_strdup_printf("%s\n%s%s%s\n%s %s", objective,
		                                 lf_world_quest_get_location_name(quest) != NULL ? LF_TR("At ") : "",
		                                 lf_world_quest_get_location_name(quest) != NULL
		                                 ? lf_world_quest_get_location_name(quest) : "",
		                                 lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_OFFERED
		                                 ? LF_TR(" (on offer)") : "",
		                                 LF_TR("Rewards:"), rewards);
	} else if (board->len == 0) {
		state->details = g_strdup(LF_TR("No world quests here."));
	}
	lf_ui_win_set_text(w, LF_UI_WORLD_QUESTS_WINDOW_NAME "Details", state->details != NULL ? state->details : "");
}

static void
on_boards_changed(
	LfWorldQuests *boards,
	gint           region,
	gpointer       user_data
){
	LfUiWindows *w;

	(void)boards;
	(void)region;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	if (w != NULL && lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		refresh(w);
}

/* =========================================================================
 * Actions
 * ========================================================================= */

static void
take_selected(LfUiWindows *w)
{
	g_autoptr(LfWorldQuests) boards = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	BoardUiState *state;
	LfQuestGuidance *guidance;
	guint64 uid;

	state = state_of(w->ui);
	boards = state != NULL ? boards_ref(state) : NULL;
	if (boards == NULL || state->selected >= LF_UI_WORLD_QUESTS_ROWS || state->uids[state->selected] == 0)
		return;
	uid = state->uids[state->selected];
	session = (LfSession *)g_weak_ref_get(&state->session);
	/* on offer: take it up; under way: make it the waypoint's focus */
	if (lf_world_quest_get_state(lf_world_quests_find(boards, uid)) == LF_WORLD_QUEST_STATE_OFFERED) {
		if (!lf_world_quests_start(boards, uid, &error) && session != NULL)
			lf_session_post_message(session, error->message);
	}
	guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
	if (guidance != NULL && lf_world_quest_get_state(lf_world_quests_find(boards, uid)) ==
	    LF_WORLD_QUEST_STATE_ACTIVE)
		lf_quest_guidance_set_focus(guidance, uid);
	refresh(w);
}

static void
show_on_map(LfUiWindows *w)
{
	g_autoptr(LfWorldQuests) boards = NULL;
	BoardUiState *state;
	LfWorldQuest *quest;
	const LfWorldQuestSpot *spot;

	state = state_of(w->ui);
	boards = state != NULL ? boards_ref(state) : NULL;
	if (boards == NULL || state->selected >= LF_UI_WORLD_QUESTS_ROWS || state->uids[state->selected] == 0)
		return;
	quest = lf_world_quests_find(boards, state->uids[state->selected]);
	if (quest == NULL)
		return;
	spot = lf_world_quest_get_spot(quest);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_WORLD_QUESTS);
	lf_ui_travel_map_window_show_place(w->ui, spot->region, spot->location, NULL);
}

static void
board_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	BoardUiState *state;

	(void)args;
	state = state_of(w->ui);
	if (state == NULL)
		return;
	switch (id) {
	case PART_TAKE:
		take_selected(w);
		return;
	case PART_MAP:
		show_on_map(w);
		return;
	case PART_UP:
		if (state->selected > 0)
			state->selected--;
		refresh(w);
		return;
	case PART_DOWN:
		if (state->selected + 1 < LF_UI_WORLD_QUESTS_ROWS && state->uids[state->selected + 1] != 0)
			state->selected++;
		refresh(w);
		return;
	case PART_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_WORLD_QUESTS);
		return;
	default:
		if (id >= PART_ROW0 && id < PART_ROW0 + (gint)LF_UI_WORLD_QUESTS_ROWS &&
		    state->uids[id - PART_ROW0] != 0)
			state->selected = (guint)(id - PART_ROW0);
		refresh(w);
		return;
	}
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* =========================================================================
 * Build
 * ========================================================================= */

static LfUiFrame *
make_button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *part,
	const gchar  *label,
	gfloat        x,
	gint          id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *button;

	name = g_strdup_printf("%s%s", LF_UI_WORLD_QUESTS_WINDOW_NAME, part);
	button = lf_ui_win_make(w, "Button", name, panel, error);
	if (button != NULL) {
		lf_ui_win_place(button, x, 186.0f, 52.0f, 10.0f);
		lf_ui_button_set_text(LF_UI_BUTTON(button), label);
		lf_ui_win_on_click(button, w, board_action, id);
	}
	return button;
}

static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_WORLD_QUESTS_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_WORLD_QUESTS_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.05f, 0.06f, 0.09f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_WORLD_QUESTS_WINDOW_NAME "Title", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 7.0f, 304.0f, 9.0f);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		for (i = 0; i < LF_UI_WORLD_QUESTS_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *text_name = NULL;
			LfUiFrame *button;

			/* a row: an invisible button (select) under its text */
			name = g_strdup_printf("%sRowButton%u", LF_UI_WORLD_QUESTS_WINDOW_NAME, i);
			button = lf_ui_win_make(w, "Button", name, panel, &local);
			if (button == NULL)
				break;
			lf_ui_win_place(button, 8.0f, ROW_TOP + ROW_H * (gfloat)i - 1.0f, 304.0f, ROW_H);
			lf_ui_win_on_click(button, w, board_action, PART_ROW0 + (gint)i);
			text_name = g_strdup_printf("%sRow%u", LF_UI_WORLD_QUESTS_WINDOW_NAME, i);
			child = lf_ui_win_make(w, "FontString", text_name, panel, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, 12.0f, ROW_TOP + ROW_H * (gfloat)i, 296.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 6);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_WORLD_QUESTS_WINDOW_NAME "Details", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 12.0f, DETAILS_TOP, 296.0f, 186.0f - DETAILS_TOP - 4.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.85f, 1.0f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		make_button(w, panel, "Take", LF_TR("Take"), 8.0f, PART_TAKE, &local);
		make_button(w, panel, "Map", LF_TR("Map"), 64.0f, PART_MAP, &local);
		make_button(w, panel, "Up", LF_TR("Up"), 120.0f, PART_UP, &local);
		make_button(w, panel, "Down", LF_TR("Down"), 176.0f, PART_DOWN, &local);
		make_button(w, panel, "Close", LF_TR("Close"), 260.0f, PART_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_WORLD_QUESTS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the world quest board was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* =========================================================================
 * Public
 * ========================================================================= */

gboolean
lf_ui_world_quests_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfWorldQuests) boards = NULL;
	BoardUiState *state;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = state_of(ui);
	boards = state != NULL ? boards_ref(state) : NULL;
	if (w == NULL || boards == NULL || !lf_world_quests_is_enabled(boards))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_WORLD_QUESTS_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("world quest board: %s", error->message);
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS)) {
		refresh(w);
		return TRUE;
	}
	state->selected = 0;
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS);
}

gboolean
lf_ui_world_quests_refresh(LfUiManager *ui)
{
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		return FALSE;
	refresh(w);
	return TRUE;
}

gboolean
lf_ui_world_quests_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL || strcmp(action, "world-quests") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS);
		return TRUE;
	}
	return lf_ui_world_quests_open(ui);
}

const gchar *
lf_ui_world_quests_get_line(
	LfUiManager *ui,
	guint        row
){
	BoardUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || row >= LF_UI_WORLD_QUESTS_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		return NULL;
	return state->lines[row];
}

const gchar *
lf_ui_world_quests_get_details(LfUiManager *ui)
{
	BoardUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = state_of(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		return NULL;
	return state->details;
}

gboolean
lf_ui_world_quests_select(
	LfUiManager *ui,
	guint        row
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || state_of(ui) == NULL || row >= LF_UI_WORLD_QUESTS_ROWS || state_of(ui)->uids[row] == 0 ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		return FALSE;
	board_action(w, PART_ROW0 + (gint)row, NULL);
	return state_of(ui)->selected == row;
}

gboolean
lf_ui_world_quests_click(
	LfUiManager *ui,
	const gchar *button
){
	static const gchar * const parts[] = { "Take", "Map", "Up", "Down", "Close" };
	LfUiWindows *w;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(button != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_WORLD_QUESTS))
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(parts); i++) {
		if (strcmp(button, parts[i]) == 0) {
			board_action(w, (gint)i, NULL);
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_ui_world_quests_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	BoardUiState *state;
	LfWorldQuests *boards;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	(void)error;
	if (state_of(ui) != NULL)
		return TRUE;
	state = g_new0(BoardUiState, 1);
	g_weak_ref_init(&state->session, session);
	boards = lf_world_quests_get_for_session(session);
	g_weak_ref_init(&state->boards, boards);
	if (boards != NULL)
		state->changed_id = g_signal_connect(boards, "board-changed", G_CALLBACK(on_boards_changed), ui);
	state->region = -1;
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, state, state_free);
	return TRUE;
}
