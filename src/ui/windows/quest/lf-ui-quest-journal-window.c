/*
 * lf-ui-quest-journal-window.c - the quest journal
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's DaggerfallQuestJournalWindow (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop): the logbook art
 * LGBK00I0.IMG with four pages the dialog button cycles through,
 *
 *   active quests     every running quest's journal steps
 *                     (lf_quest_machine_get_log(); clocks shown as the
 *                     machine expands them, counting down with
 *                     ui.quest-clocks-as-countdown), at most 20 lines;
 *   finished quests   the journals of quests that ended;
 *   notebook          quest notes, "read map" notes and the player's;
 *   messages          the quest message boxes shown so far,
 *
 * the last three at most 28 lines (DFU's smaller text).  Up and down
 * scroll by one entry; exit (or L again) closes it.
 *
 *   QuestJournalWindow > QuestJournalWindowPanel (320 x 200)
 *     > QuestJournalWindowBackground (LGBK00I0.IMG)
 *     > QuestJournalWindowTitle, QuestJournalWindowText (30, 38, 238 x 138)
 *     > QuestJournalWindowDialog (32, 187, 68 x 10), ...Up (181, 188),
 *       ...Down (209, 188), ...Exit (278, 187)
 *
 * The view state lives in w->journal_state (JournalState).  See
 * docs/quests/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/guidance/lf-ui-guidance-private.h"

#include <string.h>

#define JOURNAL_ART        "classic:LGBK00I0.IMG"
#define JOURNAL_TEXT_X     (30.0f)
#define JOURNAL_TEXT_Y     (38.0f)
#define JOURNAL_TEXT_W     (238.0f)
#define JOURNAL_TEXT_H     (138.0f)
#define JOURNAL_LINES      (20)
#define JOURNAL_LINES_SMALL (28)

G_DEFINE_ENUM_TYPE(LfUiQuestJournalPage, lf_ui_quest_journal_page,
	G_DEFINE_ENUM_VALUE(LF_UI_QUEST_JOURNAL_PAGE_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_UI_QUEST_JOURNAL_PAGE_FINISHED, "finished"),
	G_DEFINE_ENUM_VALUE(LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK, "notebook"),
	G_DEFINE_ENUM_VALUE(LF_UI_QUEST_JOURNAL_PAGE_MESSAGES, "messages"))

/* the parts a click acts on */
enum {
	UI_DIALOG,
	UI_UP,
	UI_DOWN,
	UI_EXIT,
	UI_TEXT        /* U8.2: an entry clicked (DFU HandleQuestClicks) */
};

/* the window's view state (w->journal_state) */
typedef struct {
	LfUiQuestJournalPage  page;
	guint                 first;      /* first entry shown */
	GPtrArray            *entries;    /* gchar *: one entry, its lines joined */
	GArray               *entry_uids; /* guint64: the quest of each entry (active page) */
	GArray               *line_entries; /* gint: the entry each shown line belongs to, -1 */
} JournalState;

static void
journal_state_free(gpointer data)
{
	JournalState *state;

	state = (JournalState *)data;
	g_ptr_array_unref(state->entries);
	g_array_unref(state->entry_uids);
	g_array_unref(state->line_entries);
	g_free(state);
}

static JournalState *
ui_state(LfUiWindows *w)
{
	return (JournalState *)w->journal_state;
}

static const gchar *
page_title(LfUiQuestJournalPage page)
{
	switch (page) {
	case LF_UI_QUEST_JOURNAL_PAGE_FINISHED: return LF_N("Finished Quests");
	case LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK: return LF_N("Notebook");
	case LF_UI_QUEST_JOURNAL_PAGE_MESSAGES: return LF_N("Messages");
	case LF_UI_QUEST_JOURNAL_PAGE_ACTIVE:
	default:                                return LF_N("Current Quests");
	}
}

static void
add_strv(
	GPtrArray *entries,
	gchar    **list
){
	guint i;

	for (i = 0; list != NULL && list[i] != NULL; i++)
		g_ptr_array_add(entries, g_strdup(list[i]));
}

/* the entries of the page from the quest machine and the notebook */
static void
reload(
	LfUiWindows  *w,
	JournalState *state
){
	g_autoptr(LfSession) session = NULL;
	LfQuestSessionWorld *world;
	LfQuestMachine *machine;

	g_ptr_array_set_size(state->entries, 0);
	g_array_set_size(state->entry_uids, 0);
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	world = lf_session_get_quest_world(session);
	machine = lf_session_get_quest_machine(session);
	switch (state->page) {
	case LF_UI_QUEST_JOURNAL_PAGE_ACTIVE: {
		g_autoptr(GPtrArray) log = NULL;
		guint i;

		log = machine != NULL ? lf_quest_machine_get_log(machine, 0) : NULL;
		for (i = 0; log != NULL && i < log->len; i++) {
			const LfQuestLogEntry *entry;
			gchar **lines;
			gchar *joined;
			guint l;

			entry = (const LfQuestLogEntry *)g_ptr_array_index(log, i);
			lines = g_strdupv(entry->lines);
			for (l = 0; lines != NULL && lines[l] != NULL; l++) {
				if (g_str_has_prefix(lines[l], "<ce>"))
					memmove(lines[l], lines[l] + 4, strlen(lines[l] + 4) + 1);
			}
			joined = lines != NULL ? g_strjoinv(" ", lines) : g_strdup("");
			g_ptr_array_add(state->entries, joined);
			g_array_append_val(state->entry_uids, entry->uid);
			g_strfreev(lines);
		}
		break;
	}
	case LF_UI_QUEST_JOURNAL_PAGE_FINISHED: {
		g_auto(GStrv) list = NULL;

		list = world != NULL ? lf_quest_session_world_get_finished_quests(world) : NULL;
		add_strv(state->entries, list);
		break;
	}
	case LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK: {
		g_auto(GStrv) list = NULL;

		list = world != NULL ? lf_quest_session_world_get_notes(world) : NULL;
		add_strv(state->entries, list);
		break;
	}
	case LF_UI_QUEST_JOURNAL_PAGE_MESSAGES:
	default: {
		g_auto(GStrv) list = NULL;

		list = world != NULL ? lf_quest_session_world_get_messages(world) : NULL;
		add_strv(state->entries, list);
		break;
	}
	}
	if (state->first >= state->entries->len)
		state->first = state->entries->len > 0 ? state->entries->len - 1 : 0;
}

/* SetTextWithListEntries: entries from the first shown until the lines run out */
static void
refresh(LfUiWindows *w)
{
	JournalState *state;
	g_autoptr(GString) text = NULL;
	guint max_lines;
	guint used;
	guint i;

	state = ui_state(w);
	if (state == NULL)
		return;
	max_lines = state->page == LF_UI_QUEST_JOURNAL_PAGE_ACTIVE ? JOURNAL_LINES : JOURNAL_LINES_SMALL;
	text = g_string_new(NULL);
	used = 0;
	g_array_set_size(state->line_entries, 0);
	for (i = state->first; i < state->entries->len && used < max_lines; i++) {
		gint entry_index;
		g_autofree gchar *wrapped = NULL;
		g_auto(GStrv) lines = NULL;
		guint l;

		wrapped = lf_ui_win_wrap(w, (const gchar *)g_ptr_array_index(state->entries, i),
		                         JOURNAL_TEXT_W);
		lines = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
		entry_index = (gint)i;
		for (l = 0; lines[l] != NULL && used < max_lines; l++, used++) {
			if (text->len > 0)
				g_string_append_c(text, '\n');
			g_string_append(text, lines[l]);
			g_array_append_val(state->line_entries, entry_index);
		}
		/* a blank line between entries */
		if (used < max_lines) {
			gint none = -1;

			g_string_append_c(text, '\n');
			g_array_append_val(state->line_entries, none);
			used++;
		}
	}
	if (state->entries->len == 0)
		g_string_assign(text, state->page == LF_UI_QUEST_JOURNAL_PAGE_ACTIVE
		                      ? "You have no current quests." : "");
	lf_ui_win_set_text(w, "QuestJournalWindowTitle", page_title(state->page));
	lf_ui_win_set_text(w, "QuestJournalWindowText", text->str);
}

/*
 * open_entry_place:
 * U8.2, Daggerfall Unity's HandleQuestClicks: a click on a current
 * quest's entry opens the travel map on its place; the journal makes
 * way for the map and comes back when the map cannot open (inside, a
 * foe near: the HUD says why).
 */
static gboolean
open_entry_place(
	LfUiWindows  *w,
	JournalState *state,
	LfHookEvent  *args
){
	LfUiFrame *frame;
	LfUiSkin *skin;
	LfUiRect rect;
	gfloat line_w;
	gfloat line_h;
	gdouble y;
	gint line;
	gint entry;
	guint64 uid;

	if (state->page != LF_UI_QUEST_JOURNAL_PAGE_ACTIVE || args == NULL)
		return FALSE;
	frame = lf_ui_win_get(w, "QuestJournalWindowText", LF_TYPE_UI_FONT_STRING);
	if (frame == NULL || !lf_ui_frame_get_rect(frame, &rect))
		return FALSE;
	skin = lf_ui_manager_get_skin(w->ui);
	if (skin == NULL || !lf_ui_skin_measure_text(skin, NULL, LF_N("Ag"), &line_w, &line_h) || line_h <= 0.0f)
		line_h = 7.0f;
	y = lf_hook_event_get_double(args, "y", -1.0);
	if (y < (gdouble)rect.y)
		return FALSE;
	line = (gint)((y - (gdouble)rect.y) / (gdouble)line_h);
	if (line < 0 || (guint)line >= state->line_entries->len)
		return FALSE;
	entry = g_array_index(state->line_entries, gint, line);
	if (entry < 0 || (guint)entry >= state->entry_uids->len)
		return FALSE;
	uid = g_array_index(state->entry_uids, guint64, entry);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL);
	if (lf_ui_guidance_show_quest_place(w->ui, uid))
		return TRUE;
	lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL);
	return TRUE;
}

static void
journal_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	JournalState *state;

	(void)args;
	state = ui_state(w);
	if (state == NULL)
		return;
	switch (id) {
	case UI_DIALOG:
		state->page = (LfUiQuestJournalPage)(((gint)state->page + 1) % 4);
		state->first = 0;
		reload(w, state);
		break;
	case UI_UP:
		if (state->first > 0)
			state->first--;
		break;
	case UI_DOWN:
		if (state->first + 1 < state->entries->len)
			state->first++;
		break;
	case UI_TEXT:
		if (open_entry_place(w, state, args))
			return;
		break;
	case UI_EXIT:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL);
		return;
	}
	refresh(w);
}

/* OnShow (DFU OnPush): the active quests from the top */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	JournalState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL) {
		reload(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static LfUiFrame *
journal_button(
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
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, journal_action, id);
	return button;
}

LfUiFrame *
lf_ui_quest_journal_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	JournalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_QUEST_JOURNAL_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_QUEST_JOURNAL_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(JournalState, 1);
	state->entries = g_ptr_array_new_with_free_func(g_free);
	state->entry_uids = g_array_new(FALSE, FALSE, sizeof(guint64));
	state->line_entries = g_array_new(FALSE, FALSE, sizeof(gint));
	lf_ui_win_set_state(&w->journal_state, &w->journal_state_free, state, journal_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_QUEST_JOURNAL_NAME, 0.5f, &panel, &local);
	child = lf_ui_win_make(w, "Texture", "QuestJournalWindowBackground", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), JOURNAL_ART);
	}
	child = lf_ui_win_make(w, "FontString", "QuestJournalWindowTitle", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 24.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
	child = lf_ui_win_make(w, "FontString", "QuestJournalWindowText", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, JOURNAL_TEXT_X, JOURNAL_TEXT_Y, JOURNAL_TEXT_W, JOURNAL_TEXT_H);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	}
	/* U8.2: the entries are clickable (the travel map on their place) */
	journal_button(w, panel, "QuestJournalWindowTextClick", JOURNAL_TEXT_X, JOURNAL_TEXT_Y,
	               JOURNAL_TEXT_W, JOURNAL_TEXT_H, UI_TEXT, &local);
	journal_button(w, panel, "QuestJournalWindowDialog", 32.0f, 187.0f, 68.0f, 10.0f, UI_DIALOG,
	               &local);
	journal_button(w, panel, "QuestJournalWindowUp", 181.0f, 188.0f, 13.0f, 7.0f, UI_UP, &local);
	journal_button(w, panel, "QuestJournalWindowDown", 209.0f, 188.0f, 13.0f, 7.0f, UI_DOWN, &local);
	journal_button(w, panel, "QuestJournalWindowExit", 278.0f, 187.0f, 30.0f, 9.0f, UI_EXIT, &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_QUEST_JOURNAL_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

gboolean
lf_ui_quest_journal_window_open(
	LfUiManager  *ui,
	GError      **error
){
	LfUiWindows *w;
	JournalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	if (state != NULL) {
		state->page = LF_UI_QUEST_JOURNAL_PAGE_ACTIVE;
		state->first = 0;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf_ui_quest_journal_window_open: the window is not installed");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_ui_quest_journal_window_set_page(
	LfUiManager          *ui,
	LfUiQuestJournalPage  page
){
	LfUiWindows *w;
	JournalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	if (state == NULL || (gint)page < 0 || (gint)page > (gint)LF_UI_QUEST_JOURNAL_PAGE_MESSAGES)
		return FALSE;
	state->page = page;
	state->first = 0;
	reload(w, state);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL))
		refresh(w);
	return TRUE;
}

guint
lf_ui_quest_journal_window_get_entry_count(LfUiManager *ui)
{
	LfUiWindows *w;
	JournalState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	return state != NULL ? state->entries->len : 0;
}
