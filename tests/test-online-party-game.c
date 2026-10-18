/*
 * test-online-party-game.c - the game's side of an online group: slash
 *                            commands, map pins, vitals, kill credit,
 *                            the loot rule on the player's kills and
 *                            items won (M16, U16.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic ARENA2 of the session fixture, a new game, a
 * TLS realm on 127.0.0.1 in the same process (as test-online-parties.c)
 * and two guests: Aldric (a bare client) leads, Brienne plays the
 * session through the party's game side (lf-party-game.c).
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "online/lf-party-game-private.h"

typedef struct {
	LfTsWorld       world;
	LfSession      *session;
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	LfServerConfig *config;
	LfServer       *server;
	LfOnlineClient *leader;    /* Aldric */
	LfOnlineClient *player;    /* Brienne, the session's */
	LfPartyGame    *game;
	GPtrArray      *credits;   /* gchar*: "mobile:foe:quest" */
	GPtrArray      *awards;    /* gchar*: Aldric's "item:winner" */
	gboolean        skipped;
} Fx;

typedef gboolean (*Condition) (Fx *f);

static void
fx_iterate(Fx *f)
{
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(f->leader);
	lf_online_client_iterate(f->player);
	lf_server_iterate(f->server);
	if (f->game != NULL)
		lf_party_game_update(f->game, f->session);
}

static gboolean
run_until(
	Fx        *f,
	Condition  condition
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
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

static gboolean
both_online(Fx *f)
{
	return lf_online_client_get_state(f->leader) == LF_ONLINE_STATE_ONLINE &&
	       lf_online_client_get_state(f->player) == LF_ONLINE_STATE_ONLINE;
}

static gboolean
grouped(Fx *f)
{
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) b = NULL;

	a = lf_online_party_get_members(lf_online_party_get_for_client(f->leader));
	b = lf_online_party_get_members(lf_online_party_get_for_client(f->player));
	return a->len == 2 && b->len == 2;
}

static gboolean
invited(Fx *f)
{
	g_auto(GStrv) invites = NULL;

	invites = lf_online_party_get_invites(lf_online_party_get_for_client(f->player));
	return invites[0] != NULL;
}

static gboolean
on_credit_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	Fx *f;

	f = (Fx *)user_data;
	g_ptr_array_add(f->credits, g_strdup_printf("%d:%s:%d",
	                (gint)lf_hook_event_get_int(event, "mobile-id", -2),
	                lf_hook_event_get_string(event, "foe"),
	                lf_hook_event_get_boolean(event, "quest", TRUE) ? 1 : 0));
	return FALSE;
}

static void
on_leader_award(
	LfOnlineParty *party,
	guint          roll,
	const gchar   *item,
	const gchar   *winner,
	const gchar   *name,
	gint           choice,
	guint          value,
	GBytes        *state,
	gpointer       user_data
){
	(void)party;
	(void)roll;
	(void)name;
	(void)choice;
	(void)value;
	(void)state;
	g_ptr_array_add(((Fx *)user_data)->awards, g_strdup_printf("%s:%s", item, winner));
}

static LfOnlineClient *
connect_guest(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, f->cert, &error));
	g_assert_no_error(error);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(f->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", name, NULL));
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
	f->dir = g_dir_make_tmp("lf-party-game-XXXXXX", &error);
	g_assert_no_error(error);
	f->cert = g_build_filename(f->dir, "cert.pem", NULL);
	f->key = g_build_filename(f->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, f->cert, f->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		f->skipped = TRUE;
		return;
	}

	/* the game: a new game on the synthetic data */
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);

	/* the realm */
	store = g_build_filename(f->dir, "realm.db", NULL);
	f->config = lf_server_config_new();
	g_object_set(f->config, "bind", "127.0.0.1", "port", 0u, "store", store, "tls-certificate",
	             f->cert, "tls-key", f->key, "auth-burst", 50u, "auth-rate", 50.0, NULL);
	f->server = lf_server_new(f->config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(f->server, &error));
	g_assert_no_error(error);

	f->leader = connect_guest(f, "Aldric");
	f->player = connect_guest(f, "Brienne");
	f->credits = g_ptr_array_new_with_free_func(g_free);
	f->awards = g_ptr_array_new_with_free_func(g_free);
	g_assert_true(run_until(f, both_online));
	f->game = lf_party_game_new(NULL, f->player);
	lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_PARTY_KILL_CREDIT,
	                    on_credit_hook, f, NULL, 0);
	g_signal_connect(lf_online_party_get_for_client(f->leader), "award",
	                 G_CALLBACK(on_leader_award), f);

	/* Aldric invites Brienne, who accepts */
	g_assert_true(lf_online_party_invite(lf_online_party_get_for_client(f->leader), "Brienne"));
	g_assert_true(run_until(f, invited));
	g_assert_true(lf_online_party_answer_invite(lf_online_party_get_for_client(f->player), NULL, TRUE));
	g_assert_true(run_until(f, grouped));
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_pointer(&f->game, lf_party_game_free);
	if (f->leader != NULL)
		lf_online_client_disconnect(f->leader);
	if (f->player != NULL)
		lf_online_client_disconnect(f->player);
	if (f->server != NULL) {
		lf_server_stop(f->server);
		g_clear_object(&f->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&f->leader);
	g_clear_object(&f->player);
	g_clear_object(&f->config);
	g_clear_object(&f->session);
	if (!f->skipped)
		lf_ts_world_teardown(&f->world);
	g_clear_pointer(&f->credits, g_ptr_array_unref);
	g_clear_pointer(&f->awards, g_ptr_array_unref);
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
	g_free(f->cert);
	g_free(f->key);
}

/* both players in the room of the session's space, a step apart */
static void
same_room(Fx *f)
{
	g_autofree gchar *room = NULL;

	room = lf_online_room_key_for_world(lf_session_get_world(f->session));
	g_assert_nonnull(room);
	g_assert_true(lf_online_client_enter(f->leader, room, 0.0, 0.0, 0.0, 0.0));
	g_assert_true(lf_online_client_enter(f->player, room, 1.0, 0.0, 0.0, 0.0));
	run_for(f, 0.3);
}

/* ------------------------------------------------------------------ */

static void
test_commands(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	LfOnlineParty *party;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_nonnull(runner);
	g_assert_true(lf_macro_runner_has_command(runner, "invite"));
	g_assert_true(lf_macro_runner_has_command(runner, "lootroll"));
	g_assert_true(lf_macro_runner_has_command(runner, "ready"));
	g_assert_true(lf_macro_runner_has_command(runner, "promote"));
	party = lf_online_party_get_for_client(f->player);

	/* bad arguments are the command's errors */
	g_assert_false(lf_macro_runner_execute(runner, "/lootrule shiny", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/lootroll need", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_macro_runner_execute(runner, "/kick", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* Brienne is promoted by Aldric, then uses /raid and /promote herself */
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(f->leader),
	                                   LF_PARTY_COMMAND_PROMOTE, "Brienne", NULL, 0));
	run_for(f, 0.3);
	g_assert_true(lf_online_party_is_leader(party));
	g_assert_true(lf_macro_runner_execute(runner, "/raid", &error));
	g_assert_no_error(error);
	run_for(f, 0.3);
	g_assert_cmpint(lf_online_party_get_kind(party), ==, LF_PARTY_KIND_RAID);
	g_assert_true(lf_macro_runner_execute(runner, "/raid party", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/lootrule round-robin", &error));
	g_assert_true(lf_macro_runner_execute(runner, "/promote Aldric", &error));
	g_assert_no_error(error);
	run_for(f, 0.3);
	g_assert_cmpint(lf_online_party_get_kind(party), ==, LF_PARTY_KIND_PARTY);
	g_assert_cmpint(lf_online_party_get_loot_rule(party), ==, LF_PARTY_LOOT_ROUND_ROBIN);
	g_assert_false(lf_online_party_is_leader(party));

	/* /leave; offline the commands say so */
	g_assert_true(lf_macro_runner_execute(runner, "/leave", &error));
	run_for(f, 0.3);
	g_assert_false(lf_online_party_in_group(party));
	lf_online_client_disconnect(f->player);
	run_for(f, 0.2);
	g_assert_false(lf_macro_runner_execute(runner, "/invite Aldric", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
}

static gboolean
pinned(Fx *f)
{
	LfMapModel *model;

	model = lf_map_model_attach(f->session);
	lf_map_model_refresh(model, f->session);
	return lf_map_model_count_markers(model, LF_MAP_MARKER_PARTY, -1) == 1;
}

static gboolean
vitals_seen(Fx *f)
{
	LfPartyMember *member;
	LfEntity *player;

	player = LF_ENTITY(lf_session_get_player(f->session));
	member = lf_online_party_get_member(lf_online_party_get_for_client(f->leader),
	                                    lf_online_client_get_account(f->player));
	return member != NULL && member->max_health == (guint)lf_entity_get_max_health(player) &&
	       member->level == (guint)lf_entity_get_level(player) && member->max_health > 1;
}

static void
test_pins_and_vitals(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	same_room(f);
	/* Aldric's pin on Brienne's map, Brienne's vitals on Aldric's frames */
	g_assert_true(run_until(f, pinned));
	g_assert_true(run_until(f, vitals_seen));
}

static gboolean
credited(Fx *f)
{
	return f->credits->len > 0;
}

static void
test_credit(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	same_room(f);
	/* Aldric kills near Brienne: the hook fires on her side; no quest foe here */
	g_assert_true(lf_online_party_report_kill(lf_online_party_get_for_client(f->leader), 12, "Orc"));
	g_assert_true(run_until(f, credited));
	g_assert_cmpstr((const gchar *)g_ptr_array_index(f->credits, 0), ==, "12:Orc:0");
	g_assert_false(lf_quest_session_world_share_kill(lf_session_get_quest_world(f->session), 12));
	g_assert_false(lf_quest_session_world_share_kill(lf_session_get_quest_world(f->session), -1));
}

static gboolean
two_awards(Fx *f)
{
	return f->awards->len >= 2;
}

static void
test_loot(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) first = NULL;
	g_autoptr(LfItem) second = NULL;
	g_autoptr(LfHookEvent) died = NULL;
	LfItemTemplateTable *templates;
	LfItemCollection *carried;
	LfContainer *body;
	gfloat feet[3];
	guint before;
	gchar wanted[96];

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	same_room(f);
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(f->leader),
	                                   LF_PARTY_COMMAND_LOOT_RULE, NULL, NULL,
	                                   LF_PARTY_LOOT_ROUND_ROBIN));
	run_for(f, 0.3);
	g_assert_cmpint(lf_online_party_get_loot_rule(lf_online_party_get_for_client(f->player)), ==,
	                LF_PARTY_LOOT_ROUND_ROBIN);

	/* a body with two items the player "killed" */
	templates = lf_session_get_item_templates(f->session);
	first = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
	g_assert_no_error(error);
	second = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, 0, &error);
	g_assert_no_error(error);
	lf_session_get_player_position(f->session, feet);
	{
		g_autoptr(LfContainer) pile = NULL;

		pile = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, G_GUINT64_CONSTANT(0x7000), feet);
		lf_loot_system_add(lf_session_get_loot(f->session), pile);
		body = lf_loot_system_find(lf_session_get_loot(f->session), G_GUINT64_CONSTANT(0x7000));
	}
	g_assert_nonnull(body);
	lf_item_collection_add(lf_container_get_items(body), first);
	lf_item_collection_add(lf_container_get_items(body), second);
	carried = lf_container_get_items(body);
	g_assert_cmpuint(lf_item_collection_get_count(carried), ==, 2);
	before = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session))));

	died = lf_hook_event_new(LF_HOOK_ENTITY_DIED);
	lf_hook_event_set_int(died, "load-id", (gint64)lf_container_get_load_id(body));
	lf_hook_event_set_int(died, "killer-load-id", (gint64)LF_ENTITY_PLAYER_LOAD_ID);
	lf_hook_event_set_int(died, "mobile-id", 3);
	lf_hook_event_set_string(died, "name", "Bandit");
	lf_hook_bus_emit(lf_session_get_hooks(f->session), died);

	/* the items leave the body; one each, round robin */
	g_assert_true(run_until(f, two_awards));
	g_assert_cmpuint(lf_item_collection_get_count(carried), ==, 0);
	{
		g_autofree gchar *first_name = lf_item_get_name(first);

		g_snprintf(wanted, sizeof(wanted), "%s:%s", first_name,
		           lf_online_client_get_account(f->player));
	}
	g_assert_true(g_strcmp0((const gchar *)g_ptr_array_index(f->awards, 0), wanted) == 0 ||
	              g_strcmp0((const gchar *)g_ptr_array_index(f->awards, 1), wanted) == 0);
	run_for(f, 0.2);
	/* Brienne's own item joined her inventory, rebuilt from its state */
	g_assert_cmpuint(lf_item_collection_get_count(
		lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)))), ==, before + 1);
}

static void
test_receive_item(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) junk = NULL;
	LfItemCollection *items;
	guint before;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	item = lf_item_new(lf_session_get_item_templates(f->session), LF_ITEM_GROUP_USELESS_ITEMS2, 0,
	                   &error);
	g_assert_no_error(error);
	state = lf_item_save_state(item);
	normal = g_variant_get_normal_form(state);
	bytes = g_variant_get_data_as_bytes(normal);
	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	before = lf_item_collection_get_count(items);
	g_assert_true(lf_party_game_receive_item(f->session, bytes, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 1);

	/* another player's junk is refused and adds nothing */
	junk = g_bytes_new_static("\x01\x02\x03 not an item", 18);
	g_assert_false(lf_party_game_receive_item(f->session, junk, &error));
	g_assert_nonnull(error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 1);
}

static gboolean
portal_open(Fx *f)
{
	return lf_online_party_get_portal(lf_online_party_get_for_client(f->player), NULL, NULL, NULL,
	                                  NULL);
}

static void
test_portal(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfMacroRunner *runner;
	gint x;
	gint y;

	(void)data;
	if (f->skipped) {
		g_test_skip("built without GnuTLS");
		return;
	}
	runner = lf_macro_runner_get_for_session(f->session);
	g_assert_true(lf_macro_runner_has_command(runner, "portal"));
	g_assert_false(lf_macro_runner_execute(runner, "/portal", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* Aldric, near, opens a portal to the town: Brienne follows */
	same_room(f);
	g_assert_true(lf_online_party_send(lf_online_party_get_for_client(f->leader),
	                                   LF_PARTY_COMMAND_PORTAL, NULL, LF_TS_TOWN_NAME,
	                                   (guint)LF_TS_TOWN_Y * 1000u + (guint)LF_TS_TOWN_X));
	g_assert_true(run_until(f, portal_open));
	g_assert_true(lf_macro_runner_execute(runner, "/portal", &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(f->session), &x, &y));
	g_assert_cmpint(x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(y, ==, LF_TS_TOWN_Y);
	g_assert_false(portal_open(f));
}

int
main(
	int   argc,
	char *argv[]
){
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/party-game/commands", Fx, NULL, fx_setup, test_commands, fx_teardown);
	g_test_add("/online/party-game/pins-vitals", Fx, NULL, fx_setup, test_pins_and_vitals, fx_teardown);
	g_test_add("/online/party-game/credit", Fx, NULL, fx_setup, test_credit, fx_teardown);
	g_test_add("/online/party-game/loot", Fx, NULL, fx_setup, test_loot, fx_teardown);
	g_test_add("/online/party-game/receive-item", Fx, NULL, fx_setup, test_receive_item, fx_teardown);
	g_test_add("/online/party-game/portal", Fx, NULL, fx_setup, test_portal, fx_teardown);

	return g_test_run();
}
