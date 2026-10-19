/*
 * lf-ui-survival.c - the survival indicators on the HUD (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The frame tree HudSurvival: a dark plate with five columns, each a
 * letter over a thin bar (hunger F, thirst D, sleep R, wetness W, the
 * felt temperature T).  A bar fills toward its need's last stage and
 * takes the stage's colour (green, yellow, orange, red; the temperature
 * blue toward cold and red toward heat).  The M8 HUD layout places the
 * frame (the piece "survival"); the indicators are refreshed on every
 * drawn frame (LF_HOOK_DRAW_HUD) and hidden while survival or
 * survival.hud is off.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "survival/lf-survival-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define SURVIVAL_UI_STATE_KEY "lf-ui-survival"
#define HUD_W                 (66.0f)
#define HUD_H                 (28.0f)
#define COLUMN_W              (13.0f)
#define BAR_W                 (5.0f)
#define BAR_TOP               (11.0f)
#define BAR_H                 (14.0f)

/* the columns: the need and its letter */
static const struct {
	LfSurvivalNeed  need;
	const gchar    *letter;
} columns[LF_SURVIVAL_NEED_COUNT] = {
	{ LF_SURVIVAL_NEED_HUNGER, "F" },
	{ LF_SURVIVAL_NEED_THIRST, "D" },
	{ LF_SURVIVAL_NEED_SLEEP, "R" },
	{ LF_SURVIVAL_NEED_WETNESS, "W" },
	{ LF_SURVIVAL_NEED_TEMPERATURE, "T" }
};

typedef struct {
	GWeakRef   session;
	LfHookBus *hooks;      /* owned, nullable */
	guint      draw_id;
	gchar     *hud;        /* the last refresh as text, NULL hidden */
} SurvivalUiState;

static void
survival_ui_state_free(gpointer data)
{
	SurvivalUiState *state;

	state = (SurvivalUiState *)data;
	if (state->hooks != NULL && state->draw_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->draw_id);
	g_clear_object(&state->hooks);
	g_weak_ref_clear(&state->session);
	g_free(state->hud);
	g_free(state);
}

static SurvivalUiState *
survival_ui_state(LfUiManager *ui)
{
	return (SurvivalUiState *)g_object_get_data(G_OBJECT(ui), SURVIVAL_UI_STATE_KEY);
}

/* the stage's colour: green, yellow, orange, red */
static void
stage_color(
	gint    level,
	gfloat *rgb
){
	static const gfloat colors[4][3] = {
		{ 0.35f, 0.75f, 0.35f }, { 0.90f, 0.82f, 0.30f }, { 0.95f, 0.55f, 0.15f }, { 0.90f, 0.20f, 0.15f }
	};

	level = CLAMP(level, 0, 3);
	memcpy(rgb, colors[level], sizeof(colors[level]));
}

/* the temperature's colour: blue toward cold, the stages toward heat */
static void
temperature_color(
	gint    stage,
	gfloat *rgb
){
	static const gfloat cold[3][3] = {
		{ 0.55f, 0.75f, 0.95f }, { 0.35f, 0.55f, 1.00f }, { 0.20f, 0.30f, 1.00f }
	};

	if (stage >= 0) {
		stage_color(stage, rgb);
		return;
	}
	memcpy(rgb, cold[MIN(-stage, 3) - 1], sizeof(cold[0]));
}

/* how full a need's bar is, 0 .. 1, toward its last stage */
static gdouble
fullness(
	LfSurvival     *survival,
	LfSurvivalNeed  need
){
	const LfSvData *d;
	gdouble value;
	gdouble top;
	gint last;

	value = fabs(lf_survival_get_value(survival, need));
	/* the edge of the need's last stage */
	d = lf_survival_get_data(survival);
	switch (need) {
	case LF_SURVIVAL_NEED_HUNGER:
		top = d->hunger_stages[2];
		break;
	case LF_SURVIVAL_NEED_THIRST:
		top = d->thirst_stages[2];
		break;
	case LF_SURVIVAL_NEED_SLEEP:
		top = d->sleep_stages[2];
		break;
	case LF_SURVIVAL_NEED_WETNESS:
		top = d->wetness_stages[3];
		break;
	case LF_SURVIVAL_NEED_TEMPERATURE:
	default:
		top = d->bands[2];
		break;
	}
	last = lf_survival_get_stage(survival, need);
	/* a need at its last stage is full whatever the table's numbers */
	if ((need == LF_SURVIVAL_NEED_WETNESS && last >= 4) || (need != LF_SURVIVAL_NEED_WETNESS && abs(last) >= 3))
		return 1.0;
	return CLAMP(value / top, 0.0, 1.0);
}

void
lf_ui_survival_refresh(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	SurvivalUiState *state;
	LfUiWindows *w;
	LfSurvival *survival;
	LfConfig *config;
	GString *text;
	gboolean shown;
	gboolean hud;
	guint i;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = survival_ui_state(ui);
	w = lf_ui_windows_state_peek(ui);
	if (state == NULL || w == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	survival = session != NULL ? lf_survival_get_for_session(session) : NULL;
	config = session != NULL ? lf_session_get_config(session) : NULL;
	hud = TRUE;
	if (config != NULL)
		g_object_get(config, "survival-hud", &hud, NULL);
	shown = survival != NULL && hud && lf_survival_is_enabled(survival);
	lf_ui_win_set_shown(w, LF_UI_SURVIVAL_HUD_NAME, shown);
	g_clear_pointer(&state->hud, g_free);
	if (!shown)
		return;

	text = g_string_new(NULL);
	for (i = 0; i < LF_SURVIVAL_NEED_COUNT; i++) {
		LfUiFrame *fill;
		gfloat rgb[3];
		gfloat height;
		gint stage;

		stage = lf_survival_get_stage(survival, columns[i].need);
		if (columns[i].need == LF_SURVIVAL_NEED_TEMPERATURE)
			temperature_color(stage, rgb);
		else if (columns[i].need == LF_SURVIVAL_NEED_WETNESS)
			stage_color(stage <= 1 ? 0 : stage - 1, rgb);
		else
			stage_color(stage, rgb);
		/* a sliver always shows, so an empty bar still reads */
		height = MAX(1.0f, (gfloat)(fullness(survival, columns[i].need) * BAR_H));
		fill = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, LF_UI_SURVIVAL_HUD_NAME "Fill%u", i);
		if (fill != NULL) {
			lf_ui_texture_set_color(LF_UI_TEXTURE(fill), rgb[0], rgb[1], rgb[2], 0.95f);
			lf_ui_win_place(fill, (gfloat)i * COLUMN_W + (COLUMN_W - BAR_W) / 2.0f + 1.0f,
			                BAR_TOP + BAR_H - height, BAR_W, height);
		}
		g_string_append_printf(text, "%s%s%d", i > 0 ? " " : "", columns[i].letter, stage);
	}
	state->hud = g_string_free(text, FALSE);
}

const gchar *
lf_ui_survival_get_hud(LfUiManager *ui)
{
	SurvivalUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = survival_ui_state(ui);
	return state != NULL ? state->hud : NULL;
}

static gboolean
on_draw_hud(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_ui_survival_refresh(LF_UI_MANAGER(user_data));
	return FALSE;
}

/* a frame that never takes the mouse */
static LfUiFrame *
make(
	LfUiWindows  *w,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, type, name, parent, error);
	if (frame != NULL)
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

gboolean
lf_ui_survival_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	SurvivalUiState *state;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *child;
	LfHud *hud;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (survival_ui_state(ui) != NULL)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "survival: the windows are not installed");
		return FALSE;
	}

	/* --- the plate: bottom left, above the vitals (the layout places it) --- */
	root = make(w, "Frame", LF_UI_SURVIVAL_HUD_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_point(root, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 4.0f, -60.0f);
		lf_ui_frame_set_size(root, HUD_W, HUD_H);
		child = make(w, "Texture", LF_UI_SURVIVAL_HUD_NAME "Back", root, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 0.55f);
		}
	}
	for (i = 0; root != NULL && local == NULL && i < LF_SURVIVAL_NEED_COUNT; i++) {
		g_autofree gchar *letter = NULL;
		g_autofree gchar *track = NULL;
		g_autofree gchar *fill = NULL;
		gfloat x;

		x = (gfloat)i * COLUMN_W + 1.0f;
		letter = g_strdup_printf(LF_UI_SURVIVAL_HUD_NAME "Letter%u", i);
		track = g_strdup_printf(LF_UI_SURVIVAL_HUD_NAME "Track%u", i);
		fill = g_strdup_printf(LF_UI_SURVIVAL_HUD_NAME "Fill%u", i);
		child = make(w, "FontString", letter, root, &local);
		if (child != NULL) {
			lf_ui_win_place(child, x, 1.0f, COLUMN_W, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), columns[i].letter);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 2);
		}
		child = make(w, "Texture", track, root, &local);
		if (child != NULL) {
			lf_ui_win_place(child, x + (COLUMN_W - BAR_W) / 2.0f, BAR_TOP, BAR_W, BAR_H);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.25f, 0.22f, 0.18f, 0.9f);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 1);
		}
		child = make(w, "Texture", fill, root, &local);
		if (child != NULL) {
			lf_ui_win_place(child, x + (COLUMN_W - BAR_W) / 2.0f, BAR_TOP + BAR_H - 1.0f, BAR_W, 1.0f);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 2);
		}
	}
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	if (root != NULL)
		lf_ui_frame_hide(root);

	/* --- the HUD layout's piece (a duplicate after a reinstall is fine) --- */
	hud = lf_hud_get_for_session(session);
	if (hud != NULL && lf_hud_get_layout(hud) != NULL) {
		(void)lf_hud_layout_add_piece(lf_hud_get_layout(hud), "survival", "Survival", LF_UI_SURVIVAL_HUD_NAME, TRUE,
		                              (gint)LRG_HUD_ANCHOR_BOTTOM_LEFT, 4.0f, -60.0f);
		/* stacked above the chat at the bottom left (docs/ui/hud-layout.org) */
		(void)lf_hud_layout_set_flow(lf_hud_get_layout(hud), "survival", LF_HUD_REGION_BOTTOM_LEFT,
		                             LF_HUD_REGION_BOTTOM_LEFT, 20, 52);
	}

	state = g_new0(SurvivalUiState, 1);
	g_weak_ref_init(&state->session, session);
	g_object_set_data_full(G_OBJECT(ui), SURVIVAL_UI_STATE_KEY, state, survival_ui_state_free);
	if (lf_session_get_hooks(session) != NULL) {
		state->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		state->draw_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_DRAW_HUD, "ui-survival", on_draw_hud, ui,
		                                          NULL, 0);
	}
	return TRUE;
}
