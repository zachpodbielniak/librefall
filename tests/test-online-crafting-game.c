/*
 * test-online-crafting-game.c - online professions from the game's side:
 *                               the materials bag and the realm, crafted
 *                               items made from their tickets, the notice
 *                               board window, lf.crafting and gathering
 *                               for the realm (M18, U18.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session (its item templates)
 * with the game's windows installed and the session's professions
 * attached; a TLS realm on 127.0.0.1 with a store in a temporary
 * directory; "wren" plays through LfOnlineClient, LfOnlineMarket,
 * LfOnlineGoods and LfOnlineCrafting on the session; "brisienna" is a
 * bare client posting orders.
 *
 * What is checked:
 *   - deposits leave the bag at once and stay out once the realm took
 *     them; refusals put them back; withdrawals arrive in the bag;
 *     offline nothing moves;
 *   - the journal: a deposit the realm carried out and a withdrawal it
 *     paid, both unheard when the game stopped, and a deposit it never
 *     received, resolve exactly once at the next log-in; a journal of a
 *     newer layout is left alone;
 *   - a crafted item reaches the pack: the goods collect the ticket and
 *     make the item (the same seed, the same item);
 *   - the notice board window: Board rows, Claim, Mine, Craft it, the
 *     Materials tab and Deposit bag, Crafter;
 *   - lf.crafting from Lua;
 *   - the gather handler: a placed node gathered for the realm while
 *     online, at home while offline.
 */

#include <librefall.h>

#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

#define PASSWORD "correct horse battery staple"
#define ROOM "exterior:100,200"

typedef struct {
	LfTsWorld         world;
	LfSession        *session;
	LfUiManager      *ui;
	LfEntity         *player;
	LfProfessions    *professions;
	LfOnlineClient   *client;
	LfOnlineMarket   *market;
	LfOnlineGoods    *goods;
	LfOnlineCrafting *crafting;
	gchar            *dir;
	gchar            *journals;
	gchar            *cert;
	gchar            *key;
	gchar            *store;
	LfServerConfig   *server_config;
	LfServer         *server;
	LfOnlineClient   *partner;
	LfOnlineCrafting *partner_crafting;
	GHashTable       *replies;      /* request -> status + 1 (both players) */
	gboolean          ready;
} Gt;

typedef gboolean (*Condition) (Gt *t, gpointer data);

static void
iterate(Gt *t)
{
	g_main_context_iteration(NULL, FALSE);
	lf_online_client_iterate(t->client);
	if (t->partner != NULL)
		lf_online_client_iterate(t->partner);
	if (t->server != NULL)
		lf_server_iterate(t->server);
}

static gboolean
run_until(
	Gt        *t,
	Condition  condition,
	gpointer   data
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
	while (!condition(t, data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		iterate(t);
		g_usleep(500);
	}
	return TRUE;
}

static void
start_server(Gt *t)
{
	g_autoptr(GError) error = NULL;

	t->server = lf_server_new(t->server_config, &error);
	g_assert_no_error(error);
	g_assert_true(lf_server_start(t->server, &error));
	g_assert_no_error(error);
}

static void
stop_server(Gt *t)
{
	lf_server_stop(t->server);
	g_clear_object(&t->server);
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

static gboolean
is_settled(
	Gt       *t,
	gpointer  data
){
	LfOnlineState state;

	(void)t;
	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED;
}

static gboolean
is_down(
	Gt       *t,
	gpointer  data
){
	(void)t;
	return lf_online_client_get_state(LF_ONLINE_CLIENT(data)) != LF_ONLINE_STATE_ONLINE;
}

static void
connect_client(
	Gt             *t,
	LfOnlineClient *client,
	LfOnlineMode    mode,
	const gchar    *account
){
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(t->server), mode, account,
	                                       PASSWORD, NULL, NULL));
	g_assert_true(run_until(t, is_settled, client));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_online_client_enter(client, ROOM, 0.0, 0.0, 10.0, 0.0));
}

static void
on_reply(
	LfOnlineCrafting *crafting,
	guint64           request,
	gint              action,
	gint              status,
	GVariant         *body,
	gpointer          user_data
){
	Gt *t;

	(void)crafting;
	(void)action;
	(void)body;
	t = (Gt *)user_data;
	if (request != 0)
		g_hash_table_replace(t->replies, g_memdup2(&request, sizeof(request)), GINT_TO_POINTER(status + 1));
}

static gboolean
has_reply(
	Gt       *t,
	gpointer  data
){
	return g_hash_table_contains(t->replies, data);
}

static LfMarketStatus
answer(
	Gt      *t,
	guint64  request
){
	g_assert_cmpuint(request, !=, 0);
	g_assert_true(run_until(t, has_reply, &request));
	return (LfMarketStatus)(GPOINTER_TO_INT(g_hash_table_lookup(t->replies, &request)) - 1);
}

/* wren's crafting end on the session, with its journal */
static void
make_crafting(Gt *t)
{
	t->crafting = lf_online_crafting_new(t->client, t->session);
	lf_online_crafting_set_goods(t->crafting, t->goods);
	lf_online_crafting_set_journal_dir(t->crafting, t->journals);
	g_signal_connect(t->crafting, "reply", G_CALLBACK(on_reply), t);
	lf_ui_crafting_window_set_crafting(t->ui, t->crafting);
}

static void
gt_setup(
	Gt            *t,
	gconstpointer  data
){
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
	t->player = LF_ENTITY(lf_session_get_player(t->session));
	t->professions = lf_professions_attach(t->session);
	g_assert_nonnull(t->professions);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);

	t->dir = g_dir_make_tmp("lf-crafting-game-XXXXXX", &error);
	g_assert_no_error(error);
	t->journals = g_build_filename(t->dir, "online", NULL);
	t->cert = g_build_filename(t->dir, "cert.pem", NULL);
	t->key = g_build_filename(t->dir, "key.pem", NULL);
	t->replies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	t->client = lf_online_client_new();
	t->market = lf_online_market_new(t->client);
	t->goods = lf_online_goods_new(t->market, t->session);
	make_crafting(t);
	if (!lf_online_tls_generate_self_signed("localhost", 2, t->cert, t->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		return;
	}
	t->store = g_build_filename(t->dir, "realm.db", NULL);
	t->server_config = lf_server_config_new();
	g_object_set(t->server_config, "bind", "127.0.0.1", "port", 0u, "store", t->store,
	             "tls-certificate", t->cert, "tls-key", t->key, "realm-name", "Crafting Realm",
	             "auth-burst", 100u, "auth-rate", 100.0, "crafting-burst", 1000u, "crafting-rate", 1000.0,
	             "crafting-max-materials", 100u, "crafting-gather-cooldown", 0u, NULL);
	start_server(t);
	g_assert_true(lf_online_client_set_trust_file(t->client, t->cert, &error));
	g_assert_no_error(error);
	connect_client(t, t->client, LF_ONLINE_MODE_REGISTER, "wren");
	t->ready = TRUE;
}

static void
partner_join(Gt *t)
{
	g_autoptr(GError) error = NULL;

	t->partner = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(t->partner, t->cert, &error));
	g_assert_no_error(error);
	t->partner_crafting = lf_online_crafting_new(t->partner, NULL);
	g_signal_connect(t->partner_crafting, "reply", G_CALLBACK(on_reply), t);
	connect_client(t, t->partner, LF_ONLINE_MODE_REGISTER, "brisienna");
}

static void
gt_teardown(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GDir) online = NULL;
	const gchar *name;

	(void)data;
	if (t->ui != NULL)
		lf_ui_crafting_window_set_crafting(t->ui, NULL);
	g_clear_object(&t->crafting);
	g_clear_object(&t->goods);
	if (t->partner != NULL)
		lf_online_client_disconnect(t->partner);
	g_clear_object(&t->partner_crafting);
	g_clear_object(&t->partner);
	if (t->client != NULL)
		lf_online_client_disconnect(t->client);
	g_clear_object(&t->market);
	g_clear_object(&t->client);
	if (t->server != NULL)
		stop_server(t);
	g_clear_object(&t->server_config);
	g_hash_table_unref(t->replies);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
	online = g_dir_open(t->journals, 0, NULL);
	while (online != NULL && (name = g_dir_read_name(online)) != NULL) {
		g_autofree gchar *path = g_build_filename(t->journals, name, NULL);

		g_unlink(path);
	}
	g_rmdir(t->journals);
	dir = g_dir_open(t->dir, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = g_build_filename(t->dir, name, NULL);

		g_unlink(path);
	}
	g_rmdir(t->dir);
	g_free(t->dir);
	g_free(t->journals);
	g_free(t->cert);
	g_free(t->key);
	g_free(t->store);
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static LfMaterialsBag *
bag(Gt *t)
{
	return lf_professions_get_bag(t->professions);
}

static gint64
realm_has(
	Gt          *t,
	const gchar *account,
	const gchar *material
){
	return lf_server_crafting_get_materials(lf_server_get_crafting(t->server), account, material,
	                                        LF_ITEM_TIER_COMMON);
}

static gboolean
nothing_pending(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return lf_online_crafting_get_pending_count(t->crafting) == 0;
}

typedef struct {
	const gchar *material;
	gint64       count;
} Has;

static gboolean
realm_has_count(
	Gt       *t,
	gpointer  data
){
	Has *want;

	want = (Has *)data;
	return realm_has(t, "wren", want->material) == want->count;
}

static gboolean
bag_has_count(
	Gt       *t,
	gpointer  data
){
	Has *want;

	want = (Has *)data;
	return lf_materials_bag_get_count(bag(t), want->material, LF_ITEM_TIER_COMMON) == (gint)want->count;
}

static guint
pack_count(Gt *t)
{
	return lf_item_collection_get_count(lf_entity_get_items(t->player));
}

static gboolean
pack_grew(
	Gt       *t,
	gpointer  data
){
	return pack_count(t) > GPOINTER_TO_UINT(data);
}

static void
learn(
	Gt               *t,
	LfOnlineCrafting *crafting,
	const gchar      *profession
){
	g_assert_cmpint(answer(t, lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_LEARN, "profession", profession,
	                                                    0)), ==, LF_MARKET_STATUS_OK);
}

static void
grant(
	Gt          *t,
	const gchar *account,
	const gchar *material,
	gint64       count
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *op = NULL;
	static guint serial;

	op = g_strdup_printf("game-grant-%u", ++serial);
	g_assert_true(lf_server_crafting_grant_materials(lf_server_get_crafting(t->server), account, material,
	                                                 LF_ITEM_TIER_COMMON, count, op, &error));
	g_assert_no_error(error);
}

/* ------------------------------------------------------------------ */
/* The bag and the realm                                              */

static void
test_bag(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	Has want;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	lf_materials_bag_add(bag(t), "iron-ore", LF_ITEM_TIER_COMMON, 30);
	/* a deposit leaves the bag at once and the realm keeps it */
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 12, &error), !=, 0);
	g_assert_no_error(error);
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 18);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 18);
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 12);
	/* more than the bag holds: refused before anything is sent */
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 19, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	/* the realm refuses (too many at once): the units come back */
	lf_materials_bag_add(bag(t), "coal", LF_ITEM_TIER_COMMON, 150);
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "coal", LF_ITEM_TIER_COMMON, 101, &error), !=, 0);
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "coal", LF_ITEM_TIER_COMMON), ==, 49);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "coal", LF_ITEM_TIER_COMMON), ==, 150);
	g_assert_cmpint(realm_has(t, "wren", "coal"), ==, 0);
	/* a withdrawal arrives in the bag; one past the realm's stock does not */
	g_assert_cmpuint(lf_online_crafting_withdraw(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 5), !=, 0);
	want.material = "iron-ore";
	want.count = 23;
	g_assert_true(run_until(t, bag_has_count, &want));
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 7);
	g_assert_cmpuint(lf_online_crafting_withdraw(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 8), !=, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 23);
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 7);
	/* offline: nothing moves */
	lf_online_client_disconnect(t->client);
	g_assert_true(run_until(t, is_down, t->client));
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 1, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	g_assert_cmpuint(lf_online_crafting_withdraw(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 1), ==, 0);
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 23);
	g_assert_false(lf_ui_crafting_window_open(t->ui));
}

/* the journal: unheard moves resolve at the next log-in */
static gboolean
realm_took_deposit(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return realm_has(t, "wren", "iron-ore") == 10;
}

static gboolean
realm_paid_withdrawal(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return realm_has(t, "wren", "iron-ore") == 7;
}

/* the realm answers, the game does not hear (its handler blocked) */
static void
unheard_until(
	Gt        *t,
	Condition  condition
){
	g_signal_handlers_block_matched(t->client, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->crafting);
	g_assert_true(run_until(t, condition, NULL));
	g_signal_handlers_unblock_matched(t->client, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->crafting);
}

static void
test_journal(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *journal = NULL;
	g_autofree gchar *newer = NULL;
	Has want;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	lf_materials_bag_add(bag(t), "iron-ore", LF_ITEM_TIER_COMMON, 20);
	journal = g_strdup(lf_online_crafting_get_journal_path(t->crafting));
	g_assert_nonnull(journal);
	g_assert_true(g_str_has_suffix(journal, "crafting-Crafting_Realm-wren.journal"));

	/* a deposit the realm takes; the game stops before it hears */
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 10, &error), !=, 0);
	g_assert_true(g_file_test(journal, G_FILE_TEST_EXISTS));
	unheard_until(t, realm_took_deposit);
	/* and a withdrawal the realm pays, unheard */
	g_assert_cmpuint(lf_online_crafting_withdraw(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 3), !=, 0);
	unheard_until(t, realm_paid_withdrawal);
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 10);
	/* the game stops */
	lf_ui_crafting_window_set_crafting(t->ui, NULL);
	g_clear_object(&t->crafting);
	lf_online_client_disconnect(t->client);
	g_assert_true(run_until(t, is_down, t->client));
	g_assert_true(g_file_test(journal, G_FILE_TEST_EXISTS));

	/* the next run: the deposit stays taken, the withdrawal arrives once */
	make_crafting(t);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren");
	want.material = "iron-ore";
	want.count = 13;
	g_assert_true(run_until(t, bag_has_count, &want));
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 13);
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 7);
	g_assert_false(g_file_test(journal, G_FILE_TEST_EXISTS));

	/* a deposit the realm never received (planted): it comes back */
	lf_ui_crafting_window_set_crafting(t->ui, NULL);
	g_clear_object(&t->crafting);
	lf_online_client_disconnect(t->client);
	g_assert_true(run_until(t, is_down, t->client));
	lf_materials_bag_add(bag(t), "iron-ore", LF_ITEM_TIER_COMMON, -4);
	{
		g_autoptr(GVariant) document = g_variant_ref_sink(g_variant_new_parsed(
			"{'version': <uint32 1>, 'pending': <[{'action': <uint32 6>, 'intent': <'never-sent-1'>, "
			"'material': <'iron-ore'>, 'tier': <uint32 2>, 'count': <int64 4>}]>}"));
		g_autoptr(GVariant) normal = g_variant_get_normal_form(document);

		g_assert_true(g_file_set_contents(journal, (const gchar *)g_variant_get_data(normal),
		                                  (gssize)g_variant_get_size(normal), &error));
		g_assert_no_error(error);
	}
	make_crafting(t);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren");
	want.count = 13;
	g_assert_true(run_until(t, bag_has_count, &want));
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 7);

	/* a journal of a newer layout is left alone */
	lf_ui_crafting_window_set_crafting(t->ui, NULL);
	g_clear_object(&t->crafting);
	lf_online_client_disconnect(t->client);
	g_assert_true(run_until(t, is_down, t->client));
	g_assert_true(g_file_set_contents(journal, "not a journal of this game", -1, &error));
	make_crafting(t);
	lf_online_crafting_set_journal_dir(t->crafting, NULL);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren");
	/* logged in first, then the journal opens: its warning alone */
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*left alone*");
	lf_online_crafting_set_journal_dir(t->crafting, t->journals);
	g_test_assert_expected_messages();
	g_assert_cmpuint(lf_online_crafting_deposit(t->crafting, "iron-ore", LF_ITEM_TIER_COMMON, 1, &error), !=, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	newer = NULL;
	g_assert_true(g_file_get_contents(journal, &newer, NULL, &error));
	g_assert_cmpstr(newer, ==, "not a journal of this game");
}

/* ------------------------------------------------------------------ */
/* Crafted items                                                      */

static void
test_crafted_item(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) again = NULL;
	g_autofree gchar *name = NULL;
	LfProfessions *realm_professions;
	LfItem *made;
	guint before;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	learn(t, t->crafting, "blacksmithing");
	realm_professions = lf_server_crafting_get_professions(lf_server_get_crafting(t->server), "wren", NULL);
	g_assert_true(lf_professions_set_skill(realm_professions, "blacksmithing", 10));
	grant(t, "wren", "iron-ingot", 2);
	before = pack_count(t);
	g_assert_cmpint(answer(t, lf_online_crafting_simple(t->crafting, LF_CRAFT_ACTION_CRAFT, "recipe", "iron-dagger",
	                                                    LF_TIMING_GRADE_PERFECT)), ==, LF_MARKET_STATUS_OK);
	/* the goods collect the ticket by themselves and make the dagger */
	g_assert_true(run_until(t, pack_grew, GUINT_TO_POINTER(before)));
	made = lf_item_collection_get_item(lf_entity_get_items(t->player), pack_count(t) - 1);
	g_assert_cmpint(lf_item_get_group(made), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_get_tier(made), >=, LF_ITEM_TIER_POOR);
	name = lf_item_get_name(made);
	g_assert_nonnull(name);
	/* the same ticket makes the same item */
	again = lf_professions_make_product(t->professions, "iron-dagger", lf_item_get_tier(made), 1, 1234, NULL);
	g_assert_nonnull(again);
	g_assert_cmpint(lf_item_get_group(again), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_null(lf_professions_make_product(t->professions, "smelt-iron", LF_ITEM_TIER_COMMON, 1, 1, NULL));
	g_assert_null(lf_professions_make_product(t->professions, "iron-dagger", LF_ITEM_TIER_NONE, 1, 1, NULL));
}

/* ------------------------------------------------------------------ */
/* The window                                                         */

static gboolean
row_shown(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return lf_ui_crafting_window_get_row(t->ui, 0) != NULL;
}

static gboolean
status_has(
	Gt       *t,
	gpointer  data
){
	const gchar *status;

	status = lf_ui_crafting_window_get_status(t->ui);
	return status != NULL && strstr(status, (const gchar *)data) != NULL;
}

static gboolean
partner_ingot(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return realm_has(t, "brisienna", "iron-ingot") + lf_server_crafting_get_materials(
		lf_server_get_crafting(t->server), "brisienna", "iron-ingot", LF_ITEM_TIER_UNCOMMON) +
		lf_server_crafting_get_materials(lf_server_get_crafting(t->server), "brisienna", "iron-ingot",
		                                 LF_ITEM_TIER_RARE) +
		lf_server_crafting_get_materials(lf_server_get_crafting(t->server), "brisienna", "iron-ingot",
		                                 LF_ITEM_TIER_POOR) >= 1;
}

/* the Board shows an order of Wren's (posted from the window) */
static gboolean
wren_posted(
	Gt       *t,
	gpointer  data
){
	g_autofree gchar *lower = NULL;
	const gchar *text;

	(void)data;
	text = lf_ui_crafting_window_get_row(t->ui, 0);
	if (text == NULL)
		return FALSE;
	lower = g_ascii_strdown(text, -1);
	return strstr(text, "Smelt Iron") != NULL && strstr(lower, "for wren") != NULL;
}

static void
test_window(
	Gt            *t,
	gconstpointer  data
){
	guint64 posted;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	partner_join(t);
	learn(t, t->crafting, "blacksmithing");
	grant(t, "brisienna", "iron-ore", 2);
	grant(t, "brisienna", "coal", 1);
	posted = lf_online_crafting_post(t->partner_crafting, "smelt-iron", 0, 24, NULL, "for my forge");
	g_assert_cmpint(answer(t, posted), ==, LF_MARKET_STATUS_OK);

	g_assert_true(lf_ui_crafting_window_open(t->ui));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS));
	g_assert_true(run_until(t, row_shown, NULL));
	g_assert_nonnull(strstr(lf_ui_crafting_window_get_row(t->ui, 0), "Smelt Iron"));
	g_assert_false(lf_ui_crafting_window_click(t->ui, "Action0"));      /* nothing selected */
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Row0"));
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Action0"));       /* Claim */
	g_assert_true(run_until(t, status_has, (gpointer)"yours"));
	/* Mine: the claimed order, Craft it */
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Mine"));
	g_assert_true(run_until(t, row_shown, NULL));
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Row0"));
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Action0"));       /* Craft it */
	g_assert_true(run_until(t, partner_ingot, NULL));
	/* Materials: Deposit bag sends the bag to the realm */
	lf_materials_bag_add(bag(t), "coal", LF_ITEM_TIER_COMMON, 3);
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Materials"));
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Action1"));       /* Deposit bag */
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "coal", LF_ITEM_TIER_COMMON), ==, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(realm_has(t, "wren", "coal"), ==, 3);
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Materials"));
	g_assert_true(run_until(t, row_shown, NULL));
	g_assert_nonnull(strstr(lf_ui_crafting_window_get_row(t->ui, 0), "x3"));
	/* Crafter: the known recipes */
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Crafter"));
	g_assert_true(run_until(t, row_shown, NULL));
	/* Board: Post order picks the recipe from the list, then the fee */
	grant(t, "wren", "iron-ore", 2);
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Board"));
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Action1"));       /* Post order: the picker */
	g_assert_true(row_shown(t, NULL));
	g_assert_false(lf_ui_crafting_window_click(t->ui, "Action0"));      /* nothing picked */
	{
		guint row;
		gboolean found;
		guint pages;

		found = FALSE;
		for (pages = 0; !found && pages < 64; pages++) {
			for (row = 0; row < LF_UI_CRAFTING_WINDOW_ROWS && !found; row++) {
				const gchar *text = lf_ui_crafting_window_get_row(t->ui, row);

				if (text != NULL && strstr(text, "Smelt Iron") != NULL) {
					g_autofree gchar *part = g_strdup_printf("Row%u", row);

					g_assert_true(lf_ui_crafting_window_click(t->ui, part));
					found = TRUE;
				}
			}
			if (!found)
				g_assert_true(lf_ui_crafting_window_click(t->ui, "Next"));
		}
		g_assert_true(found);
	}
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Action0"));       /* Order it */
	{
		LfUiFrame *field;

		/* the fee: no gold, the order is the crafter's goodwill */
		field = lf_ui_manager_get_frame(t->ui, "InputBoxPromptField");
		g_assert_nonnull(field);
		while (lf_ui_input_box_get_text(t->ui)[0] != '\0') {
			g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

			lf_hook_event_set_string(ev, "key", "Backspace");
			lf_ui_frame_run_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
		}
		{
			g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

			lf_hook_event_set_string(ev, "key", "0");
			lf_ui_frame_run_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
		}
		g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, "0");
		g_assert_true(lf_ui_input_box_submit(t->ui));
	}
	g_assert_true(run_until(t, wren_posted, NULL));
	g_assert_cmpint(realm_has(t, "wren", "iron-ore"), ==, 0);
	g_assert_true(lf_ui_crafting_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS));
}

/* ------------------------------------------------------------------ */
/* lf.crafting                                                        */

static void
test_lua(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	Has want;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	lf_materials_bag_add(bag(t), "iron-ore", LF_ITEM_TIER_COMMON, 5);
	/* the online feature leaves the crafting end on the session like this */
	g_object_set_data(G_OBJECT(t->session), "lf-online-crafting", t->crafting);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "crafting.lua", NULL);
	g_assert_true(g_file_set_contents(path,
		"assert(lf.crafting.state() == 'online')\n"
		"assert(lf.crafting.request('learn', 'profession', 'mining') > 0)\n"
		"assert(lf.crafting.request('state') > 0)\n"
		"assert(lf.crafting.request('craft', 'recipe', 'smelt-iron', 'perfect') > 0)\n"
		"assert(not pcall(lf.crafting.request, 'haggle'))\n"
		"assert(not pcall(lf.crafting.request, 'deposit'))\n"
		"assert(not pcall(lf.crafting.request, 'claim', 'order'))\n"
		"assert(lf.crafting.deposit('iron-ore', 'common', 3) > 0)\n"
		"assert(lf.crafting.deposit('iron-ore', 'common', 99) == 0)\n"
		"assert(not pcall(lf.crafting.deposit, 'iron-ore', 'shiny', 1))\n"
		"assert(lf.crafting.withdraw('iron-ore', 'common', 0) == 0)\n"
		"assert(lf.crafting.pending() == 1)\n"
		"assert(lf.crafting.post('smelt-iron', 5, 0) == 0)\n"
		"assert(lf.crafting.skill('mining') == -1)\n"
		"assert(lf.crafting.materials('iron-ore', 'common') == 0)\n"
		"assert(lf.crafting.orders() == 0)\n"
		"assert(lf.crafting.orders(1) == '')\n"
		"assert(lf.crafting.writs() == 0)\n"
		"assert(lf.crafting.row(0) == '')\n"
		"assert(lf.crafting.status() == '')\n"
		"assert(lf.crafting.click('Board') == false)\n"
		"ok = true\n", -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	want.material = "iron-ore";
	want.count = 3;
	g_assert_true(run_until(t, realm_has_count, &want));
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_materials_bag_get_count(bag(t), "iron-ore", LF_ITEM_TIER_COMMON), ==, 2);
	g_object_set_data(G_OBJECT(t->session), "lf-online-crafting", NULL);
}

/* ------------------------------------------------------------------ */
/* Gathering for the realm                                            */

static gboolean
realm_has_ore(
	Gt       *t,
	gpointer  data
){
	gint tier;
	gint64 total;

	(void)data;
	total = 0;
	for (tier = LF_ITEM_TIER_POOR; tier <= LF_ITEM_TIER_LEGENDARY; tier++)
		total += MAX(lf_server_crafting_get_materials(lf_server_get_crafting(t->server), "wren", "iron-ore",
		                                              (LfItemTier)tier), (gint64)0);
	return total > 0;
}

static void
test_gather_handler(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gfloat where[3] = { 0.0f, 0.0f, 0.0f };
	gboolean ready;
	gint node;
	gint units;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	lf_professions_set_enabled(t->professions, TRUE);
	learn(t, t->crafting, "mining");
	g_assert_true(lf_professions_learn(t->professions, "mining", NULL));
	lf_professions_set_gather_handler(t->professions, lf_online_crafting_gather_handler,
	                                  g_object_ref(t->crafting), g_object_unref);
	/* the realm knows the room (here as a dungeon with one spot): the
	 * handler's offset from the game's feet must land on it from the
	 * server's own position of the player, (0, 0, 10) */
	{
		g_autoptr(LfServerCraftingPlaces) places = lf_server_crafting_places_new();
		GVariantBuilder spots;
		GVariantDict room;
		gfloat feet[3];

		/* a node a pace from the game's feet; its spot a pace from the server's */
		lf_session_get_player_position(t->session, feet);
		where[0] = feet[0] + 1.0f;
		where[1] = feet[1];
		where[2] = feet[2];
		g_variant_builder_init(&spots, G_VARIANT_TYPE("a(ddd)"));
		g_variant_builder_add(&spots, "(ddd)", 1.0, 0.0, 10.0);
		g_variant_dict_init(&room, NULL);
		g_variant_dict_insert(&room, "place", "s", "dungeon");
		g_variant_dict_insert(&room, "building", "i", (gint32)-1);
		g_variant_dict_insert_value(&room, "spots", g_variant_builder_end(&spots));
		g_assert_true(lf_server_crafting_places_set_room(places, ROOM, g_variant_dict_end(&room), &error));
		g_assert_no_error(error);
		lf_server_crafting_set_world(lf_server_get_crafting(t->server), LF_SERVER_CRAFTING_WORLD(places));
	}
	node = lf_professions_add_node(t->professions, "iron-vein", where);
	g_assert_cmpint(node, >=, 0);
	/* online: the realm rolls it, nothing lands in the game's bag */
	units = lf_professions_gather_node(t->professions, (guint)node, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpint(units, ==, 0);
	g_assert_true(lf_professions_get_last_delegated(t->professions));
	g_assert_cmpint(lf_materials_bag_get_total(bag(t), "iron-ore"), ==, 0);
	g_assert_true(lf_professions_get_node(t->professions, (guint)node, NULL, NULL, &ready, NULL));
	g_assert_false(ready);
	g_assert_true(run_until(t, realm_has_ore, NULL));
	lf_server_crafting_set_world(lf_server_get_crafting(t->server), NULL);
	/* offline: gathered at home */
	lf_online_client_disconnect(t->client);
	g_assert_true(run_until(t, is_down, t->client));
	node = lf_professions_add_node(t->professions, "iron-vein", where);
	units = lf_professions_gather_node(t->professions, (guint)node, NULL, &error);
	g_assert_no_error(error);
	g_assert_false(lf_professions_get_last_delegated(t->professions));
	g_assert_cmpint(units, >, 0);
	g_assert_cmpint(lf_materials_bag_get_total(bag(t), "iron-ore"), >, 0);
	lf_professions_set_gather_handler(t->professions, NULL, NULL, NULL);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);

	g_test_add("/online/crafting-game/bag", Gt, NULL, gt_setup, test_bag, gt_teardown);
	g_test_add("/online/crafting-game/journal", Gt, NULL, gt_setup, test_journal, gt_teardown);
	g_test_add("/online/crafting-game/crafted-item", Gt, NULL, gt_setup, test_crafted_item, gt_teardown);
	g_test_add("/online/crafting-game/window", Gt, NULL, gt_setup, test_window, gt_teardown);
	g_test_add("/online/crafting-game/lua", Gt, NULL, gt_setup, test_lua, gt_teardown);
	g_test_add("/online/crafting-game/gather-handler", Gt, NULL, gt_setup, test_gather_handler, gt_teardown);
	return g_test_run();
}
