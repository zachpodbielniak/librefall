/*
 * lf-ui-law-window.c - the visible-law page and the guards' challenge box
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.8 (m13-law).  The page is librefall's own (Daggerfall
 * Online's Standing page, src/ui/statsCard.js, MIT License, Copyright
 * (c) 2026 Lattymoy, lists the same things; nothing of its layout is
 * used): a dark 320x200 panel, the title, 16 lines of
 * lf_law_describe() a page, a status line and the buttons.  Like the
 * Overhauls picker it is built the first time it opens.  The challenge
 * box is the M6 message box with three buttons (pay, come quietly,
 * resist; pay only when the player has the gold).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define LAW_STATE_KEY "lf-ui-law-window"

#define LINE_TOP   (20.0f)
#define LINE_H     (9.0f)
#define BUTTON_H   (10.0f)
#define BUTTON_Y   (183.0f)

enum {
	ACT_PENANCE,
	ACT_DEED,
	ACT_PARDON,
	ACT_FENCE,
	ACT_PREVIOUS,
	ACT_NEXT,
	ACT_CLOSE,
	ACT_WARE,
	ACT_BUY
};

typedef struct {
	GStrv  lines;
	guint  page;
	gchar *status;
	guint  ware;    /* gaps (G10): the fence's piece the Buy button buys */
} LawState;

static void
law_state_free(gpointer data)
{
	LawState *state;

	state = (LawState *)data;
	g_strfreev(state->lines);
	g_free(state->status);
	g_free(state);
}

static LawState *
law_state(LfUiManager *ui)
{
	return (LawState *)g_object_get_data(G_OBJECT(ui), LAW_STATE_KEY);
}

static void
set_status(
	LawState    *state,
	const gchar *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

static guint
line_count(LawState *state)
{
	return state->lines != NULL ? g_strv_length(state->lines) : 0;
}

/* --- refresh --- */

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *title = NULL;
	LawState *state;
	LfLaw *law;
	LfLawVenue venue;
	guint pages;
	guint row;
	gboolean anywhere;
	gboolean enabled;

	state = law_state(w->ui);
	session = lf_ui_windows_get_session(w);
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	if (state == NULL || law == NULL)
		return;

	g_strfreev(state->lines);
	state->lines = lf_law_describe(law, session);
	pages = MAX(1u, (line_count(state) + LF_UI_LAW_WINDOW_ROWS - 1) / LF_UI_LAW_WINDOW_ROWS);
	state->page = MIN(state->page, pages - 1);
	title = pages > 1 ? g_strdup_printf("Law and standing (%u/%u)", state->page + 1, pages)
	                  : g_strdup("Law and standing");
	lf_ui_win_set_text(w, LF_UI_LAW_WINDOW_NAME "Title", title);
	for (row = 0; row < LF_UI_LAW_WINDOW_ROWS; row++) {
		g_autofree gchar *name = g_strdup_printf("%sLine%u", LF_UI_LAW_WINDOW_NAME, row);
		guint index;

		index = state->page * LF_UI_LAW_WINDOW_ROWS + row;
		lf_ui_win_set_text(w, name, index < line_count(state) ? state->lines[index] : "");
	}
	lf_ui_win_set_text(w, LF_UI_LAW_WINDOW_NAME "Status", state->status != NULL ? state->status : "");

	/* the services of the place */
	enabled = lf_law_is_enabled(law);
	g_object_get(lf_session_get_config(session), "law-services-anywhere", &anywhere, NULL);
	venue = lf_law_get_venue(law, session);
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Penance",
	                    enabled && (anywhere || venue == LF_LAW_VENUE_TEMPLE));
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Deed",
	                    enabled && (anywhere || venue == LF_LAW_VENUE_TEMPLE));
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Pardon",
	                    enabled && (anywhere || venue == LF_LAW_VENUE_TEMPLE ||
	                                venue == LF_LAW_VENUE_PALACE));
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Fence",
	                    enabled && (anywhere || venue == LF_LAW_VENUE_FENCE));
	/* gaps (G10): the fence's own stock: Ware picks a piece, Buy buys it */
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Ware", enabled && (anywhere || venue == LF_LAW_VENUE_FENCE) &&
	                                                     lf_law_get_fence_stock_count(law) > 0);
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Buy", enabled && (anywhere || venue == LF_LAW_VENUE_FENCE) &&
	                                                    lf_law_get_fence_stock_count(law) > 0);
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Previous", state->page > 0);
	lf_ui_win_set_shown(w, LF_UI_LAW_WINDOW_NAME "Next", state->page + 1 < pages);
}

/* --- the services --- */

/* the region a pardon is for: here when banished, else the first banished one */
static gint
pardon_region(
	LfLaw     *law,
	LfSession *session
){
	gint here;
	gint region;

	here = lf_crime_get_player_region(session);
	if (here >= 0 && lf_law_get_banishment_days(law, here) != 0.0)
		return here;
	for (region = 0; region < LF_REGION_COUNT; region++)
		if (lf_law_get_banishment_days(law, region) != 0.0)
			return region;
	return here;
}

/* fences every stolen piece the player carries loose */
static gboolean
fence_all(
	LfLaw      *law,
	LfSession  *session,
	gint       *out_gold,
	GError    **error
){
	g_autoptr(GPtrArray) items = NULL;
	LfItemCollection *carried;
	LfPlayer *player;
	guint count;
	guint i;

	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no one to fence for.");
		return FALSE;
	}
	carried = lf_entity_get_items(LF_ENTITY(player));
	items = g_ptr_array_new();
	count = lf_item_collection_get_count(carried);
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(carried, i);
		if (item != NULL && lf_law_is_stolen(law, item) &&
		    lf_equip_table_get_slot(lf_entity_get_equipment(LF_ENTITY(player)), item) == LF_EQUIP_SLOT_NONE)
			g_ptr_array_add(items, item);
	}
	if (items->len == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You carry no stolen goods.");
		return FALSE;
	}
	return lf_law_fence(law, session, items, out_gold, error);
}

/* --- gaps (G10): the pardon asked for in words --- */

typedef struct {
	GWeakRef ui;
	gint     region;
} PardonAsk;

static void
pardon_ask_free(gpointer data)
{
	PardonAsk *ask;

	ask = (PardonAsk *)data;
	g_weak_ref_clear(&ask->ui);
	g_free(ask);
}

/* button 0 pays; anything else declines */
static void
on_pardon_answered(
	gint     button_index,
	gpointer user_data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	PardonAsk *ask;
	LfUiWindows *w;
	LawState *state;
	LfLaw *law;

	ask = (PardonAsk *)user_data;
	ui = (LfUiManager *)g_weak_ref_get(&ask->ui);
	w = ui != NULL ? lf_ui_windows_state_peek(ui) : NULL;
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	state = ui != NULL ? law_state(ui) : NULL;
	if (law == NULL || state == NULL)
		return;
	if (button_index != 0)
		set_status(state, "You keep your gold, and your banishment.");
	else if (lf_law_buy_pardon(law, session, ask->region, &error))
		set_status(state, "You are pardoned.");
	else
		set_status(state, error->message);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW))
		refresh(w);
}

/*
 * ask_pardon:
 * Gaps (G10, U13.8): a pardon is no longer a button press.  In a palace
 * the magistrate, in a temple the priest (anywhere else, law.services-
 * anywhere, a clerk) reads the banishment and names the price; the box's
 * Pay buys the pardon (lf_law_buy_pardon(), which checks the venue and the
 * gold again), Not now leaves it.  Nothing to pardon is said at once.
 */
static gboolean
ask_pardon(
	LfUiWindows  *w,
	LfLaw        *law,
	LfSession    *session,
	GError      **error
){
	static const gchar *const answers[] = { "Pay", "Not now", NULL };
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	const gchar *lines[3];
	const gchar *name;
	const gchar *who;
	PardonAsk *ask;
	LfLawVenue venue;
	gint region;
	gint price;

	region = pardon_region(law, session);
	if (region < 0 || lf_law_get_banishment_days(law, region) == 0.0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not banished from there.");
		return FALSE;
	}
	price = lf_law_get_pardon_price(law, region);
	name = lf_maps_file_get_region_name((guint)region);
	venue = lf_law_get_venue(law, session);
	who = venue == LF_LAW_VENUE_PALACE ? "The magistrate" : venue == LF_LAW_VENUE_TEMPLE ? "The priest" : "The clerk";
	first = g_strdup_printf("%s reads the writ of your banishment from %s.", who, name != NULL ? name : "the region");
	second = venue == LF_LAW_VENUE_TEMPLE
	         ? g_strdup_printf("\"The gods forgive, and the crown listens to them, for %d gold. Will you give it?\"", price)
	         : g_strdup_printf("\"The crown will lift it for %d gold. Will you pay?\"", price);
	lines[0] = first;
	lines[1] = second;
	lines[2] = NULL;
	ask = g_new0(PardonAsk, 1);
	g_weak_ref_init(&ask->ui, w->ui);
	ask->region = region;
	lf_ui_message_box_show(w->ui, lines, answers, on_pardon_answered, ask, pardon_ask_free);
	return TRUE;
}

/* the status line naming the fence's chosen piece */
static void
show_ware(
	LawState *state,
	LfLaw    *law
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;
	LfItem *item;

	if (lf_law_get_fence_stock_count(law) == 0) {
		set_status(state, "The fence has nothing for sale.");
		return;
	}
	state->ware %= lf_law_get_fence_stock_count(law);
	item = lf_law_get_fence_stock_item(law, state->ware);
	name = lf_item_get_name(item);
	text = g_strdup_printf("For sale (%u of %u): %s, %d gold.", state->ware + 1, lf_law_get_fence_stock_count(law),
	                       name, lf_law_get_fence_stock_price(law, state->ware));
	set_status(state, text);
}

static void
law_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LawState *state;
	LfLaw *law;
	gboolean done;
	gint gold;

	(void)args;
	state = law_state(w->ui);
	session = lf_ui_windows_get_session(w);
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	if (state == NULL || law == NULL)
		return;

	done = FALSE;
	gold = 0;
	switch (id) {
	case ACT_PREVIOUS:
		if (state->page > 0)
			state->page--;
		refresh(w);
		return;
	case ACT_NEXT:
		state->page++;
		refresh(w);
		return;
	case ACT_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_LAW);
		return;
	case ACT_PENANCE:
		done = lf_law_do_penance(law, session, lf_crime_get_player_region(session),
		                         LF_LAW_PENANCE_GOLD, &error);
		set_status(state, done ? "Your penance is accepted." : NULL);
		break;
	case ACT_DEED:
		done = lf_law_do_penance(law, session, lf_crime_get_player_region(session),
		                         LF_LAW_PENANCE_DEED, &error);
		set_status(state, done ? "You serve the temple; your penance is accepted." : NULL);
		break;
	case ACT_PARDON:
		/* gaps (G10): asked in words; the box's answer buys it */
		done = ask_pardon(w, law, session, &error);
		set_status(state, NULL);
		break;
	case ACT_WARE:
		state->ware++;
		show_ware(state, law);
		done = TRUE;
		break;
	case ACT_BUY:
		if (lf_law_get_fence_stock_count(law) > 0)
			state->ware %= lf_law_get_fence_stock_count(law);
		done = lf_law_buy_fenced(law, session, state->ware, &error);
		if (done)
			show_ware(state, law);
		break;
	case ACT_FENCE:
		done = fence_all(law, session, &gold, &error);
		if (done) {
			g_autofree gchar *text = g_strdup_printf("The fence pays you %d gold.", gold);

			set_status(state, text);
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
	lf_ui_win_on_click(frame, w, law_action, id);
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
	root = lf_ui_win_make_root(w, LF_UI_LAW_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		child = lf_ui_win_make(w, "Texture", LF_UI_LAW_WINDOW_NAME "Back", panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.08f, 0.06f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = label(w, panel, LF_UI_LAW_WINDOW_NAME "Title", 6.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (row = 0; row < LF_UI_LAW_WINDOW_ROWS && local == NULL; row++) {
			g_autofree gchar *name = g_strdup_printf("%sLine%u", LF_UI_LAW_WINDOW_NAME, row);

			label(w, panel, name, LINE_TOP + LINE_H * (gfloat)row, &local);
		}
		child = label(w, panel, LF_UI_LAW_WINDOW_NAME "Status", 170.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Penance", "Penance", 8.0f, 44.0f, ACT_PENANCE, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Deed", "Deed", 56.0f, 34.0f, ACT_DEED, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Pardon", "Pardon", 94.0f, 40.0f, ACT_PARDON, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Fence", "Fence", 138.0f, 36.0f, ACT_FENCE, &local);
		/* gaps (G10): the fence's wares, between the pages and Close */
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Ware", "Ware", 230.0f, 22.0f, ACT_WARE, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Buy", "Buy", 254.0f, 16.0f, ACT_BUY, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Previous", "<", 186.0f, 18.0f, ACT_PREVIOUS, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Next", ">", 208.0f, 18.0f, ACT_NEXT, &local);
		button(w, panel, LF_UI_LAW_WINDOW_NAME "Close", "Close", 272.0f, 40.0f, ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_LAW_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the law page was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- the challenge box --- */

/* button 0 pays (when offered), then come quietly, then resist */
typedef struct {
	GWeakRef session;
	gboolean can_pay;
} ChallengeAnswer;

static void
challenge_box_free(gpointer data)
{
	ChallengeAnswer *answer;

	answer = (ChallengeAnswer *)data;
	g_weak_ref_clear(&answer->session);
	g_free(answer);
}

static void
on_challenge_answered(
	gint     button_index,
	gpointer user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	ChallengeAnswer *answer;
	LfLawAnswer choice;
	LfLaw *law;

	answer = (ChallengeAnswer *)user_data;
	session = (LfSession *)g_weak_ref_get(&answer->session);
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	/* a box thrown away leaves the stop unanswered (it lapses into resisting) */
	if (law == NULL || button_index < 0)
		return;
	if (!answer->can_pay)
		button_index++;
	choice = button_index == 0 ? LF_LAW_ANSWER_PAY
	       : button_index == 1 ? LF_LAW_ANSWER_SURRENDER : LF_LAW_ANSWER_RESIST;
	if (!lf_law_answer_challenge(law, session, choice, &error))
		lf_session_post_message(session, error->message);
}

static void
on_challenged(
	LfLaw    *law,
	gint      region,
	gint      fine,
	gpointer  user_data
){
	static const gchar *const with_pay[] = { "Pay", "Come quietly", "Resist", NULL };
	static const gchar *const without_pay[] = { "Come quietly", "Resist", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	const gchar *lines[3];
	const gchar *name;
	ChallengeAnswer *answer;
	LfPlayer *player;
	LfUiWindows *w;
	gboolean banished;

	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL)
		return;
	player = lf_session_get_player(session);
	name = lf_maps_file_get_region_name((guint)MAX(region, 0));
	banished = lf_law_get_banishment_days(law, region) != 0.0;
	first = banished ? g_strdup_printf("Halt! You are banished from %s.", name != NULL ? name : "here")
	                 : g_strdup_printf("Halt! The watch of %s knows your face.",
	                                   name != NULL ? name : "this region");
	answer = g_new0(ChallengeAnswer, 1);
	g_weak_ref_init(&answer->session, session);
	answer->can_pay = player != NULL && lf_entity_get_gold(LF_ENTITY(player)) >= fine;
	second = answer->can_pay
	         ? g_strdup_printf("Pay a fine of %d gold%s, or come with me.", fine,
	                           banished ? " and be gone" : "")
	         : g_strdup("You will come with me.");
	lines[0] = first;
	lines[1] = second;
	lines[2] = NULL;
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), lines,
	                       answer->can_pay ? with_pay : without_pay,
	                       on_challenge_answered, answer, challenge_box_free);
}

/* --- entry points --- */

gboolean
lf_ui_law_window_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfLaw *law;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	law = lf_law_get_for_session(session);
	if (law != NULL)
		g_signal_connect_object(law, "challenged", G_CALLBACK(on_challenged), ui, (GConnectFlags)0);
	return TRUE;
}

gboolean
lf_ui_law_window_open(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LawState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL || lf_law_get_for_session(session) == NULL)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_LAW_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("law page: %s", error->message);
		return FALSE;
	}
	state = law_state(ui);
	if (state == NULL) {
		state = g_new0(LawState, 1);
		g_object_set_data_full(G_OBJECT(ui), LAW_STATE_KEY, state, law_state_free);
	}
	state->page = 0;
	set_status(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LAW);
}

gboolean
lf_ui_law_window_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (strcmp(action, "law") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW)) {
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_LAW);
		return TRUE;
	}
	return lf_ui_law_window_open(ui);
}

gboolean
lf_ui_law_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW))
		return FALSE;
	full = g_strconcat(LF_UI_LAW_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_law_window_get_line(
	LfUiManager *ui,
	guint        row
){
	LawState *state;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = law_state(ui);
	if (state == NULL || row >= LF_UI_LAW_WINDOW_ROWS ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW))
		return NULL;
	index = state->page * LF_UI_LAW_WINDOW_ROWS + row;
	if (index >= line_count(state) || state->lines[index][0] == '\0')
		return NULL;
	return g_strdup(state->lines[index]);
}

const gchar *
lf_ui_law_window_get_status(LfUiManager *ui)
{
	LawState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = law_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LAW))
		return NULL;
	return state->status;
}
