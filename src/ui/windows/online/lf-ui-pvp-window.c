/*
 * lf-ui-pvp-window.c - the PvP windows: the queue, a match's scoreboard,
 * the season's ratings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Three 320x200 panels built the first time they open,
 * like the online window: their lines come from
 * lf_ui_pvp_window_describe() (what #LfOnlinePvp holds), refreshed when
 * the view changes; their buttons send PvP requests.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define PW_CLIENT_KEY "lf-ui-pvp-window-client"
#define PW_STATE_KEY "lf-ui-pvp-window"

#define QUEUE_LINES (6)
#define ROW_H (11.0f)
#define BUTTON_H (11.0f)

enum {
	ACT_QUEUE_2V2,
	ACT_QUEUE_3V3,
	ACT_QUEUE_5V5,
	ACT_QUEUE_FLAGS,
	ACT_QUEUE_WELLS,
	ACT_QUEUE_SIEGE,
	ACT_PARTY,
	ACT_LEAVE,
	ACT_DESERT,
	ACT_SCOREBOARD,
	ACT_RATINGS,
	ACT_REFRESH,
	ACT_CLOSE_QUEUE,
	ACT_CLOSE_SCORE,
	ACT_CLOSE_RATINGS
};

typedef struct {
	gboolean party;       /* queue the whole party */
	gulong   changed_id;  /* the view's handler */
} PwState;

static PwState *
pw_state(LfUiManager *ui)
{
	PwState *state;

	state = (PwState *)g_object_get_data(G_OBJECT(ui), PW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(PwState, 1);
		g_object_set_data_full(G_OBJECT(ui), PW_STATE_KEY, state, g_free);
	}
	return state;
}

static LfOnlineClient *
get_client(LfUiManager *ui)
{
	return (LfOnlineClient *)g_object_get_data(G_OBJECT(ui), PW_CLIENT_KEY);
}

static const gchar *
root_name(LfUiWindowKind kind)
{
	switch (kind) {
	case LF_UI_WINDOW_KIND_PVP_SCOREBOARD:
		return LF_UI_PVP_SCOREBOARD_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PVP_RATINGS:
		return LF_UI_PVP_RATINGS_WINDOW_NAME;
	case LF_UI_WINDOW_KIND_PVP_QUEUE:
	default:
		return LF_UI_PVP_QUEUE_WINDOW_NAME;
	}
}

/* ------------------------------------------------------------------ */
/* What the windows say                                               */

static gchar *
phase_text(guint phase)
{
	switch ((LfPvpPhase)phase) {
	case LF_PVP_PHASE_FORMING:
		return g_strdup(LF_TR("gathering"));
	case LF_PVP_PHASE_COUNTDOWN:
		return g_strdup(LF_TR("about to begin"));
	case LF_PVP_PHASE_RUNNING:
		return g_strdup(LF_TR("fighting"));
	case LF_PVP_PHASE_OVER:
		return g_strdup(LF_TR("over"));
	case LF_PVP_PHASE_NONE:
	default:
		return g_strdup("");
	}
}

static void
describe_queue(
	LfOnlinePvp *pvp,
	GPtrArray   *lines
){
	g_autoptr(GVariant) state = NULL;
	const gchar *queue;
	const gchar *mode;
	const gchar *room;
	const gchar *opponent;
	guint32 waited;
	guint64 match;
	guint8 team;
	guint8 phase;
	guint32 left;
	guint32 first;
	guint32 second;
	guint8 duel;

	state = pvp != NULL ? lf_online_pvp_get_state(pvp) : NULL;
	if (state == NULL) {
		g_ptr_array_add(lines, g_strdup(LF_TR("Not queued.")));
		g_ptr_array_add(lines, g_strdup(LF_TR("No match.")));
		g_ptr_array_add(lines, g_strdup(""));
		g_ptr_array_add(lines, g_strdup(LF_TR("No duel.")));
		g_ptr_array_add(lines, g_strdup(""));
		return;
	}
	g_variant_get(state, "(&sut&s&syyuuu&sy@a(yyyddd))", &queue, &waited, &match, &mode, &room, &team,
	              &phase, &left, &first, &second, &opponent, &duel, NULL);
	(void)room;
	g_ptr_array_add(lines, queue[0] != '\0'
	                ? g_strdup_printf(LF_TR("Waiting for %s (%u s)."), queue, waited)
	                : g_strdup(LF_TR("Not queued.")));
	if (match != 0) {
		g_autofree gchar *what = NULL;

		what = phase_text(phase);
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("Match %s: %s, %u s left."), mode, what, left));
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("Score %u : %u (you are side %u)."), first, second,
		                                       (guint)team + 1));
	} else {
		g_ptr_array_add(lines, g_strdup(LF_TR("No match.")));
		g_ptr_array_add(lines, g_strdup(""));
	}
	switch ((LfPvpDuelPhase)duel) {
	case LF_PVP_DUEL_ASKED:
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("You challenged %s."), opponent));
		break;
	case LF_PVP_DUEL_CHALLENGED:
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("%s challenges you."), opponent));
		break;
	case LF_PVP_DUEL_COUNTDOWN:
	case LF_PVP_DUEL_FIGHTING:
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("Duel with %s."), opponent));
		break;
	case LF_PVP_DUEL_NONE:
	default:
		g_ptr_array_add(lines, g_strdup(LF_TR("No duel.")));
		break;
	}
	g_ptr_array_add(lines, g_strdup(lf_online_pvp_is_wild(pvp) ? LF_TR("You are in the wild zone.") : ""));
}

static void
describe_scoreboard(
	LfOnlinePvp *pvp,
	GPtrArray   *lines
){
	g_autoptr(GVariant) board = NULL;
	g_autoptr(GVariant) rows = NULL;
	GVariantIter iter;
	const gchar *mode;
	const gchar *account;
	const gchar *name;
	guint64 match;
	guint8 phase;
	guint8 winner;
	guint8 team;
	guint32 first;
	guint32 second;
	guint32 kills;
	guint32 deaths;
	guint32 damage;
	guint32 healing;
	guint32 objectives;
	guint32 honor;
	gint32 change;

	board = pvp != NULL ? lf_online_pvp_get_scoreboard(pvp) : NULL;
	if (board == NULL) {
		g_ptr_array_add(lines, g_strdup(LF_TR("No match yet.")));
		return;
	}
	g_variant_get(board, "(t&syyuu@a(ssyuuuuuui))", &match, &mode, &phase, &winner, &first, &second, &rows);
	(void)match;
	(void)phase;
	g_ptr_array_add(lines, winner == 0 ? g_strdup_printf(LF_TR("%s: %u : %u, still fought."), mode, first, second)
	                : (winner == 3 ? g_strdup_printf(LF_TR("%s: %u : %u, a draw."), mode, first, second)
	                               : g_strdup_printf(LF_TR("%s: %u : %u, side %u won."), mode, first, second,
	                                                 (guint)winner)));
	g_ptr_array_add(lines, g_strdup(LF_TR("Name           Side  K/D   Damage Heal  Obj Honour Rating")));
	g_variant_iter_init(&iter, rows);
	while (lines->len < LF_UI_PVP_WINDOW_LINES &&
	       g_variant_iter_next(&iter, "(&s&syuuuuuui)", &account, &name, &team, &kills, &deaths, &damage,
	                           &healing, &objectives, &honor, &change)) {
		(void)account;
		g_ptr_array_add(lines, g_strdup_printf("%-14.14s %4u %3u/%-3u %6u %4u %4u %6u %+6d", name,
		                                       (guint)team + 1, kills, deaths, damage, healing, objectives,
		                                       honor, change));
	}
}

static void
describe_ratings(
	LfOnlinePvp *pvp,
	GPtrArray   *lines
){
	g_autoptr(GVariant) ratings = NULL;
	g_autoptr(GVariant) mine = NULL;
	g_autoptr(GVariant) table = NULL;
	g_autoptr(GVariant) titles = NULL;
	g_autoptr(GDateTime) when = NULL;
	g_autofree gchar *date = NULL;
	GVariantIter iter;
	const gchar *season;
	const gchar *bracket;
	const gchar *name;
	const gchar *title;
	GString *joined;
	gint64 ends;
	guint32 number;
	guint32 rating;
	guint32 games;
	guint32 tally[8];
	guint32 wins;
	guint32 losses;
	guint32 draws;

	ratings = pvp != NULL ? lf_online_pvp_get_ratings(pvp) : NULL;
	if (ratings == NULL) {
		g_ptr_array_add(lines, g_strdup(LF_TR("No ratings yet.")));
		return;
	}
	g_variant_get(ratings, "(u&sx@a(suu)@a(ssuuuu)(uuuuuuuu)@as)", &number, &season, &ends, &mine, &table,
	              &tally[0], &tally[1], &tally[2], &tally[3], &tally[4], &tally[5], &tally[6], &tally[7],
	              &titles);
	(void)number;
	when = g_date_time_new_from_unix_utc(CLAMP(ends, (gint64)0, (gint64)253402300799));
	date = when != NULL ? g_date_time_format(when, "%Y-%m-%d") : g_strdup("?");
	g_ptr_array_add(lines, g_strdup_printf(LF_TR("%s, ends %s."), season, date));
	g_variant_iter_init(&iter, mine);
	while (g_variant_iter_next(&iter, "(&suu)", &bracket, &rating, &games))
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("%s: rating %u, %u games."), bracket, rating, games));
	g_ptr_array_add(lines, g_strdup_printf(LF_TR("Honour %u, kills %u, deaths %u, duels %u won %u lost."),
	                                       tally[0], tally[1], tally[2], tally[3], tally[4]));
	g_ptr_array_add(lines, g_strdup_printf(LF_TR("Matches %u won, %u lost, %u drawn."), tally[5], tally[6],
	                                       tally[7]));
	joined = g_string_new(NULL);
	g_variant_iter_init(&iter, titles);
	while (g_variant_iter_next(&iter, "&s", &title)) {
		if (joined->len > 0)
			g_string_append(joined, ", ");
		g_string_append(joined, title);
	}
	if (joined->len > 0)
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("Titles: %s."), joined->str));
	g_string_free(joined, TRUE);
	g_variant_iter_init(&iter, table);
	while (lines->len < LF_UI_PVP_WINDOW_LINES &&
	       g_variant_iter_next(&iter, "(&s&suuuu)", &bracket, &name, &rating, &wins, &losses, &draws))
		g_ptr_array_add(lines, g_strdup_printf("%s %-14.14s %5u  %u-%u-%u", bracket, name, rating, wins, losses,
		                                       draws));
}

gchar **
lf_ui_pvp_window_describe(
	LfOnlineClient *client,
	LfUiWindowKind  kind
){
	GPtrArray *lines;
	LfOnlinePvp *pvp;

	g_return_val_if_fail(client == NULL || LF_IS_ONLINE_CLIENT(client), NULL);

	lines = g_ptr_array_new();
	pvp = client != NULL ? lf_online_pvp_get_for_client(client) : NULL;
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE) {
		g_ptr_array_add(lines, g_strdup(LF_TR("You are not playing on a realm.")));
	} else if (kind == LF_UI_WINDOW_KIND_PVP_SCOREBOARD) {
		describe_scoreboard(pvp, lines);
	} else if (kind == LF_UI_WINDOW_KIND_PVP_RATINGS) {
		describe_ratings(pvp, lines);
	} else {
		describe_queue(pvp, lines);
	}
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

/* ------------------------------------------------------------------ */
/* Refreshing                                                         */

static void
refresh(
	LfUiWindows    *w,
	LfUiWindowKind  kind
){
	g_auto(GStrv) lines = NULL;
	const gchar *root;
	guint count;
	guint i;

	root = root_name(kind);
	lines = lf_ui_pvp_window_describe(get_client(w->ui), kind);
	count = kind == LF_UI_WINDOW_KIND_PVP_QUEUE ? QUEUE_LINES : LF_UI_PVP_WINDOW_LINES;
	for (i = 0; i < count; i++) {
		g_autofree gchar *part = NULL;

		part = g_strdup_printf("%sLine%u", root, i);
		lf_ui_win_set_text(w, part, i < g_strv_length(lines) ? lines[i] : "");
	}
	if (kind == LF_UI_WINDOW_KIND_PVP_QUEUE) {
		LfUiFrame *frame;

		frame = lf_ui_win_get(w, LF_UI_PVP_QUEUE_WINDOW_NAME "Party", LF_TYPE_UI_BUTTON);
		if (frame != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(frame), pw_state(w->ui)->party ? LF_TR("Party: on")
			                                                                    : LF_TR("Party: off"));
		lf_ui_win_set_text(w, LF_UI_PVP_QUEUE_WINDOW_NAME "Line5",
		                   pw_state(w->ui)->party ? LF_TR("Queues take your whole party (you lead it).")
		                                          : LF_TR("Queues take you alone."));
	}
}

static void
refresh_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_QUEUE))
		refresh(w, LF_UI_WINDOW_KIND_PVP_QUEUE);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD))
		refresh(w, LF_UI_WINDOW_KIND_PVP_SCOREBOARD);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_RATINGS))
		refresh(w, LF_UI_WINDOW_KIND_PVP_RATINGS);
}

static void
on_changed(
	LfOnlinePvp *pvp,
	guint        opcode,
	gpointer     user_data
){
	(void)pvp;
	(void)opcode;
	refresh_open(LF_UI_MANAGER(user_data));
}

void
lf_ui_pvp_window_set_client(
	LfUiManager    *ui,
	LfOnlineClient *client
){
	LfOnlineClient *old;
	PwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(client == NULL || LF_IS_ONLINE_CLIENT(client));

	state = pw_state(ui);
	old = get_client(ui);
	if (old == client)
		return;
	if (old != NULL && state->changed_id != 0)
		g_signal_handler_disconnect(lf_online_pvp_get_for_client(old), state->changed_id);
	state->changed_id = 0;
	g_object_set_data_full(G_OBJECT(ui), PW_CLIENT_KEY, client != NULL ? g_object_ref(client) : NULL,
	                       g_object_unref);
	if (client != NULL)
		state->changed_id = g_signal_connect_object(lf_online_pvp_get_for_client(client), "changed",
		                                            G_CALLBACK(on_changed), ui, (GConnectFlags)0);
	if (client == NULL) {
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_QUEUE))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD);
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PVP_RATINGS))
			lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_PVP_RATINGS);
	}
}

/* ------------------------------------------------------------------ */
/* Buttons                                                            */

static void
queue_for(
	LfUiWindows *w,
	LfPvpMode    mode
){
	LfOnlineClient *client;

	client = get_client(w->ui);
	if (client == NULL)
		return;
	lf_online_pvp_command(lf_online_pvp_get_for_client(client), LF_PVP_COMMAND_QUEUE, NULL,
	                      lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode), pw_state(w->ui)->party ? 1 : 0);
}

static void
pw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfOnlineClient *client;
	LfOnlinePvp *pvp;

	(void)args;
	client = get_client(w->ui);
	pvp = client != NULL ? lf_online_pvp_get_for_client(client) : NULL;
	switch (id) {
	case ACT_QUEUE_2V2:
		queue_for(w, LF_PVP_MODE_ARENA_2V2);
		break;
	case ACT_QUEUE_3V3:
		queue_for(w, LF_PVP_MODE_ARENA_3V3);
		break;
	case ACT_QUEUE_5V5:
		queue_for(w, LF_PVP_MODE_ARENA_5V5);
		break;
	case ACT_QUEUE_FLAGS:
		queue_for(w, LF_PVP_MODE_CAPTURE_THE_FLAG);
		break;
	case ACT_QUEUE_WELLS:
		queue_for(w, LF_PVP_MODE_RESOURCE_CONTROL);
		break;
	case ACT_QUEUE_SIEGE:
		queue_for(w, LF_PVP_MODE_SIEGE);
		break;
	case ACT_PARTY:
		pw_state(w->ui)->party = !pw_state(w->ui)->party;
		refresh(w, LF_UI_WINDOW_KIND_PVP_QUEUE);
		break;
	case ACT_LEAVE:
		if (pvp != NULL)
			lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_QUEUE, NULL, NULL, 0);
		break;
	case ACT_DESERT:
		if (pvp != NULL)
			lf_online_pvp_command(pvp, LF_PVP_COMMAND_LEAVE_MATCH, NULL, NULL, 0);
		break;
	case ACT_SCOREBOARD:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
		lf_ui_pvp_window_open(w->ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD);
		break;
	case ACT_RATINGS:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
		lf_ui_pvp_window_open(w->ui, LF_UI_WINDOW_KIND_PVP_RATINGS);
		break;
	case ACT_REFRESH:
		if (pvp != NULL)
			lf_online_pvp_command(pvp, LF_PVP_COMMAND_RATINGS, NULL, NULL, 0);
		break;
	case ACT_CLOSE_SCORE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD);
		break;
	case ACT_CLOSE_RATINGS:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PVP_RATINGS);
		break;
	case ACT_CLOSE_QUEUE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_PVP_QUEUE);
		break;
	}
}

typedef struct {
	LfUiWindows    *w;
	LfUiWindowKind  kind;
} ShowData;

static void
show_data_free(gpointer data)
{
	ShowData *show;

	show = (ShowData *)data;
	lf_ui_windows_state_unref(show->w);
	g_free(show);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	ShowData *show;

	(void)frame;
	(void)slot;
	(void)args;
	show = (ShowData *)user_data;
	refresh(show->w, show->kind);
}

/* ------------------------------------------------------------------ */
/* Building                                                           */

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
	lf_ui_win_on_click(frame, w, pw_action, id);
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
	LfUiWindows     *w,
	LfUiWindowKind   kind,
	GError         **error
){
	g_autoptr(GError) local = NULL;
	const gchar *root_id;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	LfUiFrame *child;
	ShowData *show;
	guint lines;
	guint i;

	root_id = root_name(kind);
	panel = NULL;
	root = lf_ui_win_make_root(w, root_id, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		g_autofree gchar *title_id = NULL;
		g_autofree gchar *back_id = NULL;
		const gchar *title;


		back_id = g_strconcat(root_id, "Back", NULL);
		back = lf_ui_win_make(w, "Texture", back_id, panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.07f, 0.05f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		title = kind == LF_UI_WINDOW_KIND_PVP_SCOREBOARD ? LF_TR("Scoreboard")
		        : (kind == LF_UI_WINDOW_KIND_PVP_RATINGS ? LF_TR("Arena ratings")
		                                                 : LF_TR("Player against player"));
		title_id = g_strconcat(root_id, "Title", NULL);
		child = label(w, panel, title_id, title, 8.0f, 7.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.62f, 0.3f, 1.0f);
		lines = kind == LF_UI_WINDOW_KIND_PVP_QUEUE ? QUEUE_LINES : LF_UI_PVP_WINDOW_LINES;
		for (i = 0; i < lines; i++) {
			g_autofree gchar *part = NULL;

			part = g_strdup_printf("%sLine%u", root_id, i);
			child = label(w, panel, part, NULL, 8.0f, 22.0f + (gfloat)i * ROW_H, 304.0f, &local);
			if (child != NULL)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.82f, 0.74f, 1.0f);
		}
		if (kind == LF_UI_WINDOW_KIND_PVP_QUEUE) {
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Queue2v2"), LF_TR("Arena 2v2"), 8.0f, 96.0f,
			       96.0f, ACT_QUEUE_2V2, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Queue3v3"), LF_TR("Arena 3v3"), 112.0f, 96.0f,
			       96.0f, ACT_QUEUE_3V3, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Queue5v5"), LF_TR("Arena 5v5"), 216.0f, 96.0f,
			       96.0f, ACT_QUEUE_5V5, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("QueueFlags"), LF_TR("Flags"), 8.0f, 112.0f,
			       96.0f, ACT_QUEUE_FLAGS, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("QueueWells"), LF_TR("Wells"), 112.0f, 112.0f,
			       96.0f, ACT_QUEUE_WELLS, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("QueueSiege"), LF_TR("Siege"), 216.0f, 112.0f,
			       96.0f, ACT_QUEUE_SIEGE, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Party"), LF_TR("Party: off"), 8.0f, 132.0f,
			       96.0f, ACT_PARTY, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Leave"), LF_TR("Leave queue"), 112.0f, 132.0f,
			       96.0f, ACT_LEAVE, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Desert"), LF_TR("Desert"), 216.0f, 132.0f,
			       96.0f, ACT_DESERT, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Scoreboard"), LF_TR("Scoreboard"), 8.0f, 180.0f,
			       96.0f, ACT_SCOREBOARD, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Ratings"), LF_TR("Ratings"), 112.0f, 180.0f,
			       96.0f, ACT_RATINGS, &local);
			button(w, panel, LF_UI_PVP_QUEUE_WINDOW_NAME LF_N("Close"), LF_TR("Close"), 242.0f, 180.0f,
			       70.0f, ACT_CLOSE_QUEUE, &local);
		} else if (kind == LF_UI_WINDOW_KIND_PVP_SCOREBOARD) {
			button(w, panel, LF_UI_PVP_SCOREBOARD_WINDOW_NAME LF_N("Close"), LF_TR("Close"), 242.0f, 180.0f,
			       70.0f, ACT_CLOSE_SCORE, &local);
		} else {
			button(w, panel, LF_UI_PVP_RATINGS_WINDOW_NAME LF_N("Refresh"), LF_TR("Refresh"), 8.0f, 180.0f,
			       96.0f, ACT_REFRESH, &local);
			button(w, panel, LF_UI_PVP_RATINGS_WINDOW_NAME LF_N("Close"), LF_TR("Close"), 242.0f, 180.0f,
			       70.0f, ACT_CLOSE_RATINGS, &local);
		}
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, root_id);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the PvP window was not built");
		return FALSE;
	}
	show = g_new0(ShowData, 1);
	show->w = lf_ui_windows_state_ref(w);
	show->kind = kind;
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, show, show_data_free);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Entry points                                                       */

gboolean
lf_ui_pvp_window_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;
	LfOnlinePvp *pvp;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(kind == LF_UI_WINDOW_KIND_PVP_QUEUE || kind == LF_UI_WINDOW_KIND_PVP_SCOREBOARD ||
	                     kind == LF_UI_WINDOW_KIND_PVP_RATINGS, FALSE);

	w = lf_ui_windows_state_peek(ui);
	client = get_client(ui);
	if (w == NULL || client == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, root_name(kind)) == NULL && !build(w, kind, &error)) {
		g_warning("pvp window: %s", error->message);
		return FALSE;
	}
	/* ask for what it shows; the answer refreshes it */
	pvp = lf_online_pvp_get_for_client(client);
	if (kind == LF_UI_WINDOW_KIND_PVP_SCOREBOARD && lf_online_pvp_get_match_room(pvp) != NULL)
		lf_online_pvp_command(pvp, LF_PVP_COMMAND_SCOREBOARD, NULL, NULL, 0);
	else if (kind == LF_UI_WINDOW_KIND_PVP_RATINGS)
		lf_online_pvp_command(pvp, LF_PVP_COMMAND_RATINGS, NULL, NULL, 0);
	else if (kind == LF_UI_WINDOW_KIND_PVP_QUEUE)
		lf_online_pvp_command(pvp, LF_PVP_COMMAND_STATE, NULL, NULL, 0);
	if (lf_ui_windows_is_open(ui, kind)) {
		refresh(w, kind);
		return TRUE;
	}
	return lf_ui_windows_open(ui, kind);
}

gboolean
lf_ui_pvp_window_click(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, kind))
		return FALSE;
	full = g_strconcat(root_name(kind), part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}
