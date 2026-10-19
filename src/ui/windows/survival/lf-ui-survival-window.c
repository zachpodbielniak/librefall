/*
 * lf-ui-survival-window.c - the survival pack page
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M13 U13.7 / U13.10).  The survival pack had only keys (eat
 * or drink, camp, campfire) and the HUD's five bars; this page shows it.
 * Laid out like the law page (lf-ui-law-window.c): a dark 320x200
 * panel, the title, 16 lines, a status line and the buttons.  The
 * provisions stay survival's own pack (LfSurvival's counts, saved in its
 * section), not inventory items: docs/survival/survival.org says why.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "survival/lf-survival-private.h"

#include <string.h>

#define SURVIVAL_WINDOW_STATE_KEY "lf-ui-survival-window"

#define LINE_TOP   (20.0f)
#define LINE_H     (9.0f)
#define BUTTON_H   (10.0f)
#define BUTTON_Y   (183.0f)

/* the rows above the pack: five needs, the temperature, the heading */
#define HEAD_ROWS  (7u)
#define PACK_ROWS  (LF_UI_SURVIVAL_WINDOW_ROWS - HEAD_ROWS)

/* the hours a camp from the page sleeps (the camp key's) */
#define CAMP_HOURS (8)

enum {
	ACT_ITEM,
	ACT_USE,
	ACT_DRINK,
	ACT_FIRE,
	ACT_CAMP,
	ACT_CLOSE
};

typedef struct {
	GStrv  lines;    /* LF_UI_SURVIVAL_WINDOW_ROWS rows, "" empty */
	GStrv  pack;     /* the provisions held, the table's order */
	guint  chosen;   /* index into pack */
	gchar *status;
} SurvivalState;

static void
survival_state_free(gpointer data)
{
	SurvivalState *state;

	state = (SurvivalState *)data;
	g_strfreev(state->lines);
	g_strfreev(state->pack);
	g_free(state->status);
	g_free(state);
}

static SurvivalState *
survival_state(LfUiManager *ui)
{
	return (SurvivalState *)g_object_get_data(G_OBJECT(ui), SURVIVAL_WINDOW_STATE_KEY);
}

static void
set_status(
	SurvivalState *state,
	const gchar   *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

static guint
pack_count(SurvivalState *state)
{
	return state->pack != NULL ? g_strv_length(state->pack) : 0;
}

/* the session's survival, or NULL (borrowed; @out_session keeps the session) */
static LfSurvival *
survival_of(
	LfUiWindows  *w,
	LfSession   **out_session
){
	LfSession *session;

	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	*out_session = session;
	return session != NULL ? lf_survival_get_for_session(session) : NULL;
}

/* --- the lines --- */

/* the pack's provisions held (count > 0), in the table's order */
static GStrv
held_provisions(LfSurvival *survival)
{
	g_auto(GStrv) all = NULL;
	GStrvBuilder *builder;
	GStrv out;
	guint i;

	all = lf_survival_get_provisions(survival);
	builder = g_strv_builder_new();
	for (i = 0; all != NULL && all[i] != NULL; i++)
		if (lf_survival_get_count(survival, all[i]) > 0)
			g_strv_builder_add(builder, all[i]);
	out = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return out;
}

/* one need's row: "Hunger: peckish (300)" */
static gchar *
need_line(
	LfSurvival     *survival,
	LfSurvivalNeed  need
){
	static const gchar *const names[] = { "Hunger", "Thirst", "Sleep", "Wetness", "Temperature" };
	const gchar *stage;

	stage = lf_survival_stage_nick(need, lf_survival_get_stage(survival, need));
	return g_strdup_printf("%s: %s (%.0f)", names[need], stage != NULL ? stage : "-",
	                       lf_survival_get_value(survival, need));
}

/* the temperature row: the world's reading, the clothes and the fires */
static gchar *
temperature_line(LfSurvival *survival)
{
	LfSurvivalEnv env;

	if (!lf_survival_sample_env(survival, &env))
		return g_strdup("Outside: unknown");
	return g_strdup_printf("Outside %.0f, clothes %+.0f, fires %+.0f",
	                       lf_survival_get_natural_temperature(survival, &env), env.warmth, env.fire);
}

/* a provision's row: "Travel Rations x3 (food)", "> " when chosen */
static gchar *
pack_line(
	LfSurvival  *survival,
	const gchar *id,
	gboolean     chosen
){
	const LfSvItem *item;

	item = lf_sv_data_find_item(lf_survival_get_data(survival), id);
	return g_strdup_printf("%s%s x%d (%s)", chosen ? "> " : "  ", lf_survival_get_provision_name(survival, id),
	                       lf_survival_get_count(survival, id), item != NULL ? lf_sv_kind_nick(item->kind) : "?");
}

static void
build_lines(
	SurvivalState *state,
	LfSurvival    *survival
){
	GStrvBuilder *builder;
	guint first;
	guint n;
	guint i;

	g_strfreev(state->pack);
	state->pack = held_provisions(survival);
	n = pack_count(state);
	state->chosen = n > 0 ? MIN(state->chosen, n - 1) : 0;

	builder = g_strv_builder_new();
	for (i = 0; i < LF_SURVIVAL_NEED_COUNT; i++)
		g_strv_builder_take(builder, need_line(survival, (LfSurvivalNeed)i));
	g_strv_builder_take(builder, temperature_line(survival));
	g_strv_builder_take(builder, g_strdup_printf("The pack, %.1f kg:", lf_survival_get_pack_weight(survival)));
	/* the provisions, scrolled so the chosen one shows */
	first = state->chosen >= PACK_ROWS ? state->chosen - PACK_ROWS + 1 : 0;
	for (i = 0; i < PACK_ROWS; i++) {
		if (first + i < n)
			g_strv_builder_take(builder, pack_line(survival, state->pack[first + i], first + i == state->chosen));
		else if (i == 0)
			g_strv_builder_add(builder, "  Nothing.");
		else
			g_strv_builder_add(builder, "");
	}
	g_strfreev(state->lines);
	state->lines = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	SurvivalState *state;
	LfSurvival *survival;
	guint row;

	state = survival_state(w->ui);
	survival = survival_of(w, &session);
	if (state == NULL || survival == NULL)
		return;
	build_lines(state, survival);
	lf_ui_win_set_text(w, LF_UI_SURVIVAL_WINDOW_NAME "Title", "Survival");
	for (row = 0; row < LF_UI_SURVIVAL_WINDOW_ROWS; row++) {
		g_autofree gchar *name = g_strdup_printf("%sLine%u", LF_UI_SURVIVAL_WINDOW_NAME, row);

		lf_ui_win_set_text(w, name, state->lines[row]);
	}
	lf_ui_win_set_text(w, LF_UI_SURVIVAL_WINDOW_NAME "Status", state->status != NULL ? state->status : "");
	lf_ui_win_set_shown(w, LF_UI_SURVIVAL_WINDOW_NAME "Item", pack_count(state) > 1);
	lf_ui_win_set_shown(w, LF_UI_SURVIVAL_WINDOW_NAME "Use", pack_count(state) > 0);
}

/* --- the buttons --- */

/* the chosen provision used as its kind is used */
static gboolean
use_chosen(
	LfUiWindows    *w,
	SurvivalState  *state,
	LfSurvival     *survival,
	GError        **error
){
	g_autofree gchar *text = NULL;
	const LfSvItem *item;
	const gchar *id;
	const gchar *name;

	if (pack_count(state) == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Your pack is empty.");
		return FALSE;
	}
	id = state->pack[state->chosen];
	name = lf_survival_get_provision_name(survival, id);
	item = lf_sv_data_find_item(lf_survival_get_data(survival), id);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "survival: no provision \"%s\"", id);
		return FALSE;
	}
	switch (item->kind) {
	case LF_SV_KIND_FOOD:
	case LF_SV_KIND_WATER:
		if (!lf_survival_eat(survival, id, error))
			return FALSE;
		text = item->kind == LF_SV_KIND_WATER ? g_strdup("You drink.") : g_strdup_printf("You eat the %s.", name);
		break;
	case LF_SV_KIND_SKIN:
		if (!lf_survival_drink(survival, error))
			return FALSE;
		text = g_strdup("You drink.");
		break;
	case LF_SV_KIND_FUEL:
	case LF_SV_KIND_TINDER:
		if (!lf_survival_place_campfire(survival, error))
			return FALSE;
		text = g_strdup("You light a campfire.");
		break;
	case LF_SV_KIND_CAMP:
		if (!lf_survival_camp(survival, CAMP_HOURS, error))
			return FALSE;
		/* the rest window takes over, as from the camp key */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SURVIVAL);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_REST);
		return TRUE;
	case LF_SV_KIND_REST:
		text = g_strdup_printf("The %s is drunk when you sleep (survival.auto-consume).", name);
		break;
	case LF_SV_KIND_MEAL:
	case LF_SV_KIND_DRINK:
	default:
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That is a tavern's.");
		return FALSE;
	}
	set_status(state, text);
	return TRUE;
}

static void
survival_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	SurvivalState *state;
	LfSurvival *survival;
	gboolean done;

	(void)args;
	state = survival_state(w->ui);
	survival = survival_of(w, &session);
	if (state == NULL || survival == NULL)
		return;

	done = FALSE;
	switch (id) {
	case ACT_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SURVIVAL);
		return;
	case ACT_ITEM:
		if (pack_count(state) > 0)
			state->chosen = (state->chosen + 1) % pack_count(state);
		set_status(state, NULL);
		done = TRUE;
		break;
	case ACT_USE:
		done = use_chosen(w, state, survival, &error);
		/* a camp closed the page */
		if (done && !lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_SURVIVAL))
			return;
		break;
	case ACT_DRINK:
		done = lf_survival_drink(survival, &error);
		if (done)
			set_status(state, "You drink.");
		break;
	case ACT_FIRE:
		done = lf_survival_place_campfire(survival, &error);
		if (done)
			set_status(state, "You light a campfire.");
		break;
	case ACT_CAMP:
		done = lf_survival_camp(survival, CAMP_HOURS, &error);
		if (done) {
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SURVIVAL);
			lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_REST);
			return;
		}
		break;
	default:
		break;
	}
	if (!done && error != NULL)
		set_status(state, error->message);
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

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, BUTTON_Y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, survival_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        y,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, 8.0f, y, 304.0f, LINE_H);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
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
	guint row;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_SURVIVAL_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_SURVIVAL_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.06f, 0.07f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = label(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Title", 6.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (row = 0; row < LF_UI_SURVIVAL_WINDOW_ROWS && local == NULL; row++) {
			g_autofree gchar *name = g_strdup_printf("%sLine%u", LF_UI_SURVIVAL_WINDOW_NAME, row);

			child = label(w, panel, name, LINE_TOP + LINE_H * (gfloat)row, &local);
			/* the pack's heading stands out like the title */
			if (child != NULL && row == HEAD_ROWS - 1)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.9f, 0.78f, 0.45f, 1.0f);
		}
		child = label(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Status", 170.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Item", "Item", 8.0f, 34.0f, ACT_ITEM, &local);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Use", "Use", 46.0f, 30.0f, ACT_USE, &local);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Drink", "Drink", 80.0f, 36.0f, ACT_DRINK, &local);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Fire", "Fire", 120.0f, 30.0f, ACT_FIRE, &local);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Camp", "Camp", 154.0f, 34.0f, ACT_CAMP, &local);
		button(w, panel, LF_UI_SURVIVAL_WINDOW_NAME "Close", "Close", 272.0f, 40.0f, ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_SURVIVAL_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the survival page was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

gboolean
lf_ui_survival_window_open(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	SurvivalState *state;
	LfSurvival *survival;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	survival = survival_of(w, &session);
	if (survival == NULL || !lf_survival_is_enabled(survival))
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_SURVIVAL_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("survival page: %s", error->message);
		return FALSE;
	}
	state = survival_state(ui);
	if (state == NULL) {
		state = g_new0(SurvivalState, 1);
		g_object_set_data_full(G_OBJECT(ui), SURVIVAL_WINDOW_STATE_KEY, state, survival_state_free);
	}
	state->chosen = 0;
	set_status(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SURVIVAL);
}

gboolean
lf_ui_survival_window_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "survival-pack") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SURVIVAL);
		return TRUE;
	}
	return lf_ui_survival_window_open(ui);
}

gboolean
lf_ui_survival_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL))
		return FALSE;
	full = g_strconcat(LF_UI_SURVIVAL_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_survival_window_get_line(
	LfUiManager *ui,
	guint        row
){
	SurvivalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = survival_state(ui);
	if (state == NULL || state->lines == NULL || row >= LF_UI_SURVIVAL_WINDOW_ROWS ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL) || state->lines[row][0] == '\0')
		return NULL;
	return g_strdup(state->lines[row]);
}

const gchar *
lf_ui_survival_window_get_chosen(LfUiManager *ui)
{
	SurvivalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = survival_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL) || pack_count(state) == 0)
		return NULL;
	return state->pack[state->chosen];
}

const gchar *
lf_ui_survival_window_get_status(LfUiManager *ui)
{
	SurvivalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = survival_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SURVIVAL))
		return NULL;
	return state->status;
}
