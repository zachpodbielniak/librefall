/*
 * lf-ui-finder-window.c - the group finder window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  A 320x200 panel built the first time it opens (the
 * online feature's "group-finder" action or lf.finder.open_window()), like
 * the online window.  The rows: the activity's kind (dungeon, delve,
 * raid) and a delve's tier, where (the place typed as "x,y Name" or the
 * player's own place), the roles offered (tank, healer, damage); four
 * status lines (the queue, the group found and its members, the
 * instance and its shared quest); the buttons the player's standing
 * allows (Queue, Leave, Accept, Decline, Enter, Quit, Close).  The window
 * keeps nothing of its own but the choices; the state is the server's
 * (#LfOnlineFinder).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <stdlib.h>
#include <string.h>

#define FW_STATE_KEY "lf-ui-finder-window"

#define ROW_TOP  (24.0f)
#define ROW_H    (15.0f)
#define BUTTON_H (11.0f)
#define LINE_CHARS (54)
#define STATUS_LINES (5)

enum {
	ACT_KIND,
	ACT_TIER,
	ACT_WHERE,
	ACT_HERE,
	ACT_TANK,
	ACT_HEALER,
	ACT_DAMAGE,
	ACT_QUEUE,
	ACT_LEAVE,
	ACT_ACCEPT,
	ACT_DECLINE,
	ACT_ENTER,
	ACT_QUIT,
	ACT_CLOSE
};

typedef struct {
	LfOnlineFinder      *finder;     /* owned */
	gulong               changed_id;
	gulong               event_id;
	LfUiFinderEnterFunc  enter;
	gpointer             enter_data;
	GDestroyNotify       enter_destroy;
	/* the choices */
	LfFinderKind         kind;
	gint                 map_x;      /* -1: none yet */
	gint                 map_y;
	guint                tier;
	gchar               *name;
	guint                roles;
	/* where the player stands */
	gint                 here_x;
	gint                 here_y;
	gchar               *here_name;
	gchar               *note;       /* the last refusal or event, said once */
} FwState;

static void
fw_state_free(gpointer data)
{
	FwState *state;

	state = (FwState *)data;
	if (state->finder != NULL) {
		g_clear_signal_handler(&state->changed_id, state->finder);
		g_clear_signal_handler(&state->event_id, state->finder);
	}
	g_clear_object(&state->finder);
	if (state->enter_destroy != NULL && state->enter_data != NULL)
		state->enter_destroy(state->enter_data);
	g_free(state->name);
	g_free(state->here_name);
	g_free(state->note);
	g_free(state);
}

static FwState *
fw_state(LfUiManager *ui)
{
	FwState *state;

	state = (FwState *)g_object_get_data(G_OBJECT(ui), FW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(FwState, 1);
		state->kind = LF_FINDER_KIND_DUNGEON;
		state->map_x = state->map_y = -1;
		state->here_x = state->here_y = -1;
		state->tier = 1;
		state->roles = LF_FINDER_ROLES_ALL;
		g_object_set_data_full(G_OBJECT(ui), FW_STATE_KEY, state, fw_state_free);
	}
	return state;
}

static void
set_note(
	FwState     *state,
	const gchar *note
){
	g_free(state->note);
	state->note = g_strdup(note);
}

/* ------------------------------------------------------------------ */
/* Text                                                               */

static const gchar *
role_name(gint role)
{
	switch (role) {
	case LF_BOT_ROLE_TANK:
		return LF_TR("tank");
	case LF_BOT_ROLE_HEALER:
		return LF_TR("healer");
	case LF_BOT_ROLE_DAMAGE:
	default:
		return LF_TR("damage");
	}
}

static const gchar *
kind_name(LfFinderKind kind)
{
	switch (kind) {
	case LF_FINDER_KIND_DELVE:
		return LF_TR("Delve");
	case LF_FINDER_KIND_RAID:
		return LF_TR("Raid");
	case LF_FINDER_KIND_RANDOM:
		return LF_TR("Random dungeon");
	case LF_FINDER_KIND_DUNGEON:
	default:
		return LF_TR("Dungeon");
	}
}

gchar *
lf_ui_finder_window_describe(LfOnlineFinder *finder)
{
	LfOnlineClient *client;
	const gchar *name;
	const gchar *room;
	guint objective;
	guint queued;
	guint seconds;
	gboolean completed;
	gint64 waited;
	guint progress;

	client = finder != NULL ? lf_online_finder_get_client(finder) : NULL;
	if (client == NULL)
		return g_strdup(LF_TR("Online play is off (features: online)."));
	if (lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE)
		return g_strdup(LF_TR("Not connected: the group finder is the realm's."));

	name = lf_online_finder_get_activity(finder, NULL, NULL, NULL, NULL);
	switch (lf_online_finder_get_status(finder)) {
	case LF_FINDER_STATUS_QUEUED:
		waited = lf_online_finder_get_wait(finder, &queued);
		return g_strdup_printf(LF_TR("Queued for %s: %lld s so far, %u waiting."), name,
		                       (long long)waited, queued);
	case LF_FINDER_STATUS_PROPOSED:
		lf_online_finder_get_proposal(finder, &seconds);
		return g_strdup_printf(LF_TR("A group for %s: you are its %s. Accept within %u s."), name,
		                       role_name(lf_online_finder_get_role(finder)), seconds);
	case LF_FINDER_STATUS_INSTANCE:
		progress = lf_online_finder_get_progress(finder, &objective, &completed);
		lf_online_finder_get_instance(finder, &room);
		if (completed)
			return g_strdup_printf(LF_TR("%s: done, %u foes slain. Quit when you are ready."), name,
			                       progress);
		if (objective > 0)
			return g_strdup_printf(LF_TR("%s, as %s: %u of %u foes slain."), name,
			                       role_name(lf_online_finder_get_role(finder)), progress, objective);
		return g_strdup_printf(LF_TR("%s, as %s: the instance is ready."), name,
		                       role_name(lf_online_finder_get_role(finder)));
	case LF_FINDER_STATUS_IDLE:
	default:
		return g_strdup(LF_TR("Not queued: choose an activity and your roles, then Queue."));
	}
}

/* the members, one short entry each, as one text */
static gchar *
describe_members(LfOnlineFinder *finder)
{
	GVariantIter iter;
	const gchar *account;
	const gchar *display;
	guint8 role;
	guint8 state;
	gboolean bot;
	GString *out;

	out = g_string_new(NULL);
	g_variant_iter_init(&iter, lf_online_finder_get_members(finder));
	while (g_variant_iter_next(&iter, "(&s&syyb)", &account, &display, &role, &state, &bot)) {
		const gchar *mark;

		(void)account;
		switch ((LfFinderMemberState)state) {
		case LF_FINDER_MEMBER_ACCEPTED:
		case LF_FINDER_MEMBER_INSIDE:
			mark = "+";
			break;
		case LF_FINDER_MEMBER_OFFLINE:
			mark = "~";
			break;
		case LF_FINDER_MEMBER_PENDING:
		case LF_FINDER_MEMBER_OUTSIDE:
		default:
			mark = "";
			break;
		}
		if (out->len > 0)
			g_string_append(out, ", ");
		g_string_append_printf(out, "%s%s (%s%s)", mark, display, role_name(role),
		                       bot ? LF_TR(", bot") : "");
	}
	return g_string_free(out, FALSE);
}

/* ------------------------------------------------------------------ */
/* Refresh                                                            */

static void
show_lines(
	LfUiWindows *w,
	const gchar *text,
	guint        first,
	guint        count
){
	const gchar *rest;
	guint line;

	rest = text != NULL ? text : "";
	for (line = first; line < first + count; line++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *piece = NULL;

		name = g_strdup_printf(LF_UI_FINDER_WINDOW_NAME "Status%u", line);
		if (g_utf8_strlen(rest, -1) <= LINE_CHARS || line == first + count - 1) {
			lf_ui_win_set_text(w, name, rest);
			rest = "";
			continue;
		}
		{
			const gchar *cut;
			const gchar *space;

			cut = g_utf8_offset_to_pointer(rest, LINE_CHARS);
			space = cut;
			while (space > rest && *space != ' ')
				space--;
			if (space == rest)
				space = cut;
			piece = g_strndup(rest, (gsize)(space - rest));
			lf_ui_win_set_text(w, name, piece);
			rest = *space == ' ' ? space + 1 : space;
		}
	}
}

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
}

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *status = NULL;
	g_autofree gchar *members = NULL;
	g_autofree gchar *where = NULL;
	g_autofree gchar *tier = NULL;
	g_autofree gchar *tank = NULL;
	g_autofree gchar *healer = NULL;
	g_autofree gchar *damage = NULL;
	FwState *state;
	LfFinderStatus now;
	gboolean online;

	state = fw_state(w->ui);
	now = state->finder != NULL ? lf_online_finder_get_status(state->finder) : LF_FINDER_STATUS_IDLE;
	online = state->finder != NULL && lf_online_finder_get_client(state->finder) != NULL &&
	         lf_online_client_get_state(lf_online_finder_get_client(state->finder)) == LF_ONLINE_STATE_ONLINE;

	/* --- the choices --- */
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Kind", kind_name(state->kind));
	tier = g_strdup_printf(LF_TR("Tier %u"), state->tier);
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Tier", tier);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Tier", state->kind == LF_FINDER_KIND_DELVE);
	if (state->map_x < 0)
		where = g_strdup(LF_TR("(choose: x,y Name)"));
	else if (state->name != NULL && state->name[0] != '\0')
		where = g_strdup_printf("%s (%d,%d)", state->name, state->map_x, state->map_y);
	else
		where = g_strdup_printf("%d,%d", state->map_x, state->map_y);
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Where", where);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Here", state->here_x >= 0);
	tank = g_strdup_printf("%s %s", (state->roles & (1u << LF_BOT_ROLE_TANK)) != 0 ? "[x]" : "[ ]",
	                       LF_TR("Tank"));
	healer = g_strdup_printf("%s %s", (state->roles & (1u << LF_BOT_ROLE_HEALER)) != 0 ? "[x]" : "[ ]",
	                         LF_TR("Healer"));
	damage = g_strdup_printf("%s %s", (state->roles & (1u << LF_BOT_ROLE_DAMAGE)) != 0 ? "[x]" : "[ ]",
	                         LF_TR("Damage"));
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Tank", tank);
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Healer", healer);
	set_button(w, LF_UI_FINDER_WINDOW_NAME "Damage", damage);

	/* --- the standing --- */
	status = lf_ui_finder_window_describe(state->finder);
	members = state->finder != NULL ? describe_members(state->finder) : g_strdup("");
	show_lines(w, status, 0, 2);
	show_lines(w, members, 2, 2);
	show_lines(w, state->note != NULL ? state->note : "", 4, 1);

	/* --- the buttons the standing allows --- */
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Queue", online && now == LF_FINDER_STATUS_IDLE);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Leave", online && now == LF_FINDER_STATUS_QUEUED);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Accept", online && now == LF_FINDER_STATUS_PROPOSED);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Decline", online && now == LF_FINDER_STATUS_PROPOSED);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Enter",
	                    online && now == LF_FINDER_STATUS_INSTANCE && state->enter != NULL);
	lf_ui_win_set_shown(w, LF_UI_FINDER_WINDOW_NAME "Quit", online && now == LF_FINDER_STATUS_INSTANCE);
}

static void
refresh_if_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FINDER))
		refresh(w);
}

static void
on_changed(
	LfOnlineFinder *finder,
	gpointer        user_data
){
	(void)finder;
	refresh_if_open(LF_UI_MANAGER(user_data));
}

static void
on_event(
	LfOnlineFinder *finder,
	gint            kind,
	const gchar    *name,
	const gchar    *activity,
	const gchar    *text,
	guint           number,
	gpointer        user_data
){
	LfUiManager *ui;
	g_autofree gchar *note = NULL;

	(void)finder;
	(void)activity;
	(void)number;
	ui = LF_UI_MANAGER(user_data);
	switch ((LfFinderEventKind)kind) {
	case LF_FINDER_EVENT_REFUSED:
		note = g_strdup(text);
		break;
	case LF_FINDER_EVENT_DECLINED:
		note = g_strdup_printf(LF_TR("%s declined: back in the queue."), name);
		break;
	case LF_FINDER_EVENT_EXPIRED:
		note = g_strdup_printf(LF_TR("Out of the queue: %s."), text);
		break;
	case LF_FINDER_EVENT_LEFT:
		note = g_strdup_printf(LF_TR("Out of the queue (%s)."), text);
		break;
	case LF_FINDER_EVENT_CLOSED:
		note = g_strdup(LF_TR("The instance closed."));
		break;
	default:
		break;
	}
	if (note != NULL)
		set_note(fw_state(ui), note);
	refresh_if_open(ui);
}

/* ------------------------------------------------------------------ */
/* Choices and requests                                               */

gboolean
lf_ui_finder_window_set_activity(
	LfUiManager  *ui,
	LfFinderKind  kind,
	gint          map_x,
	gint          map_y,
	guint         tier,
	const gchar  *name
){
	FwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if ((guint)kind > LF_FINDER_KIND_RANDOM || map_x < 0 || map_x >= LF_WORLD_MAP_WIDTH || map_y < 0 ||
	    map_y >= LF_WORLD_MAP_HEIGHT || tier > LF_FINDER_DELVE_TIERS ||
	    (name != NULL && strlen(name) > LF_FINDER_MAX_NAME))
		return FALSE;
	state = fw_state(ui);
	state->kind = kind;
	state->map_x = map_x;
	state->map_y = map_y;
	state->tier = kind == LF_FINDER_KIND_DELVE ? MAX(tier, 1u) : state->tier;
	g_free(state->name);
	state->name = g_strdup(name);
	refresh_if_open(ui);
	return TRUE;
}

void
lf_ui_finder_window_set_here(
	LfUiManager *ui,
	gint         map_x,
	gint         map_y,
	const gchar *name
){
	FwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = fw_state(ui);
	if (state->here_x == map_x && state->here_y == map_y && g_strcmp0(state->here_name, name) == 0)
		return;
	state->here_x = map_x;
	state->here_y = map_y;
	g_free(state->here_name);
	state->here_name = g_strdup(name);
	refresh_if_open(ui);
}

void
lf_ui_finder_window_set_roles(
	LfUiManager *ui,
	guint        roles
){
	FwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = fw_state(ui);
	state->roles = roles & LF_FINDER_ROLES_ALL;
	/* a role swap reaches the server while queued or in an instance */
	if (state->finder != NULL && state->roles != 0 &&
	    (lf_online_finder_get_status(state->finder) == LF_FINDER_STATUS_QUEUED ||
	     lf_online_finder_get_status(state->finder) == LF_FINDER_STATUS_INSTANCE))
		lf_online_finder_request(state->finder, LF_FINDER_COMMAND_ROLES, LF_FINDER_KIND_DUNGEON, 0, 0, 0,
		                         state->roles, NULL);
	refresh_if_open(ui);
}

guint
lf_ui_finder_window_get_roles(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);
	return fw_state(ui)->roles;
}

/* "x,y Name" typed into the input box */
static void
on_where(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	FwState *state;
	gchar *end;
	gint64 x;
	gint64 y;

	(void)user_data;
	if (text == NULL)
		return;
	state = fw_state(ui);
	x = g_ascii_strtoll(text, &end, 10);
	if (end == text || *end != ',') {
		set_note(state, LF_TR("Type the map pixel as x,y and a name."));
		refresh_if_open(ui);
		return;
	}
	text = end + 1;
	y = g_ascii_strtoll(text, &end, 10);
	if (end == text || (*end != '\0' && *end != ' ') ||
	    !lf_ui_finder_window_set_activity(ui, state->kind, (gint)x, (gint)y, state->tier,
	                                      *end == ' ' ? g_strstrip(end + 1) : NULL)) {
		set_note(state, LF_TR("That is no place on the map."));
		refresh_if_open(ui);
		return;
	}
	set_note(state, NULL);
	refresh_if_open(ui);
}

static void
toggle_role(
	LfUiWindows *w,
	LfBotRole    role
){
	FwState *state;
	guint roles;

	state = fw_state(w->ui);
	roles = state->roles ^ (1u << role);
	if (roles == 0) {
		set_note(state, LF_TR("Offer at least one role."));
		refresh(w);
		return;
	}
	set_note(state, NULL);
	lf_ui_finder_window_set_roles(w->ui, roles);
}

static void
fw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	FwState *state;

	(void)args;
	state = fw_state(w->ui);
	switch (id) {
	case ACT_KIND:
		state->kind = (LfFinderKind)(((guint)state->kind + 1u) % 4u);
		break;
	case ACT_TIER:
		state->tier = state->tier % LF_FINDER_DELVE_TIERS + 1u;
		break;
	case ACT_WHERE:
		lf_ui_input_box_open(w->ui, LF_TR("The place: x,y Name"), NULL, 64, on_where, NULL, NULL);
		break;
	case ACT_HERE:
		if (state->here_x >= 0)
			lf_ui_finder_window_set_activity(w->ui, state->kind, state->here_x, state->here_y, state->tier,
			                                 state->here_name);
		break;
	case ACT_TANK:
		toggle_role(w, LF_BOT_ROLE_TANK);
		return;
	case ACT_HEALER:
		toggle_role(w, LF_BOT_ROLE_HEALER);
		return;
	case ACT_DAMAGE:
		toggle_role(w, LF_BOT_ROLE_DAMAGE);
		return;
	case ACT_QUEUE:
		set_note(state, NULL);
		if (state->map_x < 0 && state->kind != LF_FINDER_KIND_RANDOM)
			set_note(state, LF_TR("Choose the place first."));
		else if (state->finder != NULL)
			lf_online_finder_request(state->finder, LF_FINDER_COMMAND_QUEUE, state->kind,
			                         MAX(state->map_x, 0), MAX(state->map_y, 0), state->kind == LF_FINDER_KIND_DELVE ? state->tier : 0,
			                         state->roles, state->name);
		break;
	case ACT_LEAVE:
		if (state->finder != NULL)
			lf_online_finder_request(state->finder, LF_FINDER_COMMAND_LEAVE, LF_FINDER_KIND_DUNGEON, 0, 0, 0,
			                         0, NULL);
		break;
	case ACT_ACCEPT:
	case ACT_DECLINE:
		if (state->finder != NULL)
			lf_online_finder_request(state->finder,
			                         id == ACT_ACCEPT ? LF_FINDER_COMMAND_ACCEPT : LF_FINDER_COMMAND_DECLINE,
			                         LF_FINDER_KIND_DUNGEON, 0, 0, 0, 0, NULL);
		break;
	case ACT_ENTER:
		if (state->enter != NULL && !state->enter(state->enter_data, &error))
			set_note(state, error->message);
		break;
	case ACT_QUIT:
		if (state->finder != NULL)
			lf_online_finder_request(state->finder, LF_FINDER_COMMAND_QUIT, LF_FINDER_KIND_DUNGEON, 0, 0, 0, 0,
			                         NULL);
		break;
	case ACT_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_FINDER);
		return;
	}
	refresh(w);
}

void
lf_ui_finder_window_set_finder(
	LfUiManager         *ui,
	LfOnlineFinder      *finder,
	LfUiFinderEnterFunc  enter,
	gpointer             user_data,
	GDestroyNotify       destroy
){
	FwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(finder == NULL || LF_IS_ONLINE_FINDER(finder));

	state = fw_state(ui);
	if (state->finder != NULL) {
		g_clear_signal_handler(&state->changed_id, state->finder);
		g_clear_signal_handler(&state->event_id, state->finder);
	}
	g_set_object(&state->finder, finder);
	if (state->enter_destroy != NULL && state->enter_data != NULL)
		state->enter_destroy(state->enter_data);
	state->enter = enter;
	state->enter_data = user_data;
	state->enter_destroy = destroy;
	if (finder != NULL) {
		state->changed_id = g_signal_connect_object(finder, "changed", G_CALLBACK(on_changed), ui,
		                                            (GConnectFlags)0);
		state->event_id = g_signal_connect_object(finder, "event", G_CALLBACK(on_event), ui,
		                                          (GConnectFlags)0);
	}
	if (finder == NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FINDER))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_FINDER);
}

/* ------------------------------------------------------------------ */
/* Building                                                           */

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
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, fw_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	if (text != NULL)
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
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
	guint line;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_FINDER_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_FINDER_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.06f, 0.07f, 0.10f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = label(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Title"), LF_TR("Group finder"), 8.0f, 7.0f,
		              304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);

		/* --- what, where, as what --- */
		label(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("KindLabel"), LF_TR("Activity"), 8.0f, ROW_TOP + 1.0f,
		      60.0f, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Kind"), "", 70.0f, ROW_TOP, 80.0f, ACT_KIND, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Tier"), "", 156.0f, ROW_TOP, 60.0f, ACT_TIER, &local);
		label(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("WhereLabel"), LF_TR("Where"), 8.0f,
		      ROW_TOP + ROW_H + 1.0f, 60.0f, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Where"), "", 70.0f, ROW_TOP + ROW_H, 186.0f,
		       ACT_WHERE, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Here"), LF_TR("Here"), 262.0f, ROW_TOP + ROW_H, 50.0f,
		       ACT_HERE, &local);
		label(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("RolesLabel"), LF_TR("Roles"), 8.0f,
		      ROW_TOP + 2.0f * ROW_H + 1.0f, 60.0f, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Tank"), "", 70.0f, ROW_TOP + 2.0f * ROW_H, 76.0f,
		       ACT_TANK, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Healer"), "", 152.0f, ROW_TOP + 2.0f * ROW_H, 76.0f,
		       ACT_HEALER, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Damage"), "", 234.0f, ROW_TOP + 2.0f * ROW_H, 78.0f,
		       ACT_DAMAGE, &local);

		/* --- the standing --- */
		for (line = 0; line < STATUS_LINES; line++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf(LF_UI_FINDER_WINDOW_NAME "Status%u", line);
			child = label(w, panel, name, NULL, 8.0f, 78.0f + 12.0f * (gfloat)line, 304.0f, &local);
			if (child != NULL)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), line == 4 ? 0.95f : 0.80f,
				                            line == 4 ? 0.55f : 0.78f, line == 4 ? 0.45f : 0.70f, 1.0f);
		}

		/* --- what the standing allows --- */
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Queue"), LF_TR("Queue"), 8.0f, 160.0f, 70.0f,
		       ACT_QUEUE, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Leave"), LF_TR("Leave queue"), 8.0f, 160.0f, 90.0f,
		       ACT_LEAVE, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Accept"), LF_TR("Accept"), 8.0f, 160.0f, 70.0f,
		       ACT_ACCEPT, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Decline"), LF_TR("Decline"), 84.0f, 160.0f, 70.0f,
		       ACT_DECLINE, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Enter"), LF_TR("Enter"), 8.0f, 160.0f, 70.0f,
		       ACT_ENTER, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Quit"), LF_TR("Quit instance"), 84.0f, 160.0f, 90.0f,
		       ACT_QUIT, &local);
		button(w, panel, LF_UI_FINDER_WINDOW_NAME LF_N("Close"), LF_TR("Close"), 242.0f, 180.0f, 70.0f,
		       ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_FINDER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the group finder window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Entry points                                                       */

gboolean
lf_ui_finder_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	FwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = fw_state(ui);
	if (w == NULL || state->finder == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_FINDER_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("group finder window: %s", error->message);
		return FALSE;
	}
	/* the place the player stands is the first choice */
	if (state->map_x < 0 && state->here_x >= 0)
		lf_ui_finder_window_set_activity(ui, state->kind, state->here_x, state->here_y, state->tier,
		                                 state->here_name);
	set_note(state, NULL);
	/* the server's view of the player, fresh */
	lf_online_finder_request(state->finder, LF_FINDER_COMMAND_STATUS, LF_FINDER_KIND_DUNGEON, 0, 0, 0, 0,
	                         NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FINDER)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_FINDER);
}

gboolean
lf_ui_finder_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_FINDER))
		return FALSE;
	full = g_strconcat(LF_UI_FINDER_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}
