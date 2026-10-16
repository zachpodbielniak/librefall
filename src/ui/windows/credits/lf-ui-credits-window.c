/*
 * lf-ui-credits-window.c - the end of the game after an ending
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0) wrote the empty root; U7.1 (m7-mainquest) the
 * layout, lf_ui_credits_window_refresh() and the main quest's other
 * presentation that lives with the windows:
 *
 *   CreditsWindow > CreditsWindowPanel (320 x 200)
 *     > CreditsWindowAnywhere  a panel-sized button: closes the window
 *     > CreditsWindowTitle     the ending
 *     > CreditsWindowText      the character and librefall's credits
 *
 * - `quests.after-ending` "title": #LfMainQuest::completed returns the
 *   front end to its title menu (as the death screen does), "credits"
 *   is the windows' (lf-ui-windows.c opens this window), "continue"
 *   shows nothing;
 * - #LfMainQuest::text-shown: the RDB "show text" actions' TEXT.RSC
 *   records in a message box (DaggerfallAction.ShowText; a riddle
 *   waits for lf_main_quest_answer()).
 *
 * All text here is librefall's own (no Bethesda text).  See
 * docs/quests/main-quest.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

/* layout in native pixels */
#define TITLE_Y   (24.0f)
#define TEXT_Y    (52.0f)
#define TEXT_W    (280.0f)

/* the parts a click acts on */
enum {
	UI_ANYWHERE = 0
};

/* librefall's own words for each ending (who holds the Totem) */
static const gchar *
ending_title(LfEnding ending)
{
	switch (ending) {
	case LF_ENDING_DAGGERFALL:
		return "The Daggerfall ending";
	case LF_ENDING_SENTINEL:
		return "The Sentinel ending";
	case LF_ENDING_WAYREST:
		return "The Wayrest ending";
	case LF_ENDING_ORSINIUM:
		return "The Orsinium ending";
	case LF_ENDING_KING_OF_WORMS:
		return "The King of Worms ending";
	case LF_ENDING_UNDERKING:
		return "The Underking ending";
	case LF_ENDING_BLADES:
		return "The Blades ending";
	case LF_ENDING_NONE:
	default:
		return "The end";
	}
}

static const gchar *
ending_holder(LfEnding ending)
{
	switch (ending) {
	case LF_ENDING_DAGGERFALL:
		return "The Totem went to the court of Daggerfall.";
	case LF_ENDING_SENTINEL:
		return "The Totem went to the court of Sentinel.";
	case LF_ENDING_WAYREST:
		return "The Totem went to the court of Wayrest.";
	case LF_ENDING_ORSINIUM:
		return "The Totem went to Orsinium.";
	case LF_ENDING_KING_OF_WORMS:
		return "The Totem went to the King of Worms.";
	case LF_ENDING_UNDERKING:
		return "The Totem went to the Underking.";
	case LF_ENDING_BLADES:
		return "The Totem went to the Blades.";
	case LF_ENDING_NONE:
	default:
		return "";
	}
}

/* whole days since the classic new game's date, -1 without a world time */
static gint64
days_played(LfSession *session)
{
	g_autoptr(LfWorldTime) start = NULL;
	LfWorldTime *now;
	gint64 seconds;

	now = lf_session_get_world_time(session);
	if (now == NULL)
		return -1;
	start = lf_world_time_new();
	lf_world_time_set_classic_start(start);
	seconds = (gint64)(lf_world_time_to_seconds(now) - lf_world_time_to_seconds(start));
	return seconds > 0 ? seconds / 86400 : 0;
}

/* the text under the title: the character, then the credits */
static gchar *
credits_text(
	LfSession *session,
	LfEnding   ending
){
	g_autoptr(GString) text = NULL;
	const gchar *name;
	const gchar *klass;
	LfPlayer *player;
	gint64 days;

	text = g_string_new(ending_holder(ending));
	g_string_append(text, "\n\n");
	if (session != NULL) {
		name = lf_session_get_player_name(session);
		klass = lf_session_get_player_class(session);
		player = lf_session_get_player(session);
		g_string_append_printf(text, "%s", name != NULL && *name != '\0' ? name : "The hero");
		if (klass != NULL && *klass != '\0')
			g_string_append_printf(text, ", %s", klass);
		if (player != NULL)
			g_string_append_printf(text, " of level %d", lf_entity_get_level(LF_ENTITY(player)));
		g_string_append(text, "\n");
		days = days_played(session);
		if (days >= 0)
			g_string_append_printf(text, "%" G_GINT64_FORMAT " days in the Iliac Bay\n", days);
		g_string_append(text, "\n");
	}
	g_string_append(text, "librefall, a free engine for Daggerfall\n"
	                      "built on libregnum, in the spirit of\n"
	                      "Daggerfall Unity and Daggerfall Online\n\n"
	                      "Click to continue");
	return g_string_free(g_steal_pointer(&text), FALSE);
}

static void
credits_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	if (id == UI_ANYWHERE)
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CREDITS);
}

/*
 * LfMainQuest::completed with quests.after-ending "title": the front
 * end's title menu (lf-ui-death-screen.c does the same after a death);
 * without a front end (a direct new game) there is no title to go to
 * and the game goes on.
 */
static void
on_completed(
	LfMainQuest *main_quest,
	LfEnding     ending,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	LfUiWindows *w;
	LfAfterEnding after;

	(void)main_quest;
	w = lf_ui_windows_state_peek(LF_UI_MANAGER(user_data));
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (session == NULL)
		return;
	g_object_get(lf_session_get_config(session), "quests-after-ending", &after, NULL);
	if (after != LF_AFTER_ENDING_TITLE)
		return;
	front_end = (LfFrontEnd *)g_weak_ref_get(&w->front_end);
	if (front_end == NULL || lf_front_end_get_session(front_end) != session ||
	    lf_front_end_get_stage(front_end) != LF_FRONT_END_STAGE_GAME) {
		g_message("credits: the %s ending: no title menu to return to",
		          lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending));
		return;
	}
	lf_front_end_return_to_title(front_end);
}

/* the riddle's answer from the input box (a cancelled box answers nothing) */
static void
on_riddle_answered(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(LfMainQuest) main_quest = NULL;

	(void)ui;
	main_quest = (LfMainQuest *)g_weak_ref_get((GWeakRef *)user_data);
	if (main_quest == NULL)
		return;
	/* DaggerfallInputMessageBox: the typed answer goes to the action
	 * (a wrong one closes the riddle too) */
	lf_main_quest_answer(main_quest, text != NULL ? text : "");
}

static void
riddle_ref_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

/*
 * LfMainQuest::text-shown: a "show text" action's record in a box; a
 * riddle ("show text with input", the Mantellan Crux) asks for its
 * answer in the input box (M7 integration: U7.3's box, U7.1's answer)
 */
static void
on_text_shown(
	LfMainQuest  *main_quest,
	gchar       **lines,
	gboolean      question,
	gpointer      user_data
){
	g_autoptr(GPtrArray) box = NULL;
	guint i;

	if (lines == NULL)
		return;
	if (question) {
		g_autofree gchar *label = NULL;
		GWeakRef *ref;

		label = g_strjoinv(" ", lines);
		ref = g_new0(GWeakRef, 1);
		g_weak_ref_init(ref, main_quest);
		if (lf_ui_input_box_open(LF_UI_MANAGER(user_data), label, NULL, 0, on_riddle_answered,
		                         ref, riddle_ref_free))
			return;
	}
	box = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; lines[i] != NULL; i++)
		g_ptr_array_add(box, g_strconcat("<ce>", lines[i], NULL));
	if (question)
		g_ptr_array_add(box, g_strdup("<ce>(the answer waits to be typed)"));
	g_ptr_array_add(box, NULL);
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), (const gchar * const *)box->pdata, NULL,
	                       NULL, NULL, NULL);
}

/*
 * lf_ui_credits_window_create:
 * The root over a dark dim (the classic ending's black), the title, the
 * text and the click; the main quest's presentation signals.
 */
LfUiFrame *
lf_ui_credits_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *anywhere;
	LfUiFrame *title;
	LfUiFrame *text;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_CREDITS_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_CREDITS_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_CREDITS_WINDOW_NAME, 0.9f, &panel, &local);
	anywhere = lf_ui_win_make(w, "Button", "CreditsWindowAnywhere", panel, &local);
	if (anywhere != NULL) {
		lf_ui_frame_set_all_points(anywhere, NULL);
		lf_ui_win_on_click(anywhere, w, credits_action, UI_ANYWHERE);
	}
	title = lf_ui_win_make(w, "FontString", "CreditsWindowTitle", panel, &local);
	if (title != NULL) {
		lf_ui_frame_set_point(title, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TITLE_Y);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(title), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(title), 0.95f, 0.8f, 0.35f, 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(title), ending_title(LF_ENDING_NONE));
	}
	text = lf_ui_win_make(w, "FontString", "CreditsWindowText", panel, &local);
	if (text != NULL) {
		lf_ui_frame_set_point(text, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TEXT_Y);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);
	}
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_CREDITS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the main quest's presentation --- */
	if (session != NULL && lf_session_get_main_quest(session) != NULL) {
		g_signal_connect_object(lf_session_get_main_quest(session), "completed",
		                        G_CALLBACK(on_completed), ui, (GConnectFlags)0);
		g_signal_connect_object(lf_session_get_main_quest(session), "text-shown",
		                        G_CALLBACK(on_text_shown), ui, (GConnectFlags)0);
	}
	return root;
}

/*
 * lf_ui_credits_window_refresh:
 * The title names the ending; the text is wrapped to the panel.
 */
void
lf_ui_credits_window_refresh(
	LfUiManager *ui,
	LfEnding     ending
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *wrapped = NULL;
	LfUiWindows *w;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	text = credits_text(session, ending);
	wrapped = lf_ui_win_wrap(w, text, TEXT_W);
	lf_ui_win_set_text(w, "CreditsWindowTitle", ending_title(ending));
	lf_ui_win_set_text(w, "CreditsWindowText", wrapped != NULL ? wrapped : text);
}
