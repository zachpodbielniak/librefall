/*
 * lf-ui-hunts.c - the hunt board window, the hunt tracker, the hunt's words
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3 (docs/entity/hunts.org, "On screen").  Frames:
 *
 *   HuntBoardWindow     the board: title, marks, the three difficulty
 *                       buttons, the page button (board / vendor), six
 *                       rows with a button each, the hunt's status lines,
 *                       a message line, Rumours, Abandon, Close
 *   HudHuntTracker      on the right of the HUD: the prey, the signs and
 *                       the next mark, the curses
 *
 * #LfHunts decides; this file shows and asks.  The board is built at
 * install (hidden), so lf.ui.open("hunt-board") works too; the key and
 * lf_ui_hunts_open_board() also check the place.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define HUNTS_UI_STATE_KEY "lf-ui-hunts"
#define ROW_TOP            (36.0f)
#define ROW_H              (16.0f)
#define STATUS_TOP         (136.0f)
#define LINE_H             (9.0f)
#define TRACKER_W          (170.0f)
#define ROW_TEXT_W         (252.0f)
#define TRACKER_LINE_H     (9.0f)
#define TRACKER_PERIOD     (0.25)

/* the parts' click ids */
enum {
	ID_CLOSE = 0,
	ID_PAGE,
	ID_RUMOUR,
	ID_ABANDON,
	ID_DIFFICULTY = 10,    /* + difficulty */
	ID_ROW = 20            /* + row */
};

typedef struct {
	GWeakRef          session;
	LfHookBus        *hooks;         /* owned, nullable */
	guint             update_id;
	LfHuntDifficulty  difficulty;
	gboolean          vendor;
	gchar            *message;       /* the last action's result */
	gchar            *rows[LF_UI_HUNT_BOARD_ROWS];
	gchar            *tracker[LF_UI_HUNT_TRACKER_LINES];
	gdouble           tracker_clock;
} HuntsUiState;

static void
hunts_ui_state_free(gpointer data)
{
	HuntsUiState *state;
	guint i;

	state = (HuntsUiState *)data;
	if (state->hooks != NULL && state->update_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->update_id);
	g_clear_object(&state->hooks);
	g_weak_ref_clear(&state->session);
	g_free(state->message);
	for (i = 0; i < LF_UI_HUNT_BOARD_ROWS; i++)
		g_free(state->rows[i]);
	for (i = 0; i < LF_UI_HUNT_TRACKER_LINES; i++)
		g_free(state->tracker[i]);
	g_free(state);
}

static HuntsUiState *
hunts_ui_state(LfUiManager *ui)
{
	return (HuntsUiState *)g_object_get_data(G_OBJECT(ui), HUNTS_UI_STATE_KEY);
}

/* the session's hunts, or NULL */
static LfHunts *
hunts_of(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	HuntsUiState *state;

	state = hunts_ui_state(ui);
	if (state == NULL)
		return NULL;
	session = (LfSession *)g_weak_ref_get(&state->session);
	return session != NULL ? lf_hunts_get_for_session(session) : NULL;
}

/* =========================================================================
 * The board window
 * ========================================================================= */

/* one offer's row */
static gchar *
offer_line(LfPrey *prey)
{
	const gchar *kind;

	kind = lf_prey_get_kind_name(prey)[0] != '\0' ? lf_prey_get_kind_name(prey) : LF_N("foe");
	if (lf_prey_get_revenant_id(prey) != 0)
		return g_strdup_printf(LF_TR("Revenant %s (%s, %d)"), lf_prey_get_name(prey), kind, lf_prey_get_level(prey));
	return g_strdup_printf("%s (%s %s, %d)", lf_prey_get_name(prey), lf_foe_rank_get_label(lf_prey_get_rank(prey)),
	                       kind, lf_prey_get_level(prey));
}

/* @text cut to the first line that fits @width (transfer full) */
static gchar *
fit_line(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
){
	gchar *wrapped;
	gchar *cut;

	wrapped = lf_ui_win_wrap(w, text, width);
	if (wrapped == NULL)
		return g_strdup(text);
	cut = strchr(wrapped, '\n');
	if (cut != NULL)
		*cut = '\0';
	return wrapped;
}

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text,
	gboolean     shown
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (button == NULL)
		return;
	if (text != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	if (shown)
		lf_ui_frame_show(button);
	else
		lf_ui_frame_hide(button);
}

/* fills the board from the hunts */
static void
board_refresh(LfUiWindows *w)
{
	g_autoptr(GPtrArray) offers = NULL;
	g_auto(GStrv) status = NULL;
	g_autofree gchar *marks = NULL;
	HuntsUiState *state;
	LfHunts *hunts;
	gboolean hunting;
	guint i;

	state = hunts_ui_state(w->ui);
	hunts = hunts_of(w->ui);
	if (state == NULL)
		return;
	hunting = hunts != NULL && lf_hunts_get_prey(hunts) != NULL;
	marks = g_strdup_printf(LF_TR("Hunt marks: %d"), hunts != NULL ? lf_hunts_get_currency(hunts) : 0);
	lf_ui_win_set_text(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Marks", marks);
	lf_ui_win_set_text(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Title", state->vendor ? LF_N("Hunt Vendor") : LF_N("Hunt Board"));
	set_button(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Page", state->vendor ? LF_N("Board") : LF_N("Vendor"), TRUE);

	/* --- the difficulty buttons: the chosen one marked --- */
	for (i = 0; i < 3; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *label = NULL;
		const gchar *text;

		text = lf_hunt_difficulty_get_label((LfHuntDifficulty)i);
		label = (guint)state->difficulty == i ? g_strdup_printf("[%s]", lf_tr(text)) : g_strdup(text);
		name = g_strdup_printf("%sDifficulty%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
		/* gaps (G10): on the vendor page the first button picks the armour slot the wares are made in */
		if (state->vendor && i == 0 && hunts != NULL) {
			g_autofree gchar *slot_label = NULL;

			slot_label = g_strdup_printf("%s", lf_tr(lf_hunt_armor_slot_get_label(lf_hunts_get_vendor_slot(hunts))));
			set_button(w, name, slot_label, TRUE);
		} else {
			set_button(w, name, label, !state->vendor);
		}
	}

	/* --- the rows: offers at the difficulty, or the wares --- */
	if (!state->vendor && hunts != NULL) {
		g_autoptr(GPtrArray) normal = NULL;

		normal = lf_hunts_list_board(hunts);
		offers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_prey_unref);
		for (i = 0; i < normal->len; i++) {
			LfPrey *offer;

			offer = lf_hunts_get_offer(hunts, i, state->difficulty);
			if (offer != NULL)
				g_ptr_array_add(offers, offer);
		}
	}
	for (i = 0; i < LF_UI_HUNT_BOARD_ROWS; i++) {
		g_autofree gchar *row_name = NULL;
		g_autofree gchar *button_name = NULL;
		gchar *text;
		const gchar *label;

		text = NULL;
		label = NULL;
		if (state->vendor) {
			if (i < lf_hunt_vendor_get_count()) {
				text = g_strdup_printf("%s: %d marks", lf_hunt_vendor_get_label(i), lf_hunt_vendor_get_cost(i));
				label = LF_N("Buy");
			}
		} else if (offers != NULL && i < offers->len) {
			text = offer_line((LfPrey *)g_ptr_array_index(offers, i));
			label = hunting ? NULL : LF_N("Hunt");
		}
		g_free(state->rows[i]);
		state->rows[i] = text;
		row_name = g_strdup_printf("%sRow%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
		{
			g_autofree gchar *shown = text != NULL ? fit_line(w, text, ROW_TEXT_W) : NULL;

			lf_ui_win_set_text(w, row_name, shown != NULL ? shown : "");
		}
		button_name = g_strdup_printf("%sRow%uButton", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
		set_button(w, button_name, label, label != NULL);
	}
	if (!state->vendor && (offers == NULL || offers->len == 0)) {
		g_free(state->rows[0]);
		state->rows[0] = g_strdup(LF_N("No prey is posted here today."));
		lf_ui_win_set_text(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Row0", state->rows[0]);
	}

	/* --- the hunt under way --- */
	status = hunts != NULL ? lf_hunts_describe(hunts) : NULL;
	for (i = 0; i < 3; i++) {
		g_autofree gchar *name = NULL;
		const gchar *text;

		text = status != NULL && i < g_strv_length(status) ? status[i] : NULL;
		if (i == 0 && text == NULL)
			text = LF_N("You are not hunting anything.");
		name = g_strdup_printf("%sStatus%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
		lf_ui_win_set_text(w, name, text != NULL ? text : "");
	}
	lf_ui_win_set_text(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Message", state->message != NULL ? state->message : "");
	set_button(w, LF_UI_HUNT_BOARD_WINDOW_NAME "Rumour", NULL, hunting && !lf_hunts_is_revealed(hunts));
	set_button(w, LF_UI_HUNT_BOARD_WINDOW_NAME LF_N("Abandon"), NULL, hunting);
}

static void
say(
	LfUiWindows *w,
	const gchar *text
){
	HuntsUiState *state;

	state = hunts_ui_state(w->ui);
	if (state == NULL)
		return;
	g_free(state->message);
	state->message = g_strdup(text);
}

static void
board_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	HuntsUiState *state;
	LfHunts *hunts;

	(void)args;
	state = hunts_ui_state(w->ui);
	hunts = hunts_of(w->ui);
	if (state == NULL)
		return;
	if (id == ID_CLOSE) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_HUNT_BOARD);
		return;
	}
	if (hunts == NULL)
		return;
	if (id == ID_PAGE) {
		state->vendor = !state->vendor;
	} else if (state->vendor && id == ID_DIFFICULTY) {
		/* gaps (G10): the armour slot, round the eight */
		lf_hunts_set_vendor_slot(hunts, (LfHuntArmorSlot)(((guint)lf_hunts_get_vendor_slot(hunts) + 1u) %
		                                                    LF_HUNT_ARMOR_SLOT_COUNT));
	} else if (id >= ID_DIFFICULTY && id < ID_DIFFICULTY + 3) {
		state->difficulty = (LfHuntDifficulty)(id - ID_DIFFICULTY);
	} else if (id == ID_RUMOUR) {
		if (lf_hunts_ask_rumour(hunts, &error))
			say(w, LF_N("You ask around about your prey."));
		else
			say(w, error->message);
	} else if (id == ID_ABANDON) {
		if (!lf_hunts_abandon(hunts, &error))
			say(w, error->message);
	} else if (id >= ID_ROW && id < ID_ROW + LF_UI_HUNT_BOARD_ROWS) {
		guint row;

		row = (guint)(id - ID_ROW);
		if (state->vendor) {
			g_autoptr(LfItem) item = NULL;

			if (lf_hunts_vendor_buy(hunts, row, &item, &error)) {
				g_autofree gchar *text = NULL;
				g_autofree gchar *name = item != NULL ? lf_item_get_name(item) : NULL;

				text = item != NULL ? g_strdup_printf(LF_TR("Bought %s."), name)
				                    : g_strdup(LF_N("The lure draws out a new sign of your prey."));
				say(w, text);
			} else {
				say(w, error->message);
			}
		} else if (lf_hunts_accept(hunts, row, state->difficulty, &error) == NULL) {
			say(w, error->message);
		} else {
			say(w, LF_N("The hunt is on. Its first sign is marked on your map."));
		}
	}
	board_refresh(w);
}

static void
board_on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	HuntsUiState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = hunts_ui_state(w->ui);
	if (state != NULL)
		g_clear_pointer(&state->message, g_free);
	/* the tracker repeats the board's status: hidden under it (windows
	 * hold the ticks that would hide it) */
	if (lf_ui_manager_get_frame(w->ui, LF_UI_HUNT_TRACKER_NAME) != NULL)
		lf_ui_frame_hide(lf_ui_manager_get_frame(w->ui, LF_UI_HUNT_TRACKER_NAME));
	board_refresh(w);
	lf_ui_windows_state_unref(w);
}

/* a text line of the panel */
static LfUiFrame *
text_at(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *child;

	child = lf_ui_win_make(w, "FontString", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_win_place(child, x, y, width, LINE_H);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(child, FALSE);
	lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
	return child;
}

/* a button of the panel */
static LfUiFrame *
button_at(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *child;

	child = lf_ui_win_make(w, "Button", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_win_place(child, x, y, width, 10.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(child), text);
	lf_ui_win_on_click(child, w, board_action, id);
	return child;
}

static gboolean
board_build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_HUNT_BOARD_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_HUNT_BOARD_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.07f, 0.05f, 0.03f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = text_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME "Title", 8.0f, 7.0f, 150.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		child = text_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME "Marks", 160.0f, 7.0f, 90.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.75f, 0.55f, 1.0f);
		button_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME "Page", LF_N("Vendor"), 260.0f, 6.0f, 52.0f, ID_PAGE, &local);
		for (i = 0; i < 3 && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sDifficulty%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
			button_at(w, panel, name, lf_hunt_difficulty_get_label((LfHuntDifficulty)i), 8.0f + 66.0f * (gfloat)i,
			          20.0f, 62.0f, ID_DIFFICULTY + (gint)i, &local);
		}
		for (i = 0; i < LF_UI_HUNT_BOARD_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *button = NULL;

			name = g_strdup_printf("%sRow%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
			text_at(w, panel, name, 8.0f, ROW_TOP + ROW_H * (gfloat)i + 1.0f, ROW_TEXT_W, &local);
			button = g_strdup_printf("%sRow%uButton", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
			button_at(w, panel, button, LF_N("Hunt"), 266.0f, ROW_TOP + ROW_H * (gfloat)i, 46.0f, ID_ROW + (gint)i,
			          &local);
		}
		for (i = 0; i < 3 && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sStatus%u", LF_UI_HUNT_BOARD_WINDOW_NAME, i);
			child = text_at(w, panel, name, 8.0f, STATUS_TOP + LINE_H * (gfloat)i, 304.0f, &local);
			if (child != NULL)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.80f, 0.20f, 1.0f);
		}
		child = text_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME "Message", 8.0f, 168.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.85f, 1.0f, 1.0f);
		button_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME "Rumour", LF_N("Rumours"), 8.0f, 184.0f, 60.0f, ID_RUMOUR,
		          &local);
		button_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME LF_N("Abandon"), LF_N("Abandon"), 74.0f, 184.0f, 60.0f, ID_ABANDON,
		          &local);
		button_at(w, panel, LF_UI_HUNT_BOARD_WINDOW_NAME LF_N("Close"), LF_N("Close"), 260.0f, 184.0f, 52.0f, ID_CLOSE,
		          &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_HUNT_BOARD_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the hunt board window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, board_on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_hunts_open_board(
	LfUiManager *ui,
	gboolean     anywhere
){
	LfUiWindows *w;
	LfHunts *hunts;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	hunts = hunts_of(ui);
	if (w == NULL || hunts == NULL || !lf_hunts_is_enabled(hunts))
		return FALSE;
	if (!anywhere && !lf_hunts_board_available(hunts)) {
		lf_ui_hud_add_message(ui, LF_N("There is no hunt board here. Look in a tavern or a guild hall."));
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD)) {
		board_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD);
}

gboolean
lf_ui_hunts_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL || strcmp(action, "hunt-board") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_HUNT_BOARD);
		return TRUE;
	}
	lf_ui_hunts_open_board(ui, FALSE);
	return TRUE;
}

void
lf_ui_hunts_set_difficulty(
	LfUiManager      *ui,
	LfHuntDifficulty  difficulty
){
	HuntsUiState *state;
	LfUiWindows *w;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = hunts_ui_state(ui);
	if (state == NULL)
		return;
	state->difficulty = CLAMP(difficulty, LF_HUNT_DIFFICULTY_NORMAL, LF_HUNT_DIFFICULTY_NIGHTMARE);
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD))
		board_refresh(w);
}

void
lf_ui_hunts_set_vendor(
	LfUiManager *ui,
	gboolean     vendor
){
	HuntsUiState *state;
	LfUiWindows *w;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = hunts_ui_state(ui);
	if (state == NULL)
		return;
	state->vendor = vendor;
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD))
		board_refresh(w);
}

const gchar *
lf_ui_hunts_get_board_line(
	LfUiManager *ui,
	guint        row
){
	HuntsUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = hunts_ui_state(ui);
	if (state == NULL || row >= LF_UI_HUNT_BOARD_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUNT_BOARD))
		return NULL;
	return state->rows[row];
}

/* =========================================================================
 * The tracker
 * ========================================================================= */

static void
tracker_refresh(
	LfUiManager  *ui,
	HuntsUiState *state
){
	g_auto(GStrv) lines = NULL;
	LfUiWindows *w;
	LfUiFrame *tracker;
	LfHunts *hunts;
	gboolean shown;
	guint count;
	guint i;

	w = lf_ui_windows_state_peek(ui);
	tracker = lf_ui_manager_get_frame(ui, LF_UI_HUNT_TRACKER_NAME);
	if (w == NULL || tracker == NULL)
		return;
	hunts = hunts_of(ui);
	lines = hunts != NULL && lf_hunts_is_enabled(hunts) ? lf_hunts_describe(hunts) : NULL;
	count = lines != NULL ? g_strv_length(lines) : 0;
	shown = count > 0 && !lf_ui_windows_any_open(ui);
	for (i = 0; i < LF_UI_HUNT_TRACKER_LINES; i++) {
		LfUiFrame *line;

		g_free(state->tracker[i]);
		state->tracker[i] = shown && i < count ? g_strdup(lines[i]) : NULL;
		line = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sLine%u", LF_UI_HUNT_TRACKER_NAME, i);
		if (line == NULL)
			continue;
		{
			g_autofree gchar *shown = state->tracker[i] != NULL ? fit_line(w, state->tracker[i], TRACKER_W - 4.0f)
			                                                    : NULL;

			lf_ui_font_string_set_text(LF_UI_FONT_STRING(line), shown != NULL ? shown : "");
		}
	}
	if (shown) {
		LfUiFrame *back;

		back = lf_ui_win_get(w, LF_UI_HUNT_TRACKER_NAME "Back", LF_TYPE_UI_TEXTURE);
		if (back != NULL)
			lf_ui_frame_set_size(back, TRACKER_W, TRACKER_LINE_H * (gfloat)MIN(count, LF_UI_HUNT_TRACKER_LINES) +
			                     4.0f);
		lf_ui_frame_show(tracker);
	} else {
		lf_ui_frame_hide(tracker);
	}
}

const gchar *
lf_ui_hunts_get_tracker_line(
	LfUiManager *ui,
	guint        row
){
	HuntsUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = hunts_ui_state(ui);
	if (state == NULL || row >= LF_UI_HUNT_TRACKER_LINES)
		return NULL;
	tracker_refresh(ui, state);
	return state->tracker[row];
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfUiManager *ui;
	HuntsUiState *state;

	ui = LF_UI_MANAGER(user_data);
	state = hunts_ui_state(ui);
	if (state == NULL)
		return FALSE;
	state->tracker_clock -= lf_hook_event_get_double(event, "delta", 0.0);
	if (state->tracker_clock > 0.0)
		return FALSE;
	state->tracker_clock = TRACKER_PERIOD;
	tracker_refresh(ui, state);
	return FALSE;
}

/* =========================================================================
 * The hunt's words
 * ========================================================================= */

static void
on_started(
	LfHunts  *hunts,
	LfPrey   *prey,
	gpointer  user_data
){
	g_autofree gchar *text = NULL;

	(void)hunts;
	text = g_strdup_printf(LF_TR("You take up the hunt for %s (%s)."), lf_prey_get_name(prey),
	                       lf_hunt_difficulty_get_label(lf_prey_get_difficulty(prey)));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

static void
on_sign_found(
	LfHunts        *hunts,
	LfPrey         *prey,
	LfHuntSignKind  kind,
	guint           index,
	const gchar    *text,
	gpointer        user_data
){
	(void)hunts;
	(void)prey;
	(void)kind;
	(void)index;
	lf_ui_hud_add_message_for(LF_UI_MANAGER(user_data), text, 6.0);
}

static void
on_revealed(
	LfHunts  *hunts,
	LfPrey   *prey,
	gpointer  user_data
){
	g_autofree gchar *text = NULL;

	(void)hunts;
	text = g_strdup_printf(LF_TR("You know where %s lairs now. It is marked on your map."), lf_prey_get_name(prey));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

static void
on_tormented(
	LfHunts       *hunts,
	LfPrey        *prey,
	LfHuntTorment  torment,
	const gchar   *text,
	gpointer       user_data
){
	(void)hunts;
	(void)prey;
	(void)torment;
	lf_ui_hud_add_message_for(LF_UI_MANAGER(user_data), text, 6.0);
}

static void
on_ambushed(
	LfHunts  *hunts,
	LfPrey   *prey,
	LfEnemy  *enemy,
	gpointer  user_data
){
	g_autofree gchar *text = NULL;

	(void)hunts;
	(void)enemy;
	text = g_strdup_printf(LF_TR("%s was hunting you! It strikes from behind."), lf_prey_get_name(prey));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

static void
on_stood(
	LfHunts  *hunts,
	LfPrey   *prey,
	LfEnemy  *enemy,
	gpointer  user_data
){
	g_autofree gchar *text = NULL;

	(void)hunts;
	(void)enemy;
	text = g_strdup_printf(LF_TR("%s rises from its lair."), lf_prey_get_name(prey));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

static void
on_ended(
	LfHunts       *hunts,
	LfPrey        *prey,
	LfHuntOutcome  outcome,
	const gchar   *text,
	gpointer       user_data
){
	(void)hunts;
	(void)prey;
	(void)outcome;
	lf_ui_hud_add_message_for(LF_UI_MANAGER(user_data), text, 8.0);
}

/* the board follows the hunts while open */
static void
on_changed(
	LfHunts  *hunts,
	gpointer  user_data
){
	LfUiWindows *w;

	(void)hunts;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	if (w != NULL && lf_ui_windows_is_open(LF_UI_MANAGER(user_data), LF_UI_WINDOW_KIND_HUNT_BOARD))
		board_refresh(w);
}

/*
 * Gaps (G10): a town's bulletin board with the hunters' notices beside the
 * news.  The box offers both: Hunts opens the hunt board (available there,
 * lf_hunts_board_available()), News reads the board as the bulletin boards
 * do (their own box), Leave does nothing.
 */
static void
on_board_answered(
	gint     button_index,
	gpointer user_data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	HuntsUiState *state;
	LfHunts *hunts;
	gfloat centre[3];

	ui = (LfUiManager *)g_weak_ref_get((GWeakRef *)user_data);
	state = ui != NULL ? hunts_ui_state(ui) : NULL;
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	hunts = session != NULL ? lf_hunts_get_for_session(session) : NULL;
	if (hunts == NULL)
		return;
	if (button_index == 0) {
		lf_ui_hunts_open_board(ui, FALSE);
	} else if (button_index == 1 && lf_hunts_get_board_point(hunts, centre) &&
	           lf_bulletin_boards_get_for_session(session) != NULL) {
		lf_bulletin_boards_read(lf_bulletin_boards_get_for_session(session), session, centre, 0.0f);
	}
}

static void
board_weak_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

static void
on_board_requested(
	LfHunts  *hunts,
	gpointer  user_data
){
	static const gchar *const answers[] = { LF_N("Hunts"), LF_N("News"), LF_N("Leave"), NULL };
	const gchar *lines[3];
	GWeakRef *ref;

	(void)hunts;
	lines[0] = LF_TR("The town's board.");
	lines[1] = LF_TR("Beside the news hang the hunters' notices.");
	lines[2] = NULL;
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, user_data);
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), lines, answers, on_board_answered, ref, board_weak_free);
}

/* =========================================================================
 * Install
 * ========================================================================= */

static gboolean
tracker_build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *tracker;
	LfUiFrame *child;
	guint i;

	tracker = lf_ui_win_make(w, "Frame", LF_UI_HUNT_TRACKER_NAME, NULL, &local);
	if (tracker != NULL) {
		lf_ui_frame_set_size(tracker, TRACKER_W, TRACKER_LINE_H * (gfloat)LF_UI_HUNT_TRACKER_LINES);
		lf_ui_frame_set_point(tracker, LF_UI_POINT_RIGHT, NULL, LF_UI_POINT_RIGHT, -4.0f, 6.0f);
		lf_ui_frame_set_strata(tracker, LF_UI_STRATA_LOW);
		lf_ui_frame_set_mouse_enabled(tracker, FALSE);
		child = lf_ui_win_make(w, "Texture", LF_UI_HUNT_TRACKER_NAME "Back", tracker, &local);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, -2.0f, -2.0f);
			lf_ui_frame_set_size(child, TRACKER_W, 4.0f);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.08f, 0.0f, 0.0f, 0.45f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		for (i = 0; i < LF_UI_HUNT_TRACKER_LINES && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("%sLine%u", LF_UI_HUNT_TRACKER_NAME, i);
			child = lf_ui_win_make(w, "FontString", name, tracker, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, 0.0f, TRACKER_LINE_H * (gfloat)i, TRACKER_W - 4.0f, TRACKER_LINE_H);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			/* the prey's line in blood red, the rest pale */
			if (i == 0)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.35f, 0.3f, 1.0f);
			else
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.92f, 0.9f, 0.84f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, 3);
		}
		lf_ui_frame_hide(tracker);
	}
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_ui_hunts_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	HuntsUiState *state;
	LfUiWindows *w;
	LfHunts *hunts;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (hunts_ui_state(ui) != NULL)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "hunts: the windows are not installed");
		return FALSE;
	}
	state = g_new0(HuntsUiState, 1);
	g_weak_ref_init(&state->session, session);
	g_object_set_data_full(G_OBJECT(ui), HUNTS_UI_STATE_KEY, state, hunts_ui_state_free);
	if (!board_build(w, error) || !tracker_build(w, error))
		return FALSE;
	hunts = lf_hunts_get_for_session(session);
	if (hunts != NULL) {
		g_signal_connect_object(hunts, "started", G_CALLBACK(on_started), ui, 0);
		g_signal_connect_object(hunts, "sign-found", G_CALLBACK(on_sign_found), ui, 0);
		g_signal_connect_object(hunts, "revealed", G_CALLBACK(on_revealed), ui, 0);
		g_signal_connect_object(hunts, "tormented", G_CALLBACK(on_tormented), ui, 0);
		g_signal_connect_object(hunts, "ambushed", G_CALLBACK(on_ambushed), ui, 0);
		g_signal_connect_object(hunts, "stood", G_CALLBACK(on_stood), ui, 0);
		g_signal_connect_object(hunts, "ended", G_CALLBACK(on_ended), ui, 0);
		g_signal_connect_object(hunts, "changed", G_CALLBACK(on_changed), ui, 0);
		g_signal_connect_object(hunts, "board-requested", G_CALLBACK(on_board_requested), ui, 0);
	}
	if (lf_session_get_hooks(session) != NULL) {
		state->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		state->update_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_PRE_UPDATE, "ui-hunts", on_pre_update,
		                                            ui, NULL, 0);
	}
	return TRUE;
}
