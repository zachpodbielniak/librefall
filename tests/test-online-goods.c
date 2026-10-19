/*
 * test-online-goods.c - the player's goods between the pack and the realm
 *                       market, the auction house window and the trade
 *                       window, end to end against a local realm (M18,
 *                       U18.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session with the game's
 * windows installed (as test-online-window does) and a quick player whose
 * pack gets real items from the session's templates; a TLS realm on
 * 127.0.0.1 with a certificate and a store in a temporary directory; a
 * second player ("brisienna") as a bare LfOnlineClient + LfOnlineMarket.
 *
 * What is checked:
 *   - LfOnlineGoods: a listing takes the item out of the pack, a refusal
 *     puts it back; deposits leave the pack and come back on a refusal;
 *     withdrawals and collected deliveries arrive (a fresh uid); a lot
 *     withdrawn comes back by itself (auto-collect);
 *   - lost answers: the server carries out a deposit and a collect and
 *     dies before the client hears; a listing and a withdrawal never
 *     reach it; after the restart the goods resolve every request
 *     exactly once (nothing doubled, nothing lost);
 *   - the journal: the game stops with a deposit carried out and a
 *     listing never received; the next run resolves both exactly once
 *     (and a withdrawal paid unheard); a journal of a newer layout is
 *     never touched;
 *   - the trade window: an invitation opens it, Accept, Offer item and a
 *     pick from the pack, the partner's gold, Agree on both sides, the
 *     swap; a cancelled trade gives the item back;
 *   - the auction house window: Browse rows, Bid through the input box,
 *     Sell with a minimum and a buyout, the Mailbox tab, Deposit;
 *   - lf.market from a Lua script: the purse, a deposit, a listing,
 *     refusals of unknown items, houses and trade actions;
 *   - offline: no window, the goods refuse; lf_market_capital_index().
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
	LfTsWorld       world;
	LfSession      *session;
	LfUiManager    *ui;
	LfEntity       *player;
	LfOnlineClient *client;
	LfOnlineMarket *market;
	LfOnlineGoods  *goods;
	gchar          *dir;
	gchar          *cert;
	gchar          *key;
	gchar          *store;
	LfServerConfig *server_config;
	LfServer       *server;
	LfOnlineClient *partner;
	LfOnlineMarket *partner_market;
	GHashTable     *partner_replies;   /* request -> status */
	gboolean        ready;
} Gt;

typedef gboolean (*Condition) (Gt *t, gpointer data);

/* ------------------------------------------------------------------ */
/* The realm                                                          */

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
	const gchar    *account,
	gdouble         x
){
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(t->server), mode, account,
	                                       PASSWORD, NULL, NULL));
	g_assert_true(run_until(t, is_settled, client));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	g_assert_true(lf_online_client_enter(client, ROOM, x, 0.0, 10.0, 0.0));
}

static void
on_partner_reply(
	LfOnlineMarket *market,
	guint64         request,
	gint            action,
	gint            status,
	GVariant       *body,
	gpointer        user_data
){
	Gt *t;

	(void)market;
	(void)action;
	(void)body;
	t = (Gt *)user_data;
	if (request != 0)
		g_hash_table_replace(t->partner_replies, g_memdup2(&request, sizeof(request)),
		                     GINT_TO_POINTER(status + 1));
}

typedef struct {
	guint64 request;
} Reply;

static gboolean
partner_replied(
	Gt       *t,
	gpointer  data
){
	return g_hash_table_contains(t->partner_replies, &((Reply *)data)->request);
}

/* the partner's request answered: its status */
static LfMarketStatus
partner_answer(
	Gt      *t,
	guint64  request
){
	Reply reply;

	g_assert_cmpuint(request, !=, 0);
	reply.request = request;
	g_assert_true(run_until(t, partner_replied, &reply));
	return (LfMarketStatus)(GPOINTER_TO_INT(g_hash_table_lookup(t->partner_replies, &request)) - 1);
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
	lf_entity_set_gold(t->player, 1000);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);

	t->dir = g_dir_make_tmp("lf-online-goods-XXXXXX", &error);
	g_assert_no_error(error);
	t->cert = g_build_filename(t->dir, "cert.pem", NULL);
	t->key = g_build_filename(t->dir, "key.pem", NULL);
	t->client = lf_online_client_new();
	t->market = lf_online_market_new(t->client);
	t->goods = lf_online_goods_new(t->market, t->session);
	lf_ui_market_window_set_goods(t->ui, t->goods);
	t->partner_replies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, t->cert, t->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		return;
	}
	t->store = g_build_filename(t->dir, "realm.db", NULL);
	t->server_config = lf_server_config_new();
	g_object_set(t->server_config, "bind", "127.0.0.1", "port", 0u, "store", t->store,
	             "tls-certificate", t->cert, "tls-key", t->key, "realm-name", "Goods Realm",
	             "auth-burst", 100u, "auth-rate", 100.0, "market-burst", 1000u, "market-rate", 1000.0,
	             "market-max-deposit-gold", 500u, NULL);
	start_server(t);
	g_assert_true(lf_online_client_set_trust_file(t->client, t->cert, &error));
	g_assert_no_error(error);
	connect_client(t, t->client, LF_ONLINE_MODE_REGISTER, "wren", 10.0);
	t->ready = TRUE;
}

/* the second player, standing next to wren */
static void
partner_join(Gt *t)
{
	g_autoptr(GError) error = NULL;

	t->partner = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(t->partner, t->cert, &error));
	g_assert_no_error(error);
	t->partner_market = lf_online_market_new(t->partner);
	g_signal_connect(t->partner_market, "reply", G_CALLBACK(on_partner_reply), t);
	connect_client(t, t->partner, LF_ONLINE_MODE_REGISTER, "brisienna", 11.0);
}

static gboolean
both_in_room(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return g_strcmp0(lf_server_get_player_room(t->server, "wren"), ROOM) == 0 &&
	       g_strcmp0(lf_server_get_player_room(t->server, "brisienna"), ROOM) == 0;
}

static void
gt_teardown(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	(void)data;
	if (t->ui != NULL)
		lf_ui_market_window_set_goods(t->ui, NULL);
	g_clear_object(&t->goods);
	if (t->partner != NULL)
		lf_online_client_disconnect(t->partner);
	g_clear_object(&t->partner_market);
	g_clear_object(&t->partner);
	if (t->client != NULL)
		lf_online_client_disconnect(t->client);
	g_clear_object(&t->market);
	g_clear_object(&t->client);
	if (t->server != NULL)
		stop_server(t);
	g_clear_object(&t->server_config);
	g_hash_table_unref(t->partner_replies);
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
	g_free(t->cert);
	g_free(t->key);
	g_free(t->store);
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static LfItem *
give_weapon(
	Gt   *t,
	gint  index
){
	g_autoptr(LfItem) item = NULL;
	g_autoptr(GError) error = NULL;

	item = lf_item_new_weapon(lf_session_get_item_templates(t->session), index, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	lf_item_collection_add(lf_entity_get_items(t->player), item);
	return item;
}

static gboolean
carries(
	Gt     *t,
	LfItem *item
){
	return lf_item_collection_contains(lf_entity_get_items(t->player), item);
}

/* how many of the pack's items are called like @item */
static guint
count_named(
	Gt          *t,
	const gchar *name
){
	LfItemCollection *pack;
	guint count;
	guint i;

	pack = lf_entity_get_items(t->player);
	count = 0;
	for (i = 0; i < lf_item_collection_get_count(pack); i++) {
		g_autofree gchar *found = lf_item_get_name(lf_item_collection_get_item(pack, i));

		if (g_strcmp0(found, name) == 0)
			count++;
	}
	return count;
}

static gboolean
nothing_pending(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return lf_online_goods_get_pending_count(t->goods) == 0;
}

static gboolean
named_count_is(
	Gt       *t,
	gpointer  data
){
	const gchar *const *want;

	want = (const gchar *const *)data;
	return count_named(t, want[0]) == (guint)g_ascii_strtoull(want[1], NULL, 10);
}

static gint64
server_purse(
	Gt          *t,
	const gchar *account
){
	return lf_server_market_get_purse(lf_server_get_market(t->server), account);
}

typedef struct {
	const gchar *account;
	gint64       coins;
} PurseIs;

static gboolean
server_purse_is(
	Gt       *t,
	gpointer  data
){
	PurseIs *want;

	want = (PurseIs *)data;
	return server_purse(t, want->account) == want->coins;
}

static LfUiFrame *
frame_of(
	Gt          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

/* clears the input box, types @text (letters, digits, spaces), OK */
static void
answer_box(
	Gt          *t,
	const gchar *text
){
	LfUiFrame *field;
	guint i;

	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	field = frame_of(t, "InputBoxPromptField");
	while (lf_ui_input_box_get_text(t->ui)[0] != '\0') {
		g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

		lf_hook_event_set_string(ev, "key", "Backspace");
		lf_ui_frame_run_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
	for (i = 0; text[i] != '\0'; i++) {
		g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
		gchar key[2];

		key[0] = text[i];
		key[1] = '\0';
		lf_hook_event_set_string(ev, "key", text[i] == ' ' ? "Space" : key);
		lf_ui_frame_run_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, text);
	g_assert_true(lf_ui_input_box_submit(t->ui));
}

/* ------------------------------------------------------------------ */
/* The goods                                                          */

static gboolean
item_back(
	Gt       *t,
	gpointer  data
){
	(void)data;
	return lf_online_goods_get_pending_count(t->goods) == 0 &&
	       lf_online_market_get_purse(t->market) >= 0;
}

static void
test_goods_pack(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	const gchar *want[2];
	LfItem *sword;
	LfItem *axe;
	guint64 request;
	guint64 old_uid;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	sword = give_weapon(t, 0);
	axe = give_weapon(t, 1);
	name = lf_item_get_name(sword);
	old_uid = lf_item_get_uid(sword);

	/* deposits: out of the pack at once; a refused one comes back */
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 300, &error), !=, 0);
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 700);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(server_purse(t, "wren"), ==, 300);
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 600, &error), !=, 0);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 100);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 700);
	g_assert_cmpint(server_purse(t, "wren"), ==, 300);
	/* more than the pack holds is refused before anything is sent */
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 5000, &error), ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	/* a withdrawal arrives in the pack */
	g_assert_cmpuint(lf_online_goods_withdraw(t->goods, 50), !=, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 750);
	g_assert_cmpint(server_purse(t, "wren"), ==, 250);

	/* a listing takes the item; a price out of bounds gives it back */
	request = lf_online_goods_sell(t->goods, axe, "region-3", 999999999, 0, LF_MARKET_DURATION_SHORT, &error);
	g_assert_cmpuint(request, !=, 0);
	g_assert_false(carries(t, axe));
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_true(carries(t, axe));
	request = lf_online_goods_sell(t->goods, sword, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error);
	g_assert_cmpuint(request, !=, 0);
	g_assert_false(carries(t, sword));
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_false(carries(t, sword));
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(t->server), "region-3"), ==, 1);
	/* an item not in the pack cannot be listed */
	{
		g_autoptr(LfItem) stray = NULL;

		stray = lf_item_new_weapon(lf_session_get_item_templates(t->session), 2, 0, &error);
		g_assert_no_error(error);
		g_assert_false(lf_online_goods_can_trade(t->goods, stray, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}

	/* withdrawn: the auctioneer's notice brings it back by itself */
	{
		g_auto(GStrv) players = lf_server_list_players(t->server);

		g_assert_cmpuint(g_strv_length(players), ==, 1);
		g_assert_cmpstr(players[0], ==, "wren");
	}
	want[0] = name;
	want[1] = "1";
	{
		GVariantDict args;

		/* the sword's lot is l1 on a fresh realm */
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "region-3");
		g_variant_dict_insert(&args, "lot", "s", "l1");
		g_assert_cmpuint(lf_online_market_request(t->market, LF_MARKET_ACTION_CANCEL,
		                                          g_variant_dict_end(&args)), !=, 0);
	}
	g_assert_true(run_until(t, named_count_is, (gpointer)want));
	g_assert_true(run_until(t, item_back, NULL));
	/* a new object with a new uid: the market's copy, not the old one */
	{
		LfItemCollection *pack;
		guint i;
		gboolean found;

		pack = lf_entity_get_items(t->player);
		found = FALSE;
		for (i = 0; i < lf_item_collection_get_count(pack); i++) {
			LfItem *item = lf_item_collection_get_item(pack, i);
			g_autofree gchar *item_name = lf_item_get_name(item);

			if (g_strcmp0(item_name, name) == 0) {
				found = TRUE;
				g_assert_cmpuint(lf_item_get_uid(item), !=, old_uid);
			}
		}
		g_assert_true(found);
	}
}

static void
test_goods_lost_answers(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *axe_name = NULL;
	const gchar *want[2];
	PurseIs purse;
	LfItem *axe;
	gulong blocked;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 200, &error), !=, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 800);

	/* 1. carried out, never heard: a deposit; the server dies */
	blocked = g_signal_handlers_block_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	g_assert_cmpuint(blocked, >, 0);
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 40, &error), !=, 0);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 760);
	purse.account = "wren";
	purse.coins = 240;
	g_assert_true(run_until(t, server_purse_is, &purse));
	stop_server(t);
	g_assert_true(run_until(t, is_down, t->client));
	g_signal_handlers_unblock_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	g_assert_cmpuint(lf_online_goods_get_unresolved_count(t->goods), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 760);

	/* 2. never carried out: a listing and a withdrawal sent while the
	 * server is gone are lost with the connection... */
	axe = give_weapon(t, 1);
	axe_name = lf_item_get_name(axe);
	g_assert_cmpuint(lf_online_goods_sell(t->goods, axe, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error),
	                 ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_true(carries(t, axe));

	/* ...the realm is back: the goods resolve on their own */
	start_server(t);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren", 10.0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpuint(lf_online_goods_get_unresolved_count(t->goods), ==, 0);
	/* the deposit happened: not refunded, in the purse once */
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 760);
	g_assert_cmpint(server_purse(t, "wren"), ==, 240);

	/* 3. a listing sent and the server killed before it reads it */
	g_assert_cmpuint(lf_online_goods_sell(t->goods, axe, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error),
	                 !=, 0);
	g_assert_false(carries(t, axe));
	g_assert_cmpuint(lf_online_goods_withdraw(t->goods, 100), !=, 0);
	stop_server(t);
	g_assert_true(run_until(t, is_down, t->client));
	g_assert_cmpuint(lf_online_goods_get_unresolved_count(t->goods), ==, 2);
	g_assert_false(carries(t, axe));
	start_server(t);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren", 10.0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	/* nothing reached the server: the axe is back, no gold came */
	g_assert_true(carries(t, axe));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 760);
	g_assert_cmpint(server_purse(t, "wren"), ==, 240);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(t->server), NULL), ==, 0);

	/* 4. a collect carried out and unheard: listed, withdrawn, collected
	 * by the server while wren does not listen */
	lf_online_goods_set_auto_collect(t->goods, FALSE);
	g_assert_cmpuint(lf_online_goods_sell(t->goods, axe, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error),
	                 !=, 0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(t->server), NULL), ==, 1);
	{
		g_autoptr(GVariant) first = NULL;
		GVariantDict args;
		GVariant *entries;
		guint64 request;
		guint64 entry;
		gint64 deadline;

		/* withdraw the lot (l1 on this realm), then fetch the mailbox */
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "house", "s", "region-3");
		g_variant_dict_insert(&args, "lot", "s", "l1");
		g_assert_cmpuint(lf_online_market_request(t->market, LF_MARKET_ACTION_CANCEL,
		                                          g_variant_dict_end(&args)), !=, 0);
		request = lf_online_market_request(t->market, LF_MARKET_ACTION_MAILBOX, NULL);
		g_assert_cmpuint(request, !=, 0);
		/* the mailbox reply fills the market's mailbox */
		deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
		while (lf_online_market_get_mailbox(t->market) == NULL ||
		       g_variant_n_children(lf_online_market_get_mailbox(t->market)) == 0) {
			g_assert_cmpint(g_get_monotonic_time(), <, deadline);
			iterate(t);
		}
		entries = lf_online_market_get_mailbox(t->market);
		first = g_variant_get_child_value(entries, 0);
		g_assert_true(g_variant_lookup(first, "id", "t", &entry));
		blocked = g_signal_handlers_block_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
		g_assert_cmpuint(lf_online_goods_collect(t->goods, entry), !=, 0);
	}
	want[0] = axe_name;
	want[1] = "0";
	g_assert_true(run_until(t, named_count_is, (gpointer)want));
	{
		g_autoptr(GPtrArray) left = NULL;

		gint64 deadline;

		/* the server took the entry */
		deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
		while (TRUE) {
			left = lf_server_delivery_queue_list(lf_server_market_get_deliveries(
				lf_server_get_market(t->server)), "wren", NULL);
			if (left != NULL && left->len == 0)
				break;
			if (g_get_monotonic_time() > deadline) {
				guint i;

				for (i = 0; left != NULL && i < left->len; i++)
					g_message("left: kind %d trade %" G_GUINT64_FORMAT, lf_server_delivery_get_kind(g_ptr_array_index(left, i)),
					          lf_server_delivery_get_trade(g_ptr_array_index(left, i)));
				g_error("the collect was not carried out");
			}
			g_clear_pointer(&left, g_ptr_array_unref);
			iterate(t);
			g_usleep(500);
		}
	}
	stop_server(t);
	g_assert_true(run_until(t, is_down, t->client));
	g_signal_handlers_unblock_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	start_server(t);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren", 10.0);
	g_assert_true(run_until(t, nothing_pending, NULL));
	/* the collected axe arrived, once */
	g_assert_cmpuint(count_named(t, axe_name), ==, 1);
}

/* ------------------------------------------------------------------ */
/* The journal: the game stops with requests unanswered               */

/* the game stops: its goods go (the journal stays) */
static void
game_stops(Gt *t)
{
	lf_ui_market_window_set_goods(t->ui, NULL);
	g_clear_object(&t->goods);
	g_clear_object(&t->market);
}

/* the next run: new goods on the same journal directory, logged in */
static void
game_starts(
	Gt          *t,
	const gchar *journals
){
	t->market = lf_online_market_new(t->client);
	t->goods = lf_online_goods_new(t->market, t->session);
	lf_online_goods_set_journal_dir(t->goods, journals);
	lf_ui_market_window_set_goods(t->ui, t->goods);
	connect_client(t, t->client, LF_ONLINE_MODE_LOGIN, "wren", 10.0);
}

static void
test_journal(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *journals = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *axe_name = NULL;
	g_autofree gchar *kept = NULL;
	PurseIs purse;
	LfItem *axe;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	journals = g_build_filename(t->dir, "journal", NULL);
	lf_online_goods_set_journal_dir(t->goods, journals);
	path = g_strdup(lf_online_goods_get_journal_path(t->goods));
	g_assert_nonnull(path);
	g_assert_true(g_str_has_suffix(path, "market-Goods_Realm-wren.journal"));
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* a deposit the server carries out unheard, a listing it never
	 * receives; then the server dies and the game stops */
	axe = give_weapon(t, 1);
	axe_name = lf_item_get_name(axe);
	g_signal_handlers_block_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 40, &error), !=, 0);
	g_assert_true(g_file_test(path, G_FILE_TEST_EXISTS));
	purse.account = "wren";
	purse.coins = 40;
	g_assert_true(run_until(t, server_purse_is, &purse));
	g_assert_cmpuint(lf_online_goods_sell(t->goods, axe, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error),
	                 !=, 0);
	g_assert_no_error(error);
	stop_server(t);
	g_assert_true(run_until(t, is_down, t->client));
	g_signal_handlers_unblock_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	game_stops(t);
	g_assert_true(g_file_test(path, G_FILE_TEST_EXISTS));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 960);
	g_assert_cmpuint(count_named(t, axe_name), ==, 0);

	/* the next run: the deposit stays done, the listing comes back */
	start_server(t);
	game_starts(t, journals);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 960);
	g_assert_cmpint(server_purse(t, "wren"), ==, 40);
	g_assert_cmpuint(count_named(t, axe_name), ==, 1);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(t->server), NULL), ==, 0);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* a withdrawal paid unheard: the next run hands the gold over once */
	g_signal_handlers_block_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	g_assert_cmpuint(lf_online_goods_withdraw(t->goods, 15), !=, 0);
	purse.coins = 25;
	g_assert_true(run_until(t, server_purse_is, &purse));
	stop_server(t);
	g_assert_true(run_until(t, is_down, t->client));
	g_signal_handlers_unblock_matched(t->market, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, t->goods);
	game_stops(t);
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 960);
	start_server(t);
	game_starts(t, journals);
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 975);
	g_assert_cmpint(server_purse(t, "wren"), ==, 25);
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* a journal of a newer layout is never touched */
	kept = g_strdup("a journal of version 99");
	{
		g_autoptr(GVariant) future = NULL;
		GVariantDict root;

		g_variant_dict_init(&root, NULL);
		g_variant_dict_insert(&root, "version", "u", (guint32)99);
		g_variant_dict_insert(&root, "pending", "s", kept);
		{
			g_autoptr(GVariant) built = g_variant_ref_sink(g_variant_dict_end(&root));

			future = g_variant_get_normal_form(built);
		}
		g_assert_true(g_file_set_contents(path, (const gchar *)g_variant_get_data(future),
		                                  (gssize)g_variant_get_size(future), &error));
		g_clear_pointer(&kept, g_free);
		kept = g_memdup2(g_variant_get_data(future), g_variant_get_size(future));
		lf_online_client_disconnect(t->client);
		game_stops(t);
		/* logged in first, then the journal opens: its warning alone */
		game_starts(t, NULL);
		g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*does not read as a version 1 journal*");
		lf_online_goods_set_journal_dir(t->goods, journals);
		g_test_assert_expected_messages();
		g_assert_cmpuint(lf_online_goods_deposit(t->goods, 5, &error), !=, 0);
		g_assert_true(run_until(t, nothing_pending, NULL));
		{
			g_autofree gchar *contents = NULL;
			gsize length;

			g_assert_true(g_file_get_contents(path, &contents, &length, &error));
			g_assert_cmpuint(length, ==, g_variant_get_size(future));
			g_assert_cmpmem(contents, length, kept, length);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The trade window                                                   */

typedef struct {
	LfOnlineMarket *market;
	LfTradeState    state;
} TradeIs;

static gboolean
trade_is(
	Gt       *t,
	gpointer  data
){
	TradeIs *want;

	(void)t;
	want = (TradeIs *)data;
	return lf_online_market_get_trade_state(want->market) == want->state;
}

static void
wait_trade(
	Gt             *t,
	LfOnlineMarket *market,
	LfTradeState    state
){
	TradeIs want;

	want.market = market;
	want.state = state;
	g_assert_true(run_until(t, trade_is, &want));
}

static gboolean
offer_shown(
	Gt       *t,
	gpointer  data
){
	GVariant *trade;
	g_autoptr(GVariant) theirs = NULL;

	(void)data;
	trade = lf_online_market_get_trade(t->partner_market);
	if (trade == NULL)
		return FALSE;
	g_variant_get_child(trade, 7, "@a(sa{sv})", &theirs);
	return g_variant_n_children(theirs) == 1;
}

static gboolean
partner_agreed(
	Gt       *t,
	gpointer  data
){
	GVariant *trade;
	gint64 gold;
	gboolean agreed;

	(void)data;
	trade = lf_online_market_get_trade(t->market);
	if (trade == NULL)
		return FALSE;
	g_variant_get_child(trade, 6, "x", &gold);
	g_variant_get_child(trade, 9, "b", &agreed);
	return gold == 60 && agreed;
}

static void
test_trade_window(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	const gchar *want[2];
	PurseIs purse;
	LfItem *sword;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	partner_join(t);
	g_assert_true(run_until(t, both_in_room, NULL));
	g_assert_cmpint(partner_answer(t, lf_online_market_coins_request(t->partner_market,
	                LF_MARKET_ACTION_DEPOSIT, 80, NULL)), ==, LF_MARKET_STATUS_OK);
	sword = give_weapon(t, 0);
	name = lf_item_get_name(sword);

	/* brisienna asks the nearest player: wren's window opens */
	g_assert_true(lf_online_market_trade(t->partner_market, LF_TRADE_ACTION_INVITE, NULL, 0, NULL));
	wait_trade(t, t->market, LF_TRADE_STATE_INVITED);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PLAYER_TRADE));
	g_assert_false(lf_ui_player_trade_window_click(t->ui, "Confirm"));
	g_assert_true(lf_ui_player_trade_window_click(t->ui, "Accept"));
	wait_trade(t, t->market, LF_TRADE_STATE_OPEN);
	wait_trade(t, t->partner_market, LF_TRADE_STATE_OPEN);

	/* Offer item lists the pack; a pick offers it */
	g_assert_true(lf_ui_player_trade_window_click(t->ui, "Offer"));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(t, "PlayerTradeWindowMine"))), ==,
	                "Pick an item to offer");
	{
		guint row;
		gboolean picked;

		/* the sword's row among the pack's tradable items */
		picked = FALSE;
		for (row = 0; row < 6 && !picked; row++) {
			g_autofree gchar *part = g_strdup_printf("PlayerTradeWindowMine%u", row);
			LfUiFrame *frame = lf_ui_manager_get_frame(t->ui, part);

			if (frame != NULL && lf_ui_frame_is_shown(frame) &&
			    g_str_has_prefix(lf_ui_button_get_text(LF_UI_BUTTON(frame)), name)) {
				g_autofree gchar *click = g_strdup_printf("Mine%u", row);

				g_assert_true(lf_ui_player_trade_window_click(t->ui, click));
				picked = TRUE;
			}
		}
		g_assert_true(picked);
	}
	g_assert_false(carries(t, sword));
	g_assert_true(run_until(t, offer_shown, NULL));
	g_assert_cmpuint(lf_online_goods_get_pending_count(t->goods), ==, 0);

	/* brisienna gives 60 gold; both agree; the swap */
	g_assert_true(lf_online_market_trade(t->partner_market, LF_TRADE_ACTION_SET_GOLD, NULL, 60, NULL));
	g_assert_true(lf_online_market_trade(t->partner_market, LF_TRADE_ACTION_CONFIRM, NULL, 0, NULL));
	/* wren agrees once the gold and brisienna's agreement show */
	g_assert_true(run_until(t, partner_agreed, NULL));
	g_assert_true(lf_ui_player_trade_window_click(t->ui, "Confirm"));
	wait_trade(t, t->market, LF_TRADE_STATE_DONE);
	purse.account = "wren";
	purse.coins = 60;
	g_assert_true(run_until(t, server_purse_is, &purse));
	g_assert_cmpint(server_purse(t, "brisienna"), ==, 20);
	g_assert_false(carries(t, sword));
	g_assert_cmpuint(count_named(t, name), ==, 0);

	/* a cancelled trade: the offered item comes back by itself */
	sword = give_weapon(t, 2);
	g_clear_pointer(&name, g_free);
	name = lf_item_get_name(sword);
	g_assert_true(lf_online_market_trade(t->market, LF_TRADE_ACTION_INVITE, "brisienna", 0, NULL));
	wait_trade(t, t->partner_market, LF_TRADE_STATE_INVITED);
	g_assert_true(lf_online_market_trade(t->partner_market, LF_TRADE_ACTION_ACCEPT, "wren", 0, NULL));
	wait_trade(t, t->market, LF_TRADE_STATE_OPEN);
	g_assert_true(lf_online_goods_offer(t->goods, sword, &error));
	g_assert_no_error(error);
	g_assert_true(run_until(t, offer_shown, NULL));
	g_assert_true(lf_online_market_trade(t->partner_market, LF_TRADE_ACTION_CANCEL, NULL, 0, NULL));
	wait_trade(t, t->market, LF_TRADE_STATE_CANCELLED);
	want[0] = name;
	want[1] = "1";
	g_assert_true(run_until(t, named_count_is, (gpointer)want));
	g_assert_true(run_until(t, nothing_pending, NULL));
	/* Close on an ended trade only closes */
	g_assert_true(lf_ui_player_trade_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PLAYER_TRADE));
}

/* ------------------------------------------------------------------ */
/* The auction house window                                           */

static gboolean
row_starts(
	Gt       *t,
	gpointer  data
){
	const gchar *row;

	row = lf_ui_market_window_get_row(t->ui, 0);
	return row != NULL && strstr(row, (const gchar *)data) != NULL;
}

static gboolean
status_is(
	Gt       *t,
	gpointer  data
){
	const gchar *status;

	status = lf_ui_market_window_get_status(t->ui);
	return status != NULL && g_strcmp0(status, (const gchar *)data) == 0;
}

static gboolean
listed(
	Gt       *t,
	gpointer  data
){
	return lf_server_market_get_listing_count(lf_server_get_market(t->server), NULL) ==
	       (guint)GPOINTER_TO_UINT(data);
}

/*
 * M21 integration: the item tooltip of a window row (ui.item-tooltips
 * on): the pointer rests on @frame_name; the item shown, or NULL
 */
static LfItem *
row_tooltip(
	Gt          *t,
	const gchar *frame_name
){
	LfUiFrame *frame;
	LfUiRect rect;

	lf_ui_manager_update(t->ui, 1.0 / 60.0);
	lf_ui_manager_layout(t->ui, 320, 200);
	frame = lf_ui_manager_get_frame(t->ui, frame_name);
	g_assert_nonnull(frame);
	g_assert_true(lf_ui_frame_get_rect(frame, &rect));
	lf_ui_item_tooltip_set_pointer(t->ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	lf_ui_manager_pointer_move(t->ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	lf_ui_manager_update(t->ui, 1.0 / 60.0);
	lf_ui_item_tooltip_update(t->ui, 1.0);
	return lf_ui_item_tooltip_get_shown(t->ui, NULL);
}

static void
test_market_window(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *name = NULL;
	PurseIs purse;
	LfItem *sword;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	partner_join(t);
	/* brisienna lists a blade in region 3 */
	sword = give_weapon(t, 0);
	name = lf_item_get_name(sword);
	state = lf_item_save_state(sword);
	g_assert_cmpint(partner_answer(t, lf_online_market_coins_request(t->partner_market,
	                LF_MARKET_ACTION_DEPOSIT, 10, NULL)), ==, LF_MARKET_STATUS_OK);
	g_assert_cmpint(partner_answer(t, lf_online_market_sell(t->partner_market, "region-3", state, name,
	                "right-hand", 30, 90, LF_MARKET_DURATION_SHORT, NULL)), ==, LF_MARKET_STATUS_OK);

	/* the window on region 3: Browse shows the lot */
	g_assert_true(lf_ui_market_window_open(t->ui, 3, "Region Three"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_MARKET));
	g_assert_cmpstr(lf_ui_market_window_get_house(t->ui), ==, "region-3");
	g_assert_true(run_until(t, row_starts, (gpointer)name));
	/* M21 integration: the lot's WoW style tooltip, built from the listing's item state */
	g_object_set(t->world.config, "ui-item-tooltips", TRUE, NULL);
	{
		LfItem *shown;
		g_autofree gchar *shown_name = NULL;

		shown = row_tooltip(t, "MarketWindowRow0");
		g_assert_nonnull(shown);
		shown_name = lf_item_get_name(shown);
		g_assert_cmpstr(shown_name, ==, name);
	}
	g_object_set(t->world.config, "ui-item-tooltips", FALSE, NULL);
	/* Deposit through the input box */
	g_assert_true(lf_ui_market_window_click(t->ui, "Deposit"));
	answer_box(t, "100");
	g_assert_true(run_until(t, status_is, (gpointer)"Done."));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 900);
	/* select, Bid 35 */
	g_assert_false(lf_ui_market_window_click(t->ui, "Action0"));
	g_assert_true(lf_ui_market_window_click(t->ui, "Row0"));
	g_assert_true(lf_ui_market_window_click(t->ui, "Action0"));
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, "30");
	answer_box(t, "35");
	purse.account = "wren";
	purse.coins = 65;
	g_assert_true(run_until(t, server_purse_is, &purse));
	g_assert_true(run_until(t, row_starts, (gpointer)"(leading)"));
	/* the realm's house is a separate one */
	g_assert_true(lf_ui_market_window_click(t->ui, "House"));
	g_assert_cmpstr(lf_ui_market_window_get_house(t->ui), ==, LF_MARKET_REALM_HOUSE);
	g_assert_true(lf_ui_market_window_click(t->ui, "House"));

	/* Sell: the pack's sword, minimum 25, buyout 0 */
	g_assert_true(lf_ui_market_window_click(t->ui, "Sell"));
	g_assert_nonnull(lf_ui_market_window_get_row(t->ui, 0));
	{
		guint row;
		gboolean picked;

		picked = FALSE;
		for (row = 0; row < LF_UI_MARKET_WINDOW_ROWS && !picked; row++) {
			const gchar *text = lf_ui_market_window_get_row(t->ui, row);

			if (text != NULL && strstr(text, name) != NULL) {
				g_autofree gchar *click = g_strdup_printf("Row%u", row);

				g_assert_true(lf_ui_market_window_click(t->ui, click));
				picked = TRUE;
			}
		}
		g_assert_true(picked);
	}
	g_assert_true(lf_ui_market_window_click(t->ui, "Action0"));
	answer_box(t, "25");
	answer_box(t, "0");
	g_assert_false(carries(t, sword));
	g_assert_true(run_until(t, listed, GUINT_TO_POINTER(2)));
	/* Mine: wren's lot and the lead */
	g_assert_true(lf_ui_market_window_click(t->ui, "Mine"));
	g_assert_true(run_until(t, row_starts, (gpointer)"(yours)"));
	/* withdraw it: back through the mailbox */
	g_assert_true(lf_ui_market_window_click(t->ui, "Row0"));
	g_assert_true(lf_ui_market_window_click(t->ui, "Action0"));
	g_assert_true(run_until(t, listed, GUINT_TO_POINTER(1)));
	g_assert_true(run_until(t, nothing_pending, NULL));
	{
		const gchar *want[2];

		want[0] = name;
		want[1] = "1";
		g_assert_true(run_until(t, named_count_is, (gpointer)want));
	}
	/* Mailbox tab, Close */
	g_assert_true(lf_ui_market_window_click(t->ui, "Mailbox"));
	g_assert_true(lf_ui_market_window_click(t->ui, "Close"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_MARKET));
}

/* ------------------------------------------------------------------ */
/* lf.market                                                          */

static void
test_script(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *source = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	LfItem *sword;

	(void)data;
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	sword = give_weapon(t, 0);
	/* the online feature leaves the goods on the session like this */
	g_object_set_data(G_OBJECT(t->session), "lf-online-goods", t->goods);
	source = g_strdup_printf(
		"assert(lf.market.state() == 'online')\n"
		"assert(lf.market.purse() == -1)\n"
		"assert(lf.market.deposit(50) > 0)\n"
		"assert(lf.market.deposit(0) == 0)\n"
		"assert(lf.market.sell(%" G_GUINT64_FORMAT ", 'region-3', 20, 0, 'medium') > 0)\n"
		"assert(lf.market.sell(424242, 'region-3', 20) == 0)\n"
		"assert(lf.market.sell(1, 'nowhere', 20) == 0)\n"
		"assert(lf.market.pending() == 2)\n"
		"assert(lf.market.trade_state() == 'none')\n"
		"assert(lf.market.trade_items() == 0)\n"
		"assert(lf.market.trade('invite', '') == true)\n"
		"assert(not pcall(lf.market.trade, 'haggle'))\n"
		"assert(lf.market.offer(424242) == false)\n"
		"assert(lf.market.row(0) == '')\n"
		"assert(lf.market.status() == '')\n"
		"ok = true\n", lf_item_get_uid(sword));
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "market.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
	/* what the script asked happened */
	g_assert_true(run_until(t, nothing_pending, NULL));
	g_assert_cmpint(server_purse(t, "wren"), ==, 50 - 2);
	g_assert_cmpuint(lf_server_market_get_listing_count(lf_server_get_market(t->server), "region-3"), ==, 1);
	g_assert_false(carries(t, sword));
	g_object_set_data(G_OBJECT(t->session), "lf-online-goods", NULL);
}

/* ------------------------------------------------------------------ */
/* Offline                                                            */

static void
test_offline(
	Gt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfItem *sword;
	static const LfLocationSummary locations[] = {
		{ "Glenpoint Hamlet", 0, 0, 0, LF_LOCATION_TYPE_TOWN_HAMLET, 0, FALSE, 0, 0, 0 },
		{ "Firstcity", 0, 0, 0, LF_LOCATION_TYPE_TOWN_CITY, 0, FALSE, 0, 0, 0 },
		{ "Glenpoint", 0, 0, 0, LF_LOCATION_TYPE_TOWN_CITY, 0, FALSE, 0, 0, 0 }
	};

	(void)data;
	/* the capital: the city named like the region, else the first city */
	g_assert_cmpint(lf_market_capital_index(locations, 3, "Glenpoint"), ==, 2);
	g_assert_cmpint(lf_market_capital_index(locations, 3, "Elsewhere"), ==, 1);
	g_assert_cmpint(lf_market_capital_index(locations, 1, "Glenpoint"), ==, -1);
	g_assert_cmpint(lf_market_capital_index(NULL, 0, NULL), ==, -1);
	if (!t->ready) {
		g_test_skip("built without GnuTLS");
		return;
	}
	lf_online_client_disconnect(t->client);
	sword = give_weapon(t, 0);
	g_assert_false(lf_ui_market_window_open(t->ui, 3, "Region Three"));
	g_assert_false(lf_ui_market_window_open_auctioneer(t->ui, t->session));
	g_assert_cmpuint(lf_online_goods_sell(t->goods, sword, "region-3", 20, 0, LF_MARKET_DURATION_SHORT, &error),
	                 ==, 0);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_false(lf_online_goods_offer(t->goods, sword, &error));
	g_clear_error(&error);
	g_assert_cmpuint(lf_online_goods_deposit(t->goods, 10, &error), ==, 0);
	g_clear_error(&error);
	g_assert_true(carries(t, sword));
	g_assert_cmpint(lf_entity_get_gold(t->player), ==, 1000);
	g_assert_cmpuint(lf_online_goods_get_pending_count(t->goods), ==, 0);
	/* without goods neither window opens */
	lf_ui_market_window_set_goods(t->ui, NULL);
	g_assert_false(lf_ui_player_trade_window_open(t->ui));
}

int
main(
	int   argc,
	char *argv[]
){
	/* no GSettings schemas in the isolated dirs: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/online/goods/pack", Gt, NULL, gt_setup, test_goods_pack, gt_teardown);
	g_test_add("/online/goods/lost-answers", Gt, NULL, gt_setup, test_goods_lost_answers, gt_teardown);
	g_test_add("/online/goods/journal", Gt, NULL, gt_setup, test_journal, gt_teardown);
	g_test_add("/online/goods/trade-window", Gt, NULL, gt_setup, test_trade_window, gt_teardown);
	g_test_add("/online/goods/market-window", Gt, NULL, gt_setup, test_market_window, gt_teardown);
	g_test_add("/online/goods/script", Gt, NULL, gt_setup, test_script, gt_teardown);
	g_test_add("/online/goods/offline", Gt, NULL, gt_setup, test_offline, gt_teardown);

	return g_test_run();
}
