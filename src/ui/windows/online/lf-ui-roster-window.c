/*
 * lf-ui-roster-window.c - the roster window: who is online, friends and
 * ignored players
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.2.  Built on first use like the online window; the state
 * (page, filter, scroll, choice, the presence's handlers) is object
 * data of the UI manager.  Every button only asks the server through
 * the presence; the lists change when the server says so.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define RW_STATE_KEY "lf-ui-roster-window"

#define ROW_TOP  (34.0f)
#define ROW_H    (12.0f)
#define BUTTON_H (11.0f)

enum {
	ACT_ROW0,          /* ACT_ROW0 + row */
	ACT_PLAYERS = 32,
	ACT_FRIENDS,
	ACT_FILTER,
	ACT_PREVIOUS,
	ACT_NEXT,
	ACT_WHISPER,
	ACT_FRIEND,
	ACT_IGNORE,
	ACT_REPORT,
	ACT_CLOSE
};

typedef struct {
	gboolean          friends;     /* the Friends page */
	gchar            *filter;      /* casefolded, NULL for all */
	guint             first;       /* the first row's index */
	gchar            *selected;    /* a display name */
	LfOnlinePresence *presence;    /* weak */
	gulong            roster_id;
	gulong            friends_id;
} RwState;

static void
unwatch(RwState *state)
{
	if (state->presence == NULL)
		return;
	g_signal_handler_disconnect(state->presence, state->roster_id);
	g_signal_handler_disconnect(state->presence, state->friends_id);
	g_object_remove_weak_pointer(G_OBJECT(state->presence), (gpointer *)&state->presence);
	state->presence = NULL;
}

static void
rw_state_free(gpointer data)
{
	RwState *state;

	state = (RwState *)data;
	unwatch(state);
	g_free(state->filter);
	g_free(state->selected);
	g_free(state);
}

static RwState *
rw_state(LfUiManager *ui)
{
	RwState *state;

	state = (RwState *)g_object_get_data(G_OBJECT(ui), RW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(RwState, 1);
		g_object_set_data_full(G_OBJECT(ui), RW_STATE_KEY, state, rw_state_free);
	}
	return state;
}

static LfOnlinePresence *
presence_of(LfUiManager *ui)
{
	LfOnlineClient *client;

	client = lf_ui_online_window_get_client(ui);
	return client != NULL ? lf_online_client_get_presence(client) : NULL;
}

static gboolean
passes(
	RwState     *state,
	const gchar *name
){
	g_autofree gchar *folded = NULL;

	if (state->filter == NULL)
		return TRUE;
	folded = g_utf8_casefold(name, -1);
	return strstr(folded, state->filter) != NULL;
}

/* where a room key is, in words */
static gchar *
describe_room(
	const gchar *room,
	gboolean     here
){
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	if (here)
		return g_strdup(LF_TR("here"));
	if (room == NULL || room[0] == '\0' || !lf_online_room_key_parse(room, &kind, &x, &y))
		return g_strdup(LF_TR("travelling"));
	switch (kind) {
	case LF_ONLINE_SPACE_DUNGEON:
		return g_strdup_printf(LF_TR("a dungeon at %d,%d"), x, y);
	case LF_ONLINE_SPACE_INTERIOR:
		return g_strdup(LF_TR("indoors"));
	case LF_ONLINE_SPACE_EXTERIOR:
	default:
		return g_strdup_printf(LF_TR("outside at %d,%d"), x, y);
	}
}

/* the rows of the page (all, not just the visible ones): (name, text) */
static GPtrArray *
page_rows(
	LfUiManager  *ui,
	GPtrArray   **names
){
	LfOnlinePresence *presence;
	RwState *state;
	GPtrArray *rows;
	guint i;

	state = rw_state(ui);
	rows = g_ptr_array_new_with_free_func(g_free);
	*names = g_ptr_array_new_with_free_func(g_free);
	presence = presence_of(ui);
	if (presence == NULL)
		return rows;

	if (!state->friends) {
		g_autoptr(GPtrArray) roster = lf_online_presence_get_roster(presence);

		for (i = 0; i < roster->len; i++) {
			LfOnlineRosterEntry *entry;
			g_autofree gchar *where = NULL;
			const gchar *name;
			const gchar *tag;
			LfOnlineRosterFlags flags;
			LfOnlineRole role;

			entry = (LfOnlineRosterEntry *)g_ptr_array_index(roster, i);
			name = lf_online_roster_entry_get_display_name(entry);
			if (!passes(state, name))
				continue;
			flags = lf_online_roster_entry_get_flags(entry);
			role = lf_online_roster_entry_get_role(entry);
			tag = lf_online_roster_entry_get_guild_tag(entry);
			where = describe_room(lf_online_roster_entry_get_room(entry),
			                      (flags & LF_ONLINE_ROSTER_SAME_ROOM) != 0);
			g_ptr_array_add(*names, g_strdup(name));
			g_ptr_array_add(rows, g_strdup_printf("%s%s%s%s%s - %s%s%s",
			                                      (flags & LF_ONLINE_ROSTER_FRIEND) != 0 ? "* " : "",
			                                      name, tag[0] != '\0' ? " <" : "", tag,
			                                      tag[0] != '\0' ? ">" : "", where,
			                                      role == LF_ONLINE_ROLE_ADMIN ? LF_TR(" (admin)")
			                                      : role == LF_ONLINE_ROLE_MODERATOR ? LF_TR(" (moderator)") : "",
			                                      (flags & LF_ONLINE_ROSTER_GUEST) != 0 ? LF_TR(" (guest)") : ""));
		}
		return rows;
	}

	{
		g_autoptr(GPtrArray) friends = lf_online_presence_get_friends(presence);

		for (i = 0; i < friends->len; i++) {
			LfOnlineFriend *friend;
			g_autofree gchar *what = NULL;
			const gchar *name;

			friend = (LfOnlineFriend *)g_ptr_array_index(friends, i);
			name = lf_online_friend_get_display_name(friend);
			if (!passes(state, name))
				continue;
			switch (lf_online_friend_get_state(friend)) {
			case LF_ONLINE_FRIEND_OUTGOING:
				what = g_strdup(LF_TR("asked"));
				break;
			case LF_ONLINE_FRIEND_INCOMING:
				what = g_strdup(LF_TR("asks to be your friend"));
				break;
			case LF_ONLINE_FRIEND_IGNORED:
				what = g_strdup(LF_TR("ignored"));
				break;
			case LF_ONLINE_FRIEND_FRIEND:
			default: {
				g_autofree gchar *where = NULL;

				if (lf_online_friend_is_online(friend)) {
					where = describe_room(lf_online_friend_get_room(friend), FALSE);
					what = g_strdup_printf(LF_TR("online, %s"), where);
				} else {
					what = g_strdup(LF_TR("offline"));
				}
				break;
			}
			}
			g_ptr_array_add(*names, g_strdup(name));
			g_ptr_array_add(rows, g_strdup_printf("%s - %s", name, what));
		}
	}
	return rows;
}

gchar **
lf_ui_roster_window_get_rows(LfUiManager *ui)
{
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GPtrArray) names = NULL;
	GPtrArray *out;
	RwState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = rw_state(ui);
	rows = page_rows(ui, &names);
	out = g_ptr_array_new();
	for (i = state->first; i < rows->len && i < state->first + LF_UI_ROSTER_WINDOW_ROWS; i++)
		g_ptr_array_add(out, g_strdup((const gchar *)g_ptr_array_index(rows, i)));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

static void
refresh(LfUiWindows *w)
{
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autofree gchar *count = NULL;
	RwState *state;
	guint i;

	state = rw_state(w->ui);
	rows = page_rows(w->ui, &names);
	if (state->first >= rows->len)
		state->first = rows->len > 0 ? (rows->len - 1) / LF_UI_ROSTER_WINDOW_ROWS *
		                               LF_UI_ROSTER_WINDOW_ROWS : 0;
	for (i = 0; i < LF_UI_ROSTER_WINDOW_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;
		LfUiFrame *frame;
		guint index;

		index = state->first + i;
		name = g_strdup_printf(LF_UI_ROSTER_WINDOW_NAME "Row%u", i);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (frame == NULL)
			continue;
		if (index < rows->len) {
			const gchar *who;

			who = (const gchar *)g_ptr_array_index(names, index);
			text = g_strdup_printf("%s%s", g_strcmp0(who, state->selected) == 0 ? "> " : "",
			                       (const gchar *)g_ptr_array_index(rows, index));
			lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
			lf_ui_frame_show(frame);
		} else {
			lf_ui_button_set_text(LF_UI_BUTTON(frame), "");
			lf_ui_frame_hide(frame);
		}
	}
	count = state->filter != NULL
	        ? g_strdup_printf(LF_TR("%u shown (filter: %s)"), rows->len, state->filter)
	        : g_strdup_printf(LF_TR("%u shown"), rows->len);
	lf_ui_win_set_text(w, LF_UI_ROSTER_WINDOW_NAME "Count", count);
	{
		LfUiFrame *players;
		LfUiFrame *friends;

		players = lf_ui_win_get(w, LF_UI_ROSTER_WINDOW_NAME "Players", LF_TYPE_UI_BUTTON);
		friends = lf_ui_win_get(w, LF_UI_ROSTER_WINDOW_NAME "Friends", LF_TYPE_UI_BUTTON);
		if (players != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(players),
			                      state->friends ? LF_TR("Players") : LF_TR("[Players]"));
		if (friends != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(friends),
			                      state->friends ? LF_TR("[Friends]") : LF_TR("Friends"));
	}
}

static void
refresh_if_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ROSTER))
		refresh(w);
}

static void
on_changed(
	LfOnlinePresence *presence,
	gpointer          user_data
){
	(void)presence;
	refresh_if_open(LF_UI_MANAGER(user_data));
}

static void
watch_presence(LfUiManager *ui)
{
	LfOnlinePresence *presence;
	RwState *state;

	state = rw_state(ui);
	presence = presence_of(ui);
	if (presence == state->presence)
		return;
	unwatch(state);
	if (presence == NULL)
		return;
	state->presence = presence;
	g_object_add_weak_pointer(G_OBJECT(presence), (gpointer *)&state->presence);
	state->roster_id = g_signal_connect(presence, "roster-changed", G_CALLBACK(on_changed), ui);
	state->friends_id = g_signal_connect(presence, "friends-changed", G_CALLBACK(on_changed), ui);
}

void
lf_ui_roster_window_show_friends(
	LfUiManager *ui,
	gboolean     friends
){
	RwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = rw_state(ui);
	state->friends = friends;
	state->first = 0;
	g_clear_pointer(&state->selected, g_free);
	refresh_if_open(ui);
}

void
lf_ui_roster_window_set_filter(
	LfUiManager *ui,
	const gchar *filter
){
	RwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = rw_state(ui);
	g_clear_pointer(&state->filter, g_free);
	if (filter != NULL && filter[0] != '\0')
		state->filter = g_utf8_casefold(filter, -1);
	state->first = 0;
	refresh_if_open(ui);
}

gboolean
lf_ui_roster_window_select(
	LfUiManager *ui,
	guint        row
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GPtrArray) names = NULL;
	RwState *state;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = rw_state(ui);
	rows = page_rows(ui, &names);
	index = state->first + row;
	if (row >= LF_UI_ROSTER_WINDOW_ROWS || index >= names->len)
		return FALSE;
	g_free(state->selected);
	state->selected = g_strdup((const gchar *)g_ptr_array_index(names, index));
	refresh_if_open(ui);
	return TRUE;
}

const gchar *
lf_ui_roster_window_get_selected(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return rw_state(ui)->selected;
}

/* --- the buttons' requests --- */

static void
say_error(
	LfUiManager *ui,
	GError      *error
){
	LfOnlinePresence *presence;

	presence = presence_of(ui);
	if (presence != NULL && error != NULL)
		lf_online_presence_add_system_line(presence, error->message);
}

static void
on_whisper(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfOnlinePresence *presence;

	presence = presence_of(ui);
	if (text == NULL || text[0] == '\0' || presence == NULL)
		return;
	if (!lf_online_presence_send_chat(presence, LF_ONLINE_CHAT_WHISPER, (const gchar *)user_data,
	                                  text, &error))
		say_error(ui, error);
}

static void
on_report(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfOnlinePresence *presence;

	presence = presence_of(ui);
	if (text == NULL || text[0] == '\0' || presence == NULL)
		return;
	if (!lf_online_presence_send_social(presence, LF_ONLINE_SOCIAL_REPORT, (const gchar *)user_data,
	                                    text, &error))
		say_error(ui, error);
}

static void
on_filter(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	(void)user_data;
	if (text != NULL)
		lf_ui_roster_window_set_filter(ui, text);
}

/* the chosen player's friend state, or -1 for none */
static gint
friend_state(
	LfOnlinePresence *presence,
	const gchar      *name
){
	g_autoptr(GPtrArray) friends = NULL;
	gint found;
	guint i;

	found = -1;
	friends = lf_online_presence_get_friends(presence);
	for (i = 0; i < friends->len; i++) {
		LfOnlineFriend *friend;

		friend = (LfOnlineFriend *)g_ptr_array_index(friends, i);
		if (g_utf8_collate(lf_online_friend_get_display_name(friend), name) != 0)
			continue;
		/* an ignored entry and a friendship may both exist: the friend wins */
		if (found < 0 || lf_online_friend_get_state(friend) != LF_ONLINE_FRIEND_IGNORED)
			found = (gint)lf_online_friend_get_state(friend);
	}
	return found;
}

static gboolean
is_ignored(
	LfOnlinePresence *presence,
	const gchar      *name
){
	g_autoptr(GPtrArray) friends = NULL;
	guint i;

	friends = lf_online_presence_get_friends(presence);
	for (i = 0; i < friends->len; i++) {
		LfOnlineFriend *friend;

		friend = (LfOnlineFriend *)g_ptr_array_index(friends, i);
		if (lf_online_friend_get_state(friend) == LF_ONLINE_FRIEND_IGNORED &&
		    g_utf8_collate(lf_online_friend_get_display_name(friend), name) == 0)
			return TRUE;
	}
	return FALSE;
}

static void
rw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	LfOnlinePresence *presence;
	RwState *state;
	const gchar *who;

	(void)args;
	state = rw_state(w->ui);
	presence = presence_of(w->ui);
	who = state->selected;
	if (id >= ACT_ROW0 && id < ACT_ROW0 + LF_UI_ROSTER_WINDOW_ROWS) {
		lf_ui_roster_window_select(w->ui, (guint)(id - ACT_ROW0));
		return;
	}
	switch (id) {
	case ACT_PLAYERS:
		lf_ui_roster_window_show_friends(w->ui, FALSE);
		break;
	case ACT_FRIENDS:
		lf_ui_roster_window_show_friends(w->ui, TRUE);
		break;
	case ACT_FILTER:
		lf_ui_input_box_open(w->ui, LF_TR("Show names with (empty: all)"), NULL,
		                     LF_ONLINE_MAX_DISPLAY_NAME, on_filter, NULL, NULL);
		break;
	case ACT_PREVIOUS:
		state->first = state->first >= LF_UI_ROSTER_WINDOW_ROWS
		               ? state->first - LF_UI_ROSTER_WINDOW_ROWS : 0;
		refresh(w);
		break;
	case ACT_NEXT:
		state->first += LF_UI_ROSTER_WINDOW_ROWS;
		refresh(w);
		break;
	case ACT_WHISPER:
		if (who != NULL) {
			g_autofree gchar *label = g_strdup_printf(LF_TR("Whisper to %s"), who);

			lf_ui_input_box_open(w->ui, label, NULL, 255, on_whisper, g_strdup(who), g_free);
		}
		break;
	case ACT_FRIEND:
		if (who != NULL && presence != NULL) {
			gint current;
			LfOnlineSocialAction action;

			/* ask, accept, or end, by what the list says */
			current = friend_state(presence, who);
			action = current == LF_ONLINE_FRIEND_INCOMING ? LF_ONLINE_SOCIAL_FRIEND_ACCEPT
			         : current == LF_ONLINE_FRIEND_FRIEND || current == LF_ONLINE_FRIEND_OUTGOING
			         ? LF_ONLINE_SOCIAL_FRIEND_REMOVE : LF_ONLINE_SOCIAL_FRIEND_REQUEST;
			if (!lf_online_presence_send_social(presence, action, who, NULL, &error))
				say_error(w->ui, error);
		}
		break;
	case ACT_IGNORE:
		if (who != NULL && presence != NULL &&
		    !lf_online_presence_send_social(presence,
		                                    is_ignored(presence, who) ? LF_ONLINE_SOCIAL_UNIGNORE
		                                                              : LF_ONLINE_SOCIAL_IGNORE,
		                                    who, NULL, &error))
			say_error(w->ui, error);
		break;
	case ACT_REPORT:
		if (who != NULL) {
			g_autofree gchar *label = g_strdup_printf(LF_TR("Why do you report %s?"), who);

			lf_ui_input_box_open(w->ui, label, NULL, 255, on_report, g_strdup(who), g_free);
		}
		break;
	case ACT_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ROSTER);
		break;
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
	watch_presence(w->ui);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *part,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	name = g_strconcat(LF_UI_ROSTER_WINDOW_NAME, part, NULL);
	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, rw_action, id);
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
	LfUiFrame *back;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_ROSTER_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_ROSTER_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.06f, 0.07f, 0.10f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_ROSTER_WINDOW_NAME LF_N("Title"), panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 7.0f, 100.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_TR("Players online"));
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_ROSTER_WINDOW_NAME LF_N("Count"), panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 140.0f, 21.0f, 172.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.75f, 0.7f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		button(w, panel, LF_N("Players"), LF_TR("Players"), 8.0f, 20.0f, 60.0f, ACT_PLAYERS, &local);
		button(w, panel, LF_N("Friends"), LF_TR("Friends"), 72.0f, 20.0f, 60.0f, ACT_FRIENDS, &local);
		for (i = 0; i < LF_UI_ROSTER_WINDOW_ROWS; i++) {
			g_autofree gchar *part = g_strdup_printf("Row%u", i);

			button(w, panel, part, "", 8.0f, ROW_TOP + (gfloat)i * ROW_H, 304.0f,
			       ACT_ROW0 + (gint)i, &local);
		}
		button(w, panel, LF_N("Filter"), LF_TR("Filter"), 8.0f, 160.0f, 60.0f, ACT_FILTER, &local);
		button(w, panel, LF_N("Previous"), LF_TR("Previous"), 72.0f, 160.0f, 56.0f, ACT_PREVIOUS,
		       &local);
		button(w, panel, LF_N("Next"), LF_TR("Next"), 132.0f, 160.0f, 56.0f, ACT_NEXT, &local);
		button(w, panel, LF_N("Close"), LF_TR("Close"), 252.0f, 160.0f, 60.0f, ACT_CLOSE, &local);
		button(w, panel, LF_N("Whisper"), LF_TR("Whisper"), 8.0f, 180.0f, 72.0f, ACT_WHISPER, &local);
		button(w, panel, LF_N("Friend"), LF_TR("Friend"), 84.0f, 180.0f, 72.0f, ACT_FRIEND, &local);
		button(w, panel, LF_N("Ignore"), LF_TR("Ignore"), 160.0f, 180.0f, 72.0f, ACT_IGNORE, &local);
		button(w, panel, LF_N("Report"), LF_TR("Report"), 236.0f, 180.0f, 76.0f, ACT_REPORT, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_ROSTER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the roster window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

gboolean
lf_ui_roster_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GError) send_error = NULL;
	LfOnlinePresence *presence;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	presence = presence_of(ui);
	if (w == NULL || presence == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_ROSTER_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("roster window: %s", error->message);
		return FALSE;
	}
	watch_presence(ui);
	/* the roster afresh; offline the window shows what it has */
	lf_online_presence_send_social(presence, LF_ONLINE_SOCIAL_ROSTER, NULL, NULL, &send_error);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ROSTER)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_ROSTER);
}

gboolean
lf_ui_roster_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_ROSTER))
		return FALSE;
	full = g_strconcat(LF_UI_ROSTER_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}
