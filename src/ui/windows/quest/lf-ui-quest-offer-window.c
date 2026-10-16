/*
 * lf-ui-quest-offer-window.c - quest offers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports the offer flow of Daggerfall Unity's guild service and questor
 * popups (DaggerfallGuildServicePopupWindow.OfferQuest,
 * DaggerfallQuestPopupWindow, the GuildQuestListBox enhancement; MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop):
 *
 *   1. the person's quest is picked (lf_quest_session_world_get_offer())
 *      or, with enhancements.guild-quest-list-box, chosen from the
 *      guild's list in this window;
 *   2. the quest is bound but held (lf_quest_session_world_prepare_offer())
 *      and its QuestorOffer message (1000) asks Yes / No in a message box;
 *   3. Yes starts it (lf_quest_session_world_accept_offer()) and shows
 *      AcceptQuest (1002); No drops it and shows RefuseQuest (1001).
 *
 *   QuestOfferWindow > QuestOfferWindowPanel (320 x 200)
 *     > QuestOfferWindowList (a dark box) > QuestOfferWindowTitle,
 *       QuestOfferWindowEntry0 .. 7, QuestOfferWindowUp, ...Down,
 *       QuestOfferWindowCancel
 *
 * The view state lives in w->offer_state (OfferState).  See
 * docs/quests/windows.org and docs/quests/offers.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#define OFFER_ROWS      (8)
#define OFFER_LIST_W    (200.0f)
#define OFFER_ROW_H     (11.0f)

/* the parts a click acts on */
enum {
	UI_ENTRY = 0,          /* .. + OFFER_ROWS - 1 */
	UI_UP = 20,
	UI_DOWN,
	UI_CANCEL
};

/* the window's view state (w->offer_state) */
typedef struct {
	gchar   **names;       /* the guild's quests listed */
	guint     scroll;
	GWeakRef  questor;     /* LfNpc */
} OfferState;

/* a Yes / No answer in flight */
typedef struct {
	GWeakRef  world;       /* LfQuestSessionWorld */
	GWeakRef  questor;     /* LfNpc */
	GWeakRef  ui;          /* LfUiManager */
	gchar    *name;
} Answer;

static void
offer_state_free(gpointer data)
{
	OfferState *state;

	state = (OfferState *)data;
	g_strfreev(state->names);
	g_weak_ref_clear(&state->questor);
	g_free(state);
}

static OfferState *
ui_state(LfUiWindows *w)
{
	return (OfferState *)w->offer_state;
}

static void
answer_free(gpointer data)
{
	Answer *answer;

	answer = (Answer *)data;
	g_weak_ref_clear(&answer->world);
	g_weak_ref_clear(&answer->questor);
	g_weak_ref_clear(&answer->ui);
	g_free(answer->name);
	g_free(answer);
}

/* a message of the quest run shown as a box without buttons */
static void
show_run_message(
	LfUiManager    *ui,
	LfQuestMachine *machine,
	guint64         uid,
	guint           message
){
	g_auto(GStrv) lines = NULL;

	lines = lf_quest_machine_expand_message(machine, uid, message, -1);
	if (lines != NULL && lines[0] != NULL)
		lf_ui_message_box_show(ui, (const gchar *const *)lines, NULL, NULL, NULL, NULL);
}

/*
 * on_answered:
 * Yes (button 0) starts the quest and shows its AcceptQuest message; No
 * or a dismissed box drops it after its RefuseQuest message is read.
 */
static void
on_answered(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfQuestSessionWorld) world = NULL;
	g_autoptr(LfNpc) questor = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) refused = NULL;
	LfSession *session;
	LfQuestMachine *machine;
	Answer *answer;
	guint64 uid;

	answer = (Answer *)user_data;
	world = (LfQuestSessionWorld *)g_weak_ref_get(&answer->world);
	questor = (LfNpc *)g_weak_ref_get(&answer->questor);
	ui = (LfUiManager *)g_weak_ref_get(&answer->ui);
	if (world == NULL)
		return;
	session = lf_quest_session_world_get_session(world);
	machine = session != NULL ? lf_session_get_quest_machine(session) : NULL;
	if (machine == NULL)
		return;
	if (button == 0 && questor != NULL) {
		uid = lf_quest_session_world_accept_offer(world, answer->name, questor, &error);
		if (uid == 0) {
			if (session != NULL)
				lf_session_post_message(session, error->message);
			return;
		}
		if (ui != NULL)
			show_run_message(ui, machine, uid, LF_QUEST_MSG_ID_ACCEPT_QUEST);
		return;
	}
	/* the refusal speaks with the offer's names, so expand it first */
	uid = 0;
	{
		g_autofree guint64 *uids = NULL;
		guint n;
		guint i;

		uids = lf_quest_machine_get_quest_uids(machine, &n);
		for (i = 0; i < n; i++) {
			if (lf_quest_machine_is_held(machine, uids[i]))
				uid = uids[i];
		}
	}
	if (uid != 0)
		refused = lf_quest_machine_expand_message(machine, uid, LF_QUEST_MSG_ID_REFUSE_QUEST, -1);
	lf_quest_session_world_refuse_offer(world);
	if (ui != NULL && refused != NULL && refused[0] != NULL)
		lf_ui_message_box_show(ui, (const gchar *const *)refused, NULL, NULL, NULL, NULL);
}

/*
 * offer:
 * Prepares @name with @questor and asks with its QuestorOffer message
 * (a quest without one is offered by its display name).
 */
static gboolean
offer(
	LfUiManager          *ui,
	LfQuestSessionWorld  *world,
	LfNpc                *questor,
	const gchar          *name,
	GError              **error
){
	static const gchar *const buttons[] = { "Yes", "No", NULL };
	g_auto(GStrv) lines = NULL;
	LfSession *session;
	LfQuestMachine *machine;
	Answer *answer;
	guint64 uid;

	session = lf_quest_session_world_get_session(world);
	machine = session != NULL ? lf_session_get_quest_machine(session) : NULL;
	if (machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there are no quests to offer");
		return FALSE;
	}
	uid = lf_quest_session_world_prepare_offer(world, name, questor, error);
	if (uid == 0)
		return FALSE;
	lines = lf_quest_machine_expand_message(machine, uid, LF_QUEST_MSG_ID_QUESTOR_OFFER, -1);
	if (lines == NULL || lines[0] == NULL) {
		LfQuest *quest;
		gchar *fallback[2];

		g_strfreev(lines);
		quest = lf_quest_machine_get_quest(machine, uid);
		fallback[0] = g_strdup_printf("Will you take on %s?",
		                              quest != NULL && lf_quest_get_display_name(quest) != NULL
		                                  ? lf_quest_get_display_name(quest) : name);
		fallback[1] = NULL;
		lines = g_strdupv(fallback);
		g_free(fallback[0]);
	}
	answer = g_new0(Answer, 1);
	g_weak_ref_init(&answer->world, world);
	g_weak_ref_init(&answer->questor, questor);
	g_weak_ref_init(&answer->ui, ui);
	answer->name = g_strdup(name);
	if (!lf_ui_message_box_show(ui, (const gchar *const *)lines, buttons, on_answered, answer,
	                            answer_free)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the message box is not installed");
		return FALSE;
	}
	return TRUE;
}

/* the list rows from the scroll position */
static void
refresh(LfUiWindows *w)
{
	OfferState *state;
	guint count;
	guint i;

	state = ui_state(w);
	if (state == NULL)
		return;
	count = state->names != NULL ? g_strv_length(state->names) : 0;
	for (i = 0; i < OFFER_ROWS; i++) {
		g_autofree gchar *frame_name = NULL;
		LfUiFrame *row;
		guint index;

		frame_name = g_strdup_printf("QuestOfferWindowEntry%u", i);
		row = lf_ui_win_get(w, frame_name, LF_TYPE_UI_BUTTON);
		if (row == NULL)
			continue;
		index = state->scroll + i;
		if (index >= count) {
			lf_ui_frame_hide(row);
			continue;
		}
		lf_ui_button_set_text(LF_UI_BUTTON(row), state->names[index]);
		lf_ui_frame_show(row);
	}
	lf_ui_win_set_text(w, "QuestOfferWindowTitle",
	                   count > 0 ? "Which quest will you take?" : "There is no work for you now.");
}

static void
offer_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNpc) questor = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	OfferState *state;
	guint count;

	(void)args;
	state = ui_state(w);
	if (state == NULL)
		return;
	count = state->names != NULL ? g_strv_length(state->names) : 0;
	if (id == UI_UP) {
		if (state->scroll > 0)
			state->scroll--;
		refresh(w);
		return;
	}
	if (id == UI_DOWN) {
		if (state->scroll + OFFER_ROWS < count)
			state->scroll++;
		refresh(w);
		return;
	}
	if (id >= UI_ENTRY && id < UI_ENTRY + OFFER_ROWS && state->scroll + (guint)id < count)
		name = g_strdup(state->names[state->scroll + (guint)id]);
	questor = (LfNpc *)g_weak_ref_get(&state->questor);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_QUEST_OFFER);
	session = lf_ui_windows_get_session(w);
	if (name == NULL || questor == NULL || session == NULL ||
	    lf_session_get_quest_world(session) == NULL)
		return;
	if (!offer(w->ui, lf_session_get_quest_world(session), questor, name, &error))
		lf_session_post_message(session, error->message);
}

static LfUiFrame *
offer_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, OFFER_ROW_H);
	lf_ui_win_on_click(button, w, offer_action, id);
	return button;
}

LfUiFrame *
lf_ui_quest_offer_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *list;
	LfUiFrame *child;
	OfferState *state;
	gfloat height;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_QUEST_OFFER_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_QUEST_OFFER_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(OfferState, 1);
	g_weak_ref_init(&state->questor, NULL);
	lf_ui_win_set_state(&w->offer_state, &w->offer_state_free, state, offer_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_QUEST_OFFER_NAME, 0.5f, &panel, &local);
	height = 16.0f + (gfloat)OFFER_ROWS * OFFER_ROW_H + 18.0f;
	list = lf_ui_win_make(w, "Texture", "QuestOfferWindowList", panel, &local);
	if (list != NULL) {
		lf_ui_frame_set_point(list, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(list, OFFER_LIST_W, height);
		lf_ui_texture_set_color(LF_UI_TEXTURE(list), 0.0f, 0.0f, 0.0f, 0.85f);
	}
	child = lf_ui_win_make(w, "FontString", "QuestOfferWindowTitle", list, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
	for (i = 0; i < OFFER_ROWS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("QuestOfferWindowEntry%u", i);
		offer_button(w, list, name, 8.0f, 16.0f + (gfloat)i * OFFER_ROW_H, OFFER_LIST_W - 30.0f,
		             UI_ENTRY + (gint)i, &local);
	}
	child = offer_button(w, list, "QuestOfferWindowUp", OFFER_LIST_W - 18.0f, 16.0f, 12.0f, UI_UP,
	                     &local);
	if (child != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(child), "^");
	child = offer_button(w, list, "QuestOfferWindowDown", OFFER_LIST_W - 18.0f,
	                     16.0f + (gfloat)(OFFER_ROWS - 1) * OFFER_ROW_H, 12.0f, UI_DOWN, &local);
	if (child != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(child), "v");
	child = offer_button(w, list, "QuestOfferWindowCancel", (OFFER_LIST_W - 50.0f) / 2.0f,
	                     height - OFFER_ROW_H - 4.0f, 50.0f, UI_CANCEL, &local);
	if (child != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(child), "Cancel");
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_QUEST_OFFER_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	return root;
}

/*
 * lf_ui_quest_offer_window_open:
 * With the list box enhancement, a guild member lists the guild's
 * quests here; otherwise the person's offer goes straight to the
 * message box.
 */
gboolean
lf_ui_quest_offer_window_open(
	LfUiManager  *ui,
	LfNpc        *questor,
	GError      **error
){
	LfUiWindows *w;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *name = NULL;
	LfQuestSessionWorld *world;
	OfferState *state;
	gboolean list_box;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(questor), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	world = session != NULL ? lf_session_get_quest_world(session) : NULL;
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf_ui_quest_offer_window_open: the window is not installed");
		return FALSE;
	}
	g_object_get(lf_session_get_config(session), "enhancements-guild-quest-list-box", &list_box,
	             NULL);
	state = ui_state(w);
	if (list_box && state != NULL) {
		g_auto(GStrv) names = NULL;

		names = lf_quest_session_world_list_offers(world, questor);
		if (names != NULL && names[0] != NULL) {
			g_strfreev(state->names);
			state->names = g_steal_pointer(&names);
			state->scroll = 0;
			g_weak_ref_set(&state->questor, questor);
			if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_OFFER)) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
				            "lf_ui_quest_offer_window_open: the window is not installed");
				return FALSE;
			}
			refresh(w);
			return TRUE;
		}
	}
	name = lf_quest_session_world_get_offer(world, questor, error);
	if (name == NULL)
		return FALSE;
	return offer(ui, world, questor, name, error);
}
