/*
 * test-online-chat-window.c - the chat and roster windows against a
 *                             local realm (M16, U16.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session with the game's
 * windows installed (as test-online-window does), and a TLS realm on
 * 127.0.0.1 (fixtures/lf-test-realm) with two guests: "Wren", whose
 * client the windows use, and "Old Dorn".
 *
 * What is checked:
 *   - the chat window opens only with a client; its rows show the log
 *     filtered by the tab, the newest at the bottom;
 *   - Type opens the input box; a typed line and a whisper typed there
 *     reach the other player; an unknown command is said in the log;
 *   - the Whisper tab shows whispers only; a hook handler on
 *     "chat-received" hides a line;
 *   - the online window's Chat and Players buttons while online;
 *   - the roster window lists both players with the same-room mark, the
 *     filter narrows it, a row is chosen and Friend, Ignore and Whisper
 *     act on it (a guest's friend request is refused by the server).
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-realm.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define ROOM "exterior:100,200"

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	LfUiManager    *ui;
	LfTrRealm       realm;
	gboolean        have_realm;
	LfOnlineClient *wren;
	LfOnlineClient *dorn;
} Cw;

static void
cw_setup(
	Cw            *t,
	gconstpointer  data
){
	static const gchar *const settings[] = { "chat-burst", "100", "chat-rate", "100", NULL };
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	memset(t, 0, sizeof(*t));
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Wanderer", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);

	t->have_realm = lf_tr_setup(&t->realm, settings);
	if (!t->have_realm)
		return;
	t->wren = lf_tr_guest(&t->realm, "Wren");
	t->dorn = lf_tr_guest(&t->realm, "Old Dorn");
	lf_tr_enter(&t->realm, t->wren, ROOM, 0.0, 0.0, 0.0);
	lf_tr_enter(&t->realm, t->dorn, ROOM, 2.0, 0.0, 0.0);
	lf_tr_run_for(&t->realm, 0.3);
}

static void
cw_teardown(
	Cw            *t,
	gconstpointer  data
){
	(void)data;
	if (t->ui != NULL)
		lf_ui_online_window_set_client(t->ui, NULL, NULL);
	if (t->have_realm)
		lf_tr_teardown(&t->realm);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

static gboolean
rows_contain(
	gchar       **rows,
	const gchar  *needle
){
	guint i;

	for (i = 0; rows[i] != NULL; i++) {
		if (strstr(rows[i], needle) != NULL)
			return TRUE;
	}
	return FALSE;
}

/* types @text into the input box's field (printable ASCII and spaces) */
static void
type_into_box(
	Cw          *t,
	const gchar *text
){
	LfUiFrame *frame;
	guint i;

	frame = lf_ui_manager_get_frame(t->ui, "InputBoxPromptField");
	g_assert_nonnull(frame);
	for (i = 0; text[i] != '\0'; i++) {
		g_autoptr(LfHookEvent) ev = NULL;
		gchar key[2];

		key[0] = text[i];
		key[1] = '\0';
		ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_string(ev, "key", text[i] == ' ' ? "Space" : key);
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
}

static gboolean
hide_secrets(
	LfHookEvent *event,
	gpointer     user_data
){
	const gchar *text;

	(void)user_data;
	text = lf_hook_event_get_string(event, "text");
	return text != NULL && strstr(text, "secret") != NULL;
}

static void
test_chat_window(
	Cw            *t,
	gconstpointer  data
){
	g_auto(GStrv) rows = NULL;
	guint id;

	(void)data;
	/* without a client: no window */
	g_assert_false(lf_ui_chat_window_open(t->ui));
	if (!t->have_realm)
		return;
	lf_ui_online_window_set_client(t->ui, t->wren, t->world.config);
	g_assert_true(lf_ui_chat_window_open(t->ui));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_CHAT));

	/* Dorn speaks: the All tab shows it at the bottom */
	g_assert_true(lf_online_presence_execute(lf_online_client_get_presence(t->dorn),
	                                         "fine weather", NULL));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "Old Dorn says: fine weather", 1));
	rows = lf_ui_chat_window_get_rows(t->ui);
	g_assert_true(rows_contain(rows, "Old Dorn says: fine weather"));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
		lf_ui_manager_get_frame(t->ui, "ChatWindowLine12"))), ==, rows[g_strv_length(rows) - 1]);
	g_clear_pointer(&rows, g_strfreev);

	/* typed through the box: a line and a whisper */
	g_assert_true(lf_ui_chat_window_click(t->ui, "Type"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	type_into_box(t, "hello there");
	g_assert_true(lf_ui_input_box_submit(t->ui));
	g_assert_true(lf_tr_wait_line(&t->realm, t->dorn, "Wren says: hello there", 1));
	g_assert_true(lf_ui_chat_window_submit(t->ui, "/w Old Dorn psst"));
	g_assert_true(lf_tr_wait_line(&t->realm, t->dorn, "Wren whispers: psst", 1));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "To Old Dorn: psst", 1));

	/* the Whisper tab: whispers only */
	g_assert_true(lf_ui_chat_window_click(t->ui, "TabWhisper"));
	g_assert_cmpint(lf_ui_chat_window_get_tab(t->ui), ==, LF_UI_CHAT_TAB_WHISPER);
	rows = lf_ui_chat_window_get_rows(t->ui);
	g_assert_true(rows_contain(rows, "To Old Dorn: psst"));
	g_assert_false(rows_contain(rows, "fine weather"));
	g_clear_pointer(&rows, g_strfreev);
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(
		lf_ui_manager_get_frame(t->ui, "ChatWindowTabWhisper"))), ==, "[Whisper]");

	/* a command nobody here knows goes to the realm (its server-command
	 * handlers may take it; M16 integration, U16.2 x U16.5); the realm's
	 * answer is a system line of the log */
	g_assert_true(lf_ui_chat_window_click(t->ui, "TabAll"));
	g_assert_true(lf_ui_chat_window_submit(t->ui, "/frobnicate now"));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "unknown command: frobnicate", 1));
	rows = lf_ui_chat_window_get_rows(t->ui);
	g_assert_true(rows_contain(rows, "unknown command: frobnicate"));
	g_clear_pointer(&rows, g_strfreev);

	/* a mod hides lines through "chat-received" (the feature's handler
	 * is emulated: the presence's signal goes to the hook here) */
	id = lf_hook_bus_connect(t->world.hooks, LF_HOOK_CHAT_RECEIVED, hide_secrets, NULL, NULL,
	                         LF_HOOK_PRIORITY_DEFAULT);
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_CHAT_RECEIVED);
		g_autoptr(LfOnlineChatLine) line = lf_online_chat_line_new(LF_ONLINE_CHAT_SAY, "Old Dorn", "",
		                                                           "a secret", 0, 0, FALSE);

		lf_hook_event_set_string(event, "text", lf_online_chat_line_get_text(line));
		if (lf_hook_bus_emit(t->world.hooks, event))
			lf_online_chat_line_set_hidden(line, TRUE);
		lf_online_presence_add_line(lf_online_client_get_presence(t->wren), line);
		g_assert_true(lf_online_chat_line_is_hidden(line));
		g_assert_false(lf_ui_chat_tab_shows(LF_UI_CHAT_TAB_ALL, line));
	}
	lf_hook_bus_disconnect(t->world.hooks, id);
	rows = lf_ui_chat_window_get_rows(t->ui);
	g_assert_false(rows_contain(rows, "a secret"));

	g_assert_true(lf_ui_chat_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_CHAT));
}

/* the gaps unit (G4): Dorn's carried weapon, for his link resolver */
static GVariant *
dorn_resolver(
	const gchar *name,
	gpointer     user_data
){
	LfItem *item;
	g_autofree gchar *item_name = NULL;
	g_autoptr(GVariant) state = NULL;
	GVariantDict link;

	item = LF_ITEM(user_data);
	item_name = lf_item_get_name(item);
	if (g_ascii_strcasecmp(name, item_name) != 0)
		return NULL;
	state = lf_item_save_state(item);
	g_variant_dict_init(&link, NULL);
	g_variant_dict_insert_value(&link, "state", state);
	g_variant_dict_insert(&link, "name", "s", item_name);
	return g_variant_ref_sink(g_variant_dict_end(&link));
}

/* a link of @state named @name, as an aa{sv} of one */
static GVariant *
one_link(
	GVariant    *state,
	const gchar *name
){
	GVariantBuilder links;
	GVariantDict link;

	g_variant_dict_init(&link, NULL);
	g_variant_dict_insert_value(&link, "state", state);
	g_variant_dict_insert(&link, "name", "s", name);
	g_variant_builder_init(&links, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&links, g_variant_dict_end(&link));
	return g_variant_ref_sink(g_variant_builder_end(&links));
}

/*
 * The gaps unit (G4): chat item links.  "[name]" of a carried item
 * travels as a link the server checks; the receiver's line shows
 * "[name]" and the chat window's span over it opens the item's tooltip.
 */
static void
test_chat_links(
	Cw            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) blade = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) links = NULL;
	g_autoptr(GVariant) gold = NULL;
	g_autofree gchar *blade_name = NULL;
	g_autofree gchar *said = NULL;
	g_autofree gchar *line = NULL;
	LfOnlinePresence *dorn;
	LfItem *shown;

	(void)data;
	if (!t->have_realm)
		return;
	lf_ui_online_window_set_client(t->ui, t->wren, t->world.config);
	g_assert_true(lf_ui_chat_window_open(t->ui));
	blade = lf_item_new_weapon(lf_session_get_item_templates(t->session), 0, 0, &error);
	g_assert_no_error(error);
	blade_name = lf_item_get_name(blade);
	dorn = lf_online_client_get_presence(t->dorn);
	lf_online_presence_set_link_resolver(dorn, dorn_resolver, g_object_ref(blade), g_object_unref);

	/* "[the blade]" is linked, "[nothing]" stays words */
	said = g_strdup_printf("selling [%s] and [nothing]", blade_name);
	g_assert_true(lf_online_presence_execute(dorn, said, NULL));
	line = g_strdup_printf("Old Dorn says: selling [%s] and [nothing]", blade_name);
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, line, 1));
	{
		g_autoptr(GPtrArray) lines = lf_online_presence_get_lines(lf_online_client_get_presence(t->wren));
		LfOnlineChatLine *last = (LfOnlineChatLine *)g_ptr_array_index(lines, lines->len - 1);

		g_assert_nonnull(lf_online_chat_line_get_links(last));
		g_assert_cmpuint(g_variant_n_children(lf_online_chat_line_get_links(last)), ==, 1);
		g_assert_cmpstr(lf_online_chat_line_get_text(last), ==, "selling [item:1] and [nothing]");
	}

	/* the span over it opens the item's tooltip (ui.item-tooltips on) */
	g_object_set(t->world.config, "ui-item-tooltips", TRUE, NULL);
	lf_ui_manager_update(t->ui, 1.0 / 60.0);
	lf_ui_manager_layout(t->ui, 320, 200);
	g_assert_true(lf_ui_chat_window_open(t->ui));
	g_assert_true(lf_ui_chat_window_click_link(t->ui, LF_UI_CHAT_WINDOW_ROWS - 1, 0));
	shown = lf_ui_item_tooltip_get_shown(t->ui, NULL);
	g_assert_nonnull(shown);
	{
		g_autofree gchar *shown_name = lf_item_get_name(shown);

		g_assert_cmpstr(shown_name, ==, blade_name);
	}
	/* a row without a link has no span */
	g_assert_false(lf_ui_chat_window_click_link(t->ui, LF_UI_CHAT_WINDOW_ROWS - 1, 1));
	g_object_set(t->world.config, "ui-item-tooltips", FALSE, NULL);

	/* the server's checks: a link the text does not name, gold */
	state = lf_item_save_state(blade);
	links = one_link(state, blade_name);
	g_assert_true(lf_online_presence_send_chat_linked(dorn, LF_ONLINE_CHAT_SAY, NULL, "no token here", links,
	                                                  &error));
	g_assert_no_error(error);
	g_assert_true(lf_tr_wait_line(&t->realm, t->dorn, "Those item links do not match the line.", 1));
	{
		g_autoptr(LfItem) coins = lf_item_new_gold(lf_session_get_item_templates(t->session), 25);
		g_autoptr(GVariant) coin_state = NULL;

		g_assert_nonnull(coins);
		coin_state = lf_item_save_state(coins);
		gold = one_link(coin_state, "Gold");
	}
	g_assert_true(lf_online_presence_send_chat_linked(dorn, LF_ONLINE_CHAT_SAY, NULL, "take [item:1]", gold,
	                                                  &error));
	g_assert_true(lf_tr_wait_line(&t->realm, t->dorn, "That item cannot be linked", 1));
	/* the client refuses an empty link list */
	g_clear_pointer(&links, g_variant_unref);
	links = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
	g_assert_false(lf_online_presence_send_chat_linked(dorn, LF_ONLINE_CHAT_SAY, NULL, "x", links, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_roster_window(
	Cw            *t,
	gconstpointer  data
){
	g_auto(GStrv) rows = NULL;

	(void)data;
	g_assert_false(lf_ui_roster_window_open(t->ui));
	if (!t->have_realm)
		return;
	lf_ui_online_window_set_client(t->ui, t->wren, t->world.config);

	/* from the online window's Players button */
	g_assert_true(lf_ui_online_window_open(t->ui));
	g_assert_true(lf_ui_online_window_click(t->ui, "Players"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ROSTER));
	lf_tr_run_for(&t->realm, 0.3);
	rows = lf_ui_roster_window_get_rows(t->ui);
	g_assert_cmpuint(g_strv_length(rows), ==, 2);
	g_assert_true(rows_contain(rows, "Old Dorn - here (guest)"));
	g_clear_pointer(&rows, g_strfreev);

	/* the filter */
	lf_ui_roster_window_set_filter(t->ui, "DORN");
	rows = lf_ui_roster_window_get_rows(t->ui);
	g_assert_cmpuint(g_strv_length(rows), ==, 1);
	g_clear_pointer(&rows, g_strfreev);

	/* a row chosen; the buttons act on it */
	g_assert_true(lf_ui_roster_window_click(t->ui, "Row0"));
	g_assert_cmpstr(lf_ui_roster_window_get_selected(t->ui), ==, "Old Dorn");
	g_assert_false(lf_ui_roster_window_select(t->ui, 5));
	g_assert_true(lf_ui_roster_window_click(t->ui, "Friend"));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "Guests cannot keep a friend list.", 1));
	g_assert_true(lf_ui_roster_window_click(t->ui, "Whisper"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	type_into_box(t, "over here");
	g_assert_true(lf_ui_input_box_submit(t->ui));
	g_assert_true(lf_tr_wait_line(&t->realm, t->dorn, "Wren whispers: over here", 1));
	g_assert_true(lf_ui_roster_window_click(t->ui, "Ignore"));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "You ignore Old Dorn.", 1));

	/* the Friends page shows the ignored player */
	g_assert_true(lf_ui_roster_window_click(t->ui, "Friends"));
	lf_ui_roster_window_set_filter(t->ui, NULL);
	rows = lf_ui_roster_window_get_rows(t->ui);
	g_assert_true(rows_contain(rows, "Old Dorn - ignored"));
	g_clear_pointer(&rows, g_strfreev);
	g_assert_true(lf_ui_roster_window_click(t->ui, "Row0"));
	g_assert_true(lf_ui_roster_window_click(t->ui, "Ignore"));
	g_assert_true(lf_tr_wait_line(&t->realm, t->wren, "You no longer ignore Old Dorn.", 1));
	g_assert_true(lf_ui_roster_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ROSTER));
}

int
main(
	int   argc,
	char *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/chat-window/chat", Cw, NULL, cw_setup, test_chat_window, cw_teardown);
	g_test_add("/online/chat-window/roster", Cw, NULL, cw_setup, test_roster_window, cw_teardown);
	g_test_add("/online/chat-window/links", Cw, NULL, cw_setup, test_chat_links, cw_teardown);

	return g_test_run();
}
