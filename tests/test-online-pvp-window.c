/*
 * test-online-pvp-window.c - the PvP windows driven by their buttons
 *                            (M19, U19.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the game's windows over the synthetic world and a realm in
 * the process (plaintext on loopback, PvP on, one-a-side battlegrounds)
 * with two registered players.  The PvP window's buttons queue (alone,
 * the Party toggle), leave the queue, show the match, open the
 * scoreboard and the ratings (Refresh, Close) and desert; the lines
 * follow the server's answers; a closed window or an unknown part is no
 * click.
 */

#include <librefall.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define PASSWORD "correct horse battery staple"

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	LfUiManager    *ui;
	LfOnlineClient *client;
	LfOnlineClient *other;
	gchar          *dir;
	LfServerConfig *config;
	LfServer       *server;
} Pw;

static void
pw_iterate(Pw *t)
{
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(t->client);
	lf_online_client_iterate(t->other);
	lf_server_iterate(t->server);
}

static void
run_for(
	Pw      *t,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		pw_iterate(t);
		g_usleep(1000);
	}
}

static void
advance(
	Pw      *t,
	gdouble  seconds
){
	gdouble done;

	for (done = 0.0; done < seconds - 1e-9; done += 0.25) {
		lf_server_bots_advance(lf_server_get_bots(t->server), MIN(0.25, seconds - done));
		pw_iterate(t);
	}
	run_for(t, 0.1);
}

static LfOnlineClient *
connect_client(
	Pw          *t,
	const gchar *account,
	const gchar *display
){
	LfOnlineClient *client;
	gint64 deadline;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(t->server),
	                                       LF_ONLINE_MODE_REGISTER, account, PASSWORD, display, NULL));
	deadline = g_get_monotonic_time() + 30 * G_USEC_PER_SEC;
	while (lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE && g_get_monotonic_time() < deadline) {
		g_main_context_iteration(NULL, FALSE);
		lf_online_client_iterate(client);
		lf_server_iterate(t->server);
		g_usleep(1000);
	}
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	return client;
}

static void
pw_setup(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *store = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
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

	t->dir = g_dir_make_tmp("lf-pvp-window-XXXXXX", &error);
	g_assert_no_error(error);
	store = g_build_filename(t->dir, "realm.db", NULL);
	t->config = lf_server_config_new();
	g_object_set(t->config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE,
	             "auth-burst", 50u, "auth-rate", 50.0, "pvp-enabled", TRUE, "pvp-battleground-size", 1u,
	             "pvp-countdown-seconds", 1u, "pvp-end-seconds", 1u, NULL);
	t->server = lf_server_new(t->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(t->server, &error));
	g_assert_no_error(error);
	t->client = connect_client(t, "brienne", "Brienne");
	t->other = connect_client(t, "osric", "Osric");
	lf_ui_pvp_window_set_client(t->ui, t->client);
}

static void
pw_teardown(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	(void)data;
	lf_ui_pvp_window_set_client(t->ui, NULL);
	lf_online_client_disconnect(t->client);
	lf_online_client_disconnect(t->other);
	lf_server_stop(t->server);
	g_clear_object(&t->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&t->client);
	g_clear_object(&t->other);
	g_clear_object(&t->config);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	dir = g_dir_open(t->dir, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = g_build_filename(t->dir, name, NULL);

		g_unlink(path);
	}
	g_rmdir(t->dir);
	g_free(t->dir);
}

static const gchar *
text_of(
	Pw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static void
click(
	Pw             *t,
	LfUiWindowKind  kind,
	const gchar    *part
){
	g_assert_true(lf_ui_pvp_window_click(t->ui, kind, part));
	run_for(t, 0.2);
}

static void
test_buttons(
	Pw            *t,
	gconstpointer  data
){
	(void)data;
	/* the PvP window: nothing yet */
	g_assert_true(lf_ui_pvp_window_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	run_for(t, 0.2);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	g_assert_cmpstr(text_of(t, "PvpWindowLine0"), ==, "Not queued.");
	g_assert_cmpstr(text_of(t, "PvpWindowLine1"), ==, "No match.");
	g_assert_false(lf_ui_pvp_window_click(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE, "Nonsense"));

	/* the Party toggle */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Party");
	g_assert_cmpstr(text_of(t, "PvpWindowParty"), ==, "Party: on");
	g_assert_cmpstr(text_of(t, "PvpWindowLine5"), ==, "Queues take your whole party (you lead it).");
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Party");
	g_assert_cmpstr(text_of(t, "PvpWindowParty"), ==, "Party: off");

	/* queue for the flags, leave again */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "QueueFlags");
	g_assert_cmpstr(lf_server_pvp_get_queue_mode(lf_server_get_pvp(t->server), "brienne"), ==, "capture-the-flag");
	g_assert_true(g_str_has_prefix(text_of(t, "PvpWindowLine0"), "Waiting for capture-the-flag"));
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Leave");
	g_assert_null(lf_server_pvp_get_queue_mode(lf_server_get_pvp(t->server), "brienne"));
	g_assert_cmpstr(text_of(t, "PvpWindowLine0"), ==, "Not queued.");

	/* the arena needs a side of two: queued and waiting */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Queue2v2");
	g_assert_cmpstr(lf_server_pvp_get_queue_mode(lf_server_get_pvp(t->server), "brienne"), ==, "arena-2v2");
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Leave");

	/* the wells with another player: a match the window shows */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "QueueWells");
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(t->other), LF_PVP_COMMAND_QUEUE, NULL,
	                                    "resource-control", 0));
	run_for(t, 0.2);
	advance(t, 1.5);
	g_assert_nonnull(lf_server_pvp_get_match_room(lf_server_get_pvp(t->server), "brienne"));
	g_assert_true(g_str_has_prefix(text_of(t, "PvpWindowLine1"), "Match resource-control"));
	g_assert_true(g_str_has_prefix(text_of(t, "PvpWindowLine2"), "Score 0 : 0"));

	/* the scoreboard, from the PvP window */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Scoreboard");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD));
	g_assert_true(g_str_has_prefix(text_of(t, "PvpScoreLine0"), "resource-control: 0 : 0"));
	g_assert_true(strstr(text_of(t, "PvpScoreLine2"), "Brienne") != NULL ||
	              strstr(text_of(t, "PvpScoreLine3"), "Brienne") != NULL);
	click(t, LF_UI_WINDOW_KIND_PVP_SCOREBOARD, "Close");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD));
	g_assert_false(lf_ui_pvp_window_click(t->ui, LF_UI_WINDOW_KIND_PVP_SCOREBOARD, "Close"));

	/* Desert: out of the match, a deserter */
	g_assert_true(lf_ui_pvp_window_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	run_for(t, 0.2);
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Desert");
	g_assert_null(lf_server_pvp_get_match_room(lf_server_get_pvp(t->server), "brienne"));
	g_assert_cmpstr(text_of(t, "PvpWindowLine1"), ==, "No match.");
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "QueueSiege");
	g_assert_null(lf_server_pvp_get_queue_mode(lf_server_get_pvp(t->server), "brienne"));

	/* the ratings: the season and the tally, Refresh, Close */
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Ratings");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_RATINGS));
	g_assert_true(g_str_has_prefix(text_of(t, "PvpRatingsLine0"), "Season 1, ends "));
	g_assert_cmpstr(text_of(t, "PvpRatingsLine1"), ==, "arena-2v2: rating 1500, 0 games.");
	g_assert_true(g_str_has_prefix(text_of(t, "PvpRatingsLine5"), "Matches 0 won"));
	click(t, LF_UI_WINDOW_KIND_PVP_RATINGS, "Refresh");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_RATINGS));
	click(t, LF_UI_WINDOW_KIND_PVP_RATINGS, "Close");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_RATINGS));

	/* Close; without a client the windows do not open */
	g_assert_true(lf_ui_pvp_window_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	click(t, LF_UI_WINDOW_KIND_PVP_QUEUE, "Close");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
	lf_ui_pvp_window_set_client(t->ui, NULL);
	g_assert_false(lf_ui_pvp_window_open(t->ui, LF_UI_WINDOW_KIND_PVP_QUEUE));
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add("/online/pvp-window/buttons", Pw, NULL, pw_setup, test_buttons, pw_teardown);
	return g_test_run();
}
