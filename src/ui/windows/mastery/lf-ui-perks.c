/*
 * lf-ui-perks.c - the perks window: specialisation, perk tree, signature
 *                 spell and master perks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9.  Frames:
 *
 *   PerksWindow              the root (dim layer, 320x200 panel)
 *   PerksWindowLine0 .. 14   the text lines (lf_ui_perks_get_line())
 *   PerksWindowPerk0 .. 3    the arcane perks' click areas (buy a rank)
 *   PerksWindowSchool0 .. 5  the schools (choose the specialisation)
 *   PerksWindowSignature     the next spell becomes the signature
 *   PerksWindowClose         close
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define PERKS_UI_STATE_KEY "lf-ui-perks"
#define LINE_H             (10.0f)
#define MASTER_ROWS        (6)

/* the lines (LF_UI_PERKS_ROWS) */
enum {
	LINE_LEVELING = 0,
	LINE_SPECIALISATION,
	LINE_PERKS,                       /* .. LINE_PERKS + 3 */
	LINE_SIGNATURE = LINE_PERKS + LF_ARCANE_PERK_COUNT,
	LINE_MASTERS_HEADING,
	LINE_MASTERS,                     /* .. LINE_MASTERS + MASTER_ROWS - 1 */
	LINE_STATUS = LINE_MASTERS + MASTER_ROWS
};

/* the clickable parts */
enum {
	ACTION_PERK = 0,                  /* + LfArcanePerk */
	ACTION_SCHOOL = 100,              /* + LfSpecialisation - 1 */
	ACTION_SIGNATURE = 200,
	ACTION_CLOSE
};

typedef struct {
	gchar *status;
	gchar *lines[LF_UI_PERKS_ROWS];
} PerksUiState;

static void
perks_ui_state_free(gpointer data)
{
	PerksUiState *state;
	guint i;

	state = (PerksUiState *)data;
	g_free(state->status);
	for (i = 0; i < LF_UI_PERKS_ROWS; i++)
		g_free(state->lines[i]);
	g_free(state);
}

static PerksUiState *
perks_ui_state(LfUiManager *ui)
{
	PerksUiState *state;

	state = (PerksUiState *)g_object_get_data(G_OBJECT(ui), PERKS_UI_STATE_KEY);
	if (state == NULL) {
		state = g_new0(PerksUiState, 1);
		g_object_set_data_full(G_OBJECT(ui), PERKS_UI_STATE_KEY, state, perks_ui_state_free);
	}
	return state;
}

static LfMastery *
mastery_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_mastery_get_for_session(session) : NULL;
}

static void
set_line(
	PerksUiState *state,
	guint         row,
	gchar        *text
){
	g_free(state->lines[row]);
	state->lines[row] = text;
}

static void
set_status(
	LfUiWindows *w,
	const gchar *text
){
	PerksUiState *state;

	state = perks_ui_state(w->ui);
	g_free(state->status);
	state->status = g_strdup(text);
}

/* =========================================================================
 * The lines
 * ========================================================================= */

static void
refresh(LfUiWindows *w)
{
	PerksUiState *state;
	LfMastery *mastery;
	LfSpecialisation specialisation;
	guint shown;
	guint masters;
	guint i;

	state = perks_ui_state(w->ui);
	mastery = mastery_of(w);
	if (mastery == NULL)
		return;

	/* --- the leveling mode --- */
	set_line(state, LINE_LEVELING, g_strdup_printf(LF_TR("Leveling: %s"),
	         lf_enum_to_nick(LF_TYPE_LEVELING_MODE, (gint)lf_mastery_get_leveling(mastery))));

	/* --- the specialisation and its points --- */
	specialisation = lf_mastery_get_specialisation(mastery);
	if (specialisation == LF_SPECIALISATION_NONE)
		set_line(state, LINE_SPECIALISATION, g_strdup(LF_TR("Specialisation: none (choose a school below)")));
	else
		set_line(state, LINE_SPECIALISATION, g_strdup_printf(LF_TR("Specialisation: %s   Points: %d free of %d"),
		         lf_enum_to_nick(LF_TYPE_SPECIALISATION, (gint)specialisation),
		         lf_mastery_get_perk_points(mastery) - lf_mastery_get_perk_points_spent(mastery),
		         lf_mastery_get_perk_points(mastery)));

	/* --- the four arcane perks --- */
	for (i = 0; i < LF_ARCANE_PERK_COUNT; i++) {
		g_autofree gchar *needs = NULL;

		if (lf_arcane_perk_get_required_spent((LfArcanePerk)i) > 0)
			needs = g_strdup_printf(LF_TR("  (needs %d spent)"),
			                        lf_arcane_perk_get_required_spent((LfArcanePerk)i));
		set_line(state, LINE_PERKS + i, g_strdup_printf("%s %d/%d%s",
		         lf_enum_to_nick(LF_TYPE_ARCANE_PERK, (gint)i),
		         lf_mastery_get_perk_rank(mastery, (LfArcanePerk)i),
		         lf_arcane_perk_get_max_rank((LfArcanePerk)i),
		         needs != NULL ? needs : ""));
	}

	/* --- the signature spell --- */
	if (lf_mastery_get_signature(mastery) == NULL)
		set_line(state, LINE_SIGNATURE, g_strdup(LF_TR("Signature spell: none")));
	else
		set_line(state, LINE_SIGNATURE, g_strdup_printf(LF_TR("Signature spell: %s, level %d (%d casts)"),
		         lf_mastery_get_signature(mastery), lf_mastery_get_signature_level(mastery),
		         lf_mastery_get_signature_casts(mastery)));

	/* --- the masters --- */
	masters = lf_mastery_get_master_count(mastery);
	set_line(state, LINE_MASTERS_HEADING, g_strdup_printf(LF_TR("Master perks earned: %u"), masters));
	shown = 0;
	for (i = 0; i < MASTER_ROWS; i++)
		set_line(state, LINE_MASTERS + i, NULL);
	for (i = 0; i < LF_SKILL_COUNT && shown < MASTER_ROWS; i++) {
		g_autofree gchar *skill_name = NULL;
		g_autofree gchar *what = NULL;

		if (lf_master_perk_get_kind((LfSkill)i) == LF_MASTER_PERK_KIND_NONE ||
		    !lf_mastery_is_master(mastery, (LfSkill)i))
			continue;
		skill_name = lf_skill_get_display_name((LfSkill)i);
		what = lf_master_perk_describe((LfSkill)i);
		set_line(state, LINE_MASTERS + shown, g_strdup_printf("%s (%s): %s", lf_master_perk_get_name((LfSkill)i),
		                                                     skill_name, what));
		shown++;
	}
	set_line(state, LINE_STATUS, g_strdup(state->status));

	/* --- onto the frames --- */
	for (i = 0; i < LF_UI_PERKS_ROWS; i++) {
		LfUiFrame *frame;

		frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sLine%u", LF_UI_PERKS_WINDOW_NAME, i);
		if (frame == NULL)
			continue;
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), state->lines[i]);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.9f, 0.9f, 0.9f, 1.0f);
	}
}

/* =========================================================================
 * Actions
 * ========================================================================= */

static void
on_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	if (id >= ACTION_PERK && id < ACTION_PERK + LF_ARCANE_PERK_COUNT) {
		lf_ui_perks_buy(w->ui, (LfArcanePerk)(id - ACTION_PERK));
		return;
	}
	if (id >= ACTION_SCHOOL && id < ACTION_SCHOOL + 6) {
		lf_ui_perks_specialise(w->ui, (LfSpecialisation)(id - ACTION_SCHOOL + 1));
		return;
	}
	if (id == ACTION_SIGNATURE)
		lf_ui_perks_cycle_signature(w->ui);
	else if (id == ACTION_CLOSE)
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PERKS);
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
	g_clear_pointer(&perks_ui_state(w->ui)->status, g_free);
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

	name = g_strdup_printf("%s%s", LF_UI_PERKS_WINDOW_NAME, suffix);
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
	root = lf_ui_win_make_root(w, LF_UI_PERKS_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_PERKS_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.05f, 0.05f, 0.07f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_PERKS_WINDOW_NAME "Title", panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 6.0f, 304.0f, 9.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_TR("Perks"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		for (i = 0; i < LF_UI_PERKS_ROWS && local == NULL; i++) {
			g_autofree gchar *name = NULL;
			gfloat y;

			name = g_strdup_printf("%sLine%u", LF_UI_PERKS_WINDOW_NAME, i);
			child = lf_ui_win_make(w, "FontString", name, panel, &local);
			if (child == NULL)
				break;
			y = i == LINE_STATUS ? 176.0f : 18.0f + LINE_H * (gfloat)i;
			lf_ui_win_place(child, 8.0f, y, 304.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		/* a click on a perk's line buys its next rank */
		for (i = 0; i < LF_ARCANE_PERK_COUNT && local == NULL; i++) {
			g_autofree gchar *suffix = NULL;

			suffix = g_strdup_printf("Perk%u", i);
			child = button(w, panel, suffix, "", 8.0f, 18.0f + LINE_H * (gfloat)(LINE_PERKS + i), 304.0f,
			               ACTION_PERK + (gint)i, &local);
			if (child != NULL)
				lf_ui_frame_set_alpha(child, 0.25f);
		}
		/* the six schools */
		for (i = 0; i < 6 && local == NULL; i++) {
			g_autofree gchar *suffix = NULL;

			suffix = g_strdup_printf("School%u", i);
			button(w, panel, suffix, lf_enum_to_nick(LF_TYPE_SPECIALISATION, (gint)i + 1),
			       8.0f + 51.0f * (gfloat)i, 164.0f, 49.0f, ACTION_SCHOOL + (gint)i, &local);
		}
		if (local == NULL)
			button(w, panel, "Signature", LF_TR("Next signature"), 8.0f, 186.0f, 90.0f, ACTION_SIGNATURE, &local);
		if (local == NULL)
			button(w, panel, "Close", LF_TR("Close"), 260.0f, 186.0f, 52.0f, ACTION_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_PERKS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the perks window was not built");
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
lf_ui_perks_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || mastery_of(w) == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_PERKS_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("perks window: %s", error->message);
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PERKS)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PERKS);
}

gboolean
lf_ui_perks_buy(
	LfUiManager  *ui,
	LfArcanePerk  perk
){
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LfMastery *mastery;
	gboolean done;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	mastery = w != NULL ? mastery_of(w) : NULL;
	if (mastery == NULL)
		return FALSE;
	done = lf_mastery_buy_perk(mastery, perk, &error);
	set_status(w, done ? NULL : error->message);
	refresh(w);
	return done;
}

gboolean
lf_ui_perks_specialise(
	LfUiManager      *ui,
	LfSpecialisation  specialisation
){
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LfMastery *mastery;
	gboolean done;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	mastery = w != NULL ? mastery_of(w) : NULL;
	if (mastery == NULL)
		return FALSE;
	done = lf_mastery_specialise(mastery, specialisation, &error);
	set_status(w, done ? NULL : error->message);
	refresh(w);
	return done;
}

gboolean
lf_ui_perks_cycle_signature(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfMastery *mastery;
	LfSpellbook *book;
	const gchar *current;
	guint count;
	guint start;
	guint i;
	gboolean done;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	mastery = w != NULL ? mastery_of(w) : NULL;
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (mastery == NULL || session == NULL || lf_session_get_player(session) == NULL)
		return FALSE;
	book = lf_entity_get_spellbook(LF_ENTITY(lf_session_get_player(session)));
	count = book != NULL ? lf_spellbook_get_count(book) : 0;
	if (count == 0) {
		set_status(w, LF_TR("Your spellbook is empty."));
		refresh(w);
		return FALSE;
	}

	/* the spell after the current signature (the first when there is none) */
	current = lf_mastery_get_signature(mastery);
	start = 0;
	for (i = 0; current != NULL && i < count; i++) {
		LfEffectBundleSettings *spell;

		spell = lf_spellbook_get_spell(book, i);
		if (spell != NULL && g_strcmp0(spell->name, current) == 0) {
			start = (i + 1) % count;
			break;
		}
	}
	done = FALSE;
	for (i = 0; i < count && !done; i++) {
		LfEffectBundleSettings *spell;

		spell = lf_spellbook_get_spell(book, (start + i) % count);
		if (spell == NULL || spell->name == NULL)
			continue;
		g_clear_error(&error);
		done = lf_mastery_set_signature(mastery, spell->name, &error);
	}
	set_status(w, done ? NULL : (error != NULL ? error->message : LF_TR("No spell can be a signature.")));
	refresh(w);
	return done;
}

const gchar *
lf_ui_perks_get_line(
	LfUiManager *ui,
	guint        row
){
	PerksUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (row >= LF_UI_PERKS_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PERKS))
		return NULL;
	state = perks_ui_state(ui);
	return state->lines[row];
}

gboolean
lf_ui_perks_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (action == NULL || strcmp(action, "perks") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PERKS)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PERKS);
		return TRUE;
	}
	return lf_ui_perks_open(ui);
}
