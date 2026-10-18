/*
 * lf-ui-activities.c - the bounty board, card game, mill board, arena
 *   and family tree windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  Every window is drawn from the session's
 * #LfActivities each time it opens or something changes; clicks call
 * the activities and refresh.  Click ids: view * 1000 + code.  See
 * docs/activities/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define ACTIVITIES_UI_KEY "lf-ui-activities"

#define ROW_TOP   (28.0f)
#define ROW_H     (13.0f)
#define BUTTON_H  (10.0f)
#define POINT_SIZE (14.0f)
#define POINT_STEP (18.0f)
#define BOARD_X   (10.0f)
#define BOARD_Y   (30.0f)

enum {
	VIEW_BOUNTY,
	VIEW_CARDS,
	VIEW_BOARD,
	VIEW_ARENA,
	VIEW_FAMILY,
	N_VIEWS
};

enum {
	CODE_ROW_A = 0,
	CODE_ROW_B = 100,
	CODE_TOOL = 200,
	CODE_PREVIOUS = 300,
	CODE_NEXT,
	CODE_CLOSE,
	CODE_NAV = 400,
	CODE_POINT = 500
};

typedef struct {
	guint  page;
	gchar *status;
	gint   from;       /* the mill board: the stone picked up, -1 none */
	gint   to;         /* the point a mill-closing move waits on, -1 none */
	gboolean confirm;  /* the family tree: Retire asked once */
} View;

typedef struct {
	View views[N_VIEWS];
} ActivitiesUi;

typedef struct {
	gchar *label;
	gchar *a;
	gchar *b;
	gint   data;
} Row;

static const gchar * const roots[N_VIEWS] = {
	LF_UI_BOUNTY_BOARD_WINDOW_NAME, LF_UI_CARD_GAME_WINDOW_NAME, LF_UI_BOARD_GAME_WINDOW_NAME,
	LF_UI_ARENA_WINDOW_NAME, LF_UI_FAMILY_LINE_WINDOW_NAME
};

static const LfUiWindowKind kinds[N_VIEWS] = {
	LF_UI_WINDOW_KIND_BOUNTY_BOARD, LF_UI_WINDOW_KIND_CARD_GAME, LF_UI_WINDOW_KIND_BOARD_GAME,
	LF_UI_WINDOW_KIND_ARENA, LF_UI_WINDOW_KIND_FAMILY_LINE
};

static const gchar * const nav_names[N_VIEWS] = { "Bounties", "Cards", "Mill", "Arena", "Family" };

static const gchar * const titles[N_VIEWS] = {
	"Bounty Board", "Twenty-One", "The Mill Board", "The Arena League", "The Family Line"
};

static void
row_free(gpointer data)
{
	Row *row;

	row = (Row *)data;
	g_free(row->label);
	g_free(row->a);
	g_free(row->b);
	g_free(row);
}

static void
add_row(
	GPtrArray   *rows,
	gint         data,
	const gchar *a,
	const gchar *b,
	gchar       *label
){
	Row *row;

	row = g_new0(Row, 1);
	row->label = label;
	row->a = g_strdup(a);
	row->b = g_strdup(b);
	row->data = data;
	g_ptr_array_add(rows, row);
}

static void
activities_ui_free(gpointer data)
{
	ActivitiesUi *a;
	guint i;

	a = (ActivitiesUi *)data;
	for (i = 0; i < N_VIEWS; i++)
		g_free(a->views[i].status);
	g_free(a);
}

static ActivitiesUi *
activities_ui(LfUiManager *ui)
{
	ActivitiesUi *a;

	a = (ActivitiesUi *)g_object_get_data(G_OBJECT(ui), ACTIVITIES_UI_KEY);
	if (a == NULL) {
		guint i;

		a = g_new0(ActivitiesUi, 1);
		for (i = 0; i < N_VIEWS; i++) {
			a->views[i].from = -1;
			a->views[i].to = -1;
		}
		g_object_set_data_full(G_OBJECT(ui), ACTIVITIES_UI_KEY, a, activities_ui_free);
	}
	return a;
}

static void
set_status(
	View        *view,
	const gchar *text
){
	g_free(view->status);
	view->status = g_strdup(text);
}

static void
report(
	View        *view,
	gboolean     ok,
	GError      *error,
	const gchar *done
){
	set_status(view, ok ? done : (error != NULL ? error->message : "That did not work."));
}

gboolean
lf_ui_activities_is_kind(LfUiWindowKind kind)
{
	return kind == LF_UI_WINDOW_KIND_BOUNTY_BOARD || kind == LF_UI_WINDOW_KIND_CARD_GAME ||
	       kind == LF_UI_WINDOW_KIND_BOARD_GAME || kind == LF_UI_WINDOW_KIND_ARENA ||
	       kind == LF_UI_WINDOW_KIND_FAMILY_LINE;
}

static gint
view_of(LfUiWindowKind kind)
{
	guint i;

	for (i = 0; i < N_VIEWS; i++)
		if (kinds[i] == kind)
			return (gint)i;
	return -1;
}

const gchar *
lf_ui_activities_root_name(LfUiWindowKind kind)
{
	gint which;

	which = view_of(kind);
	return which >= 0 ? roots[which] : NULL;
}

static LfActivities *
activities_of(
	LfUiWindows  *w,
	LfSession   **out_session
){
	LfSession *session;

	session = (LfSession *)g_weak_ref_get(&w->session);
	*out_session = session;
	return session != NULL ? lf_activities_get_for_session(session) : NULL;
}

/* =========================================================================
 * Rows of each view
 * ========================================================================= */

static GPtrArray *
bounty_rows(LfActivities *act)
{
	g_autoptr(GPtrArray) postings = NULL;
	GPtrArray *rows;
	GPtrArray *taken;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	postings = lf_activities_get_postings(act);
	for (i = 0; i < postings->len; i++) {
		const LfBounty *b = (const LfBounty *)g_ptr_array_index(postings, i);

		add_row(rows, (gint)b->slot, "Take", NULL, lf_bounty_describe(b));
	}
	taken = lf_bounty_board_get_taken(lf_activities_get_bounties(act));
	if (taken->len > 0)
		add_row(rows, -1, NULL, NULL, g_strdup("Your bounties:"));
	for (i = 0; i < taken->len; i++) {
		const LfBounty *b = (const LfBounty *)g_ptr_array_index(taken, i);
		g_autofree gchar *line = lf_bounty_describe(b);
		gboolean ready;

		ready = b->state == LF_BOUNTY_STATE_DONE ||
		        (b->kind == LF_BOUNTY_KIND_FETCH &&
		         lf_activities_count_items(act, b->group, b->group_index) >= b->count);
		add_row(rows, 1000 + (gint)i, ready ? "Claim" : NULL, "Drop",
		        g_strdup_printf("%s%s", line, ready ? " - ready" : ""));
	}
	return rows;
}

static GPtrArray *
card_rows(LfActivities *act)
{
	GPtrArray *rows;
	LfCardGame *game;
	guint s;

	rows = g_ptr_array_new_with_free_func(row_free);
	game = lf_activities_get_card_game(act);
	if (lf_card_game_get_phase(game) == LF_CARD_GAME_PHASE_BETTING) {
		add_row(rows, 0, NULL, NULL, g_strdup("A patron shuffles a worn deck and waits for your stake."));
		return rows;
	}
	for (s = 0; s < 2; s++) {
		const gint *hand;
		gboolean patron;
		gboolean hidden;
		guint n;
		guint i;

		patron = s == 1;
		hand = lf_card_game_get_hand(game, patron, &n);
		hidden = patron && lf_card_game_get_phase(game) == LF_CARD_GAME_PHASE_PLAYER;
		if (hidden)
			add_row(rows, 0, NULL, NULL, g_strdup("The patron's hand:"));
		else
			add_row(rows, 0, NULL, NULL, g_strdup_printf("%s hand (%d):", patron ? "The patron's" : "Your",
			                                             lf_card_game_get_total(game, patron)));
		for (i = 0; i < n; i++) {
			g_autofree gchar *card = NULL;

			/* lf_card_name() is (transfer full) */
			card = lf_card_name(hand[i]);
			add_row(rows, 0, NULL, NULL, i == 1 && hidden ? g_strdup("  a card face down") :
			        g_strconcat("  ", card, NULL));
		}
	}
	return rows;
}

static GPtrArray *
board_rows(
	LfActivities *act,
	View         *view
){
	GPtrArray *rows;
	LfBoardGame *game;
	guint hand;
	guint stones;

	rows = g_ptr_array_new_with_free_func(row_free);
	game = lf_activities_get_board_game(act);
	stones = lf_board_game_get_stones(game, LF_BOARD_GAME_SIDE_PLAYER, &hand);
	add_row(rows, 0, NULL, NULL, g_strdup_printf("You (o): %u on the board, %u to place", stones, hand));
	stones = lf_board_game_get_stones(game, LF_BOARD_GAME_SIDE_PATRON, &hand);
	add_row(rows, 0, NULL, NULL, g_strdup_printf("Patron (x): %u on the board, %u to place", stones, hand));
	add_row(rows, 0, NULL, NULL, g_strdup_printf("Stake: %d gold", lf_activities_get_board_wager(act)));
	if (lf_activities_get_board_wager(act) == 0)
		add_row(rows, 0, NULL, NULL, g_strdup("Set a stake to begin."));
	else if (view->to >= 0)
		add_row(rows, 0, NULL, NULL, g_strdup("A mill! Pick a patron's stone."));
	else if (view->from >= 0)
		add_row(rows, 0, NULL, NULL, g_strdup("Pick where the stone goes."));
	else if (lf_board_game_get_phase(game) == LF_BOARD_GAME_PHASE_PLACE)
		add_row(rows, 0, NULL, NULL, g_strdup("Place a stone."));
	else
		add_row(rows, 0, NULL, NULL, g_strdup("Pick a stone to move."));
	return rows;
}

static GPtrArray *
arena_rows(LfActivities *act)
{
	GPtrArray *rows;
	LfArenaLeague *arena;
	guint player_rank;
	guint rank;

	rows = g_ptr_array_new_with_free_func(row_free);
	arena = lf_activities_get_arena(act);
	player_rank = lf_arena_league_get_player_rank(arena);
	for (rank = 1; rank <= lf_arena_league_get_ranks(arena) + 1; rank++) {
		const LfArenaChampion *c = lf_arena_league_get_champion(arena, rank);

		if (rank == player_rank)
			add_row(rows, (gint)rank, NULL, NULL, g_strdup_printf("%2u. You", rank));
		else if (c != NULL)
			add_row(rows, (gint)rank, NULL, NULL,
			        g_strdup_printf("%2u. %s - purse %d", rank, c->name, lf_arena_league_get_purse(arena, rank)));
	}
	return rows;
}

static GPtrArray *
family_rows(LfActivities *act)
{
	GPtrArray *rows;
	GPtrArray *members;
	guint i;

	rows = g_ptr_array_new_with_free_func(row_free);
	members = lf_family_line_get_members(lf_activities_get_family_line(act));
	for (i = 0; i < members->len; i++)
		add_row(rows, (gint)i, NULL, NULL,
		        lf_family_line_describe(lf_activities_get_family_line(act),
		                                (const LfFamilyMember *)g_ptr_array_index(members, i)));
	return rows;
}

static GPtrArray *
rows_of(
	LfActivities *act,
	gint          which,
	View         *view
){
	switch (which) {
	case VIEW_BOUNTY:
		return bounty_rows(act);
	case VIEW_CARDS:
		return card_rows(act);
	case VIEW_BOARD:
		return board_rows(act, view);
	case VIEW_ARENA:
		return arena_rows(act);
	case VIEW_FAMILY:
	default:
		return family_rows(act);
	}
}

static void
tools_of(
	LfActivities *act,
	gint          which,
	View         *view,
	const gchar **tools
){
	guint i;

	for (i = 0; i < LF_UI_ACTIVITIES_TOOLS; i++)
		tools[i] = NULL;
	switch (which) {
	case VIEW_CARDS:
		if (lf_card_game_get_phase(lf_activities_get_card_game(act)) == LF_CARD_GAME_PHASE_PLAYER) {
			tools[3] = "Hit";
			tools[4] = "Stand";
		} else {
			tools[0] = "Bet 10";
			tools[1] = "Bet 50";
			tools[2] = "Bet 100";
		}
		break;
	case VIEW_BOARD:
		if (lf_activities_get_board_wager(act) == 0) {
			tools[0] = "Bet 10";
			tools[1] = "Bet 50";
			tools[2] = "Bet 100";
		} else {
			tools[4] = "Cancel";
			tools[5] = "Concede";
		}
		break;
	case VIEW_ARENA:
		if (lf_activities_get_arena_fight(act) != 0)
			tools[1] = "Yield";
		else
			tools[0] = "Challenge";
		break;
	case VIEW_FAMILY:
		tools[0] = view->confirm ? "Confirm" : "Retire";
		break;
	case VIEW_BOUNTY:
	default:
		break;
	}
}

static void
texts_of(
	LfActivities  *act,
	LfSession     *session,
	gint           which,
	gchar        **out_info
){
	LfPlayer *player;
	gint gold;

	player = lf_session_get_player(session);
	gold = player != NULL ? lf_entity_get_gold(LF_ENTITY(player)) : 0;
	switch (which) {
	case VIEW_BOUNTY:
		*out_info = g_strdup_printf("Day %u - carrying %u of %u bounties", lf_activities_get_day(act),
		                            lf_bounty_board_get_taken(lf_activities_get_bounties(act))->len,
		                            lf_bounty_board_get_max_taken());
		break;
	case VIEW_ARENA: {
		guint wins;
		guint losses;
		const LfArenaChampion *opponent;

		lf_arena_league_get_record(lf_activities_get_arena(act), &wins, &losses);
		opponent = lf_arena_league_get_opponent(lf_activities_get_arena(act));
		*out_info = g_strdup_printf("Rank %u, %u won, %u lost - next: %s (fee %d, gold %d)",
		                            lf_arena_league_get_player_rank(lf_activities_get_arena(act)), wins, losses,
		                            opponent != NULL ? opponent->name : "none", lf_arena_league_get_entry_fee(), gold);
		break;
	}
	case VIEW_FAMILY:
		*out_info = g_strdup_printf("%u in the family tree", lf_family_line_get_members(
		                            lf_activities_get_family_line(act))->len);
		break;
	case VIEW_CARDS:
	case VIEW_BOARD:
	default:
		*out_info = g_strdup_printf("Your purse: %d gold", gold);
		break;
	}
}

/* =========================================================================
 * Refresh
 * ========================================================================= */

static void
refresh_points(
	LfUiWindows  *w,
	LfActivities *act,
	View         *view
){
	LfBoardGame *game;
	gint p;

	game = lf_activities_get_board_game(act);
	for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
		g_autofree gchar *name = g_strdup_printf("%sPoint%d", roots[VIEW_BOARD], p);
		LfUiFrame *button;
		const gchar *mark;

		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button == NULL)
			continue;
		switch (lf_board_game_get_point(game, p)) {
		case LF_BOARD_GAME_SIDE_PLAYER:
			mark = p == view->from ? "O" : "o";
			break;
		case LF_BOARD_GAME_SIDE_PATRON:
			mark = "x";
			break;
		case LF_BOARD_GAME_SIDE_NONE:
		default:
			mark = p == view->to ? "*" : "+";
			break;
		}
		lf_ui_button_set_text(LF_UI_BUTTON(button), mark);
	}
}

static void
refresh(
	LfUiWindows *w,
	gint         which
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *info = NULL;
	const gchar *tools[LF_UI_ACTIVITIES_TOOLS];
	const gchar *root;
	LfActivities *act;
	View *view;
	guint pages;
	guint row;
	guint i;

	act = activities_of(w, &session);
	if (act == NULL)
		return;
	view = &activities_ui(w->ui)->views[which];
	root = roots[which];
	rows = rows_of(act, which, view);
	pages = MAX(1u, (rows->len + LF_UI_ACTIVITIES_ROWS - 1) / LF_UI_ACTIVITIES_ROWS);
	view->page = MIN(view->page, pages - 1);
	texts_of(act, session, which, &info);
	title = pages > 1 ? g_strdup_printf("%s (%u/%u)", titles[which], view->page + 1, pages) : g_strdup(titles[which]);
	{
		g_autofree gchar *name = g_strconcat(root, "Title", NULL);
		g_autofree gchar *info_name = g_strconcat(root, "Info", NULL);

		lf_ui_win_set_text(w, name, title);
		lf_ui_win_set_text(w, info_name, info);
	}
	for (row = 0; row < LF_UI_ACTIVITIES_ROWS; row++) {
		g_autofree gchar *label = g_strdup_printf("%sRow%uLabel", root, row);
		g_autofree gchar *a = g_strdup_printf("%sRow%uA", root, row);
		g_autofree gchar *b = g_strdup_printf("%sRow%uB", root, row);
		guint index;
		Row *r;

		index = view->page * LF_UI_ACTIVITIES_ROWS + row;
		r = index < rows->len ? (Row *)g_ptr_array_index(rows, index) : NULL;
		lf_ui_win_set_shown(w, label, r != NULL);
		lf_ui_win_set_shown(w, a, r != NULL && r->a != NULL);
		lf_ui_win_set_shown(w, b, r != NULL && r->b != NULL);
		if (r == NULL)
			continue;
		lf_ui_win_set_text(w, label, r->label);
		if (r->a != NULL) {
			LfUiFrame *button = lf_ui_win_get(w, a, LF_TYPE_UI_BUTTON);

			if (button != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(button), r->a);
		}
		if (r->b != NULL) {
			LfUiFrame *button = lf_ui_win_get(w, b, LF_TYPE_UI_BUTTON);

			if (button != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(button), r->b);
		}
	}
	tools_of(act, which, view, tools);
	for (i = 0; i < LF_UI_ACTIVITIES_TOOLS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sTool%u", root, i);
		LfUiFrame *button;

		lf_ui_win_set_shown(w, name, tools[i] != NULL);
		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button != NULL && tools[i] != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), tools[i]);
	}
	if (which == VIEW_BOARD)
		refresh_points(w, act, view);
	{
		g_autofree gchar *status = g_strconcat(root, "Status", NULL);
		g_autofree gchar *previous = g_strconcat(root, "Previous", NULL);
		g_autofree gchar *next = g_strconcat(root, "Next", NULL);

		if (view->status == NULL)
			set_status(view, rows->len == 0 ? "Nothing to show." : "");
		lf_ui_win_set_text(w, status, view->status);
		lf_ui_win_set_shown(w, previous, view->page > 0);
		lf_ui_win_set_shown(w, next, view->page + 1 < pages);
	}
}

static void
refresh_open(LfUiWindows *w)
{
	guint i;

	for (i = 0; i < N_VIEWS; i++)
		if (lf_ui_windows_is_open(w->ui, kinds[i]))
			refresh(w, (gint)i);
}

/* =========================================================================
 * Clicks
 * ========================================================================= */

static void
act_bounty_row(
	LfActivities *act,
	View         *view,
	const Row    *r,
	gboolean      second
){
	g_autoptr(GError) error = NULL;

	if (r->data < 0)
		return;
	if (r->data < 1000) {
		report(view, lf_activities_take_bounty(act, (guint)r->data, &error) != NULL, error, "Bounty taken.");
	} else if (second) {
		report(view, lf_activities_abandon_bounty(act, (guint)(r->data - 1000)), NULL, "Bounty dropped.");
	} else {
		gint gold;

		gold = lf_activities_claim_bounty(act, (guint)(r->data - 1000), &error);
		if (gold >= 0) {
			g_autofree gchar *text = g_strdup_printf("Paid %d gold.", gold);

			set_status(view, text);
		} else {
			report(view, FALSE, error, NULL);
		}
	}
}

static void
act_tool(
	LfUiWindows  *w,
	LfActivities *act,
	gint          which,
	View         *view,
	guint         tool
){
	static const gint bets[3] = { 10, 50, 100 };
	g_autoptr(GError) error = NULL;

	switch (which) {
	case VIEW_CARDS:
		if (tool < 3)
			report(view, lf_activities_card_deal(act, bets[tool], &error), error, "Cards dealt.");
		else if (tool == 3)
			report(view, lf_activities_card_hit(act, &error), error, "A card.");
		else if (tool == 4)
			report(view, lf_activities_card_stand(act, &error), error, "You stand.");
		if (lf_card_game_get_phase(lf_activities_get_card_game(act)) == LF_CARD_GAME_PHASE_DONE) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("%s: %d to %d.",
			                       lf_enum_to_nick(LF_TYPE_CARD_GAME_OUTCOME,
			                                       (gint)lf_card_game_get_outcome(lf_activities_get_card_game(act))),
			                       lf_card_game_get_total(lf_activities_get_card_game(act), FALSE),
			                       lf_card_game_get_total(lf_activities_get_card_game(act), TRUE));
			set_status(view, text);
		}
		break;
	case VIEW_BOARD:
		view->from = -1;
		view->to = -1;
		if (tool < 3)
			report(view, lf_activities_board_start(act, bets[tool], &error), error, "The stones are set out.");
		else if (tool == 5)
			report(view, lf_activities_board_forfeit(act), NULL, "You concede.");
		else
			set_status(view, "Choice cleared.");
		break;
	case VIEW_ARENA:
		if (tool == 0) {
			gboolean ok;

			ok = lf_activities_arena_challenge(act, &error) != 0;
			report(view, ok, error, "The bout begins.");
			/* the fight is in the street: the window steps aside */
			if (ok) {
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ARENA);
				return;
			}
		} else if (tool == 1) {
			report(view, lf_activities_arena_forfeit(act), NULL, "You yield.");
		}
		break;
	case VIEW_FAMILY:
		if (tool == 0 && !view->confirm) {
			view->confirm = TRUE;
			set_status(view, "Retire and hand on to an heir? Press Confirm.");
		} else if (tool == 0) {
			view->confirm = FALSE;
			report(view, lf_activities_continue_line(act, LF_FAMILY_FATE_RETIRED, NULL, &error) != NULL, error,
			       "The heir takes up the road.");
		}
		break;
	case VIEW_BOUNTY:
	default:
		break;
	}
}

/* a point of the mill board: pick up, put down, take */
static void
act_point(
	LfActivities *act,
	View         *view,
	gint          point
){
	g_autoptr(GError) error = NULL;
	LfBoardGame *game;
	LfBoardMove move;

	game = lf_activities_get_board_game(act);
	if (lf_activities_get_board_wager(act) == 0) {
		set_status(view, "Set a stake first.");
		return;
	}
	/* --- a mill waits for its take --- */
	if (view->to >= 0) {
		move.from = view->from;
		move.to = view->to;
		move.take = point;
		view->from = -1;
		view->to = -1;
		report(view, lf_activities_board_play(act, &move, &error), error, "Taken.");
		return;
	}
	/* --- moving: pick up a stone first --- */
	if (lf_board_game_get_phase(game) == LF_BOARD_GAME_PHASE_MOVE && view->from < 0) {
		if (lf_board_game_get_point(game, point) != LF_BOARD_GAME_SIDE_PLAYER) {
			set_status(view, "Pick one of your stones.");
			return;
		}
		view->from = point;
		set_status(view, NULL);
		return;
	}
	if (lf_board_game_get_point(game, point) == LF_BOARD_GAME_SIDE_PLAYER && view->from >= 0) {
		view->from = point;
		return;
	}
	move.from = lf_board_game_get_phase(game) == LF_BOARD_GAME_PHASE_PLACE ? -1 : view->from;
	move.to = point;
	move.take = -1;
	if (lf_board_game_closes_mill(game, move.from, move.to)) {
		view->to = point;
		view->from = move.from;
		set_status(view, "A mill! Pick a patron's stone to take.");
		return;
	}
	view->from = -1;
	report(view, lf_activities_board_play(act, &move, &error), error, "");
}

static void
activities_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	LfActivities *act;
	View *view;
	gint which;
	gint code;

	(void)args;
	which = id / 1000;
	code = id % 1000;
	if (which < 0 || which >= N_VIEWS)
		return;
	act = activities_of(w, &session);
	if (act == NULL)
		return;
	view = &activities_ui(w->ui)->views[which];

	if (code == CODE_PREVIOUS) {
		if (view->page > 0)
			view->page--;
	} else if (code == CODE_NEXT) {
		view->page++;
	} else if (code == CODE_CLOSE) {
		lf_ui_windows_close(w->ui, kinds[which]);
		return;
	} else if (code >= CODE_POINT) {
		act_point(act, view, code - CODE_POINT);
	} else if (code >= CODE_NAV) {
		gint to;

		to = code - CODE_NAV;
		if (to >= 0 && to < N_VIEWS && to != which) {
			lf_ui_windows_close(w->ui, kinds[which]);
			lf_ui_windows_open(w->ui, kinds[to]);
		}
		return;
	} else if (code >= CODE_TOOL) {
		set_status(view, NULL);
		act_tool(w, act, which, view, (guint)(code - CODE_TOOL));
		if (!lf_ui_windows_is_open(w->ui, kinds[which]))
			return;
	} else {
		g_autoptr(GPtrArray) rows = rows_of(act, which, view);
		guint index;

		index = view->page * LF_UI_ACTIVITIES_ROWS + (guint)(code % 100);
		if (index >= rows->len)
			return;
		set_status(view, NULL);
		if (which == VIEW_BOUNTY)
			act_bounty_row(act, view, (const Row *)g_ptr_array_index(rows, index), code >= CODE_ROW_B);
	}
	refresh_open(w);
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	const gchar *name;
	guint i;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	name = lf_ui_frame_get_name(frame);
	for (i = 0; i < N_VIEWS; i++)
		if (g_strcmp0(name, roots[i]) == 0) {
			View *view;

			view = &activities_ui(w->ui)->views[i];
			view->page = 0;
			view->from = -1;
			view->to = -1;
			view->confirm = FALSE;
			set_status(view, NULL);
			refresh(w, (gint)i);
		}
	lf_ui_windows_state_unref(w);
}

/* the activities changed: open windows follow */
static void
on_changed(
	LfActivities *act,
	gpointer      user_data
){
	LfUiWindows *w;

	(void)act;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	if (w != NULL)
		refresh_open(w);
}

/* =========================================================================
 * Building
 * ========================================================================= */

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
	lf_ui_win_on_click(frame, w, activities_action, id);
	return frame;
}

static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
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
	return frame;
}

/* the centre of grid column (or row) @i of the mill board */
static gfloat
board_x(gint i)
{
	return BOARD_X + POINT_STEP * (gfloat)i + POINT_SIZE * 0.5f;
}

static gfloat
board_y(gint i)
{
	return BOARD_Y + POINT_STEP * (gfloat)i + POINT_SIZE * 0.5f;
}

/* one line of the board from (@x0, @y0) to (@x1, @y1), level or upright */
static void
board_line(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	guint         n,
	gfloat        x0,
	gfloat        y0,
	gfloat        x1,
	gfloat        y1,
	GError      **error
){
	g_autofree gchar *name = g_strdup_printf("%sLine%u", roots[VIEW_BOARD], n);
	LfUiFrame *line;

	line = lf_ui_win_make(w, "Texture", name, panel, error);
	if (line == NULL)
		return;
	lf_ui_win_place(line, x0, y0, MAX(1.0f, x1 - x0 + 1.0f), MAX(1.0f, y1 - y0 + 1.0f));
	lf_ui_texture_set_color(LF_UI_TEXTURE(line), 0.6f, 0.5f, 0.3f, 1.0f);
	lf_ui_frame_set_mouse_enabled(line, FALSE);
}

/* the lines of the mill board under its points: three squares and the
 * four crossings */
static void
board_lines(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	guint n;
	gint s;

	n = 0;
	for (s = 0; s < 3; s++) {
		gint lo;
		gint hi;

		lo = s;
		hi = 6 - s;
		board_line(w, panel, n++, board_x(lo), board_y(lo), board_x(hi), board_y(lo), error);
		board_line(w, panel, n++, board_x(lo), board_y(hi), board_x(hi), board_y(hi), error);
		board_line(w, panel, n++, board_x(lo), board_y(lo), board_x(lo), board_y(hi), error);
		board_line(w, panel, n++, board_x(hi), board_y(lo), board_x(hi), board_y(hi), error);
	}
	board_line(w, panel, n++, board_x(3), board_y(0), board_x(3), board_y(2), error);
	board_line(w, panel, n++, board_x(3), board_y(4), board_x(3), board_y(6), error);
	board_line(w, panel, n++, board_x(0), board_y(3), board_x(2), board_y(3), error);
	board_line(w, panel, n++, board_x(4), board_y(3), board_x(6), board_y(3), error);
}

static gboolean
build_one(
	LfUiWindows  *w,
	gint          which,
	GError      **error
){
	static const gfloat nav_x[N_VIEWS] = { 76.0f, 118.0f, 160.0f, 202.0f, 244.0f };
	const gchar *root_name;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	gfloat row_x;
	gfloat row_w;
	guint row;
	guint i;
	gint base;

	root_name = roots[which];
	base = which * 1000;
	panel = NULL;
	root = lf_ui_win_make_root(w, root_name, 0.5f, &panel, error);
	if (root == NULL || panel == NULL)
		return FALSE;
	{
		g_autofree gchar *name = g_strconcat(root_name, "Back", NULL);

		child = lf_ui_win_make(w, "Texture", name, panel, error);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.07f, 0.06f, 0.08f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
	}
	{
		g_autofree gchar *title = g_strconcat(root_name, "Title", NULL);
		g_autofree gchar *info = g_strconcat(root_name, "Info", NULL);
		g_autofree gchar *status = g_strconcat(root_name, "Status", NULL);

		child = label(w, panel, title, 6.0f, 5.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		child = label(w, panel, info, 6.0f, 16.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.8f, 0.78f, 0.7f, 1.0f);
		child = label(w, panel, status, 6.0f, 159.0f, 308.0f, error);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.9f, 0.7f, 1.0f);
	}

	/* --- the rows (beside the board on the mill board) --- */
	row_x = which == VIEW_BOARD ? 146.0f : 6.0f;
	row_w = which == VIEW_BOARD ? 168.0f : 236.0f;
	for (row = 0; row < LF_UI_ACTIVITIES_ROWS; row++) {
		g_autofree gchar *label_name = g_strdup_printf("%sRow%uLabel", root_name, row);
		g_autofree gchar *a = g_strdup_printf("%sRow%uA", root_name, row);
		g_autofree gchar *b = g_strdup_printf("%sRow%uB", root_name, row);
		gfloat y;

		y = ROW_TOP + ROW_H * (gfloat)row;
		label(w, panel, label_name, row_x, y + 1.0f, row_w, error);
		button(w, panel, a, "", 246.0f, y, 34.0f, base + CODE_ROW_A + (gint)row, error);
		button(w, panel, b, "", 282.0f, y, 34.0f, base + CODE_ROW_B + (gint)row, error);
	}

	/* --- the mill board's points --- */
	if (which == VIEW_BOARD) {
		gint p;

		board_lines(w, panel, error);
		for (p = 0; p < LF_BOARD_GAME_POINTS; p++) {
			g_autofree gchar *name = g_strdup_printf("%sPoint%d", root_name, p);
			gint column;
			gint line;

			lf_board_game_point_position(p, &column, &line);
			child = button(w, panel, name, "+", board_x(column) - POINT_SIZE * 0.5f,
			               board_y(line) - BUTTON_H * 0.5f, POINT_SIZE, base + CODE_POINT + p, error);
			if (child != NULL)
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 6);
		}
	}

	for (i = 0; i < LF_UI_ACTIVITIES_TOOLS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sTool%u", root_name, i);

		button(w, panel, name, "", 4.0f + 52.0f * (gfloat)i, 170.0f, 48.0f, base + CODE_TOOL + (gint)i, error);
	}
	{
		g_autofree gchar *previous = g_strconcat(root_name, "Previous", NULL);
		g_autofree gchar *next = g_strconcat(root_name, "Next", NULL);
		g_autofree gchar *close = g_strconcat(root_name, "Close", NULL);

		button(w, panel, previous, "Prev", 4.0f, 184.0f, 34.0f, base + CODE_PREVIOUS, error);
		button(w, panel, next, "Next", 40.0f, 184.0f, 34.0f, base + CODE_NEXT, error);
		button(w, panel, close, "Close", 286.0f, 184.0f, 30.0f, base + CODE_CLOSE, error);
	}
	for (i = 0; i < N_VIEWS; i++) {
		g_autofree gchar *name = g_strconcat(root_name, nav_names[i], NULL);

		child = button(w, panel, name, nav_names[i], nav_x[i], 184.0f, 40.0f, base + CODE_NAV + (gint)i, error);
		if (child != NULL && (gint)i == which)
			lf_ui_frame_hide(child);
	}
	if (error != NULL && *error != NULL)
		return FALSE;
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

gboolean
lf_ui_activities_ensure(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfActivities *act;
	LfUiWindows *w;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, roots[0]) != NULL)
		return TRUE;
	for (i = 0; i < N_VIEWS; i++)
		if (!build_one(w, (gint)i, &error)) {
			guint j;

			/* a part failed: nothing half built stays */
			for (j = 0; j <= i; j++) {
				LfUiFrame *root;

				root = lf_ui_manager_get_frame(ui, roots[j]);
				if (root != NULL)
					lf_ui_manager_destroy_frame(ui, root);
			}
			g_warning("activity windows: %s", error != NULL ? error->message : "not built");
			return FALSE;
		}
	activities_ui(ui);
	act = activities_of(w, &session);
	if (act != NULL)
		g_signal_connect_object(act, "changed", G_CALLBACK(on_changed), ui, (GConnectFlags)0);
	return TRUE;
}

gboolean
lf_ui_activities_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_autoptr(LfSession) session = NULL;
	LfActivities *act;
	LfUiWindows *w;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "activities") != 0)
		return FALSE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return TRUE;
	for (i = 0; i < N_VIEWS; i++)
		if (lf_ui_windows_is_open(ui, kinds[i])) {
			lf_ui_windows_close(ui, kinds[i]);
			return TRUE;
		}
	act = activities_of(w, &session);
	if (act == NULL)
		return TRUE;
	if (lf_activities_is_enabled(act, LF_ACTIVITY_TAVERN_GAMES) && lf_activities_in_tavern(act))
		lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_CARD_GAME);
	else if (lf_activities_is_enabled(act, LF_ACTIVITY_ARENA) && lf_activities_in_city(act))
		lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_ARENA);
	else if (lf_activities_is_enabled(act, LF_ACTIVITY_FAMILY_LINE))
		lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_FAMILY_LINE);
	else
		lf_session_post_message(session, "There is nothing to do here (the activities.* options).");
	return TRUE;
}

gchar *
lf_ui_activities_get_row(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) rows = NULL;
	LfActivities *act;
	LfUiWindows *w;
	View *view;
	guint index;
	gint which;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	which = view_of(kind);
	w = lf_ui_windows_state_peek(ui);
	if (which < 0 || w == NULL || row >= LF_UI_ACTIVITIES_ROWS || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	act = activities_of(w, &session);
	if (act == NULL)
		return NULL;
	view = &activities_ui(ui)->views[which];
	rows = rows_of(act, which, view);
	index = view->page * LF_UI_ACTIVITIES_ROWS + row;
	if (index >= rows->len)
		return NULL;
	return g_strdup(((Row *)g_ptr_array_index(rows, index))->label);
}

const gchar *
lf_ui_activities_get_status(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	gint which;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	which = view_of(kind);
	if (which < 0 || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	return activities_ui(ui)->views[which].status;
}
