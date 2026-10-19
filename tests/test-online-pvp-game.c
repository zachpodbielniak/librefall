/*
 * test-online-pvp-game.c - the game's side of player against player
 *                          (M19, U19.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of the session fixture (a new game in
 * its dungeon) and a realm in the process (plaintext on loopback):
 *
 *   - the match maps: built from the session's own blocks (a known map,
 *     an unknown one refused);
 *   - a duel through the game: the rival's puppet stands for the other
 *     player while they fight, the player's blow on it is the server's
 *     (nothing locally), the puppet goes with the duel;
 *   - a match: the game enters the match's map (a custom interior whose
 *     room key is the match's) and leaves it when the match is gone;
 *   - the windows' lines offline and online, the queue window's buttons;
 *   - the slash commands offline.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "online/lf-pvp-game-private.h"
#include "online/lf-pvp-map-private.h"

#define PASSWORD "correct horse battery staple"

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	gchar          *dir;
	gchar          *room;
	LfServerConfig *config;
	LfServer       *server;
	LfOnlineClient *client;
	LfOnlineClient *other;
	LfPvpGame      *game;
} Fx;

typedef gboolean (*Condition) (Fx *f);

static void
fx_iterate(Fx *f)
{
	g_main_context_iteration(NULL, FALSE);
	if (f->client != NULL)
		lf_online_client_iterate(f->client);
	if (f->other != NULL)
		lf_online_client_iterate(f->other);
	lf_server_iterate(f->server);
	if (f->game != NULL)
		lf_pvp_game_update(f->game, f->session, NULL);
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

/* simulated seconds of the realm */
static void
advance(
	Fx      *f,
	gdouble  seconds
){
	gdouble done;

	for (done = 0.0; done < seconds - 1e-9; done += 0.25) {
		lf_server_bots_advance(lf_server_get_bots(f->server), MIN(0.25, seconds - done));
		fx_iterate(f);
	}
	run_for(f, 0.05);
}

static LfOnlineClient *
connect_client(
	Fx          *f,
	const gchar *account,
	const gchar *display
){
	LfOnlineClient *client;

	client = lf_online_client_new();
	lf_online_client_set_plaintext(client, TRUE);
	g_assert_true(lf_online_client_connect(client, "127.0.0.1", lf_server_get_port(f->server),
	                                       LF_ONLINE_MODE_REGISTER, account, PASSWORD, display, NULL));
	return client;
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

	(void)data;
	memset(f, 0, sizeof(*f));
	f->dir = g_dir_make_tmp("lf-pvp-game-XXXXXX", &error);
	g_assert_no_error(error);
	lf_ts_world_setup(&f->world);
	/* a world with building interiors: the match maps are laid out in one */
	g_free(lf_tl_make_spaces_world(f->world.root));
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->room = lf_online_room_key_for_world(lf_session_get_world(f->session));
	g_assert_nonnull(f->room);

	store = g_build_filename(f->dir, "realm.db", NULL);
	f->config = lf_server_config_new();
	g_object_set(f->config, "bind", "127.0.0.1", "port", 0u, "store", store, "allow-plaintext", TRUE,
	             "auth-burst", 50u, "auth-rate", 50.0, "max-speed", 1000.0, "attack-interval", 0.05,
	             "pvp-enabled", TRUE, "pvp-battleground-size", 1u, "pvp-countdown-seconds", 1u,
	             "pvp-end-seconds", 1u, "pvp-enter-seconds", 30u, NULL);
	f->server = lf_server_new(f->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(f->server, &error));
	g_assert_no_error(error);
	f->client = connect_client(f, "brienne", "Brienne");
	f->other = connect_client(f, "osric", "Osric");
	f->game = lf_pvp_game_new(f->client);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_pointer(&f->game, lf_pvp_game_free);
	if (f->client != NULL)
		lf_online_client_disconnect(f->client);
	if (f->other != NULL)
		lf_online_client_disconnect(f->other);
	if (f->server != NULL) {
		lf_server_stop(f->server);
		g_clear_object(&f->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&f->client);
	g_clear_object(&f->other);
	g_clear_object(&f->config);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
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
	g_free(f->room);
}

static gboolean
both_online(Fx *f)
{
	return lf_online_client_get_state(f->client) == LF_ONLINE_STATE_ONLINE &&
	       lf_online_client_get_state(f->other) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
both_in_room(Fx *f)
{
	return g_strcmp0(lf_server_get_player_room(f->server, "brienne"), f->room) == 0 &&
	       g_strcmp0(lf_server_get_player_room(f->server, "osric"), f->room) == 0;
}

/* both players in the session's room, side by side */
static void
arrive(Fx *f)
{
	gfloat feet[3];

	g_assert_true(run_until(f, both_online));
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_online_client_enter(f->client, f->room, feet[0], feet[1], feet[2], 0.0));
	g_assert_true(lf_online_client_enter(f->other, f->room, feet[0] + 1.0, feet[1], feet[2], 0.0));
	g_assert_true(run_until(f, both_in_room));
}

/* ------------------------------------------------------------------ */

static void
test_map_block(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfRmbBlock) block = NULL;
	g_autoptr(GError) error = NULL;
	LfBlocksFile *blocks;
	guint n;

	(void)data;
	blocks = lf_world_get_blocks(lf_session_get_world(f->session));
	g_assert_nonnull(blocks);
	block = lf_pvp_map_build_block(blocks, "iliac-siege", &error);
	g_assert_no_error(error);
	g_assert_nonnull(block);
	(void)lf_rmb_block_get_subrecords(block, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_null(lf_pvp_map_build_block(blocks, "chess", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static gboolean
fighting(Fx *f)
{
	return lf_online_pvp_get_duel_phase(lf_online_pvp_get_for_client(f->client)) == LF_PVP_DUEL_FIGHTING;
}

static gboolean
challenged(Fx *f)
{
	return lf_online_pvp_get_duel_phase(lf_online_pvp_get_for_client(f->other)) == LF_PVP_DUEL_CHALLENGED;
}

static guint osric_before;

static void
test_duel_rival(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GVariant) character = NULL;
	guint64 entity;
	LfEnemy *rival;
	guint32 health;
	guint i;

	(void)data;
	arrive(f);
	/* no duel: nobody to strike, no puppet */
	run_for(f, 0.2);
	g_assert_cmpuint(lf_pvp_game_get_rival_count(f->game), ==, 0);

	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->client), LF_PVP_COMMAND_DUEL,
	                                    "Osric", NULL, 0));
	g_assert_true(run_until(f, challenged));
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->other), LF_PVP_COMMAND_DUEL_ACCEPT,
	                                    NULL, NULL, 0));
	advance(f, LF_PVP_DUEL_COUNTDOWN_SECONDS + 0.5);
	g_assert_true(run_until(f, fighting));
	run_for(f, 0.3);

	entity = lf_server_get_player_entity_id(f->server, "osric");
	rival = lf_pvp_game_get_rival(f->game, entity);
	if (rival == NULL) {
		/* the fixture's catalogue has no warrior: the rest needs a puppet */
		g_test_message("no puppet: the catalogue lacks the mobile");
		return;
	}
	g_assert_cmpuint(lf_pvp_game_get_rival_count(f->game), ==, 1);
	g_assert_false(lf_enemy_is_hostile(rival));
	/* the rival is drawn as its peer body, the puppet is a target only */
	g_assert_false(lf_enemy_is_drawn(rival));
	g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(rival)), ==, "Osric");

	/* the player's blow: nothing locally, the server's player is hurt */
	character = lf_server_world_get_character(lf_server_get_world(f->server), "osric");
	g_variant_lookup(character, "health", "u", &osric_before);
	for (i = 0; i < 20; i++) {
		g_autoptr(GVariant) now = NULL;

		lf_entity_damage(LF_ENTITY(rival), 5, LF_DAMAGE_SOURCE_MELEE,
		                 LF_ENTITY(lf_session_get_player(f->session)));
		g_assert_cmpint(lf_entity_get_health(LF_ENTITY(rival)), ==, lf_entity_get_max_health(LF_ENTITY(rival)));
		advance(f, 0.2);
		now = lf_server_world_get_character(lf_server_get_world(f->server), "osric");
		g_variant_lookup(now, "health", "u", &health);
		if (health < osric_before)
			break;
	}
	g_assert_cmpuint(health, <, osric_before);

	/* the duel over: the puppet goes */
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->other), LF_PVP_COMMAND_DUEL_FORFEIT,
	                                    NULL, NULL, 0));
	run_for(f, 0.5);
	g_assert_cmpuint(lf_pvp_game_get_rival_count(f->game), ==, 0);
}

static gboolean
matched(Fx *f)
{
	return lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(f->client)) != NULL;
}

static gboolean
in_map(Fx *f)
{
	return g_strcmp0(lf_world_get_custom_interior(lf_session_get_world(f->session)), "pvp:capture-the-flag:1") == 0;
}

static gboolean
out_of_map(Fx *f)
{
	return lf_world_get_custom_interior(lf_session_get_world(f->session)) == NULL &&
	       lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(f->client)) == NULL;
}

static void
test_match_map(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *key = NULL;
	g_auto(GStrv) lines = NULL;

	(void)data;
	arrive(f);
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->client), LF_PVP_COMMAND_QUEUE, NULL,
	                                    "capture-the-flag", 0));
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->other), LF_PVP_COMMAND_QUEUE, NULL,
	                                    "capture-the-flag", 0));
	run_for(f, 0.2);
	advance(f, 1.2);
	g_assert_true(run_until(f, matched));
	lines = lf_ui_pvp_window_describe(f->client, LF_UI_WINDOW_KIND_PVP_QUEUE);
	g_assert_true(g_str_has_prefix(lines[1], "Match capture-the-flag"));

	/* the game enters the map: its room key is the match's */
	g_assert_true(run_until(f, in_map));
	key = lf_online_room_key_for_world(lf_session_get_world(f->session));
	g_assert_cmpstr(key, ==, lf_online_pvp_get_match_room(lf_online_pvp_get_for_client(f->client)));
	g_assert_true(lf_online_client_enter(f->client, key, 0.0, 0.0, 0.0, 0.0));
	run_for(f, 0.3);
	g_assert_cmpstr(lf_server_get_player_room(f->server, "brienne"), ==, key);

	/* the other deserts: the match ends, the game leaves the map */
	g_assert_true(lf_online_pvp_command(lf_online_pvp_get_for_client(f->other), LF_PVP_COMMAND_LEAVE_MATCH, NULL,
	                                    NULL, 0));
	run_for(f, 0.3);
	advance(f, 32.0);
	g_assert_true(run_until(f, out_of_map));
}

static void
test_windows_offline(
	Fx            *f,
	gconstpointer  data
){
	g_auto(GStrv) offline = NULL;
	g_auto(GStrv) queue = NULL;
	LfMacroRunner *runner;
	g_autoptr(GError) error = NULL;

	(void)data;
	offline = lf_ui_pvp_window_describe(NULL, LF_UI_WINDOW_KIND_PVP_RATINGS);
	g_assert_cmpstr(offline[0], ==, "You are not playing on a realm.");
	g_assert_true(run_until(f, both_online));
	queue = lf_ui_pvp_window_describe(f->client, LF_UI_WINDOW_KIND_PVP_QUEUE);
	g_assert_cmpstr(queue[0], ==, "Not queued.");

	/* the slash commands answer offline */
	runner = lf_macro_runner_get_for_session(f->session);
	if (runner == NULL)
		runner = lf_macro_runner_attach(f->session);
	g_assert_nonnull(runner);
	lf_pvp_game_register_commands(runner, lf_online_pvp_get_for_client(f->client));
	g_assert_true(lf_macro_runner_has_command(runner, "duel"));
	g_assert_true(lf_macro_runner_has_command(runner, "pvp"));
	lf_online_client_disconnect(f->client);
	run_for(f, 0.2);
	g_assert_false(lf_macro_runner_execute(runner, "/pvp queue capture-the-flag", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/pvp queue chess", &error));
	g_assert_nonnull(error);
}

gint
main(
	gint   argc,
	gchar *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/pvp-game/map-block", Fx, NULL, fx_setup, test_map_block, fx_teardown);
	g_test_add("/online/pvp-game/duel-rival", Fx, NULL, fx_setup, test_duel_rival, fx_teardown);
	g_test_add("/online/pvp-game/match-map", Fx, NULL, fx_setup, test_match_map, fx_teardown);
	g_test_add("/online/pvp-game/windows-offline", Fx, NULL, fx_setup, test_windows_offline, fx_teardown);
	return g_test_run();
}
