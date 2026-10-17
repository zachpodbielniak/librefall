/*
 * lf-ui-quest-log-window.c - the quest log window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2.  Our own layout after World of Warcraft's quest log, on
 * the classic 320x200 panel (both skins draw it: the modern one at the
 * window's resolution):
 *
 *   QuestLogWindow > QuestLogWindowPanel (320 x 200)
 *     > ...Back (a dark parchment fill), ...Title (top)
 *     > the list, 6,16 118 x 140: LF_UI_QUEST_LOG_ROWS rows of 10 units,
 *       zone headers in gold, quests in white (tracked "+", abandoned
 *       grey), the selection on a lighter band; Up / Down under it
 *     > ...Search (6,181): "Search: words" (click to type, Enter or
 *       Escape stops typing)
 *     > ...Details (130,16 184 x 150): title, zone, time left, the
 *       objectives with progress and the waypoint's distance, the
 *       latest journal step
 *     > buttons: Track, Abandon / Reclaim, Map, Repair (row 168); the
 *       filter, the order, the guidance tier, Close (row 181)
 *
 * The view state lives on the manager as object data; the window
 * follows #LfQuestGuidance::changed while it is open.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/guidance/lf-ui-guidance-private.h"

#include <libregnum.h>
#include <string.h>

#define LOG_STATE_KEY    "lf-ui-quest-log"
#define LIST_X           (6.0f)
#define LIST_Y           (16.0f)
#define LIST_W           (118.0f)
#define ROW_H            (10.0f)
#define DETAILS_X        (130.0f)
#define DETAILS_Y        (16.0f)
#define DETAILS_W        (184.0f)
#define DETAILS_H        (150.0f)
#define DETAILS_LINES    (17)
#define SEARCH_MAX_CHARS (24)

enum {
	ACT_ROW,             /* + row */
	ACT_TRACK = 100,
	ACT_ABANDON,
	ACT_MAP,
	ACT_REPAIR,
	ACT_FILTER,
	ACT_SORT,
	ACT_GUIDE,
	ACT_CLOSE,
	ACT_UP,
	ACT_DOWN,
	ACT_SEARCH
};

/* one row of the list: a zone header (uid 0) or a quest */
typedef struct {
	guint64   uid;
	gchar    *text;
	gboolean  header;
	gboolean  tracked;
	gboolean  abandoned;
} Row;

typedef struct {
	LfQuestLogFilter  filter;
	LfQuestLogSort    sort;
	GString          *search;
	gboolean          typing;
	guint64           selected;
	guint             first;      /* first row shown */
	GArray           *rows;       /* Row */
	gchar            *details;
	gchar            *status;     /* the last refusal or result */
	gulong            changed_id;
	GWeakRef          guidance;
} LogState;

static void
row_clear(gpointer data)
{
	g_free(((Row *)data)->text);
}

static void
log_state_free(gpointer data)
{
	LogState *state;
	g_autoptr(LfQuestGuidance) guidance = NULL;

	state = (LogState *)data;
	guidance = (LfQuestGuidance *)g_weak_ref_get(&state->guidance);
	if (guidance != NULL && state->changed_id != 0)
		g_signal_handler_disconnect(guidance, state->changed_id);
	g_weak_ref_clear(&state->guidance);
	g_string_free(state->search, TRUE);
	g_array_unref(state->rows);
	g_free(state->details);
	g_free(state->status);
	g_free(state);
}

static LogState *
log_state(LfUiManager *ui)
{
	return (LogState *)g_object_get_data(G_OBJECT(ui), LOG_STATE_KEY);
}

static LfQuestGuidance *
session_guidance(LfSession *session)
{
	return session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
}

/* "3 days", "5 hours", "under an hour" */
static gchar *
time_left(gint seconds)
{
	if (seconds >= 2 * 86400)
		return g_strdup_printf("%d days", seconds / 86400);
	if (seconds >= 86400)
		return g_strdup(LF_N("1 day"));
	if (seconds >= 2 * 3600)
		return g_strdup_printf("%d hours", seconds / 3600);
	if (seconds >= 3600)
		return g_strdup(LF_N("1 hour"));
	return g_strdup(LF_N("under an hour"));
}

/* the button labels that follow the state */
static const gchar *
filter_label(LfQuestLogFilter filter)
{
	switch (filter) {
	case LF_QUEST_LOG_FILTER_ALL:       return LF_N("All");
	case LF_QUEST_LOG_FILTER_TRACKED:   return LF_N("Tracked");
	case LF_QUEST_LOG_FILTER_ABANDONED: return LF_N("Abandoned");
	case LF_QUEST_LOG_FILTER_ACTIVE:
	default:                            return LF_N("Active");
	}
}

static const gchar *
sort_label(LfQuestLogSort sort)
{
	switch (sort) {
	case LF_QUEST_LOG_SORT_NAME:     return LF_N("Name");
	case LF_QUEST_LOG_SORT_STARTED:  return LF_N("Age");
	case LF_QUEST_LOG_SORT_DEADLINE: return LF_N("Time");
	case LF_QUEST_LOG_SORT_ZONE:
	default:                         return LF_N("Zone");
	}
}

static const gchar *
tier_label(LfQuestGuidance *guidance)
{
	if (guidance == NULL)
		return "-";
	switch (lf_quest_guidance_get_tier(guidance)) {
	case LF_QUEST_GUIDANCE_TIER_EXACT: return LF_N("Exact");
	case LF_QUEST_GUIDANCE_TIER_TOWN:  return LF_N("Town");
	case LF_QUEST_GUIDANCE_TIER_JOURNAL:
	default:                           return LF_N("Journal");
	}
}

/* --- building the rows and the details --- */

static void
add_row(
	LogState    *state,
	guint64      uid,
	const gchar *text,
	gboolean     header,
	gboolean     tracked,
	gboolean     abandoned
){
	Row row;

	row.uid = uid;
	row.text = g_strdup(text);
	row.header = header;
	row.tracked = tracked;
	row.abandoned = abandoned;
	g_array_append_val(state->rows, row);
}

/* the details of the selected quest */
static gchar *
details_text(
	LfQuestGuidance      *guidance,
	const LfQuestLogItem *item
){
	g_autoptr(LfQuestWaypoint) w = NULL;
	GString *text;
	guint i;

	text = g_string_new(NULL);
	g_string_append_printf(text, "%s\n%s", item->title, item->zone);
	if (item->deadline >= 0) {
		g_autofree gchar *left = time_left(item->deadline);

		g_string_append_printf(text, LF_TR(" - %s left"), left);
	}
	if (item->abandoned)
		g_string_append(text, LF_N(" - abandoned"));
	g_string_append(text, "\n\n");
	if (item->objectives->len == 0)
		g_string_append(text, LF_N("Read the journal.\n"));
	w = item->abandoned ? NULL : lf_quest_guidance_get_waypoint(guidance, item->uid);
	for (i = 0; i < item->objectives->len; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(item->objectives, i);
		g_string_append_printf(text, "- %s", o->text);
		if (o->total > 1)
			g_string_append_printf(text, " (%d/%d)", MAX(o->count, 0), o->total);
		if (i == 0 && w != NULL && w->has_position && w->distance >= 0.0f) {
			g_autofree gchar *distance = lrg_waypoint_format_distance(w->distance);

			g_string_append_printf(text, " [%s]", distance);
		}
		g_string_append_c(text, '\n');
	}
	if (item->journal != NULL)
		g_string_append_printf(text, "\n%s", item->journal);
	return g_string_free(text, FALSE);
}

static void
reload(
	LfUiWindows *w,
	LogState    *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) items = NULL;
	LfQuestGuidance *guidance;
	const gchar *zone;
	gboolean selected_seen;
	guint i;

	g_array_set_size(state->rows, 0);
	g_clear_pointer(&state->details, g_free);
	session = lf_ui_windows_get_session(w);
	guidance = session_guidance(session);
	if (guidance == NULL)
		return;
	items = lf_quest_guidance_list(guidance, state->filter, state->sort, state->search->str);
	zone = NULL;
	selected_seen = FALSE;
	for (i = 0; i < items->len; i++) {
		const LfQuestLogItem *item;

		item = (const LfQuestLogItem *)g_ptr_array_index(items, i);
		/* zones as headers when the log is ordered by zone */
		if (state->sort == LF_QUEST_LOG_SORT_ZONE && g_strcmp0(zone, item->zone) != 0) {
			zone = item->zone;
			add_row(state, 0, zone, TRUE, FALSE, FALSE);
		}
		add_row(state, item->uid, item->title, FALSE, item->tracked, item->abandoned);
		if (item->uid == state->selected) {
			selected_seen = TRUE;
			state->details = details_text(guidance, item);
		}
	}
	/* the first quest is selected when the selection left the list */
	if (!selected_seen) {
		state->selected = 0;
		for (i = 0; i < items->len && state->selected == 0; i++) {
			const LfQuestLogItem *item;

			item = (const LfQuestLogItem *)g_ptr_array_index(items, i);
			state->selected = item->uid;
			state->details = details_text(guidance, item);
		}
	}
	if (state->first >= state->rows->len)
		state->first = state->rows->len > 0 ? state->rows->len - 1 : 0;
}

/* the text clipped to the details pane's lines */
static gchar *
clip_lines(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width,
	guint        max_lines
){
	g_autofree gchar *wrapped = NULL;
	g_auto(GStrv) lines = NULL;
	GString *out;
	guint i;

	wrapped = lf_ui_win_wrap(w, text, width);
	lines = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
	out = g_string_new(NULL);
	for (i = 0; lines[i] != NULL && i < max_lines; i++) {
		if (i > 0)
			g_string_append_c(out, '\n');
		g_string_append(out, lines[i]);
	}
	return g_string_free(out, FALSE);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *search = NULL;
	LfQuestGuidance *guidance;
	LogState *state;
	const Row *selected;
	guint quests;
	guint i;

	state = log_state(w->ui);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	guidance = session_guidance(session);

	/* --- the list --- */
	quests = 0;
	selected = NULL;
	for (i = 0; i < state->rows->len; i++) {
		const Row *row;

		row = &g_array_index(state->rows, Row, i);
		if (!row->header)
			quests++;
		if (!row->header && row->uid == state->selected)
			selected = row;
	}
	for (i = 0; i < LF_UI_QUEST_LOG_ROWS; i++) {
		LfUiFrame *text_frame;
		LfUiFrame *back;
		guint index;

		index = state->first + i;
		text_frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "QuestLogWindowRow%uText", i);
		back = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "QuestLogWindowRow%uBack", i);
		if (text_frame == NULL || back == NULL)
			continue;
		if (index >= state->rows->len) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), "");
			lf_ui_frame_hide(back);
			continue;
		}
		{
			const Row *row;
			g_autofree gchar *shown = NULL;

			row = &g_array_index(state->rows, Row, index);
			if (row->header) {
				shown = g_strdup(row->text);
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.95f, 0.78f, 0.25f, 1.0f);
			} else {
				shown = g_strdup_printf("%s%s", row->tracked ? "+ " : "", row->text);
				if (row->abandoned)
					lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.55f, 0.55f, 0.55f, 1.0f);
				else
					lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), 0.95f, 0.95f, 0.9f, 1.0f);
			}
			/* one line: what does not fit the list is cut at a word */
			{
				g_autofree gchar *wrapped = lf_ui_win_wrap(w, shown, LIST_W - 4.0f);

				if (wrapped != NULL && strchr(wrapped, '\n') != NULL)
					*strchr(wrapped, '\n') = '\0';
				lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame),
				                           wrapped != NULL ? wrapped : shown);
			}
			if (!row->header && row->uid == state->selected)
				lf_ui_frame_show(back);
			else
				lf_ui_frame_hide(back);
		}
	}

	/* --- the details, the title, the buttons --- */
	{
		g_autofree gchar *clipped = NULL;
		const gchar *text;

		text = state->details != NULL ? state->details
		     : state->search->len > 0 ? LF_N("No quest matches the search.")
		     : state->filter == LF_QUEST_LOG_FILTER_ABANDONED ? LF_N("No abandoned quests.")
		     : LF_N("You have no current quests.");
		if (state->status != NULL) {
			g_autofree gchar *with_status = g_strdup_printf("%s\n\n%s", text, state->status);

			clipped = clip_lines(w, with_status, DETAILS_W, DETAILS_LINES);
		} else {
			clipped = clip_lines(w, text, DETAILS_W, DETAILS_LINES);
		}
		lf_ui_win_set_text(w, "QuestLogWindowDetails", clipped);
	}
	title = g_strdup_printf(LF_TR("Quest Log (%u)"), quests);
	lf_ui_win_set_text(w, "QuestLogWindowTitle", title);
	search = g_strdup_printf("Search: %s%s", state->search->str, state->typing ? "_" : "");
	lf_ui_win_set_text(w, "QuestLogWindowSearch", search);
	{
		LfUiFrame *button;

		button = lf_ui_win_get(w, "QuestLogWindowTrack", LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button),
			                      selected != NULL && selected->tracked ? LF_N("Untrack") : LF_N("Track"));
		button = lf_ui_win_get(w, "QuestLogWindowAbandon", LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button),
			                      selected != NULL && selected->abandoned ? LF_N("Reclaim") : LF_N("Abandon"));
		button = lf_ui_win_get(w, "QuestLogWindowFilter", LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), filter_label(state->filter));
		button = lf_ui_win_get(w, "QuestLogWindowSort", LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), sort_label(state->sort));
		button = lf_ui_win_get(w, "QuestLogWindowGuide", LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), tier_label(guidance));
	}
}

/* --- actions --- */

static void
set_status(
	LogState    *state,
	const gchar *status
){
	g_free(state->status);
	state->status = g_strdup(status);
}

/*
 * set_typing:
 * The search takes the keyboard only while it is typed: the root holds
 * the focus then (letters reach on_key), and gives it back after, so
 * the game's keys (J, Escape) act on the window again.
 */
static void
set_typing(
	LfUiWindows *w,
	LogState    *state,
	gboolean     typing
){
	LfUiFrame *root;

	state->typing = typing;
	root = lf_ui_manager_get_frame(w->ui, LF_UI_QUEST_LOG_WINDOW_NAME);
	if (typing && root != NULL)
		lf_ui_manager_set_focus(w->ui, root);
	else if (!typing && root != NULL && lf_ui_manager_get_focus(w->ui) == root)
		lf_ui_manager_set_focus(w->ui, NULL);
}

static void
log_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfQuestGuidance *guidance;
	LogState *state;

	(void)args;
	state = log_state(w->ui);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	guidance = session_guidance(session);
	if (id != ACT_SEARCH && state->typing)
		set_typing(w, state, FALSE);
	set_status(state, NULL);

	if (id >= ACT_ROW && id < ACT_ROW + LF_UI_QUEST_LOG_ROWS) {
		guint index;

		index = state->first + (guint)(id - ACT_ROW);
		if (index < state->rows->len && !g_array_index(state->rows, Row, index).header)
			state->selected = g_array_index(state->rows, Row, index).uid;
	} else {
		switch (id) {
		case ACT_TRACK:
			if (guidance != NULL && state->selected != 0) {
				gboolean on;

				on = !lf_quest_guidance_is_tracked(guidance, state->selected);
				if (!lf_quest_guidance_set_tracked(guidance, state->selected, on) && on)
					set_status(state, LF_N("The tracker is full, or this quest cannot be tracked."));
			}
			break;
		case ACT_ABANDON:
			if (guidance != NULL && state->selected != 0) {
				gboolean ok;

				if (lf_quest_guidance_is_abandoned(guidance, state->selected))
					ok = lf_quest_guidance_reclaim(guidance, state->selected, &error);
				else
					ok = lf_quest_guidance_abandon(guidance, state->selected, &error);
				if (!ok)
					set_status(state, error->message);
			}
			break;
		case ACT_MAP:
			if (guidance != NULL && state->selected != 0) {
				guint64 uid;

				/* the map opens instead of the log (DFU HandleQuestClicks) */
				uid = state->selected;
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_QUEST_LOG);
				if (lf_ui_guidance_show_quest_place(w->ui, uid))
					return;
				lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_QUEST_LOG);
				state = log_state(w->ui);
				if (state == NULL)
					return;
				set_status(state, LF_N("The map cannot show this quest's place here."));
			}
			break;
		case ACT_REPAIR:
			if (guidance != NULL) {
				g_autofree gchar *note = NULL;
				guint fixed;

				fixed = lf_quest_guidance_repair(guidance);
				note = fixed > 0 ? g_strdup_printf(LF_TR("Repaired the active quests: %u put right."), fixed)
				                 : g_strdup(LF_N("The active quests are in order."));
				set_status(state, note);
			}
			break;
		case ACT_FILTER:
			state->filter = (LfQuestLogFilter)(((gint)state->filter + 1) % 4);
			state->first = 0;
			break;
		case ACT_SORT:
			state->sort = (LfQuestLogSort)(((gint)state->sort + 1) % 4);
			state->first = 0;
			break;
		case ACT_GUIDE:
			/* the character's own tier: journal, town, exact, the option */
			if (guidance != NULL) {
				gint tier;

				tier = lf_quest_guidance_get_character_tier(guidance);
				tier = tier < 0 ? 0 : (tier >= (gint)LF_QUEST_GUIDANCE_TIER_EXACT ? -1 : tier + 1);
				lf_quest_guidance_set_character_tier(guidance, tier);
			}
			break;
		case ACT_UP:
			if (state->first > 0)
				state->first--;
			break;
		case ACT_DOWN:
			if (state->first + 1 < state->rows->len)
				state->first++;
			break;
		case ACT_SEARCH:
			set_typing(w, state, !state->typing);
			break;
		case ACT_CLOSE:
		default:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_QUEST_LOG);
			return;
		}
	}
	reload(w, state);
	refresh(w);
}

/* typing into the search; Enter and Escape stop typing */
static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	LogState *state;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = log_state(w->ui);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (state != NULL && key != NULL && state->typing) {
		if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0 ||
		    g_ascii_strcasecmp(key, "Escape") == 0) {
			set_typing(w, state, FALSE);
		} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
			if (state->search->len > 0)
				g_string_truncate(state->search, state->search->len - 1);
		} else if (g_ascii_strcasecmp(key, "Space") == 0) {
			if (state->search->len < SEARCH_MAX_CHARS)
				g_string_append_c(state->search, ' ');
		} else if (strlen(key) == 1 && g_ascii_isprint(key[0]) &&
		           state->search->len < SEARCH_MAX_CHARS) {
			g_string_append_c(state->search, g_ascii_tolower(key[0]));
		}
		state->first = 0;
		reload(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* the guidance changed (a quest tracked, a step logged): read it again */
static void
on_guidance_changed(
	LfQuestGuidance *guidance,
	gpointer         user_data
){
	LfUiManager *ui;
	LfUiWindows *w;
	LogState *state;

	(void)guidance;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	state = log_state(ui);
	if (w == NULL || state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG))
		return;
	reload(w, state);
	refresh(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LogState *state;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = log_state(w->ui);
	if (state != NULL) {
		LfQuestGuidance *guidance;

		/* follow the guidance (connected once it exists) */
		session = lf_ui_windows_get_session(w);
		guidance = session_guidance(session);
		if (guidance != NULL && state->changed_id == 0) {
			g_weak_ref_set(&state->guidance, guidance);
			/* plain: log_state_free() disconnects while the guidance lives */
			state->changed_id = g_signal_connect(guidance, "changed",
			                                     G_CALLBACK(on_guidance_changed), w->ui);
		}
		set_typing(w, state, FALSE);
		set_status(state, NULL);
		reload(w, state);
		refresh(w);
	}
	(void)frame;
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
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 10.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, log_action, id);
	return frame;
}

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

/* a small grey caption before a button of the second row */
static void
caption(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, 182.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.65f, 0.6f, 0.5f, 1.0f);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
}

LfUiFrame *
lf_ui_quest_log_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	LogState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_QUEST_LOG_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_QUEST_LOG_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(LogState, 1);
	state->filter = LF_QUEST_LOG_FILTER_ACTIVE;
	state->sort = LF_QUEST_LOG_SORT_ZONE;
	state->search = g_string_new(NULL);
	state->rows = g_array_new(FALSE, FALSE, sizeof(Row));
	g_array_set_clear_func(state->rows, row_clear);
	g_weak_ref_init(&state->guidance, NULL);
	g_object_set_data_full(G_OBJECT(ui), LOG_STATE_KEY, state, log_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_QUEST_LOG_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL)
		lf_ui_frame_set_keyboard_enabled(root, TRUE);
	/* a dark parchment with a gold rim */
	fill(w, panel, "QuestLogWindowRim", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H,
	     0.55f, 0.42f, 0.18f, 1.0f, &local);
	fill(w, panel, "QuestLogWindowBack", 1.0f, 1.0f, LF_UI_WIN_NATIVE_W - 2.0f, LF_UI_WIN_NATIVE_H - 2.0f,
	     0.13f, 0.10f, 0.07f, 0.97f, &local);
	fill(w, panel, "QuestLogWindowListBack", LIST_X - 2.0f, LIST_Y - 1.0f, LIST_W + 4.0f,
	     ROW_H * (gfloat)LF_UI_QUEST_LOG_ROWS + 2.0f, 0.08f, 0.06f, 0.04f, 1.0f, &local);
	fill(w, panel, "QuestLogWindowDetailsBack", DETAILS_X - 2.0f, DETAILS_Y - 1.0f, DETAILS_W + 4.0f,
	     DETAILS_H + 2.0f, 0.18f, 0.15f, 0.10f, 1.0f, &local);
	child = lf_ui_win_make(w, "FontString", "QuestLogWindowTitle", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
	}

	/* --- the list --- */
	for (i = 0; i < LF_UI_QUEST_LOG_ROWS && local == NULL; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *back_name = NULL;
		g_autofree gchar *text_name = NULL;
		LfUiFrame *row;

		name = g_strdup_printf("QuestLogWindowRow%u", i);
		back_name = g_strdup_printf("QuestLogWindowRow%uBack", i);
		text_name = g_strdup_printf("QuestLogWindowRow%uText", i);
		row = lf_ui_win_make(w, "Button", name, panel, &local);
		if (row == NULL)
			break;
		lf_ui_win_place(row, LIST_X, LIST_Y + ROW_H * (gfloat)i, LIST_W, ROW_H);
		lf_ui_win_on_click(row, w, log_action, ACT_ROW + (gint)i);
		child = fill(w, row, back_name, 0.0f, 0.0f, LIST_W, ROW_H, 0.45f, 0.35f, 0.15f, 0.55f, &local);
		if (child != NULL)
			lf_ui_frame_hide(child);
		child = lf_ui_win_make(w, "FontString", text_name, row, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 2.0f, 1.0f, LIST_W - 4.0f, ROW_H - 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		}
	}
	button(w, panel, "QuestLogWindowUp", LF_N("Up"), LIST_X, 168.0f, 57.0f, ACT_UP, &local);
	button(w, panel, "QuestLogWindowDown", LF_N("Down"), LIST_X + 61.0f, 168.0f, 57.0f, ACT_DOWN, &local);
	child = button(w, panel, "QuestLogWindowSearchButton", "", LIST_X, 181.0f, LIST_W, ACT_SEARCH, &local);
	child = lf_ui_win_make(w, "FontString", "QuestLogWindowSearch", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, LIST_X + 2.0f, 182.0f, LIST_W - 4.0f, 9.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}

	/* --- the details --- */
	child = lf_ui_win_make(w, "FontString", "QuestLogWindowDetails", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, DETAILS_X, DETAILS_Y, DETAILS_W, DETAILS_H);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	}

	/* --- the buttons: the quest's on the first row, the view's on the
	 *     second (each with a small caption), Close in the corner --- */
	button(w, panel, "QuestLogWindowTrack", LF_N("Track"), 130.0f, 168.0f, 44.0f, ACT_TRACK, &local);
	button(w, panel, "QuestLogWindowAbandon", LF_N("Abandon"), 176.0f, 168.0f, 48.0f, ACT_ABANDON, &local);
	button(w, panel, "QuestLogWindowMap", LF_N("Map"), 226.0f, 168.0f, 32.0f, ACT_MAP, &local);
	button(w, panel, "QuestLogWindowRepair", LF_N("Repair"), 260.0f, 168.0f, 54.0f, ACT_REPAIR, &local);
	caption(w, panel, "QuestLogWindowFilterCaption", LF_N("Show"), 130.0f, &local);
	button(w, panel, "QuestLogWindowFilter", LF_N("Active"), 150.0f, 181.0f, 50.0f, ACT_FILTER, &local);
	caption(w, panel, "QuestLogWindowSortCaption", LF_N("By"), 204.0f, &local);
	button(w, panel, "QuestLogWindowSort", LF_N("Zone"), 216.0f, 181.0f, 30.0f, ACT_SORT, &local);
	caption(w, panel, "QuestLogWindowGuideCaption", LF_N("Guide"), 250.0f, &local);
	button(w, panel, "QuestLogWindowGuide", LF_N("Journal"), 274.0f, 181.0f, 40.0f, ACT_GUIDE, &local);
	button(w, panel, "QuestLogWindowClose", LF_N("Close"), 284.0f, 3.0f, 30.0f, ACT_CLOSE, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_QUEST_LOG_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/* --- script and test entry points --- */

gboolean
lf_ui_quest_log_window_refresh(LfUiManager *ui)
{
	LfUiWindows *w;
	LogState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = log_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	reload(w, state);
	refresh(w);
	return TRUE;
}

guint
lf_ui_quest_log_window_get_row_count(LfUiManager *ui)
{
	LogState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = log_state(ui);
	return state != NULL ? state->rows->len : 0;
}

guint64
lf_ui_quest_log_window_get_selected(LfUiManager *ui)
{
	LogState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = log_state(ui);
	return state != NULL ? state->selected : 0;
}

gboolean
lf_ui_quest_log_window_select(
	LfUiManager *ui,
	guint64      uid
){
	LfUiWindows *w;
	LogState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = log_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	reload(w, state);
	for (i = 0; i < state->rows->len; i++) {
		const Row *row;

		row = &g_array_index(state->rows, Row, i);
		if (!row->header && row->uid == uid) {
			state->selected = uid;
			/* keep the row in view */
			if (i < state->first || i >= state->first + LF_UI_QUEST_LOG_ROWS)
				state->first = i;
			reload(w, state);
			refresh(w);
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_ui_quest_log_window_click(
	LfUiManager *ui,
	const gchar *name
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	full = g_strdup_printf("QuestLogWindow%s", strcmp(name, "Search") == 0 ? "SearchButton" : name);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_quest_log_window_set_view(
	LfUiManager      *ui,
	LfQuestLogFilter  filter,
	LfQuestLogSort    sort,
	const gchar      *search
){
	LfUiWindows *w;
	LogState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = log_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	state->filter = filter;
	state->sort = sort;
	g_string_assign(state->search, search != NULL ? search : "");
	state->first = 0;
	reload(w, state);
	refresh(w);
	return TRUE;
}

const gchar *
lf_ui_quest_log_window_get_details(LfUiManager *ui)
{
	LogState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = log_state(ui);
	return state != NULL ? state->details : NULL;
}
