/*
 * test-online-finder-game.c - the game's side of the group finder and its
 *                             window (M19, U19.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic ARENA2 of the session fixture (M3 and M6 data),
 * a new game started outside the fixture's dungeon (101, 200), the
 * game's windows installed, a realm on 127.0.0.1 (plaintext, loopback
 * only) in the same process with bots and a planned dungeon, and the
 * session's client:
 *
 *   - offline: /finder answers "not online", the window opens with the
 *     state said and offers no request;
 *   - the window: Here, the roles, Queue; the group found (bots in the
 *     empty seats) answered with Accept; the instance's room key for the
 *     dungeon of the instance, the classic key elsewhere;
 *   - entering: the finder-enter hook with its fields (a consuming
 *     handler goes in itself), then /finder enter into the dungeon, the
 *     server admitting the instance's room;
 *   - quests: /finder take of an unknown quest fails, /finder quests;
 *   - leaving: Quit takes the player back outside;
 *   - bad /finder words.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "online/lf-finder-game-private.h"

#define PASSWORD "correct horse battery staple"
#define DUNGEON "dungeon:101,200"

typedef struct {
	LfTsWorld           world;
	LfSession          *session;
	LfUiManager        *ui;
	gchar              *dir;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	LfOnlineClient     *client;
	LfFinderGame       *game;
	GPtrArray          *entered;   /* fields the finder-enter handler saw */
	const gchar        *want_room; /* in_room()'s room (borrowed) */
} Fx;

typedef gboolean (*Condition) (Fx *f);

static void
fx_iterate(Fx *f)
{
	g_main_context_iteration(NULL, FALSE);
	if (f->client != NULL)
		lf_online_client_iterate(f->client);
	lf_server_iterate(f->server);
	if (f->game != NULL)
		lf_finder_game_update(f->game, f->session);
}

static gboolean
run_until(
	Fx        *f,
	Condition  condition
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 20 * G_USEC_PER_SEC;
	while (!condition(f)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		fx_iterate(f);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Fx      *f,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		fx_iterate(f);
		g_usleep(1000);
	}
}

/* the finder's next round of work */
static void
step(Fx *f)
{
	lf_server_finder_advance(lf_server_get_finder(f->server), 1.05);
	run_for(f, 0.15);
}

static gboolean
window_enter(
	gpointer   user_data,
	GError   **error
){
	return lf_finder_game_enter((LfFinderGame *)user_data, error);
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *store = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantDict plan;

	memset(f, 0, sizeof(*f));
	f->entered = g_ptr_array_new_with_free_func(g_free);
	f->dir = g_dir_make_tmp("lf-finder-game-XXXXXX", &error);
	g_assert_no_error(error);

	/* --- the game: a new game outside the fixture's dungeon, the windows --- */
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "start-in-dungeon", FALSE,
	             "start-tutorial", FALSE, NULL);
	/* the delve test: M12's delves take the finder's delve in */
	if (g_strcmp0((const gchar *)data, "delve") == 0)
		g_object_set(f->world.config, "delves-enabled", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);

	/* --- the realm: bots, groups that start at once, a dungeon of one frail rat --- */
	g_variant_dict_init(&plan, NULL);
	foes = g_variant_parse(G_VARIANT_TYPE("aa{sv}"),
		"[{'id': <uint32 10>, 'name': <'Rat'>, 'mobile': <0>, 'level': <uint32 1>, 'health': <uint32 1>, "
		"'damage-min': <uint32 1>, 'damage-max': <uint32 1>, 'speed': <0.0>, 'x': <40.0>, 'y': <0.0>, "
		"'z': <40.0>}]", NULL, NULL, &error);
	g_assert_no_error(error);
	g_variant_dict_insert_value(&plan, "foes", foes);
	f->plans = lf_server_plan_source_new();
	g_assert_true(lf_server_plan_source_set_plan(f->plans, DUNGEON, g_variant_dict_end(&plan), &error));
	g_assert_no_error(error);
	store = g_build_filename(f->dir, "realm.db", NULL);
	f->config = lf_server_config_new();
	g_object_set(f->config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE,
	             "allow-registration", TRUE, "auth-burst", 50u, "auth-rate", 50.0, "max-speed", 100000.0,
	             "foe-aggro-radius", 0.0, "bots-enabled", TRUE, "finder-fill-after", 0u, NULL);
	f->server = lf_server_new(f->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(f->server), LF_SERVER_ROOM_SOURCE(f->plans));
	g_assert_true(lf_server_start(f->server, &error));
	g_assert_no_error(error);

	/* --- the session's client and the finder's game side --- */
	f->client = lf_online_client_new();
	lf_online_client_set_plaintext(f->client, TRUE);
	f->game = lf_finder_game_new(f->client);
	lf_ui_finder_window_set_finder(f->ui, lf_finder_game_get_finder(f->game), window_enter, f->game, NULL);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (f->ui != NULL)
		lf_ui_finder_window_set_finder(f->ui, NULL, NULL, NULL, NULL);
	g_clear_pointer(&f->game, lf_finder_game_free);
	if (f->client != NULL)
		lf_online_client_disconnect(f->client);
	if (f->server != NULL) {
		lf_server_stop(f->server);
		g_clear_object(&f->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&f->client);
	g_clear_object(&f->config);
	g_clear_object(&f->plans);
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_clear_pointer(&f->entered, g_ptr_array_unref);
	if (f->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(f->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(f->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(f->dir);
	}
	g_free(f->dir);
}

static gboolean
online(Fx *f)
{
	return lf_online_client_get_state(f->client) == LF_ONLINE_STATE_ONLINE;
}

static void
connect_client(Fx *f)
{
	g_assert_true(lf_online_client_connect(f->client, "127.0.0.1", lf_server_get_port(f->server),
	                                       LF_ONLINE_MODE_REGISTER, "gwendolyn", PASSWORD, "Gwendolyn", NULL));
	g_assert_true(run_until(f, online));
}

static LfFinderStatus
status(Fx *f)
{
	return lf_online_finder_get_status(lf_finder_game_get_finder(f->game));
}

static gboolean
proposed(Fx *f)
{
	return status(f) == LF_FINDER_STATUS_PROPOSED;
}

static gboolean
in_instance(Fx *f)
{
	return status(f) == LF_FINDER_STATUS_INSTANCE;
}

/* the whole group is in the view: the player and the four bots */
static gboolean
five_members(Fx *f)
{
	GVariant *members;

	/* transfer none */
	members = lf_online_finder_get_members(lf_finder_game_get_finder(f->game));
	return members != NULL && g_variant_n_children(members) == 5;
}

/* the server has the player in f->want_room */
static gboolean
in_room(Fx *f)
{
	return g_strcmp0(lf_server_get_player_room(f->server, "gwendolyn"), f->want_room) == 0;
}

static gboolean
idle(Fx *f)
{
	return status(f) == LF_FINDER_STATUS_IDLE;
}

static gboolean
outside(Fx *f)
{
	return lf_world_get_space(lf_session_get_world(f->session)) == LF_SPACE_EXTERIOR;
}

/* a finder-enter handler that takes the player in itself */
static gboolean
on_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_ptr_array_add(f->entered, g_strdup_printf("%s:%s:%" G_GINT64_FORMAT ",%" G_GINT64_FORMAT ":%s:%s:%"
	                                            G_GINT64_FORMAT,
	                                            lf_hook_event_get_string(event, "kind"),
	                                            lf_hook_event_get_string(event, "instance"),
	                                            lf_hook_event_get_int(event, "map-x", -1),
	                                            lf_hook_event_get_int(event, "map-y", -1),
	                                            lf_hook_event_get_string(event, "role"),
	                                            lf_hook_event_get_string(event, "room"),
	                                            lf_hook_event_get_int(event, "size", 0)));
	return TRUE;
}

/* ------------------------------------------------------------------ */

static void
test_offline(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfMacroRunner *runner;

	(void)data;
	run_for(f, 0.1);
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "finder"));
	g_assert_false(lf_macro_runner_execute(runner, "/finder queue dungeon here", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the window opens and says why nothing can be asked */
	g_assert_true(lf_ui_finder_window_open(f->ui));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_FINDER));
	text = lf_ui_finder_window_describe(lf_finder_game_get_finder(f->game));
	g_assert_true(g_str_has_prefix(text, "Not connected"));
	g_assert_false(lf_ui_finder_window_click(f->ui, "Queue"));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Kind"));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_FINDER));
	/* no finder, no window */
	lf_ui_finder_window_set_finder(f->ui, NULL, NULL, NULL, NULL);
	g_assert_false(lf_ui_finder_window_open(f->ui));
	g_clear_pointer(&text, g_free);
	text = lf_ui_finder_window_describe(NULL);
	g_assert_true(g_str_has_prefix(text, "Online play is off"));
}

static void
test_instance(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *mapped = NULL;
	g_autofree gchar *outside_key = NULL;
	g_autofree gchar *here_key = NULL;
	g_autofree gchar *room = NULL;
	const gchar *view_room;
	LfMacroRunner *runner;
	LfOnlineFinder *view;
	LfWorld *world;
	gulong handler;
	gint x;
	gint y;

	(void)data;
	connect_client(f);
	view = lf_finder_game_get_finder(f->game);
	runner = lf_macro_runner_get_for_session(f->session);
	world = lf_session_get_world(f->session);
	g_assert_true(outside(f));
	lf_world_get_map_pixel(world, &x, &y);

	/* --- bad words --- */
	g_assert_false(lf_macro_runner_execute(runner, "/finder queue castle", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/finder roles wizard", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/finder queue delve 101,200 12", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/finder fly", &error));
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/finder enter", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* --- no instance yet: the room keys are the classic ones --- */
	mapped = lf_finder_game_room_key(f->game, DUNGEON);
	g_assert_cmpstr(mapped, ==, DUNGEON);
	g_clear_pointer(&mapped, g_free);

	/* --- the window: here, a healer or damage dealer, queue --- */
	lf_ui_finder_window_set_here(f->ui, 101, 200, "Castle Test");
	g_assert_true(lf_ui_finder_window_open(f->ui));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Here"));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Tank"));
	g_assert_cmpuint(lf_ui_finder_window_get_roles(f->ui), ==,
	                 (1u << LF_BOT_ROLE_HEALER) | (1u << LF_BOT_ROLE_DAMAGE));
	g_assert_false(lf_ui_finder_window_click(f->ui, "Accept"));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Queue"));
	run_for(f, 0.2);
	step(f);
	g_assert_true(run_until(f, proposed));
	g_assert_true(lf_ui_finder_window_click(f->ui, "Accept"));
	g_assert_true(run_until(f, in_instance));
	/* four bots took the other seats (the condition, not a wait: the
	 * members may come in a later state than the instance); the player
	 * heals or deals damage */
	g_assert_true(run_until(f, five_members));
	g_assert_cmpint(lf_online_finder_get_role(view), !=, LF_BOT_ROLE_TANK);
	g_assert_cmpuint(lf_online_finder_get_instance(view, &view_room), !=, 0);
	room = g_strdup(view_room);
	g_assert_cmpstr(lf_online_room_key_get_instance(room), ==, "f1");

	/* --- the instance's room stands for its dungeon only --- */
	mapped = lf_finder_game_room_key(f->game, DUNGEON);
	g_assert_cmpstr(mapped, ==, room);
	outside_key = lf_finder_game_room_key(f->game, "exterior:101,200");
	g_assert_cmpstr(outside_key, ==, "exterior:101,200");
	g_clear_pointer(&mapped, g_free);
	mapped = lf_finder_game_room_key(f->game, "dungeon:5,5");
	g_assert_cmpstr(mapped, ==, "dungeon:5,5");

	/* --- a handler takes the player in itself: the hook's fields --- */
	handler = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_FINDER_ENTER, on_enter, f, NULL,
	                              LF_HOOK_PRIORITY_DEFAULT);
	g_assert_true(lf_ui_finder_window_click(f->ui, "Enter"));
	g_assert_cmpuint(f->entered->len, ==, 1);
	g_assert_true(g_str_has_prefix((const gchar *)g_ptr_array_index(f->entered, 0), "dungeon:f1:101,200:"));
	g_assert_true(g_str_has_suffix((const gchar *)g_ptr_array_index(f->entered, 0), ":5"));
	g_assert_true(outside(f));
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), handler);

	/* --- /finder enter: into the dungeon; the server admits the instance's room --- */
	g_assert_true(lf_macro_runner_execute(runner, "/finder enter", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	here_key = lf_online_room_key_for_world(world);
	g_assert_cmpstr(here_key, ==, DUNGEON);
	g_clear_pointer(&mapped, g_free);
	mapped = lf_finder_game_room_key(f->game, here_key);
	g_assert_cmpstr(mapped, ==, room);
	g_assert_true(lf_online_client_enter(f->client, mapped, 0.0, 0.0, 0.0, 0.0));
	f->want_room = mapped;
	g_assert_true(run_until(f, in_room));
	g_assert_cmpstr(lf_server_get_player_room(f->server, "gwendolyn"), ==, mapped);
	/* entering again is no journey */
	g_assert_true(lf_finder_game_enter(f->game, &error));
	g_assert_no_error(error);

	/* --- quests --- */
	g_assert_false(lf_macro_runner_execute(runner, "/finder take NOSUCHQ", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_true(lf_macro_runner_execute(runner, "/finder quests", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/finder share", &error) == FALSE);
	g_clear_error(&error);

	/* --- the status line, then Quit: back outside --- */
	{
		g_autofree gchar *text = NULL;

		text = lf_ui_finder_window_describe(view);
		g_assert_nonnull(strstr(text, "Castle Test"));
	}
	g_assert_true(lf_ui_finder_window_click(f->ui, "Quit"));
	g_assert_true(run_until(f, idle));
	g_assert_true(run_until(f, outside));
	lf_world_get_map_pixel(world, &x, &y);
	g_assert_cmpint(x, ==, 101);
	g_assert_cmpint(y, ==, 200);
	g_clear_pointer(&mapped, g_free);
	mapped = lf_finder_game_room_key(f->game, DUNGEON);
	g_assert_cmpstr(mapped, ==, DUNGEON);
	g_assert_true(lf_ui_finder_window_click(f->ui, "Close"));
}

static void
test_delve(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) planner = NULL;
	g_autoptr(LfServerSessionSource) source = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autofree gchar *here_key = NULL;
	g_autofree gchar *mapped = NULL;
	g_autofree gchar *room = NULL;
	const gchar *view_room;
	LfMacroRunner *runner;
	LfDelves *delves;
	LfWorld *world;
	guint tier;
	guint party;

	(void)data;
	connect_client(f);
	runner = lf_macro_runner_get_for_session(f->session);
	world = lf_session_get_world(f->session);
	delves = lf_delves_get_for_session(f->session);
	g_assert_nonnull(delves);
	g_assert_true(lf_delves_is_enabled(delves));

	/* --- a tier 2 delve here, a healer: bots fill the group --- */
	g_assert_true(lf_macro_runner_execute(runner, "/finder queue delve here 2 healer", &error));
	g_assert_no_error(error);
	run_for(f, 0.2);
	step(f);
	g_assert_true(run_until(f, proposed));
	g_assert_true(lf_macro_runner_execute(runner, "/finder accept", &error));
	g_assert_true(run_until(f, in_instance));
	/* a copy: the view's string goes with its next state */
	lf_online_finder_get_instance(lf_finder_game_get_finder(f->game), &view_room);
	room = g_strdup(view_room);
	g_assert_true(lf_finder_parse_delve_tag(lf_online_room_key_get_instance(room), &tier, &party, NULL, NULL));
	g_assert_cmpuint(tier, ==, 2);
	g_assert_cmpuint(party, ==, 5);

	/* --- entering: the delve takes the player into the group's layout --- */
	g_assert_true(lf_macro_runner_execute(runner, "/finder enter", &error));
	g_assert_no_error(error);
	g_assert_true(lf_delves_in_run(delves));
	g_assert_cmpint(lf_delves_get_run_tier(delves), ==, 2);
	g_assert_cmpuint(lf_delves_get_run_party(delves), ==, 5);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_world_get_instance(world), ==, lf_online_room_key_get_instance(room));
	/* the room the client reports is the group's: the server admits it */
	here_key = lf_online_room_key_for_world(world);
	mapped = lf_finder_game_room_key(f->game, here_key);
	g_assert_cmpstr(mapped, ==, room);
	g_assert_true(lf_online_client_enter(f->client, mapped, 0.0, 0.0, 0.0, 0.0));
	f->want_room = room;
	g_assert_true(run_until(f, in_room));
	g_assert_cmpstr(lf_server_get_player_room(f->server, "gwendolyn"), ==, room);
	/* entering again is no new run */
	g_assert_true(lf_finder_game_enter(f->game, &error));
	g_assert_no_error(error);

	/* --- the server side: a session source plans the same delve layout --- */
	planner = lf_ts_world_new_session(&f->world);
	source = lf_server_session_source_new(planner);
	plan = lf_server_room_source_build_plan(LF_SERVER_ROOM_SOURCE(source), room, &error);
	g_assert_no_error(error);
	g_assert_nonnull(plan);
	g_assert_true(lf_server_world_check_plan(plan, NULL));
	g_assert_cmpstr(lf_world_get_instance(lf_session_get_world(planner)), ==,
	                lf_online_room_key_get_instance(room));

	/* --- the gaps unit (G4): each member's own pieces, rolled the same every time --- */
	{
		g_autoptr(GVariant) first = NULL;
		g_autoptr(GVariant) again = NULL;
		LfServerFinder *finder;
		LfDelveTier row;

		finder = lf_server_get_finder(f->server);
		lf_delve_tier_get(2, &row);
		g_assert_null(lf_server_finder_get_personal_pieces(finder, "gwendolyn"));
		lf_server_finder_set_session_source(finder, source);
		first = lf_server_finder_get_personal_pieces(finder, "gwendolyn");
		again = lf_server_finder_get_personal_pieces(finder, "gwendolyn");
		if (row.pieces > 0) {
			g_assert_nonnull(first);
			g_variant_ref_sink(first);
			g_variant_ref_sink(again);
			g_assert_cmpuint(g_variant_n_children(first), ==, (guint)row.pieces);
			/* the same pieces (each roll's uid is fresh) */
			{
				guint k;

				g_assert_cmpuint(g_variant_n_children(again), ==, g_variant_n_children(first));
				for (k = 0; k < g_variant_n_children(first); k++) {
					const gchar *one;
					const gchar *two;

					g_variant_get_child(first, k, "(&syu@ay)", &one, NULL, NULL, NULL);
					g_variant_get_child(again, k, "(&syu@ay)", &two, NULL, NULL, NULL);
					g_assert_cmpstr(one, ==, two);
				}
			}
		}
		g_assert_null(lf_server_finder_get_personal_pieces(finder, "nobody"));
		lf_server_finder_set_session_source(finder, NULL);
	}

	/* --- quitting ends the run and leads out --- */
	g_assert_true(lf_macro_runner_execute(runner, "/finder quit", &error));
	g_assert_true(run_until(f, idle));
	g_assert_true(run_until(f, outside));
	g_assert_false(lf_delves_in_run(delves));
}

int
main(
	int   argc,
	char *argv[]
){
	/* the isolated directories hold no GSettings schemas: no proxy lookups */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/finder-game/offline", Fx, NULL, fx_setup, test_offline, fx_teardown);
	g_test_add("/online/finder-game/instance", Fx, NULL, fx_setup, test_instance, fx_teardown);
	g_test_add("/online/finder-game/delve", Fx, "delve", fx_setup, test_delve, fx_teardown);
	return g_test_run();
}
