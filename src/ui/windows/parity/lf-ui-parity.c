/*
 * lf-ui-parity.c - the M7 parity windows, their keys and their hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Behaviour from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 *
 * - Game/GameManager.cs and Game/DaggerfallUI.cs: the Transport and
 *   NoteBook keys, dfuiStatusInfo;
 * - Game/PlayerActivate.cs: a cart owner at a dungeon exit is asked
 *   "access the wagon?" (TEXT.RSC 38, DungeonExitWagonPrompt); Yes
 *   opens the wagon (DaggerfallInventoryWindow.AllowDungeonWagonAccess),
 *   No leaves the dungeon;
 * - Game/UserInterfaceWindows/DaggerfallCharacterSheetWindow.cs: the
 *   history button opens DaggerfallPlayerHistoryWindow;
 * - Game/UserInterfaceWindows/DaggerfallPauseOptionsWindow.cs: Controls
 *   opens the controls window (the options window's Keys page);
 * - Game/UserInterfaceWindows/DaggerfallQuestJournalWindow.cs: the
 *   notebook takes the player's notes through an input box.
 *
 * Everything here lives on the manager (object data "lf-ui-parity"):
 * the activate hook goes when the manager goes.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "talk/lf-talk-private.h"

#include <string.h>

#define PARITY_STATE_KEY  "lf-ui-parity"
#define PARITY_HOOK_OWNER "parity-ui"
/* TEXT.RSC: the dungeon exit's wagon question (PlayerActivate) */
#define WAGON_PROMPT_TEXT (38)

typedef struct {
	LfHookBus *hooks;        /* owned */
	guint      activate_id;
	GWeakRef   session;
	GWeakRef   ui;
} ParityState;

static void
parity_state_free(gpointer data)
{
	ParityState *state;

	state = (ParityState *)data;
	if (state->hooks != NULL && state->activate_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->activate_id);
	g_clear_object(&state->hooks);
	g_weak_ref_clear(&state->session);
	g_weak_ref_clear(&state->ui);
	g_free(state);
}

/* --- the dungeon exit's wagon prompt --- */

/* the answer: Yes (0) opens the wagon here, No (1) or none leaves */
static void
on_wagon_answer(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	ParityState *state;
	LfTransport *transport;

	state = (ParityState *)user_data;
	ui = (LfUiManager *)g_weak_ref_get(&state->ui);
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (ui == NULL || session == NULL)
		return;
	transport = lf_transport_get_for_session(session);
	if (button == 0 && transport != NULL) {
		lf_transport_allow_dungeon_wagon(transport, TRUE);
		if (!lf_ui_transport_window_open_wagon(ui, &error))
			g_debug("parity: wagon: %s", error->message);
		return;
	}
	if (button == 1 && lf_world_get_space(lf_session_get_world(session)) == LF_SPACE_DUNGEON &&
	    !lf_world_exit_interior(lf_session_get_world(session), &error))
		g_debug("parity: dungeon exit: %s", error->message);
}

/*
 * on_activate:
 * A dungeon exit door, a cart and the option: the question replaces the
 * exit (the hook is consumed).  Steal mode bashes doors in DFU; here it
 * leaves as usual.
 */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *question = NULL;
	ParityState *state;
	LfTransport *transport;
	GObject *subject;
	const LfSceneObjectStaticDoor *door;
	LfUiWindows *w;
	gboolean prompt;
	const gchar *lines[2];
	static const gchar *const buttons[] = { "Yes", "No", NULL };

	state = (ParityState *)user_data;
	ui = (LfUiManager *)g_weak_ref_get(&state->ui);
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (ui == NULL || session == NULL)
		return FALSE;
	if (lf_world_get_space(lf_session_get_world(session)) != LF_SPACE_DUNGEON ||
	    g_strcmp0(lf_hook_event_get_string(event, "mode"), "steal") == 0)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_SCENE_OBJECT(subject))
		return FALSE;
	door = lf_scene_object_get_static_door(LF_SCENE_OBJECT(subject));
	if (door == NULL || door->type != LF_STATIC_DOOR_TYPE_DUNGEON_EXIT)
		return FALSE;
	prompt = FALSE;
	g_object_get(lf_session_get_config(session), "ui-dungeon-exit-wagon-prompt", &prompt, NULL);
	transport = lf_transport_get_for_session(session);
	if (!prompt || transport == NULL || !lf_transport_has_cart(transport))
		return FALSE;

	w = lf_ui_windows_state_peek(ui);
	question = w != NULL ? lf_ui_magic_text_record(w, WAGON_PROMPT_TEXT,
	                                               "Do you wish to access your wagon?")
	           : g_strdup("Do you wish to access your wagon?");
	lines[0] = question;
	lines[1] = NULL;
	return lf_ui_message_box_show(ui, lines, buttons, on_wagon_answer, state, NULL);
}

/* --- the overrides of other windows' parts --- */

/* the character sheet's history button: the history window */
static void
history_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	lf_ui_player_history_window_open(((LfUiWindows *)user_data)->ui);
}

/*
 * controls_click:
 * DaggerfallPauseOptionsWindow's Controls button opens the controls
 * window; librefall's key rebinding is the options window's Keys page
 * (the fourth tab, "OptionsWindowTab3").
 */
static void
controls_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	LfUiFrame *tab;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	if (!lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_OPTIONS))
		return;
	tab = lf_ui_win_get(w, "OptionsWindowTab3", LF_TYPE_UI_BUTTON);
	if (tab != NULL)
		lf_ui_button_click(LF_UI_BUTTON(tab), 0);
}

static void
add_note_click(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)id;
	(void)args;
	lf_ui_parity_add_note(w->ui);
}

static void
connect_overrides(
	LfUiWindows  *w,
	GError      **error
){
	LfUiFrame *frame;
	LfUiFrame *panel;

	frame = lf_ui_manager_get_frame(w->ui, "CharacterSheetHistory");
	if (frame != NULL)
		lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_CLICK, history_click,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);

	frame = lf_ui_manager_get_frame(w->ui, "PauseMenuControls");
	if (frame != NULL)
		lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_CLICK, controls_click,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);

	panel = lf_ui_manager_get_frame(w->ui, "QuestJournalWindowPanel");
	if (panel != NULL && lf_ui_manager_get_frame(w->ui, LF_UI_PARITY_ADD_NOTE_NAME) == NULL) {
		frame = lf_ui_magic_button(w, panel, LF_UI_PARITY_ADD_NOTE_NAME, 112.0f, 187.0f, 62.0f,
		                           10.0f, add_note_click, 0, error);
		if (frame != NULL)
			lf_ui_magic_set_button_text(w, LF_UI_PARITY_ADD_NOTE_NAME, "Add note");
	}
}

static void
add_tooltips(LfUiManager *ui)
{
	static const struct {
		const gchar *frame;
		const gchar *text;
	} tips[] = {
		{ "BookReaderWindowNext", "Next page" },
		{ "BookReaderWindowPrevious", "Previous page" },
		{ "BookReaderWindowExit", "Close the book" },
		{ "PlayerHistoryWindowNext", "Next page" },
		{ "PlayerHistoryWindowPrevious", "Previous page" },
		{ "PlayerHistoryWindowExit", "Close" },
		{ "TransportWindowFoot", "Walk" },
		{ "TransportWindowHorse", "Ride your horse" },
		{ "TransportWindowCart", "Ride your horse and cart" },
		{ "TransportWindowShip", "Board or leave your ship" },
		{ "TeleportWindowYes", "Teleport" },
		{ "TeleportWindowNo", "Stay" },
		{ LF_UI_PARITY_ADD_NOTE_NAME, "Write a note in your notebook" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(tips); i++)
		(void)lf_ui_hud_extras_set_tooltip(ui, tips[i].frame, tips[i].text);
}

gboolean
lf_ui_parity_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const gchar *const roots[] = {
		LF_UI_BOOK_READER_WINDOW_NAME, LF_UI_TRANSPORT_WINDOW_NAME,
		LF_UI_PLAYER_HISTORY_WINDOW_NAME, LF_UI_INPUT_BOX_NAME, LF_UI_TELEPORT_WINDOW_NAME,
		LF_UI_HUD_EXTRAS_NAME
	};
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	ParityState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (g_object_get_data(G_OBJECT(ui), PARITY_STATE_KEY) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the parity windows are installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	if (lf_ui_book_reader_window_create(ui, session, &local) == NULL ||
	    lf_ui_transport_window_create(ui, session, &local) == NULL ||
	    lf_ui_player_history_window_create(ui, session, &local) == NULL ||
	    lf_ui_input_box_create(ui, session, &local) == NULL ||
	    lf_ui_teleport_window_create(ui, session, &local) == NULL ||
	    lf_ui_hud_extras_create(ui, session, &local) == NULL) {
		for (i = 0; i < G_N_ELEMENTS(roots); i++) {
			LfUiFrame *partial;

			partial = lf_ui_manager_get_frame(ui, roots[i]);
			if (partial != NULL)
				lf_ui_manager_destroy_frame(ui, partial);
		}
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "parity windows: ");
		return FALSE;
	}
	connect_overrides(w, &local);
	if (local != NULL)
		g_debug("parity: %s", local->message);
	add_tooltips(ui);

	state = g_new0(ParityState, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->ui, ui);
	if (lf_session_get_hooks(session) != NULL) {
		state->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		/* before the activation's own door handling */
		state->activate_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_ACTIVATE,
		                                              PARITY_HOOK_OWNER, on_activate, state, NULL,
		                                              -10);
	}
	g_object_set_data_full(G_OBJECT(ui), PARITY_STATE_KEY, state, parity_state_free);
	return TRUE;
}

gboolean
lf_ui_parity_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (g_object_get_data(G_OBJECT(ui), PARITY_STATE_KEY) == NULL)
		return FALSE;

	if (strcmp(action, "transport") == 0) {
		g_autoptr(GError) error = NULL;

		/* the transport key closes the window again */
		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TRANSPORT))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TRANSPORT);
		if (lf_ui_windows_any_open(ui))
			return FALSE;
		/* a refusal inside is said on the HUD and still takes the key */
		return lf_ui_transport_window_open(ui, &error) ||
		       g_error_matches(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	}
	if (strcmp(action, "notebook") == 0) {
		g_autoptr(GError) error = NULL;

		if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL))
			return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL);
		if (lf_ui_windows_any_open(ui))
			return FALSE;
		if (!lf_ui_quest_journal_window_open(ui, &error))
			return FALSE;
		lf_ui_quest_journal_window_set_page(ui, LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK);
		return TRUE;
	}
	if (strcmp(action, "status") == 0) {
		if (lf_ui_windows_any_open(ui))
			return FALSE;
		lf_ui_parity_post_status(ui);
		return TRUE;
	}
	return FALSE;
}

/*
 * lf_ui_parity_post_status:
 * "Location, region.  Weekday, day Month 3E year, hh:mm."  Inside a
 * dungeon or building the location's name; in the wilderness the
 * region only.
 */
void
lf_ui_parity_post_status(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GString) text = NULL;
	LfUiWindows *w;
	LfWorld *world;
	LfLocation *location;
	LfWorldTime *clock;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL)
		return;
	world = lf_session_get_world(session);
	location = lf_world_get_location(world);
	text = g_string_new(NULL);
	if (location != NULL)
		g_string_append_printf(text, "%s, %s.", lf_location_get_name(location),
		                       lf_location_get_region_name(location));
	else
		g_string_append(text, "You are in the wilderness.");
	clock = lf_session_get_world_time(session);
	if (clock != NULL)
		g_string_append_printf(text, " %s, %d %s 3E %d, %02d:%02d.",
		                       lf_talk_weekday_name(lf_world_time_get_weekday(clock)),
		                       lf_world_time_get_day(clock) + 1,
		                       lf_talk_month_name(lf_world_time_get_month(clock)),
		                       lf_world_time_get_year(clock), lf_world_time_get_hour(clock),
		                       lf_world_time_get_minute(clock));
	lf_session_post_message(session, text->str);
}

/* the note's answer into the notebook */
static void
on_note(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;

	(void)user_data;
	if (text == NULL || text[0] == '\0')
		return;
	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL || lf_session_get_quest_world(session) == NULL)
		return;
	lf_quest_session_world_add_note(lf_session_get_quest_world(session), text);
	lf_ui_quest_journal_window_set_page(ui, LF_UI_QUEST_JOURNAL_PAGE_NOTEBOOK);
}

gboolean
lf_ui_parity_add_note(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL || lf_session_get_quest_world(session) == NULL)
		return FALSE;
	return lf_ui_input_box_open(ui, "Write a note:", NULL, 0, on_note, NULL, NULL);
}
