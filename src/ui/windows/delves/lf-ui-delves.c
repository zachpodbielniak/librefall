/*
 * lf-ui-delves.c - the delve window: the delves near, the tier, the
 *                  week's affixes, the companion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org, "The delve window").  Frames:
 *
 *   DelvesWindow              the root (dim layer, 320x200 panel)
 *   DelvesWindowLine0 .. 13   the text lines (lf_ui_delves_get_line())
 *   DelvesWindowSite0 .. 7    the delves (click: select)
 *   DelvesWindowTierDown/Up   the tier
 *   DelvesWindowRole          the companion's role (click: the next)
 *   DelvesWindowEnter         start the run
 *   DelvesWindowClose         close
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define DELVES_UI_STATE_KEY "lf-ui-delves"
#define LINE_H              (10.0f)
#define SITE_TOP            (30.0f)
#define RIGHT_X             (206.0f)

/* the lines (LF_UI_DELVES_ROWS) */
enum {
	LINE_WEEK = 0,
	LINE_SITES = 1,                                    /* .. LINE_SITES + 7 */
	LINE_TIER = LINE_SITES + LF_DELVES_BOARD_SIZE,
	LINE_AFFIXES,
	LINE_COMPANION,
	LINE_TALENTS,
	LINE_STATUS
};

/* the clickable parts */
enum {
	ACTION_SITE = 0,      /* + index */
	ACTION_TIER_DOWN = 100,
	ACTION_TIER_UP,
	ACTION_ROLE,
	ACTION_ENTER,
	ACTION_CLOSE
};

typedef struct {
	GPtrArray *sites;                    /* LfDelveSite, the board */
	guint      selected;
	gint       tier;
	gchar     *status;
	gchar     *lines[LF_UI_DELVES_ROWS];
} DelvesUiState;

static void
delves_ui_state_free(gpointer data)
{
	DelvesUiState *state;
	guint i;

	state = (DelvesUiState *)data;
	g_clear_pointer(&state->sites, g_ptr_array_unref);
	g_free(state->status);
	for (i = 0; i < LF_UI_DELVES_ROWS; i++)
		g_free(state->lines[i]);
	g_free(state);
}

static DelvesUiState *
delves_ui_state(LfUiManager *ui)
{
	DelvesUiState *state;

	state = (DelvesUiState *)g_object_get_data(G_OBJECT(ui), DELVES_UI_STATE_KEY);
	if (state == NULL) {
		state = g_new0(DelvesUiState, 1);
		state->tier = 1;
		g_object_set_data_full(G_OBJECT(ui), DELVES_UI_STATE_KEY, state, delves_ui_state_free);
	}
	return state;
}

static LfDelves *
delves_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_delves_get_for_session(session) : NULL;
}

/* the highest open tier */
static gint
highest_open(LfDelves *delves)
{
	gint tier;

	tier = LF_DELVE_MAX_TIER;
	while (tier > LF_DELVE_MIN_TIER && !lf_delve_tier_is_open(tier, lf_delves_get_best_tier(delves)))
		tier--;
	return tier;
}

/* =========================================================================
 * The lines
 * ========================================================================= */

static void
set_line(
	DelvesUiState *state,
	guint          row,
	gchar         *text
){
	g_free(state->lines[row]);
	state->lines[row] = text;
}

static void
refresh(LfUiWindows *w)
{
	DelvesUiState *state;
	LfDelveCompanionStats stats;
	LfDelveTier row;
	LfDelves *delves;
	guint affixes;
	guint i;

	state = delves_ui_state(w->ui);
	delves = delves_of(w);
	if (delves == NULL)
		return;

	/* --- the week, keys, the journey --- */
	{
		g_autofree gchar *week = NULL;
		GString *names;
		gint a;

		affixes = lf_delves_get_week_affixes(delves);
		names = g_string_new(NULL);
		for (a = 0; a < LF_DELVE_AFFIX_COUNT; a++)
			if ((affixes & (1u << a)) != 0)
				g_string_append_printf(names, "%s%s", names->len > 0 ? ", " : "",
				                       lf_delve_affix_get_name((LfDelveAffix)a));
		week = g_string_free(names, FALSE);
		set_line(state, LINE_WEEK, g_strdup_printf(LF_TR("Week %u: %s   Keys %d   Journey %d"),
		         lf_delves_get_week(delves), week[0] != '\0' ? week : LF_TR("no affixes"),
		         lf_delves_get_keys(delves), lf_delves_get_journey_level(delves)));
	}

	/* --- the delves --- */
	for (i = 0; i < LF_DELVES_BOARD_SIZE; i++) {
		const LfDelveSite *site;

		site = state->sites != NULL && i < state->sites->len
		       ? (const LfDelveSite *)g_ptr_array_index(state->sites, i) : NULL;
		set_line(state, LINE_SITES + i, site == NULL ? NULL :
		         g_strdup_printf("%s%s%s", i == state->selected ? "> " : "  ", site->name,
		                         site->bountiful ? LF_TR(" (bountiful)") : ""));
	}
	if (state->sites == NULL || state->sites->len == 0)
		set_line(state, LINE_SITES, g_strdup(LF_TR("No delves in this region.")));

	/* --- the tier and its affixes --- */
	lf_delve_tier_get(state->tier, &row);
	set_line(state, LINE_TIER, g_strdup_printf(LF_TR("Tier %d: foes +%d levels, %s rewards%s"), state->tier,
	         row.level_offset, lf_item_tier_get_label(row.reward_tier),
	         lf_delve_tier_needs_key(state->tier) ? LF_TR(" (costs a key)") : ""));
	affixes = lf_delves_affixes_for_tier(delves, state->tier);
	{
		GString *names;
		gint affixes_listed;
		gint a;

		affixes_listed = 0;
		names = g_string_new(LF_TR("Affixes: "));
		for (a = 0; a < LF_DELVE_AFFIX_COUNT; a++)
			if ((affixes & (1u << a)) != 0)
				g_string_append_printf(names, "%s%s", affixes_listed++ > 0 ? ", " : "",
				                       lf_delve_affix_get_name((LfDelveAffix)a));
		if (affixes == 0)
			g_string_append(names, LF_TR("none"));
		set_line(state, LINE_AFFIXES, g_string_free(names, FALSE));
	}

	/* --- the companion --- */
	lf_delves_get_companion_stats(delves, &stats);
	set_line(state, LINE_COMPANION, g_strdup_printf(LF_TR("Companion: %s, level %d"),
	         lf_enum_to_nick(LF_TYPE_DELVE_ROLE, (gint)lf_delves_get_companion_role(delves)), stats.level));
	set_line(state, LINE_TALENTS, g_strdup_printf(LF_TR("Talent points: %d free"),
	         lf_delves_get_free_talent_points(delves)));
	set_line(state, LINE_STATUS, g_strdup(state->status));

	/* --- onto the frames --- */
	for (i = 0; i < LF_UI_DELVES_ROWS; i++) {
		LfUiFrame *frame;

		frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sLine%u", LF_UI_DELVES_WINDOW_NAME, i);
		if (frame == NULL)
			continue;
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), state->lines[i]);
		if (i >= LINE_SITES && i < LINE_SITES + LF_DELVES_BOARD_SIZE && state->sites != NULL &&
		    i - LINE_SITES < state->sites->len &&
		    ((const LfDelveSite *)g_ptr_array_index(state->sites, i - LINE_SITES))->bountiful)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.98f, 0.82f, 0.3f, 1.0f);
		else
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.9f, 0.9f, 0.9f, 1.0f);
	}
	{
		LfUiFrame *role;

		role = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sRole", LF_UI_DELVES_WINDOW_NAME);
		if (role != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(role),
			                      lf_enum_to_nick(LF_TYPE_DELVE_ROLE, (gint)lf_delves_get_companion_role(delves)));
	}
}

/* =========================================================================
 * Actions
 * ========================================================================= */

static gboolean
enter_selected(LfUiWindows *w)
{
	g_autoptr(GError) error = NULL;
	DelvesUiState *state;
	const LfDelveSite *site;
	LfDelves *delves;

	state = delves_ui_state(w->ui);
	delves = delves_of(w);
	if (delves == NULL || state->sites == NULL || state->selected >= state->sites->len)
		return FALSE;
	site = (const LfDelveSite *)g_ptr_array_index(state->sites, state->selected);
	if (!lf_delves_start(delves, site->region, site->location, state->tier, 1, &error)) {
		g_free(state->status);
		state->status = g_strdup(error->message);
		refresh(w);
		return FALSE;
	}
	g_clear_pointer(&state->status, g_free);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DELVES);
	return TRUE;
}

static void
on_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	DelvesUiState *state;
	LfDelves *delves;

	(void)args;
	state = delves_ui_state(w->ui);
	delves = delves_of(w);
	if (delves == NULL)
		return;
	switch (id) {
	case ACTION_TIER_DOWN:
		lf_ui_delves_set_tier(w->ui, state->tier - 1);
		return;
	case ACTION_TIER_UP:
		lf_ui_delves_set_tier(w->ui, state->tier + 1);
		return;
	case ACTION_ROLE:
		lf_delves_set_companion_role(delves, (LfDelveRole)(((gint)lf_delves_get_companion_role(delves) + 1) % 3));
		break;
	case ACTION_ENTER:
		enter_selected(w);
		return;
	case ACTION_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_DELVES);
		return;
	default:
		if (id >= ACTION_SITE && id < ACTION_SITE + LF_DELVES_BOARD_SIZE)
			lf_ui_delves_select(w->ui, (guint)(id - ACTION_SITE));
		return;
	}
	refresh(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	DelvesUiState *state;
	LfDelves *delves;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = delves_ui_state(w->ui);
	delves = delves_of(w);
	if (delves != NULL) {
		g_clear_pointer(&state->sites, g_ptr_array_unref);
		state->sites = lf_delves_list_sites(delves);
		state->selected = 0;
		state->tier = highest_open(delves);
		g_clear_pointer(&state->status, g_free);
	}
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* =========================================================================
 * Building
 * ========================================================================= */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	const gchar  *suffix,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *child;

	name = g_strdup_printf("%s%s", LF_UI_DELVES_WINDOW_NAME, suffix);
	child = lf_ui_win_make(w, "Button", name, panel, error);
	if (child == NULL)
		return NULL;
	lf_ui_win_place(child, x, y, width, LINE_H);
	lf_ui_button_set_text(LF_UI_BUTTON(child), text);
	lf_ui_win_on_click(child, w, on_action, id);
	return child;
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
	root = lf_ui_win_make_root(w, LF_UI_DELVES_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_DELVES_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.05f, 0.05f, 0.07f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_DELVES_WINDOW_NAME "Title", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 6.0f, 304.0f, 9.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_TR("Delves"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}

		/* the lines: the week on top, the delves on the left, the run's
		 * choices on the right, the status at the bottom */
		for (i = 0; i < LF_UI_DELVES_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;
			gfloat x;
			gfloat y;
			gfloat width;

			name = g_strdup_printf("%sLine%u", LF_UI_DELVES_WINDOW_NAME, i);
			child = lf_ui_win_make(w, "FontString", name, panel, &local);
			if (child == NULL)
				break;
			if (i == LINE_WEEK) {
				x = 8.0f; y = 17.0f; width = 304.0f;
			} else if (i < LINE_TIER) {
				x = 10.0f; y = SITE_TOP + LINE_H * (gfloat)(i - LINE_SITES); width = 190.0f;
			} else if (i == LINE_STATUS) {
				x = 8.0f; y = 174.0f; width = 304.0f;
			} else {
				x = 8.0f; y = SITE_TOP + LINE_H * (gfloat)(LF_DELVES_BOARD_SIZE + 1 + (i - LINE_TIER));
				width = 304.0f;
			}
			lf_ui_win_place(child, x, y, width, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		/* the delves' click areas under their lines */
		for (i = 0; i < LF_DELVES_BOARD_SIZE && local == NULL; i++) {
			g_autofree gchar *suffix = NULL;

			suffix = g_strdup_printf("Site%u", i);
			child = button(w, panel, suffix, "", 8.0f, SITE_TOP + LINE_H * (gfloat)i, 194.0f,
			               ACTION_SITE + (gint)i, &local);
			if (child != NULL)
				lf_ui_frame_set_alpha(child, 0.25f);
		}
		if (local == NULL)
			button(w, panel, "TierDown", LF_TR("Tier -"), RIGHT_X, SITE_TOP, 50.0f, ACTION_TIER_DOWN, &local);
		if (local == NULL)
			button(w, panel, "TierUp", LF_TR("Tier +"), RIGHT_X + 54.0f, SITE_TOP, 50.0f, ACTION_TIER_UP, &local);
		if (local == NULL)
			button(w, panel, "Role", "damage", RIGHT_X, SITE_TOP + 14.0f, 104.0f, ACTION_ROLE, &local);
		if (local == NULL)
			button(w, panel, LF_TR("Enter"), LF_TR("Enter"), RIGHT_X, SITE_TOP + 28.0f, 104.0f, ACTION_ENTER, &local);
		if (local == NULL)
			button(w, panel, LF_TR("Close"), LF_TR("Close"), 260.0f, 186.0f, 52.0f, ACTION_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_DELVES_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the delve window was not built");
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
lf_ui_delves_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LfDelves *delves;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	delves = w != NULL ? delves_of(w) : NULL;
	if (delves == NULL || !lf_delves_is_enabled(delves))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_DELVES_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("delve window: %s", error->message);
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DELVES)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_DELVES);
}

gboolean
lf_ui_delves_select(
	LfUiManager *ui,
	guint        index
){
	DelvesUiState *state;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = delves_ui_state(ui);
	if (state->sites == NULL || index >= state->sites->len)
		return FALSE;
	state->selected = index;
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL)
		refresh(w);
	return TRUE;
}

gint
lf_ui_delves_set_tier(
	LfUiManager *ui,
	gint         tier
){
	DelvesUiState *state;
	LfUiWindows *w;
	LfDelves *delves;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 1);

	state = delves_ui_state(ui);
	w = lf_ui_windows_state_peek(ui);
	delves = w != NULL ? delves_of(w) : NULL;
	state->tier = CLAMP(tier, LF_DELVE_MIN_TIER, delves != NULL ? highest_open(delves) : LF_DELVE_FREE_TIERS);
	if (w != NULL)
		refresh(w);
	return state->tier;
}

gboolean
lf_ui_delves_enter(LfUiManager *ui)
{
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	return w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DELVES) && enter_selected(w);
}

const gchar *
lf_ui_delves_get_line(
	LfUiManager *ui,
	guint        row
){
	DelvesUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (row >= LF_UI_DELVES_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DELVES))
		return NULL;
	state = delves_ui_state(ui);
	return state->lines[row];
}

gboolean
lf_ui_delves_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	LfUiWindows *w;
	LfDelves *delves;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL || strcmp(action, "delve-board") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_DELVES)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_DELVES);
		return TRUE;
	}
	w = lf_ui_windows_state_peek(ui);
	delves = w != NULL ? delves_of(w) : NULL;
	if (delves == NULL || !lf_delves_is_enabled(delves))
		return FALSE;
	if (!lf_delves_board_available(delves)) {
		g_autoptr(LfSession) session = NULL;

		session = lf_ui_windows_get_session(w);
		if (session != NULL)
			lf_session_post_message(session, LF_TR("There is no delve board here."));
		return TRUE;
	}
	return lf_ui_delves_open(ui);
}
